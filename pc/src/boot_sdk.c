#include "game_random.h"
#include "pc/src/fixed_angle.h"
#include <string.h>
#include <sys/types.h>
#include <libgte.h>
#include <inline_c.h>
#include "gte_value.h"
#include "frames.h"
#include <libgpu.h>
#include <libpad.h>
#include "host_format.h"
#include "upload_mode.h"
#include "image_table.h" /* pc_image_name */
extern void pc_log(const char*);
extern void pc_present(void);
extern void pc_vram_upload(int, int, int, int, const void*, pc_upload_role);
extern void pc_vram_frame_read(int, int, int, int, void*);
extern void pc_store_image_debug(int, int, int, int, const void*);
extern void pc_vram_clear(int, int, int, int, int, int, int);
extern void pc_vram_rect(int, int, int, int, int, int, int);
extern void pc_unimplemented(const char*);
extern void pc_tick(void);
#include "audio.h"
#include "view_state.h"
#include "view.h"
#include "widescreen.h"
#include "draw_items.h"
/* Weak so the standalone GTE/GPU probes link without the audio objects. */
#pragma weak pc_audio_set_tick
#pragma weak pc_audio_enable_tick
extern int vs_core_elapsedFrameCounterTicks(void);
static unsigned int rng = 1;
/* vs_main_setDisplayOn(0) blanks the display until vs_main_setDisplayOn(1): the PS1 shows
 * black, not VRAM, while the game loads or rebuilds its frame buffers
 * (skipping the title's idle cutscene). The presenters draw black then;
 * ROOD_DISPLAY_MASK=0 ignores the mask (as before). */
int pc_display_masked;
extern char* getenv(const char*);
void vs_main_setDisplayOn(int mask)
{
    static int honour __attribute__((section(".data.rood_host"))) = -1; /* host setting: not saved state */
    if (honour < 0)
        honour = !getenv("ROOD_DISPLAY_MASK") || *getenv("ROOD_DISPLAY_MASK") != '0';
    pc_display_masked = honour && !mask;
    if (mask)
        pc_present();
}
/* libgpu's ClearImage (func_80029BE8 in SLUS_010.40) clips the size to
 * 1023 x 511, then uses the GPU fill only when x and w are both multiples of
 * 64 and draws a flat rectangle otherwise. Unclipped, the loading screen's
 * 1024 x 512 clear wraps to an empty fill and old VRAM shows behind
 * "NOW LOADING". */
void pc_surface_clear(const RECT* r, unsigned char red, unsigned char green, unsigned char blue)
{
    int w = r->w < 0 ? 0 : r->w > 1023 ? 1023 : r->w;
    int h = r->h < 0 ? 0 : r->h > 511 ? 511 : r->h;
    if ((r->x & 0x3f) || (w & 0x3f))
        pc_vram_rect(r->x, r->y, w, h, red, green, blue);
    else
        pc_vram_clear(r->x, r->y, w, h, red, green, blue);
}
/* The classic layer records uploads and reads (its draws at once: draw_items.c). A claimed
 * upload can be held back. Weak outside the battle builds. */
extern int pc_classic_immediate_load(int x, int y, int w, int h, const void* pixels) __attribute__((weak));
extern void pc_classic_immediate_store(int x, int y, int w, int h) __attribute__((weak));
/* Every upload is named where the game makes it (the image table, T5): the name goes with the rectangle and its words, so the write takes it
 * whenever it is made (now, or later when the classic layer held it back or a script replays it). */
void pc_surface_upload(const RECT* rect, const void* pixels, pc_upload_role role, pc_image_kind kind, const char* name)
{
    pc_image_name(rect->x, rect->y, rect->w, rect->h, pixels, kind, name);
    if (pc_classic_immediate_load && pc_classic_immediate_load(rect->x, rect->y, rect->w, rect->h, pixels))
        return;
    pc_vram_upload(rect->x, rect->y, rect->w, rect->h, pixels, role);
}
void pc_texture_upload(const RECT* rect, const void* pixels, const char* name)
{
    pc_surface_upload(rect, pixels, PC_UPLOAD_TEXTURE, PC_IMAGE_TEXTURE, name);
}
void pc_palette_upload(const RECT* rect, const void* colours, const char* name)
{
    pc_surface_upload(rect, colours, PC_UPLOAD_TEXTURE, PC_IMAGE_PALETTE, name);
}
void pc_picture_upload(const RECT* rect, const void* pixels, const char* name)
{
    pc_surface_upload(rect, pixels, PC_UPLOAD_TEXTURE, PC_IMAGE_PICTURE, name);
}
/* Read packed texture words from the provider. */
extern void pc_vram_read_area(int, int, int, int, void*);
int pc_vram_read(RECT* r, u_long* p)
{
    pc_store_image_debug(r->x, r->y, r->w, r->h, __builtin_return_address(0));
    if (pc_classic_immediate_store)
        pc_classic_immediate_store(r->x, r->y, r->w, r->h);
    pc_vram_read_area(r->x, r->y, r->w, r->h, p);
    return 0;
}
/* Images by name (T5 slice 6): the game asks for an image by its name and size and gets a handle; it writes the image's words by handle at
 * image-space places, and its draws name the handle. The host turns a handle into the place it has for now, the page and palette words of the
 * draws included. Two kinds of image share the handles: the pinned homes (image_homes.h: the images that always lie in one place, handle = index
 * + 1, a table of their own in read-only data) and the images the host places (pc_image_alloc: the loaders that choose a place at run time;
 * handle = generation << 16 | (homes + slot + 1), past the homes, so a handle kept past its image's free names no image). */
#include "images.h"
#include "image_homes.h"
extern void abort(void) __attribute__((noreturn));
enum { PC_IMAGE_HOMES = (int)(sizeof pc_image_homes / sizeof pc_image_homes[0]), PC_IMAGE_LIVE = 256, PC_IMAGE_NAME = 40 };
/* The images the host placed: game state (this unit's statics are saved with the game's, in rood_state_bss: a save state, a rewind and an
 * engine reload bring the table back with the handles the game holds). Nothing in it is an address: the name is held inline. */
static struct {
    char name[PC_IMAGE_NAME];
    pc_image_kind kind;
    unsigned char depth;
    short x, y, w, h;
    unsigned short generation; /* moves at every alloc of the slot: 1 the first */
    unsigned char live;
    unsigned char retiring; /* given up (pc_image_release): the game's retirement advances left before the slot is free; 0 in use */
    unsigned char parked; /* a model's texture whose place a claimer took, with no lent page free: its record in pc_image_parked + 1, 0 none */
    unsigned char unplaced; /* a model's texture born parked (pc_image_unplaced_place): no place in the space, ever; drawn by its twin */
    unsigned users; /* an unplaced texture's: the actor records that draw with it (bit r: vs_actors_actorRecords[r]), 0 for any other image */
} pc_image_live[PC_IMAGE_LIVE];
/* The texels of the models' textures that are parked (pc_image_move_tenants): kept here while the claimer holds their place (its entry
 * of no width: it holds no place), and written back when the place is clear again, or into a lent page that is free (pc_image_unpark).
 * Game state with the table. How many at once: the game's claims are all in rows 256-511 (the effects' pages 25-31, the GIM pictures'
 * pages, the shared sheets' homes), where a weapon's texture never is (rows 224-255) and an actor's lies in the slots of rows 256-511
 * (0-3: pages 16 and 18; 12-23: pages 29-31; native_model.c actor_origin) or in a lent page it moved to, still holding those slots. A
 * texture is at most a page wide (64 words) and holds one 64-row slot for every 64 rows it has (model_images.zig slotAt). So sixteen
 * slots' worth at most: sixteen textures, in sixteen strips of a slot's size (a texture in as many strips as its rows need).
 * The ETMs (load_etm.zig: the actors' texture moves' source, named by its page, never moved) are parked under an effect's or a sheet's
 * claim of their page (the scripts' 0x1A-0x1D): one for each shared sequence bank (three: objects 1-3, vs_event_scriptLoadObjectModel),
 * a page of at most 256 rows (four strips) each. The claims' records and strips are one pool, sized as the two counts added.
 * The unplaced textures (pc_image_unplaced_place: a model's load with no texture slot left, which the original drew with slot 0's texels)
 * have records and strips of their own, past the claims' (a claim never takes them, nor they a claim's). How many at once: on the disc's
 * rooms none in the game's order of loads and at most one in any order or with page 31 held by other than an actor, two with the debug
 * zone's event 511 (pc/docs/plans/2026-12-29-actors-by-image-handle.md "Unplaced textures"); so two records, and strips for the widest
 * texture of the disc (256 texels of 8 bits, 128 words, by 256 rows: eight strips of 32 rows) or two of any texture up to four slots. A
 * load past them fails by name (pc_image_fail), never on another's texels. */
enum {
    PC_IMAGE_PARKED_ACTORS = 16, PC_IMAGE_ACTOR_STRIPS = 16,
    PC_IMAGE_PARKED_ETMS = 3, PC_IMAGE_ETM_STRIPS = PC_IMAGE_PARKED_ETMS * 4,
    PC_IMAGE_PARKED_UNPLACED = 2, PC_IMAGE_UNPLACED_STRIPS = 8,
    PC_IMAGE_PARKED_CLAIMS = PC_IMAGE_PARKED_ACTORS + PC_IMAGE_PARKED_ETMS, PC_IMAGE_CLAIM_STRIPS = PC_IMAGE_ACTOR_STRIPS + PC_IMAGE_ETM_STRIPS,
    PC_IMAGE_PARKED = PC_IMAGE_PARKED_CLAIMS + PC_IMAGE_PARKED_UNPLACED, PC_IMAGE_STRIPS = PC_IMAGE_CLAIM_STRIPS + PC_IMAGE_UNPLACED_STRIPS,
    PC_IMAGE_STRIP_WORDS = 64 * 64, PC_IMAGE_KEPT_W = 128
};
static struct {
    short w, h; /* 0 a free record */
    signed char strips[8]; /* its rows' strips in pc_image_strips: PC_IMAGE_STRIP_WORDS words each, 64 rows of up to 64 words, 32 of up to 128 */
} pc_image_parked[PC_IMAGE_PARKED];
static unsigned short pc_image_strips[PC_IMAGE_STRIPS][PC_IMAGE_STRIP_WORDS];
/* The claims whose claimer is not placed yet (pc_image_claim_from_models): no parked texture goes back into one, nor any into it from
 * elsewhere, until an image of the claimer's name is asked for (pc_image_alloc_at, pc_image_place_near: placed there or not, the claim is
 * over; placed, the image holds the place itself) or the claim is given up (pc_image_unclaim; pc_image_free_placed, where the game frees
 * all its pages: a room left). The game's claimers place right after the claim, in the same call (effect_images.zig, gim_images.zig); a
 * test's claim may wait frames. Game state with the table. */
enum { PC_IMAGE_CLAIMS = 4 };
static struct {
    char name[PC_IMAGE_NAME];
    short x, y, w, h; /* w 0 a free record */
} pc_image_claims[PC_IMAGE_CLAIMS];
static void pc_image_unpark(void);
static void pc_image_extent(int slot, int* w, int* h);
static int pc_image_unplaced_strips_free(void);
enum { PC_IMAGE_SHARED = (int)(sizeof pc_image_shared / sizeof pc_image_shared[0]) };
/* A placed image as a home (its name pointing at the table's own copy), made when it is looked up: host memory, never saved. */
static pc_image_home pc_image_live_home[PC_IMAGE_LIVE] __attribute__((section(".data.rood_host")));
/* Host images (images.h pc_image_host; pc/docs/plans/2026-12-29-actors-by-image-handle.md S1): images with words and no place in the space. The
 * renderer keeps the words (tex_provider.h pc_tex_image_*: by id, the slot + 1, through hw_cmd.h pc_hwc_image_*); the table is game state
 * with the placed images'. handle = generation << 16 | (homes + PC_IMAGE_LIVE + slot + 1). */
static struct {
    char name[PC_IMAGE_NAME];
    pc_image_kind kind;
    unsigned char depth, live;
    short w, h;
    unsigned short generation;
} pc_image_hosts[PC_IMAGE_HOSTS];
extern void pc_hwc_image_set(unsigned, int, int, int) __attribute__((weak));
extern void pc_hwc_image_write(unsigned, int, int, int, int, const unsigned short*) __attribute__((weak));
extern void pc_hwc_image_drop(unsigned) __attribute__((weak));
extern void pc_hwc_image_from_space(unsigned, int, int, int, int, int, int) __attribute__((weak));
extern int pc_hwc_image_read(unsigned, int, int, int, int, unsigned short*) __attribute__((weak));
extern void pc_hwc_palette_released(int, int, int) __attribute__((weak));
/* A placed image gone (freed, or its retirement run out): the part of it in the palette rows (224-255 of the columns 768-1023) is given up, a
 * record in the order of the draws; the renderer counts a draw that reads those colours before something writes them again (render_stats
 * palette_reads_released). */
static void pc_image_gone(int slot)
{
    int x0 = pc_image_live[slot].x < 768 ? 768 : pc_image_live[slot].x, x1 = pc_image_live[slot].x + pc_image_live[slot].w;
    int y0 = pc_image_live[slot].y < 224 ? 224 : pc_image_live[slot].y, y1 = pc_image_live[slot].y + pc_image_live[slot].h;
    if (x1 > 1024)
        x1 = 1024;
    if (y1 > 256)
        y1 = 256;
    if (!pc_hwc_palette_released || pc_image_live[slot].unplaced || pc_image_live[slot].w <= 0)
        return;
    for (int y = y0; y < y1 && x0 < x1; ++y)
        pc_hwc_palette_released(x0, y, x1 - x0);
}
static pc_image pc_image_host_handle(int slot) { return (int)((unsigned)pc_image_hosts[slot].generation << 16) | (PC_IMAGE_HOMES + PC_IMAGE_LIVE + slot + 1); }
/* The host image `image` names (its slot), or -1: not a host image's handle, or one from before its image was given up. */
static int pc_image_host_slot(pc_image image)
{
    int slot = (image & 0xFFFF) - 1 - PC_IMAGE_HOMES - PC_IMAGE_LIVE;
    return image > 0 && slot >= 0 && slot < PC_IMAGE_HOSTS && pc_image_hosts[slot].live && pc_image_hosts[slot].generation == (unsigned)image >> 16 ? slot : -1;
}
/* The host image of this name (its slot), or -1. */
static int pc_image_host_named(const char* name)
{
    for (int slot = 0; slot < PC_IMAGE_HOSTS; ++slot)
        if (pc_image_hosts[slot].live && strcmp(pc_image_hosts[slot].name, name) == 0)
            return slot;
    return -1;
}
static const pc_image_home* pc_image_slot_home(int slot)
{
    pc_image_home* h = &pc_image_live_home[slot];
    *h = (pc_image_home){ pc_image_live[slot].name, pc_image_live[slot].kind, pc_image_live[slot].depth, pc_image_live[slot].x,
        pc_image_live[slot].y, pc_image_live[slot].w, pc_image_live[slot].h };
    return h;
}
static pc_image pc_image_slot_handle(int slot) { return (int)((unsigned)pc_image_live[slot].generation << 16) | (PC_IMAGE_HOMES + slot + 1); }
/* Every image there is now, one at a time: i below PC_IMAGE_HOMES is a pinned home, then the placed images in table order. The one walk
 * the names are looked up by (pc_image_named, pc_image_home_at: the state digest by name, the Lua HUD's places). 0 past the last. */
static pc_image pc_image_walk(int i, const pc_image_home** home)
{
    if (i < 0)
        return 0;
    if (i < PC_IMAGE_HOMES) {
        *home = &pc_image_homes[i];
        return i + 1;
    }
    i -= PC_IMAGE_HOMES;
    for (int slot = 0; slot < PC_IMAGE_LIVE; ++slot)
        if (pc_image_live[slot].live && i-- == 0) {
            *home = pc_image_slot_home(slot);
            return pc_image_slot_handle(slot);
        }
    return 0;
}
static void pc_image_fail(const char* what, const char* name)
{
    static int said __attribute__((section(".data.rood_host")));
    int test = getenv("ROOD_TEST") && getenv("ROOD_TEST")[0] == '1';
    char line[256];
    if (!said++ || test) {
        pc_format(line, sizeof line, "image: %s: %s", what, name ? name : "(none)");
        pc_log_line(line);
    }
    if (test)
        abort(); /* (a test run stops at the first image the game names wrongly) */
}
/* The place of `image`, or NULL (and `*why`) for none: no image, or a placed image's handle from before its slot was freed. */
static const pc_image_home* pc_image_find(pc_image image, const char** why)
{
    int index = (image & 0xFFFF) - 1, slot = index - PC_IMAGE_HOMES;
    *why = NULL;
    if (image <= 0 || index < 0 || (index < PC_IMAGE_HOMES && image >> 16)) {
        *why = "no image";
        return NULL;
    }
    if (index < PC_IMAGE_HOMES)
        return &pc_image_homes[index];
    if (slot >= PC_IMAGE_LIVE && pc_image_host_slot(image) >= 0) {
        *why = "a host image has no place in the space";
        return NULL;
    }
    if (slot >= PC_IMAGE_LIVE || !pc_image_live[slot].live || pc_image_live[slot].generation != (unsigned)image >> 16) {
        *why = "a handle from before its image was freed";
        return NULL;
    }
    return pc_image_slot_home(slot);
}
static const pc_image_home* pc_image_home_of(pc_image image)
{
    const char* why;
    const pc_image_home* home = pc_image_find(image, &why);
    if (home == NULL && image > 0)
        pc_image_fail(why, NULL);
    return home;
}
int pc_image_home_at(int i, const char** name, int* x, int* y, int* w, int* h)
{
    const pc_image_home* home;
    if (!pc_image_walk(i, &home))
        return 0;
    *name = home->name, *x = home->x, *y = home->y, *w = home->w, *h = home->h;
    return 1;
}
/* The placed image of this name (its slot), or -1. */
static int pc_image_live_slot(const char* name)
{
    for (int slot = 0; slot < PC_IMAGE_LIVE; ++slot)
        if (pc_image_live[slot].live && strcmp(pc_image_live[slot].name, name) == 0)
            return slot;
    return -1;
}
pc_image pc_image_named(const char* name)
{
    static int last __attribute__((section(".data.rood_host"))); /* (the draws of a screen name the same few images again and again) */
    const char* why;
    const pc_image_home* home = last > 0 ? pc_image_find(last, &why) : NULL;
    pc_image image;
    int i;
    if (home != NULL && strcmp(home->name, name) == 0)
        return last;
    for (i = 0; (image = pc_image_walk(i, &home)) != 0; ++i)
        if (strcmp(home->name, name) == 0)
            return last = image;
    if ((i = pc_image_host_named(name)) >= 0)
        return pc_image_host_handle(i);
    pc_image_fail("no image of this name", name);
    return 0;
}
/* The census of the actors' textures drawn without a native list (draw_items.c pc_item_census_texels): what kind of actor image the
 * rectangle meets, 1 a model's texture, 2 a weapon's, 3 an ETM, 0 none. */
int pc_image_actor_meets(int x, int y, int w, int h)
{
    for (int i = 0; i < PC_IMAGE_LIVE; ++i) {
        char* name = pc_image_live[i].name; /* (not const: the PS1 headers' strncmp) */
        int kind = !pc_image_live[i].live || pc_image_live[i].w <= 0 ? 0 : strncmp(name, "model.", 6) == 0 ? 1 : strncmp(name, "weapon.", 7) == 0 ? 2
                 : strncmp(name, "etm.", 4) == 0 ? 3 : 0;
        if (kind && x < pc_image_live[i].x + pc_image_live[i].w && pc_image_live[i].x < x + w && y < pc_image_live[i].y + pc_image_live[i].h
            && pc_image_live[i].y < y + h)
            return kind;
    }
    return 0;
}
pc_image pc_image_size_named(const char* name, int* w, int* h)
{
    const pc_image_home* home;
    pc_image image;
    int slot = pc_image_host_named(name);
    if (slot >= 0) {
        *w = pc_image_hosts[slot].w, *h = pc_image_hosts[slot].h;
        return pc_image_host_handle(slot);
    }
    for (int i = 0; (image = pc_image_walk(i, &home)) != 0; ++i)
        if (strcmp(home->name, name) == 0) {
            *w = home->w, *h = home->h;
            if ((image & 0xFFFF) > PC_IMAGE_HOMES) /* (a parked or unplaced one: its kept extent) */
                pc_image_extent((image & 0xFFFF) - 1 - PC_IMAGE_HOMES, w, h);
            return image;
        }
    *w = *h = 0;
    return 0;
}
pc_image pc_image_place(const char* name, int w, int h, pc_image_kind kind, int depth, int x, int y, const char** why)
{
    int i, slot = -1;
    *why = NULL;
    if (name == NULL || !name[0] || strlen(name) >= PC_IMAGE_NAME)
        *why = "no name, or a name too long";
    else if (w <= 0 || h <= 0 || x < 0 || y < 0 || x >= 1024 || y >= 512 || w > 1024 - x || h > 512 - y)
        *why = "no place in the space for it (until the draws carry handles, T8, the image goes where the loader asks)";
    else if (kind < PC_IMAGE_TEXTURE || kind > PC_IMAGE_PICTURE)
        *why = "no such kind of image";
    else if (kind == PC_IMAGE_TEXTURE ? depth < 0 || depth > 2 : depth != 0)
        *why = "no such texel size";
    for (i = 0; !*why && i < PC_IMAGE_SHARED; ++i)
        if (strcmp(pc_image_shared[i].name, name) == 0 && (pc_image_shared[i].x != x || pc_image_shared[i].y != y))
            *why = "an image whose place is the host's (image_homes.h pc_image_shared) asked for elsewhere";
    for (i = 0; !*why && i < PC_IMAGE_HOMES; ++i) {
        const pc_image_home* e = &pc_image_homes[i];
        if (strcmp(e->name, name) == 0)
            *why = "a pinned image has this name";
        else if (x < e->x + e->w && e->x < x + w && y < e->y + e->h && e->y < y + h)
            *why = "the place is a pinned image's home";
    }
    if (!*why && pc_image_host_named(name) >= 0)
        *why = "a host image has this name";
    for (i = 0; !*why && i < PC_IMAGE_LIVE; ++i) {
        if (!pc_image_live[i].live) {
            slot = slot < 0 ? i : slot;
            continue;
        }
        if (strcmp(pc_image_live[i].name, name) == 0)
            *why = "an image of this name is placed already";
        else if (pc_image_live[i].w > 0 && x < pc_image_live[i].x + pc_image_live[i].w && pc_image_live[i].x < x + w && y < pc_image_live[i].y + pc_image_live[i].h
                 && pc_image_live[i].y < y + h)
            *why = "the place is another placed image's";
    }
    if (!*why && slot < 0)
        *why = "no free slot in the table of placed images";
    if (*why)
        return 0;
    memcpy(pc_image_live[slot].name, name, strlen(name) + 1);
    pc_image_live[slot].kind = kind, pc_image_live[slot].depth = (unsigned char)depth;
    pc_image_live[slot].x = (short)x, pc_image_live[slot].y = (short)y, pc_image_live[slot].w = (short)w, pc_image_live[slot].h = (short)h;
    pc_image_live[slot].generation = (unsigned short)(pc_image_live[slot].generation % 0x7FFF + 1);
    pc_image_live[slot].live = 1, pc_image_live[slot].retiring = 0, pc_image_live[slot].parked = 0;
    pc_image_live[slot].unplaced = 0, pc_image_live[slot].users = 0;
    return pc_image_slot_handle(slot);
}
pc_image pc_image_host_place(const char* name, int w, int h, pc_image_kind kind, int depth, const char** why)
{
    int i, slot = -1;
    *why = NULL;
    if (name == NULL || !name[0] || strlen(name) >= PC_IMAGE_NAME)
        *why = "no name, or a name too long";
    else if (w <= 0 || h <= 0 || w > PC_IMAGE_HOST_W || h > PC_IMAGE_HOST_H)
        *why = "a host image is at most a page of the 4-bit mode (64 words by 256 rows)";
    else if (kind < PC_IMAGE_TEXTURE || kind > PC_IMAGE_PICTURE)
        *why = "no such kind of image";
    else if (kind == PC_IMAGE_TEXTURE ? depth < 0 || depth > 2 : depth != 0)
        *why = "no such texel size";
    else if (!pc_hwc_image_set)
        *why = "no host images in this build";
    for (i = 0; !*why && i < PC_IMAGE_HOMES; ++i)
        if (strcmp(pc_image_homes[i].name, name) == 0)
            *why = "a pinned image has this name";
    if (!*why && pc_image_live_slot(name) >= 0)
        *why = "an image of this name is placed already";
    for (i = 0; !*why && i < PC_IMAGE_HOSTS; ++i)
        if (!pc_image_hosts[i].live)
            slot = slot < 0 ? i : slot;
        else if (strcmp(pc_image_hosts[i].name, name) == 0)
            *why = "a host image has this name";
    if (!*why && slot < 0)
        *why = "no free slot in the table of host images";
    if (*why)
        return 0;
    memcpy(pc_image_hosts[slot].name, name, strlen(name) + 1);
    pc_image_hosts[slot].kind = kind, pc_image_hosts[slot].depth = (unsigned char)depth;
    pc_image_hosts[slot].w = (short)w, pc_image_hosts[slot].h = (short)h;
    pc_image_hosts[slot].generation = (unsigned short)(pc_image_hosts[slot].generation % 0x7FFF + 1);
    pc_image_hosts[slot].live = 1;
    pc_hwc_image_set((unsigned)slot + 1, w, h, depth);
    return pc_image_host_handle(slot);
}
pc_image pc_image_host(const char* name, int w, int h, pc_image_kind kind, int depth)
{
    const char* why;
    pc_image image = pc_image_host_place(name, w, h, kind, depth, &why);
    if (!image)
        pc_image_fail(why, name);
    return image;
}
int pc_image_unplace(pc_image image, const char** why)
{
    int host = pc_image_host_slot(image);
    if (host >= 0) {
        pc_image_hosts[host].live = 0;
        pc_hwc_image_drop((unsigned)host + 1);
        *why = NULL;
        return 1;
    }
    const pc_image_home* home = pc_image_find(image, why);
    if (home == NULL)
        return 0;
    if ((image & 0xFFFF) <= PC_IMAGE_HOMES) {
        *why = "a pinned image is not freed";
        return 0;
    }
    int slot = (image & 0xFFFF) - 1 - PC_IMAGE_HOMES;
    if (pc_image_live[slot].parked) /* (its slot's last user gone while parked: the texels go with it, never written over what came next) */
        pc_image_parked[pc_image_live[slot].parked - 1].w = 0, pc_image_live[slot].parked = 0;
    pc_image_gone(slot);
    pc_image_live[slot].live = 0, pc_image_live[slot].unplaced = 0, pc_image_live[slot].users = 0;
    pc_image_unpark();
    return 1;
}
/* (every placed image that overlaps the rectangle is retiring, and one does) */
static int pc_image_only_retiring_at(int x, int y, int w, int h)
{
    int any = 0;
    for (int i = 0; i < PC_IMAGE_LIVE; ++i)
        if (pc_image_live[i].live && pc_image_live[i].w > 0 && x < pc_image_live[i].x + pc_image_live[i].w && pc_image_live[i].x < x + w && y < pc_image_live[i].y + pc_image_live[i].h
            && pc_image_live[i].y < y + h) {
            if (!pc_image_live[i].retiring)
                return 0;
            any = 1;
        }
    return any;
}
static pc_image pc_image_place_near_(const char* name, int w, int h, pc_image_kind kind, int depth, int hint_x, int hint_y, const short* places,
    int n, const char** why)
{
    int slot = name ? pc_image_live_slot(name) : -1;
    pc_image image;
    if (slot >= 0 && pc_image_live[slot].retiring && pc_image_live[slot].w == w && pc_image_live[slot].h == h && pc_image_live[slot].kind == kind
        && pc_image_live[slot].depth == depth) {
        *why = NULL;
        pc_image_live[slot].retiring = 0; /* (asked for again before its retirement ran out: kept, where it is) */
        return pc_image_slot_handle(slot);
    }
    image = pc_image_place(name, w, h, kind, depth, hint_x, hint_y, why);
    if (!image && n > 0 && pc_image_only_retiring_at(hint_x, hint_y, w, h)) {
        const char* other;
        for (int i = 0; !image && i < n; ++i)
            image = pc_image_place(name, w, h, kind, depth, places[2 * i], places[2 * i + 1], &other);
        if (image)
            *why = NULL;
    }
    return image;
}
static pc_image pc_image_alloc_at_(const char* name, int w, int h, pc_image_kind kind, int depth, int x, int y);
/* (the claim of the place by this name over: its claimer came. 1 when there was one) */
static int pc_image_claim_over(const char* name)
{
    int over = 0;
    for (int i = 0; name && i < PC_IMAGE_CLAIMS; ++i)
        if (pc_image_claims[i].w && strcmp(pc_image_claims[i].name, name) == 0)
            pc_image_claims[i].w = 0, over = 1;
    return over;
}
/* (a claim not yet over lies on the rectangle) */
static int pc_image_claimed(int x, int y, int w, int h)
{
    for (int i = 0; i < PC_IMAGE_CLAIMS; ++i)
        if (pc_image_claims[i].w && x < pc_image_claims[i].x + pc_image_claims[i].w && pc_image_claims[i].x < x + w && y < pc_image_claims[i].y + pc_image_claims[i].h
            && pc_image_claims[i].y < y + h)
            return 1;
    return 0;
}
/* The claimer asked for (pc_image_claims): its claim over, and what is parked under it back if it went elsewhere or was refused. */
pc_image pc_image_place_near(const char* name, int w, int h, pc_image_kind kind, int depth, int hint_x, int hint_y, const short* places, int n,
    const char** why)
{
    int over = pc_image_claim_over(name);
    pc_image image = pc_image_place_near_(name, w, h, kind, depth, hint_x, hint_y, places, n, why);
    if (over)
        pc_image_unpark();
    return image;
}
pc_image pc_image_alloc_at(const char* name, int w, int h, pc_image_kind kind, int depth, int x, int y)
{
    int over = pc_image_claim_over(name);
    pc_image image = pc_image_alloc_at_(name, w, h, kind, depth, x, y);
    if (over)
        pc_image_unpark();
    return image;
}
void pc_image_unclaim(const char* name)
{
    if (pc_image_claim_over(name))
        pc_image_unpark();
}
pc_image pc_image_alloc_near(const char* name, int w, int h, pc_image_kind kind, int depth, int hint_x, int hint_y, const short* places, int n)
{
    const char* why;
    pc_image image = pc_image_place_near(name, w, h, kind, depth, hint_x, hint_y, places, n, &why);
    if (!image) {
        char named[96];
        pc_format(named, sizeof named, "%s (%d x %d at %d, %d)", name ? name : "(none)", w, h, hint_x, hint_y);
        pc_image_fail(why, named);
    }
    return image;
}
pc_image pc_image_alloc(const char* name, int w, int h, pc_image_kind kind, int depth, int hint_x, int hint_y)
{
    return pc_image_alloc_near(name, w, h, kind, depth, hint_x, hint_y, NULL, 0);
}
/* (a model's or a weapon's texture: game/battle/model_images.zig) */
static int pc_image_is_model(const char* name) { return strncmp(name, "model.", 6) == 0 || strncmp(name, "weapon.", 7) == 0; }
/* (an ETM's texture, the actors' texture moves' source: game/battle/load_etm.zig; named by its page, never moved: parked under a claim) */
static int pc_image_is_etm(const char* name) { return strncmp(name, "etm.", 4) == 0; }
/* (an effect's package texture: game/battle/effect_images.zig; drawn by its page's word, from data, never by handle) */
static int pc_image_is_effect(const char* name) { return strncmp(name, "effect.", 7) == 0; }
void pc_image_fault(const char* what, const char* name) { pc_image_fail(what, name); }
static pc_image pc_image_alloc_at_(const char* name, int w, int h, pc_image_kind kind, int depth, int x, int y)
{
    char named[96];
    const char* why = NULL;
    int slot = name ? pc_image_live_slot(name) : -1;
    pc_format(named, sizeof named, "%s (%d x %d at %d, %d)", name ? name : "(none)", w, h, x, y);
    if (slot >= 0) {
        if (pc_image_live[slot].retiring && pc_image_live[slot].x == x && pc_image_live[slot].y == y && pc_image_live[slot].w == w
            && pc_image_live[slot].h == h && pc_image_live[slot].kind == kind && pc_image_live[slot].depth == depth) {
            pc_image_live[slot].retiring = 0; /* (asked for again before its retirement ran out: kept, where it is: here) */
            return pc_image_slot_handle(slot);
        }
        if (!pc_image_live[slot].retiring) {
            pc_image_fail("an image of this name is placed already", named);
            return 0;
        }
        pc_image_gone(slot);
        pc_image_live[slot].live = 0, pc_image_live[slot].retiring = 0; /* (retiring elsewhere: its words are not these) */
    }
    /* Images still retiring where this one goes: written over now, as the original's load wrote over the page it had given up. */
    for (int i = 0; i < PC_IMAGE_LIVE; ++i)
        if (pc_image_live[i].live && pc_image_live[i].retiring && pc_image_live[i].w > 0 && x < pc_image_live[i].x + pc_image_live[i].w
            && pc_image_live[i].x < x + w && y < pc_image_live[i].y + pc_image_live[i].h && pc_image_live[i].y < y + h)
            pc_image_gone(i), pc_image_live[i].live = 0, pc_image_live[i].retiring = 0;
    pc_image image = pc_image_place(name, w, h, kind, depth, x, y, &why);
    if (!image)
        pc_image_fail(why, named);
    return image;
}
pc_image pc_image_model_at(int x, int y, int given_up)
{
    for (int slot = 0; slot < PC_IMAGE_LIVE; ++slot)
        if (pc_image_live[slot].live && !pc_image_live[slot].retiring && !pc_image_live[slot].unplaced && pc_image_live[slot].x == x
            && pc_image_live[slot].y == y && pc_image_is_model(pc_image_live[slot].name) && (pc_image_live[slot].w == 0) == (given_up != 0))
            return pc_image_slot_handle(slot);
    return 0;
}
/* A model's image under a shared home: the game's slot follows it (model_images.zig: the slot records' page words and the lent page's
 * reservation, in the same step). 1 when a texture slot held the image. */
extern int pc_model_image_moved(int from_x, int from_y, int to_x, int to_y, int w, int h) __attribute__((weak));
pc_image pc_image_held(const char* name)
{
    int slot = pc_image_live_slot(name);
    return slot >= 0 ? pc_image_slot_handle(slot) : 0;
}
void pc_image_free(pc_image image)
{
    const char* why;
    if (!pc_image_unplace(image, &why))
        pc_image_fail(why, NULL);
}
void pc_image_release_named(const char* name)
{
    int slot = pc_image_live_slot(name);
    if (slot >= 0 && !pc_image_live[slot].retiring)
        pc_image_live[slot].retiring = 2;
}
void pc_image_release_at(const char* prefix, int x, int y)
{
    size_t n = strlen(prefix);
    for (int slot = 0; slot < PC_IMAGE_LIVE; ++slot)
        if (pc_image_live[slot].live && !pc_image_live[slot].retiring && pc_image_live[slot].x == x && pc_image_live[slot].y == y
            && strncmp(pc_image_live[slot].name, prefix, n) == 0)
            pc_image_live[slot].retiring = 2;
}
void pc_image_free_named(const char* name)
{
    int slot = pc_image_live_slot(name);
    if (slot >= 0) {
        if (pc_image_live[slot].parked)
            pc_image_parked[pc_image_live[slot].parked - 1].w = 0, pc_image_live[slot].parked = 0;
        pc_image_gone(slot);
        pc_image_live[slot].live = 0, pc_image_live[slot].retiring = 0;
        pc_image_unpark();
    }
}
void pc_image_advance_retirements(void)
{
    int freed = 0;
    for (int slot = 0; slot < PC_IMAGE_LIVE; ++slot)
        if (pc_image_live[slot].live && pc_image_live[slot].retiring && --pc_image_live[slot].retiring == 0)
            pc_image_gone(slot), pc_image_live[slot].live = 0, freed = 1;
    if (freed) /* (a place given up: the textures parked under it go back) */
        pc_image_unpark();
}
void pc_image_free_placed(void)
{
    for (int slot = 0; slot < PC_IMAGE_LIVE; ++slot) {
        if (pc_image_live[slot].live)
            pc_image_gone(slot);
        pc_image_live[slot].live = 0, pc_image_live[slot].retiring = 0, pc_image_live[slot].parked = 0, pc_image_live[slot].unplaced = 0,
        pc_image_live[slot].users = 0;
    }
    for (int i = 0; i < PC_IMAGE_PARKED; ++i)
        pc_image_parked[i].w = 0;
    for (int i = 0; i < PC_IMAGE_CLAIMS; ++i)
        pc_image_claims[i].w = 0;
}
/* An image's name as a JSON string's contents, into `out` (PC_IMAGE_NAME * 6 + 1 bytes: six characters a byte at most). */
static void pc_image_json_name(char* out, const char* name)
{
    int k = 0;
    for (const unsigned char* c = (const unsigned char*)name; *c; ++c)
        if (*c == '"' || *c == '\\')
            out[k++] = '\\', out[k++] = (char)*c;
        else if (*c < 0x20)
            k += pc_format(out + k, PC_IMAGE_NAME * 6 + 1 - k, "\\u%04x", *c);
        else
            out[k++] = (char)*c;
    out[k] = 0;
}
int pc_image_allocations_json(char* out, int size)
{
    int n = pc_format(out, size, "{\"pinned\":%d,\"live\":[", PC_IMAGE_HOMES), first = 1;
    for (int i = 0; i < PC_IMAGE_LIVE && n < size; ++i) {
        char name[PC_IMAGE_NAME * 6 + 1];
        if (!pc_image_live[i].live || pc_image_live[i].unplaced)
            continue;
        pc_image_json_name(name, pc_image_live[i].name);
        n += pc_format(out + n, size - n,
            "%s{\"name\":\"%s\",\"handle\":%d,\"generation\":%u,\"kind\":%d,\"depth\":%d,\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"retiring\":%d,"
            "\"parked\":%d}",
            first ? "" : ",", name, pc_image_slot_handle(i), pc_image_live[i].generation, (int)pc_image_live[i].kind, pc_image_live[i].depth,
            pc_image_live[i].x, pc_image_live[i].y, pc_image_live[i].w, pc_image_live[i].h, pc_image_live[i].retiring,
            pc_image_live[i].parked ? pc_image_parked[pc_image_live[i].parked - 1].w : 0);
        first = 0;
    }
    if (n < size)
        n += pc_format(out + n, size - n, "],\"unplaced\":[");
    first = 1;
    for (int i = 0; i < PC_IMAGE_LIVE && n < size; ++i) {
        char name[PC_IMAGE_NAME * 6 + 1];
        if (!pc_image_live[i].live || !pc_image_live[i].unplaced)
            continue;
        pc_image_json_name(name, pc_image_live[i].name);
        const int r = pc_image_live[i].parked - 1;
        n += pc_format(out + n, size - n, "%s{\"name\":\"%s\",\"handle\":%d,\"generation\":%u,\"depth\":%d,\"w\":%d,\"h\":%d,\"users\":%u,\"record\":%d}",
            first ? "" : ",", name, pc_image_slot_handle(i), pc_image_live[i].generation, pc_image_live[i].depth, pc_image_parked[r].w,
            pc_image_parked[r].h, pc_image_live[i].users, r - PC_IMAGE_PARKED_CLAIMS);
        first = 0;
    }
    if (n < size)
        n += pc_format(out + n, size - n, "],\"unplaced_strips_free\":%d,\"host\":[", pc_image_unplaced_strips_free());
    first = 1;
    for (int i = 0; i < PC_IMAGE_HOSTS && n < size; ++i) {
        char name[PC_IMAGE_NAME * 6 + 1];
        if (!pc_image_hosts[i].live)
            continue;
        pc_image_json_name(name, pc_image_hosts[i].name);
        n += pc_format(out + n, size - n, "%s{\"name\":\"%s\",\"handle\":%d,\"generation\":%u,\"kind\":%d,\"depth\":%d,\"w\":%d,\"h\":%d}",
            first ? "" : ",", name, pc_image_host_handle(i), pc_image_hosts[i].generation, (int)pc_image_hosts[i].kind, pc_image_hosts[i].depth,
            pc_image_hosts[i].w, pc_image_hosts[i].h);
        first = 0;
    }
    if (n < size)
        n += pc_format(out + n, size - n, "]}");
    return n;
}
/* The game's page reservations (vs_render_legacyTexturePageReservations, BATTLE 146C.c): pages 0x19-0x1F (x (page - 16) * 64, rows
 * 256-511) that loaders take and give back; 0 a page no one holds. (weak: a build without the battle code has none, and moves nothing) */
extern char vs_render_legacyTexturePageReservations[] __attribute__((weak));
static int pc_image_is_shared(const char* name)
{
    for (int i = 0; i < PC_IMAGE_SHARED; ++i)
        if (strcmp(pc_image_shared[i].name, name) == 0)
            return 1;
    return 0;
}
/* (placed image `slot` could lie at (x, y): no pinned home, no home of a shared image (any of them may be asked for while it lives), no
 * other placed image there) */
static int pc_image_room_for(int slot, int x, int y)
{
    int w = pc_image_live[slot].w, h = pc_image_live[slot].h, i;
    if (x < 0 || y < 0 || w > 1024 - x || h > 512 - y)
        return 0;
    for (i = 0; i < PC_IMAGE_HOMES + PC_IMAGE_SHARED; ++i) {
        const pc_image_home* e = i < PC_IMAGE_HOMES ? &pc_image_homes[i] : &pc_image_shared[i - PC_IMAGE_HOMES];
        if (x < e->x + e->w && e->x < x + w && y < e->y + e->h && e->y < y + h)
            return 0;
    }
    for (i = 0; i < PC_IMAGE_LIVE; ++i)
        if (i != slot && pc_image_live[i].live && pc_image_live[i].w > 0 && x < pc_image_live[i].x + pc_image_live[i].w && pc_image_live[i].x < x + w
            && y < pc_image_live[i].y + pc_image_live[i].h && pc_image_live[i].y < y + h)
            return 0;
    return 1;
}
/* A free lent page for placed image `slot` (0x19-0x1F, x (page - 16) * 64, rows 256-511) at the same place in its page: no page of it
 * reserved, no image, pinned home or shared image's home there, and not over `e` (the place being claimed, or NULL). Its x, or -1. Only
 * these pages are known to be free: the rest of the space holds the game's uploads that are not yet images, which the host does not track
 * (the image table is a host record, not the game's state). (The rest of the space joins the search once every upload is a placed image:
 * A7-S20, pc/docs/plans/2026-12-25-t5-image-allocator.md.) */
static int pc_image_lent_place(int slot, int w, const pc_image_home* e)
{
    int x = pc_image_live[slot].x, y = pc_image_live[slot].y, h = pc_image_live[slot].h, offset = x & 63, pages = (offset + w + 63) / 64;
    short kept = pc_image_live[slot].w;
    if (y < 256)
        return -1;
    pc_image_live[slot].w = (short)w; /* (pc_image_room_for measures the entry) */
    for (int to = 0x19; to + pages - 1 <= 0x1F; ++to) {
        int page = to;
        while (page < to + pages && vs_render_legacyTexturePageReservations && vs_render_legacyTexturePageReservations[page] == 0)
            ++page;
        int nx = (to - 16) * 64 + offset;
        if (page == to + pages && pc_image_room_for(slot, nx, y) && !(e && nx < e->x + e->w && e->x < nx + w && y < e->y + e->h && e->y < y + h)
            && !pc_image_claimed(nx, y, w, h)) {
            pc_image_live[slot].w = kept;
            return nx;
        }
    }
    pc_image_live[slot].w = kept;
    return -1;
}
/* A model's image parked (its texels kept in pc_image_parked, the entry of no width) or put back: the game's slot follows (model_images.zig:
 * a lent page's reservation given back while the claimer holds it; taken again on the way back, 0 when the page is not free for it). */
extern void pc_model_image_parked(int x, int y, int w, int h) __attribute__((weak));
extern int pc_model_image_may_return(int x, int y, int w, int h) __attribute__((weak));
/* A shared image claims its home (pc_image_create): an image the draws name by handle that still lies there (a GIM picture whose pages
 * the game gave up while it goes on drawing it: Game Over's, under the LOAD menu's card sheet) moves to the pages the game lends at the
 * same place in its page (pc_image_lent_place). Its handle stays; its words go with it. On the PS1 the new image wrote over it. One with
 * no free lent page stays, named, and the claim faults. A model's texture with no free lent page is parked: its texels kept by the host,
 * its entry of no width (no place) until the place is clear again (pc_image_unpark); on the PS1 the claimer's texels stayed there. */
/* (the rows a strip holds of a kept texture w words wide: 64 up to a page's width, 32 up to two pages') */
static int pc_image_strip_rows_of(int w) { return w > 64 ? 32 : 64; }
/* (the rows of strip k of a kept texture w words wide and h rows high) */
static int pc_image_strip_rows(int w, int h, int k)
{
    int n = pc_image_strip_rows_of(w);
    return h - k * n < n ? h - k * n : n;
}
/* (row v of parked record r's kept texels: pc_image_parked[r].w words) */
static unsigned short* pc_image_kept_row(int r, int v)
{
    int n = pc_image_strip_rows_of(pc_image_parked[r].w);
    return pc_image_strips[pc_image_parked[r].strips[v / n]] + (v % n) * pc_image_parked[r].w;
}
/* (free record r given its extent, w words by h rows, and free strips of pc_image_strips[first .. last - 1] for them: 0 when there are not
 * enough, the record left free) */
static int pc_image_park_strips(int r, int w, int h, int first, int last)
{
    int k = 0, n = pc_image_strip_rows_of(w);
    for (int strip = first; strip < last && k * n < h; ++strip) {
        int used = 0;
        for (int i = 0; !used && i < PC_IMAGE_PARKED; ++i)
            for (int j = 0; !used && pc_image_parked[i].w && j * pc_image_strip_rows_of(pc_image_parked[i].w) < pc_image_parked[i].h; ++j)
                used = pc_image_parked[i].strips[j] == strip;
        if (!used)
            pc_image_parked[r].strips[k++] = (signed char)strip;
    }
    if (k * n < h)
        return 0;
    pc_image_parked[r].w = (short)w, pc_image_parked[r].h = (short)h;
    return 1;
}
static void pc_image_move_tenants(const pc_image_home* e, int models_only)
{
    for (int slot = 0; slot < PC_IMAGE_LIVE; ++slot) {
        int x = pc_image_live[slot].x, y = pc_image_live[slot].y, w = pc_image_live[slot].w, h = pc_image_live[slot].h;
        if (!pc_image_live[slot].live || w <= 0 /* (parked: no place) */ || !(x < e->x + e->w && e->x < x + w && y < e->y + e->h && e->y < y + h)
            || pc_image_is_shared(pc_image_live[slot].name) || (models_only && !pc_image_is_model(pc_image_live[slot].name) && !pc_image_is_etm(pc_image_live[slot].name)))
            continue;
        if (pc_image_is_effect(pc_image_live[slot].name)) {
            /* An effect's texture is drawn by its page's word, so a copy elsewhere would not be drawn: it gives its place up, the shared
             * image's texels where it was, as the original's sheet went over it (its load asked for again, later, places it anew). */
            pc_image_live[slot].live = 0, pc_image_live[slot].retiring = 0;
            continue;
        }
        int model = pc_image_is_model(pc_image_live[slot].name), etm = pc_image_is_etm(pc_image_live[slot].name);
        int nx = etm ? -1 : pc_image_lent_place(slot, w, e);
        pc_image image = pc_image_slot_handle(slot);
        if (nx < 0) {
            if (!model && !etm) {
                pc_image_fail("no free lent page for an image drawn by handle under a shared image's home", pc_image_live[slot].name);
                continue;
            }
            int r = 0;
            while (r < PC_IMAGE_PARKED_CLAIMS && pc_image_parked[r].w)
                ++r;
            if (r == PC_IMAGE_PARKED_CLAIMS || w > 64 || h > 256 || !pc_image_park_strips(r, w, h, 0, PC_IMAGE_CLAIM_STRIPS)) {
                pc_image_fail("no room to park a model's texture under a claim", pc_image_live[slot].name);
                continue;
            }
            for (int k = 0; k * pc_image_strip_rows_of(w) < h; ++k)
                pc_image_read(image, 0, k * pc_image_strip_rows_of(w), w, pc_image_strip_rows(w, h, k), pc_image_kept_row(r, k * pc_image_strip_rows_of(w)));
            pc_image_live[slot].parked = (unsigned char)(r + 1), pc_image_live[slot].w = 0;
            if (model && pc_model_image_parked)
                pc_model_image_parked(x, y, w, h);
            continue;
        }
        unsigned short* words = malloc((size_t)w * (size_t)h * sizeof *words);
        if (!words)
            continue;
        pc_image_read(image, 0, 0, w, h, words);
        pc_image_live[slot].x = (short)nx;
        pc_image_write(image, 0, 0, w, h, words);
        free(words);
        /* (a model's texture is drawn by its slot's page word, not by handle: the slot follows, in the same step) */
        if (model && !(pc_model_image_moved && pc_model_image_moved(x, y, pc_image_live[slot].x, y, w, h)))
            pc_image_fail("a model's image moved that no texture slot holds", pc_image_live[slot].name);
    }
}
/* The parked textures back (a place given up: an image freed, a claim over): each at its own place when nothing lies there now (no pinned
 * home, no placed image, retiring ones included, no claim whose claimer is not placed yet, and its lent page not reserved by another), else in a free lent page, its slot following, else it
 * stays parked. */
static void pc_image_unpark(void)
{
    for (int slot = 0; slot < PC_IMAGE_LIVE; ++slot) {
        if (!pc_image_live[slot].live || !pc_image_live[slot].parked || pc_image_live[slot].unplaced) /* (an unplaced texture stays so) */
            continue;
        int r = pc_image_live[slot].parked - 1, x = pc_image_live[slot].x, y = pc_image_live[slot].y, w = pc_image_parked[r].w, h = pc_image_parked[r].h;
        int clear = 1;
        for (int i = 0; clear && i < PC_IMAGE_HOMES; ++i) {
            const pc_image_home* e = &pc_image_homes[i];
            clear = !(x < e->x + e->w && e->x < x + w && y < e->y + e->h && e->y < y + h);
        }
        for (int i = 0; clear && i < PC_IMAGE_LIVE; ++i)
            clear = i == slot || !pc_image_live[i].live || pc_image_live[i].w <= 0 || !(x < pc_image_live[i].x + pc_image_live[i].w
                && pc_image_live[i].x < x + w && y < pc_image_live[i].y + pc_image_live[i].h && pc_image_live[i].y < y + h);
        int nx = -1, etm = pc_image_is_etm(pc_image_live[slot].name);
        if (clear && pc_image_claimed(x, y, w, h))
            clear = 0;
        if (clear && !etm && !(pc_model_image_may_return && pc_model_image_may_return(x, y, w, h)))
            clear = 0;
        if (!clear && (etm || (nx = pc_image_lent_place(slot, w, NULL)) < 0)) /* (an ETM only at its own page) */
            continue;
        pc_image_live[slot].w = (short)w, pc_image_live[slot].parked = 0, pc_image_parked[r].w = 0;
        if (nx >= 0)
            pc_image_live[slot].x = (short)nx;
        for (int k = 0; k * pc_image_strip_rows_of(w) < h; ++k)
            pc_image_write(pc_image_slot_handle(slot), 0, k * pc_image_strip_rows_of(w), w, pc_image_strip_rows(w, h, k), pc_image_kept_row(r, k * pc_image_strip_rows_of(w)));
        if (nx >= 0 && !(pc_model_image_moved && pc_model_image_moved(x, y, nx, y, w, h)))
            pc_image_fail("a model's image moved that no texture slot holds", pc_image_live[slot].name);
    }
}
/* (the words of the rectangle (x, y, w, h: rect[0..3]) of the space where it lies wholly in a parked image's place: from its kept texels,
 * the claimer's lying there now. 1 when one holds it) */
static int pc_image_kept_source(const short* rect, unsigned short* words)
{
    int sx = rect[0], sy = rect[1], w = rect[2], h = rect[3];
    for (int slot = 0; slot < PC_IMAGE_LIVE; ++slot) {
        if (!pc_image_live[slot].live || !pc_image_live[slot].parked || pc_image_live[slot].unplaced) /* (an unplaced one has no place) */
            continue;
        int r = pc_image_live[slot].parked - 1, ix = pc_image_live[slot].x, iy = pc_image_live[slot].y, iw = pc_image_parked[r].w;
        if (!(sx >= ix && sy >= iy && sx + w <= ix + iw && sy + h <= iy + pc_image_parked[r].h))
            continue;
        for (int row = 0; row < h; ++row)
            for (int col = 0; col < w; ++col) {
                int u = sx - ix + col, v = sy - iy + row;
                words[row * w + col] = pc_image_kept_row(r, v)[u];
            }
        return 1;
    }
    return 0;
}
static unsigned short pc_image_move_words[64 * 256] __attribute__((section(".data.rood_host")));
/* A texture move into a parked image (the actors' texture maps' frames, overlays and scrolls, a script's patch: model_images.zig): the copy
 * of the rectangle (x, y, w, h: rect[0..3]) in the space to (x, y), the image's place, made now into its kept texels, as the game's move
 * packet would have made it in the frame. A source in a parked image's place (its own, a scroll's; an ETM's under an effect) is read from
 * that image's kept texels (the claimer's lie there now); any other from the space. The part outside the image is not written. 1 when
 * `image` is a parked image. */
static void pc_image_twin_parked_moved(int slot, int x, int y, int w, int h);
/* (the move into the kept texels of parked image `slot`, its place taken as (ix, iy): its own for one a claimer parked, the place its
 * draws name for an unplaced one, whose source in that place is its own kept texels too: pc_image_unplaced_move) */
static void pc_image_move_into_kept(int slot, const short* rect, int x, int y, int ix, int iy)
{
    int r = pc_image_live[slot].parked - 1, iw = pc_image_parked[r].w, ih = pc_image_parked[r].h, w = rect[2], h = rect[3];
    unsigned short* words = pc_image_move_words;
    if (w <= 0 || h <= 0 || w > 64 || h > 256)
        return;
    if (pc_image_live[slot].unplaced && rect[0] >= ix && rect[1] >= iy && rect[0] + w <= ix + iw && rect[1] + h <= iy + ih) {
        for (int row = 0; row < h; ++row) /* (a scroll within its own texture) */
            memcpy(words + row * w, pc_image_kept_row(r, rect[1] - iy + row) + (rect[0] - ix), (size_t)w * 2);
    } else if (!pc_image_kept_source(rect, words)) {
        RECT from = { rect[0], rect[1], (short)w, (short)h };
        pc_vram_read(&from, (u_long*)words);
    }
    for (int row = 0; row < h; ++row)
        for (int col = 0; col < w; ++col) {
            int u = x - ix + col, v = y - iy + row;
            if (u >= 0 && v >= 0 && u < iw && v < ih)
                pc_image_kept_row(r, v)[u] = words[row * w + col];
        }
    pc_image_twin_parked_moved(slot, x - ix, y - iy, w, h); /* (its twin follows its true texels) */
}
int pc_image_parked_move(pc_image image, const short* rect, int x, int y)
{
    int slot = (image & 0xFFFF) - 1 - PC_IMAGE_HOMES;
    if ((image & 0xFFFF) <= PC_IMAGE_HOMES || slot >= PC_IMAGE_LIVE || !pc_image_live[slot].live || !pc_image_live[slot].parked
        || pc_image_live[slot].unplaced || pc_image_live[slot].generation != (unsigned short)((unsigned)image >> 16))
        return 0;
    pc_image_move_into_kept(slot, rect, x, y, pc_image_live[slot].x, pc_image_live[slot].y);
    return 1;
}
/* ---- the actors' twins (pc/docs/plans/2026-12-29-actors-by-image-handle.md S2) ----
 * A model's or weapon's placed image has a twin: a host copy of its true texels in the renderer's store (id PC_IMAGE_HOSTS + twin + 1), which
 * the actors' lists read (actor_native.c, by the slot their mesh's texels lie in). The true texels are its place in the space, or its kept
 * texels while it is parked under a claim (the space there holds the claimer's). The twin is copied again from them when they change, in the
 * records' order (after the write and before the draws that follow it): a write into the space that reaches its place (hw_cmd.c
 * pc_image_twins_space_written: an upload is "placed", a copy or a fill "moved"), a move into its kept texels (pc_image_parked_move: "moved"),
 * and every twin after a save state, a rewind or an engine reload (pc_image_twins_stale: "restored", at its next draw). S4 makes the moves
 * write the twin and these copies go. Host memory, never saved: a restore brings back the table and every twin is made current from it.
 * A column twin is a model image's column of its whole page (256 rows, the image's width): for a mesh whose texels run past the image's
 * head or foot, as the original drew it. Its image's rows are the image's true texels; the rows above and below are the space's there,
 * followed as the space is written: another model's image, or whatever was left (main's picture, whatever lies there). Zone 63's shade
 * (model 192, OBJ/C0.SHP, the disc's only such model by its rows against its texture's) has coloured polygons at rows 96-191 of its
 * page, past the foot of its 128 rows: the next slot's, empty when it first draws and model 195's once that loads. S6, which takes the
 * space away, must give those rows a source of their own. */
enum { PC_TWIN_PLACED, PC_TWIN_MOVED, PC_TWIN_RESTORED, PC_TWIN_REASONS };
enum { PC_TWIN_NO_IMAGE = 1, PC_TWIN_NO_UNPLACED, PC_TWIN_NO_FREE, PC_TWIN_NO_ROOM }; /* (why a lookup gave no twin) */
static struct {
    short live;                /* its image's slot in pc_image_live, -1 a free twin */
    unsigned short generation; /* ... and that image's generation */
    unsigned char stale;       /* to be copied again before its next draw (a restore) */
    unsigned char column;      /* the image's column of its whole page (the rows above and below the space's) */
} pc_image_twin[PC_IMAGE_TWINS] __attribute__((section(".data.rood_host")));
static int pc_image_twins_ready __attribute__((section(".data.rood_host")));
#define PC_TWIN_HOST __attribute__((section(".data.rood_host")))
static unsigned long long pc_image_twin_copies[PC_TWIN_REASONS] PC_TWIN_HOST, pc_image_twin_bytes[PC_TWIN_REASONS] PC_TWIN_HOST; /* by reason */
static unsigned long long pc_image_twin_refused PC_TWIN_HOST; /* twins asked for with the pool full */
static unsigned long long pc_image_twin_unowned PC_TWIN_HOST; /* actor texels no model's or weapon's image holds (a gimmick's too) */
static unsigned long long pc_image_twin_faults PC_TWIN_HOST; /* actor meshes drawn from the space for want of a twin (pc_image_twin_fault) */
static int pc_image_twin_why PC_TWIN_HOST;                   /* why the last lookup gave no twin (pc_image_twin_failed): PC_TWIN_NO_* */
static int pc_image_twins_force PC_TWIN_HOST;                /* a test's forced lookup failure (pc_image_twins_forced) */
static unsigned short pc_image_twin_words[PC_IMAGE_KEPT_W * 256] __attribute__((section(".data.rood_host")));
static unsigned pc_image_twin_id(int t) { return (unsigned)(PC_IMAGE_HOSTS + t + 1); }
static void pc_image_twins_init(void)
{
    if (pc_image_twins_ready)
        return;
    for (int t = 0; t < PC_IMAGE_TWINS; ++t)
        pc_image_twin[t].live = -1;
    pc_image_twins_ready = 1;
}
/* The extent of placed image `slot` (its width and height, kept by its parked record while it is parked) */
static void pc_image_extent(int slot, int* w, int* h)
{
    int r = pc_image_live[slot].parked - 1;
    *w = r >= 0 ? pc_image_parked[r].w : pc_image_live[slot].w;
    *h = r >= 0 ? pc_image_parked[r].h : pc_image_live[slot].h;
}
/* Twin `t`'s extent, and the row of the twin that is its image's first (0 but for a column twin). */
static int pc_image_twin_extent(int t, int* w, int* h)
{
    int slot = pc_image_twin[t].live;
    pc_image_extent(slot, w, h);
    if (!pc_image_twin[t].column)
        return 0;
    *h = 256;
    return pc_image_live[slot].y & 255;
}
/* Twin `t`'s rectangle (x, y, w, h, in the twin) copied again from its true texels: its image's (the space at its place, or its kept
 * texels while parked), a column twin's other rows the space's. */
static void pc_image_twin_copy(int t, int x, int y, int w, int h, int reason)
{
    int slot = pc_image_twin[t].live, r = pc_image_live[slot].parked - 1, tw, th, top = pc_image_twin_extent(t, &tw, &th), iw, ih;
    if (w <= 0 || h <= 0)
        return;
    pc_image_extent(slot, &iw, &ih);
    int ix = pc_image_live[slot].x, py = pc_image_live[slot].y - top; /* (the space's row of the twin's first) */
    int k0 = y > top ? y : top, k1 = y + h < top + ih ? y + h : top + ih; /* (its image's rows of these) */
    if (r < 0 || k0 >= k1) { /* (all from the space: its image's place, or a column's rows around it) */
        if (pc_hwc_image_from_space)
            pc_hwc_image_from_space(pc_image_twin_id(t), ix + x, py + y, x, y, w, h);
    } else {
        for (int row = k0; row < k1; ++row) /* (parked: its kept texels) */
            memcpy(pc_image_twin_words + (row - k0) * w, pc_image_kept_row(r, row - top) + x, (size_t)w * 2);
        if (pc_hwc_image_write)
            pc_hwc_image_write(pc_image_twin_id(t), x, k0, w, k1 - k0, pc_image_twin_words);
        if (pc_hwc_image_from_space && y < k0)
            pc_hwc_image_from_space(pc_image_twin_id(t), ix + x, py + y, x, y, w, k0 - y);
        if (pc_hwc_image_from_space && y + h > k1)
            pc_hwc_image_from_space(pc_image_twin_id(t), ix + x, py + k1, x, k1, w, y + h - k1);
    }
    ++pc_image_twin_copies[reason], pc_image_twin_bytes[reason] += (unsigned long long)w * (unsigned long long)h * 2;
}
/* The twin of placed image `slot` (`column`: its column twin; made and copied when it has none or its twin was another image's, copied
 * again when stale), -1 when the pool is full (counted) or the image is larger than a twin, the cause kept for its draw's fault
 * (pc_image_twin_failed). */
static int pc_image_twin_of(int slot, int column)
{
    int free = -1, w, h;
    pc_image_twins_init();
    if (pc_image_twins_force == 2) { /* (a test's: as if every twin were another image's) */
        ++pc_image_twin_refused, pc_image_twin_why = PC_TWIN_NO_FREE;
        return -1;
    }
    for (int t = 0; t < PC_IMAGE_TWINS; ++t) {
        int s = pc_image_twin[t].live;
        if (s == slot && pc_image_twin[t].generation == pc_image_live[slot].generation && pc_image_twin[t].column == column) {
            if (pc_image_twin[t].stale) {
                /* (made again: a restore can bring back another image under the same slot and generation, of another extent, and
                 * an engine reload's renderer holds no twin) */
                pc_image_twin_extent(t, &w, &h);
                if (w > PC_IMAGE_HOST_W << pc_image_live[slot].depth || h > PC_IMAGE_HOST_H) {
                    pc_image_twin_why = PC_TWIN_NO_ROOM; /* (its draw's fault: actor_native.c actor_twin) */
                    return -1;
                }
                if (pc_hwc_image_set)
                    pc_hwc_image_set(pc_image_twin_id(t), w, h, pc_image_live[slot].depth);
                pc_image_twin_copy(t, 0, 0, w, h, PC_TWIN_RESTORED);
                pc_image_twin[t].stale = 0;
            }
            return t;
        }
        if (free < 0 && (s < 0 || !pc_image_live[s].live || pc_image_live[s].generation != pc_image_twin[t].generation))
            free = t; /* (a free twin, or one whose image is gone) */
    }
    if (free < 0) {
        ++pc_image_twin_refused, pc_image_twin_why = PC_TWIN_NO_FREE;
        return -1;
    }
    pc_image_extent(slot, &w, &h);
    if (w > PC_IMAGE_HOST_W << pc_image_live[slot].depth || h > PC_IMAGE_HOST_H) {
        pc_image_twin_why = PC_TWIN_NO_ROOM;
        return -1;
    }
    pc_image_twin[free].live = (short)slot, pc_image_twin[free].generation = pc_image_live[slot].generation, pc_image_twin[free].stale = 0;
    pc_image_twin[free].column = (unsigned char)column;
    pc_image_twin_extent(free, &w, &h);
    if (pc_hwc_image_set)
        pc_hwc_image_set(pc_image_twin_id(free), w, h, pc_image_live[slot].depth);
    pc_image_twin_copy(free, 0, 0, w, h, PC_TWIN_PLACED);
    return free;
}
int pc_image_twin_for(int page_x, int page_y, const int box[4], int place[4])
{
    /* (asked for every mesh drawn, and an actor's meshes lie in one image: the last found is tried first, then the table; placed images
     * never overlap, so the image found is the table's either way) */
    static int last __attribute__((section(".data.rood_host")));
    for (int k = pc_image_twins_force == 1 ? PC_IMAGE_LIVE : -1; k < PC_IMAGE_LIVE; ++k) { /* (forced: as if no image held them) */
        int iw, ih, slot = k < 0 ? last : k;
        if ((k >= 0 && k == last) || !pc_image_live[slot].live || pc_image_live[slot].retiring || pc_image_live[slot].unplaced
            || !pc_image_is_model(pc_image_live[slot].name))
            continue; /* (an unplaced texture is found by its actor: pc_image_twin_own) */
        pc_image_extent(slot, &iw, &ih);
        int shift = pc_image_live[slot].depth == 0 ? 2 : pc_image_live[slot].depth == 1 ? 1 : 0; /* (texels a word) */
        int x0 = page_x + (box[0] >> shift), x1 = page_x + (box[2] >> shift), y0 = page_y + box[1], y1 = page_y + box[3];
        int ix = pc_image_live[slot].x, iy = pc_image_live[slot].y;
        /* (a box in the image's columns and page that runs past its head or foot: its column twin, the page's rows) */
        int column = x0 >= ix && x1 < ix + iw && (iy & ~255) == page_y && (y0 < iy || y1 >= iy + ih) && (y0 < iy + ih && y1 >= iy);
        if (!column && (x0 < ix || y0 < iy || x1 >= ix + iw || y1 >= iy + ih))
            continue;
        int t = pc_image_twin_of(slot, column);
        if (t < 0)
            return 0;
        last = slot;
        place[0] = (ix - page_x) << shift, place[1] = column ? 0 : iy - page_y, place[2] = iw << shift, place[3] = column ? 256 : ih;
        return (int)pc_image_twin_id(t);
    }
    ++pc_image_twin_unowned, pc_image_twin_why = PC_TWIN_NO_IMAGE;
    return 0;
}
const char* pc_image_twin_failed(void)
{
    switch (pc_image_twin_why) {
    case PC_TWIN_NO_IMAGE: return "no model's or weapon's image holds its texels";
    case PC_TWIN_NO_UNPLACED: return "its unplaced image is gone";
    case PC_TWIN_NO_FREE: return "every twin is taken";
    case PC_TWIN_NO_ROOM: return "its image is larger than a twin";
    default: return "(none)";
    }
}
void pc_image_twin_fault(const char* what, const char* name)
{
    ++pc_image_twin_faults;
    pc_image_fail(what, name);
}
void pc_image_twins_forced(int force) { pc_image_twins_force = force >= 0 && force <= 2 ? force : 0; }
void pc_image_twins_space_written(int x0, int y0, int x1, int y1, int moved)
{
    if (!pc_image_twins_ready)
        return;
    for (int t = 0; t < PC_IMAGE_TWINS; ++t) {
        int slot = pc_image_twin[t].live;
        if (slot < 0 || !pc_image_live[slot].live || pc_image_live[slot].generation != pc_image_twin[t].generation || pc_image_twin[t].stale)
            continue;
        int tw, th, top = pc_image_twin_extent(t, &tw, &th), ih = pc_image_live[slot].h;
        int ix = pc_image_live[slot].x, iy = pc_image_live[slot].y - top, a = x0 > ix ? x0 : ix, b = y0 > iy ? y0 : iy,
            c = x1 < ix + pc_image_live[slot].w - 1 ? x1 : ix + pc_image_live[slot].w - 1, d = y1 < iy + th - 1 ? y1 : iy + th - 1;
        if (a > c || b > d)
            continue;
        if (!pc_image_live[slot].parked)
            pc_image_twin_copy(t, a - ix, b - iy, c - a + 1, d - b + 1, moved ? PC_TWIN_MOVED : PC_TWIN_PLACED);
        else { /* (a parked image's true texels are its kept ones: the space there is the claimer's; a column's other rows follow it) */
            if (b < iy + top)
                pc_image_twin_copy(t, a - ix, b - iy, c - a + 1, (d < iy + top - 1 ? d : iy + top - 1) - b + 1, moved ? PC_TWIN_MOVED : PC_TWIN_PLACED);
            if (d >= iy + top + ih) {
                int from = b > iy + top + ih ? b : iy + top + ih;
                pc_image_twin_copy(t, a - ix, from - iy, c - a + 1, d - from + 1, moved ? PC_TWIN_MOVED : PC_TWIN_PLACED);
            }
        }
    }
}
static void pc_image_twin_parked_moved(int slot, int x, int y, int w, int h)
{
    int iw, ih;
    pc_image_extent(slot, &iw, &ih);
    int a = x > 0 ? x : 0, b = y > 0 ? y : 0, c = x + w < iw ? x + w : iw, d = y + h < ih ? y + h : ih;
    for (int t = 0; pc_image_twins_ready && t < PC_IMAGE_TWINS && a < c && b < d; ++t)
        if (pc_image_twin[t].live == slot && pc_image_twin[t].generation == pc_image_live[slot].generation && !pc_image_twin[t].stale) {
            int tw, th, top = pc_image_twin_extent(t, &tw, &th);
            pc_image_twin_copy(t, a, top + b, c - a, d - b, PC_TWIN_MOVED);
        }
}
void pc_image_twins_stale(void)
{
    if (!pc_image_twins_ready)
        return;
    for (int t = 0; t < PC_IMAGE_TWINS; ++t)
        pc_image_twin[t].stale = pc_image_twin[t].live >= 0;
}
int pc_image_twins_stats(unsigned long long copies[3], unsigned long long bytes[3], unsigned long long* refused, unsigned long long* unowned,
    unsigned long long* faults)
{
    int live = 0;
    for (int t = 0; pc_image_twins_ready && t < PC_IMAGE_TWINS; ++t)
        live += pc_image_twin[t].live >= 0 && pc_image_live[pc_image_twin[t].live].live
            && pc_image_live[pc_image_twin[t].live].generation == pc_image_twin[t].generation;
    for (int r = 0; r < PC_TWIN_REASONS; ++r)
        copies[r] = pc_image_twin_copies[r], bytes[r] = pc_image_twin_bytes[r];
    *refused = pc_image_twin_refused, *unowned = pc_image_twin_unowned, *faults = pc_image_twin_faults;
    return live;
}
/* ---- the unplaced textures (pc/docs/plans/2026-12-29-actors-by-image-handle.md "Unplaced textures") ----
 * A model's load that finds no texture slot (parse_shp.zig: slots 4-11 or 12-19 full and page 31 held) gets an image of its own born
 * parked: its texels kept in an unplaced record's strips, no place in the space (none is taken, none written, none ever moved into), its
 * twin read by its draws (pc_image_twin_own, by the actor record: actor_prepare.c). The original drew it with slot 0's texels. Who draws
 * with it is its mask of actor records (users): the load's record, a copy of it (.copy_shared) and a part that references its texture
 * (a two-part enemy's second), each added once; each record's release takes itself out (vs_content_releaseActorModel.zig), the last frees
 * it. A record is in one mask at most, and never also holds slots (those are counted by the slots' refCount instead). Game state with the
 * table: a save state, a rewind and an engine reload keep it, its twin copied again from the strips. */
static int pc_image_unplaced_slot(int record)
{
    int any = 0; /* (asked for every body drawn: none unplaced, the usual case, answered without the table) */
    for (int r = PC_IMAGE_PARKED_CLAIMS; r < PC_IMAGE_PARKED; ++r)
        any |= pc_image_parked[r].w != 0;
    for (int slot = 0; any && record >= 0 && record < 32 && slot < PC_IMAGE_LIVE; ++slot)
        if (pc_image_live[slot].live && pc_image_live[slot].unplaced && (pc_image_live[slot].users >> record & 1))
            return slot;
    return -1;
}
pc_image pc_image_unplaced_place(const char* name, int w, int h, int depth, const unsigned short* texels, int record)
{
    const char* why = NULL;
    int slot = -1, r = PC_IMAGE_PARKED_CLAIMS;
    if (record < 0 || record >= 32)
        why = "no such actor record";
    else if (pc_image_unplaced_slot(record) >= 0)
        why = "an actor record that draws with an unplaced texture loads another";
    else if (name == NULL || !name[0] || strlen(name) >= PC_IMAGE_NAME)
        why = "no name, or a name too long";
    else if (w <= 0 || h <= 0 || w > PC_IMAGE_KEPT_W || h > 256 || depth < 0 || depth > 1 || texels == NULL)
        why = "an unplaced texture is at most 128 words by 256 rows, of 4 or 8 bits a texel";
    else if (pc_image_live_slot(name) >= 0 || pc_image_host_named(name) >= 0)
        why = "an image of this name is placed already";
    for (int i = 0; !why && i < PC_IMAGE_LIVE && slot < 0; ++i)
        if (!pc_image_live[i].live)
            slot = i;
    if (!why && slot < 0)
        why = "no free slot in the table of placed images";
    while (!why && r < PC_IMAGE_PARKED && pc_image_parked[r].w)
        ++r;
    if (!why && (r == PC_IMAGE_PARKED || !pc_image_park_strips(r, w, h, PC_IMAGE_CLAIM_STRIPS, PC_IMAGE_STRIPS)))
        why = "no room for a model's texture with no texture slot (the unplaced textures' records and strips are all taken)";
    if (why) {
        pc_image_fail(why, name);
        return 0;
    }
    memcpy(pc_image_live[slot].name, name, strlen(name) + 1);
    pc_image_live[slot].kind = PC_IMAGE_TEXTURE, pc_image_live[slot].depth = (unsigned char)depth;
    pc_image_live[slot].x = pc_image_live[slot].y = pc_image_live[slot].w = pc_image_live[slot].h = 0;
    pc_image_live[slot].generation = (unsigned short)(pc_image_live[slot].generation % 0x7FFF + 1);
    pc_image_live[slot].live = 1, pc_image_live[slot].retiring = 0, pc_image_live[slot].parked = (unsigned char)(r + 1);
    pc_image_live[slot].unplaced = 1, pc_image_live[slot].users = 1u << record;
    for (int v = 0; v < h; ++v)
        memcpy(pc_image_kept_row(r, v), texels + (size_t)v * (size_t)w, (size_t)w * 2);
    return pc_image_slot_handle(slot);
}
/* (the unplaced textures' strips no record holds) */
static int pc_image_unplaced_strips_free(void)
{
    int n = 0;
    for (int strip = PC_IMAGE_CLAIM_STRIPS; strip < PC_IMAGE_STRIPS; ++strip) {
        int used = 0;
        for (int i = PC_IMAGE_PARKED_CLAIMS; !used && i < PC_IMAGE_PARKED; ++i)
            for (int j = 0; !used && pc_image_parked[i].w && j * pc_image_strip_rows_of(pc_image_parked[i].w) < pc_image_parked[i].h; ++j)
                used = pc_image_parked[i].strips[j] == strip;
        n += !used;
    }
    return n;
}
pc_image pc_image_unplaced_of(int record)
{
    int slot = pc_image_unplaced_slot(record);
    return slot >= 0 ? pc_image_slot_handle(slot) : 0;
}
int pc_image_unplaced_depth(int record)
{
    int slot = pc_image_unplaced_slot(record);
    return slot >= 0 ? pc_image_live[slot].depth : -1;
}
void pc_image_unplaced_add(int record, int from)
{
    int slot = pc_image_unplaced_slot(from);
    if (record < 0 || record >= 32 || slot < 0)
        pc_image_fail("an actor record added to an unplaced texture that its other record does not draw with", NULL);
    else if (pc_image_unplaced_slot(record) >= 0)
        pc_image_fail("an actor record added twice to the unplaced textures", pc_image_live[pc_image_unplaced_slot(record)].name);
    else
        pc_image_live[slot].users |= 1u << record;
}
int pc_image_unplaced_drop(int record)
{
    int slot = pc_image_unplaced_slot(record);
    if (slot < 0)
        return 0;
    pc_image_live[slot].users &= ~(1u << record);
    if (!pc_image_live[slot].users)
        pc_image_free(pc_image_slot_handle(slot));
    return 1;
}
int pc_image_unplaced_move(pc_image image, const short* rect, int x, int y, int ox, int oy)
{
    int slot = (image & 0xFFFF) - 1 - PC_IMAGE_HOMES;
    if ((image & 0xFFFF) <= PC_IMAGE_HOMES || slot >= PC_IMAGE_LIVE || !pc_image_live[slot].live || !pc_image_live[slot].unplaced
        || pc_image_live[slot].generation != (unsigned short)((unsigned)image >> 16))
        return 0;
    pc_image_move_into_kept(slot, rect, x, y, ox, oy);
    return 1;
}
int pc_image_twin_own(pc_image image, int place[4])
{
    int slot = (image & 0xFFFF) - 1 - PC_IMAGE_HOMES, w, h;
    if (pc_image_twins_force == 1 || (image & 0xFFFF) <= PC_IMAGE_HOMES || slot >= PC_IMAGE_LIVE || !pc_image_live[slot].live
        || !pc_image_live[slot].unplaced || pc_image_live[slot].generation != (unsigned short)((unsigned)image >> 16)) {
        pc_image_twin_why = PC_TWIN_NO_UNPLACED; /* (forced: as if it were) */
        return 0;
    }
    int t = pc_image_twin_of(slot, 0), shift = pc_image_live[slot].depth == 0 ? 2 : 1;
    if (t < 0)
        return 0;
    pc_image_extent(slot, &w, &h);
    place[0] = 0, place[1] = 0, place[2] = w << shift, place[3] = h;
    return (int)pc_image_twin_id(t);
}
/* A texture move into a placed image whose source lies in a parked image's place (an ETM's frames while an effect holds its page): made
 * now from the kept texels into the image (a move packet would copy the claimer's). The part outside the image is not written. 1 when
 * it was made so, 0 when no parked image holds the source (the move packet's to make). */
int pc_image_kept_move(pc_image image, const short* rect, int x, int y)
{
    const pc_image_home* home = pc_image_home_of(image);
    int w = rect[2], h = rect[3];
    if (home == NULL || w <= 0 || h <= 0 || w > 64 || h > 256 || !pc_image_kept_source(rect, pc_image_move_words))
        return 0;
    int x0 = x < home->x ? home->x : x, y0 = y < home->y ? home->y : y;
    int x1 = x + w > home->x + home->w ? home->x + home->w : x + w, y1 = y + h > home->y + home->h ? home->y + home->h : y + h;
    for (int row = y0; x0 < x1 && row < y1; ++row)
        pc_image_write(image, x0 - home->x, row - home->y, x1 - x0, 1, pc_image_move_words + (row - y) * w + (x0 - x));
    return 1;
}
/* A GIM picture's claim of the pages the game reserves for it (game/battle/gim_images.zig): the models' textures that lie there move
 * as under a shared image's claim (their slots follow), or are parked until the place is clear. On the PS1 the picture went over them
 * (Game Over's, gim.9 in page 31, over a slot-20 model's texture). */
void pc_image_claim_from_models(const char* name, int x, int y, int w, int h)
{
    int i = 0;
    pc_image_claim_over(name); /* (claimed again: the new rectangle) */
    while (i < PC_IMAGE_CLAIMS && pc_image_claims[i].w)
        ++i;
    if (i == PC_IMAGE_CLAIMS || !name || strlen(name) >= PC_IMAGE_NAME) {
        pc_image_fail("no room for another claim whose claimer is not placed", name);
        return;
    }
    memcpy(pc_image_claims[i].name, name, strlen(name) + 1);
    pc_image_claims[i].x = (short)x, pc_image_claims[i].y = (short)y, pc_image_claims[i].w = (short)w, pc_image_claims[i].h = (short)h;
    const pc_image_home claim = { name, PC_IMAGE_TEXTURE, 0, (short)x, (short)y, (short)w, (short)h };
    pc_image_move_tenants(&claim, 1);
}
pc_image pc_image_create(const char* name, int w, int h)
{
    pc_image image;
    for (int i = 0; i < PC_IMAGE_SHARED; ++i) {
        const pc_image_home* e = &pc_image_shared[i];
        int slot;
        if (strcmp(e->name, name) != 0)
            continue;
        if ((slot = pc_image_live_slot(name)) >= 0 && !pc_image_live[slot].retiring) /* (asked for again while it is up) */
            image = pc_image_slot_handle(slot);
        else {
            pc_image_move_tenants(e, 0);
            image = pc_image_alloc(name, e->w, e->h, e->kind, e->depth, e->x, e->y);
        }
        if (image && (w <= 0 || h <= 0 || w > e->w || h > e->h)) {
            pc_image_fail("larger than its home", name);
            return 0;
        }
        return image;
    }
    image = pc_image_named(name);
    int host = pc_image_host_slot(image);
    if (host >= 0) {
        if (w <= 0 || h <= 0 || w > pc_image_hosts[host].w || h > pc_image_hosts[host].h) {
            pc_image_fail("larger than its image", name);
            return 0;
        }
        return image;
    }
    const pc_image_home* home = pc_image_home_of(image);
    if (home != NULL && (w <= 0 || h <= 0 || w > home->w || h > home->h)) {
        pc_image_fail("larger than its home", name);
        return 0;
    }
    return image;
}
void pc_image_write(pc_image image, int x, int y, int w, int h, const void* words)
{
    int host = pc_image_host_slot(image);
    if (host >= 0) {
        if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > pc_image_hosts[host].w || y + h > pc_image_hosts[host].h)
            pc_image_fail("a write outside the image", pc_image_hosts[host].name);
        else
            pc_hwc_image_write((unsigned)host + 1, x, y, w, h, words);
        return;
    }
    const pc_image_home* home = pc_image_home_of(image);
    RECT rect;
    if (home == NULL || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > home->w || y + h > home->h) {
        pc_image_fail("a write outside the image", home ? home->name : NULL);
        return;
    }
    rect.x = (short)(home->x + x), rect.y = (short)(home->y + y), rect.w = (short)w, rect.h = (short)h;
    pc_surface_upload(&rect, words, PC_UPLOAD_TEXTURE, home->kind, home->name);
}
unsigned short pc_image_page_word(pc_image image, int blend)
{
    const pc_image_home* home = pc_image_home_of(image);
    if (home == NULL || home->kind != PC_IMAGE_TEXTURE || (home->x & 63) || (home->y & 255)) {
        pc_image_fail("no texture page for this image", home ? home->name : NULL); /* (image texels are page texels: the home starts a page) */
        return 0;
    }
    return (unsigned short)(((home->depth & 3) << 7) | ((blend & 3) << 5) | ((home->y & 0x100) >> 4) | ((home->x & 0x3FF) >> 6)
                            | ((home->y & 0x200) << 2));
}
unsigned short pc_image_page_word_at(pc_image image, int x, int y, int blend, int* u, int* v)
{
    const pc_image_home* home = pc_image_home_of(image);
    return home == NULL ? 0 : pc_image_page_word_as(image, x, y, home->depth, blend, u, v);
}
unsigned short pc_image_page_word_as(pc_image image, int x, int y, int depth, int blend, int* u, int* v)
{
    const pc_image_home* home = pc_image_home_of(image);
    int sx, sy;
    if (home == NULL || home->kind != PC_IMAGE_TEXTURE || x < 0 || y < 0 || x >= home->w || y >= home->h || depth < 0 || depth > 2) {
        pc_image_fail("no texture page at this place of the image", home ? home->name : NULL);
        *u = *v = 0;
        return 0;
    }
    sx = home->x + x, sy = home->y + y;
    *u = (sx & 63) << (2 - (depth & 3)); /* (texels: 4, 2 or 1 a word) */
    *v = sy & 255;
    return (unsigned short)(((depth & 3) << 7) | ((blend & 3) << 5) | ((sy & 0x100) >> 4) | ((sx & 0x3FF) >> 6) | ((sy & 0x200) << 2));
}
void pc_image_read(pc_image image, int x, int y, int w, int h, void* words)
{
    int host = pc_image_host_slot(image);
    if (host >= 0) {
        if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > pc_image_hosts[host].w || y + h > pc_image_hosts[host].h)
            pc_image_fail("a read outside the image", pc_image_hosts[host].name);
        else if (!pc_hwc_image_read((unsigned)host + 1, x, y, w, h, words)) {
            memset(words, 0, (size_t)w * (size_t)h * 2);
            pc_image_fail("a host image's words not held by the renderer", pc_image_hosts[host].name);
        }
        return;
    }
    int slot = (image & 0xFFFF) - 1 - PC_IMAGE_HOMES, r = slot >= 0 && slot < PC_IMAGE_LIVE ? pc_image_live[slot].parked - 1 : -1;
    if (r >= 0 && pc_image_live[slot].live && pc_image_live[slot].generation == (unsigned short)((unsigned)image >> 16)) {
        /* (parked by a claim, or unplaced: its kept texels) */
        if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > pc_image_parked[r].w || y + h > pc_image_parked[r].h)
            pc_image_fail("a read outside the image", pc_image_live[slot].name);
        else
            for (int row = 0; row < h; ++row)
                memcpy((unsigned short*)words + (size_t)row * (size_t)w, pc_image_kept_row(r, y + row) + x, (size_t)w * 2);
        return;
    }
    const pc_image_home* home = pc_image_home_of(image);
    RECT rect;
    if (home == NULL || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > home->w || y + h > home->h) {
        pc_image_fail("a read outside the image", home ? home->name : NULL);
        return;
    }
    rect.x = (short)(home->x + x), rect.y = (short)(home->y + y), rect.w = (short)w, rect.h = (short)h;
    pc_vram_read(&rect, (u_long*)words);
}
unsigned short pc_image_palette_word(pc_image image, int x, int y)
{
    const pc_image_home* home = pc_image_home_of(image);
    if (home == NULL || x < 0 || y < 0 || x >= home->w || y >= home->h || ((home->x + x) & 15)) {
        pc_image_fail("no CLUT at this place of the image", home ? home->name : NULL);
        return 0;
    }
    return (unsigned short)(((home->y + y) << 6) | (((home->x + x) >> 4) & 0x3F));
}
/* The renderer's target over a rectangle (frames.c pc_frames_capture: a frame's logical rectangle, placed). */
int pc_frame_read_area(int x, int y, int w, int h, void* p)
{
    pc_store_image_debug(x, y, w, h, __builtin_return_address(0));
    if (pc_classic_immediate_store)
        pc_classic_immediate_store(x, y, w, h);
    pc_vram_frame_read(x, y, w, h, p);
    return 1;
}
/* This return site lives with the pinned game code, so a saved game can
 * still complete after an engine-only relink. */
extern void vs_main_exec(void) __attribute__((weak));
extern void pc_snapshot_game_finished(void) __attribute__((weak, noreturn));
void pc_game_exec(void)
{
    if (vs_main_exec)
        vs_main_exec();
    if (pc_snapshot_game_finished)
        pc_snapshot_game_finished();
}
static int ticks;
/* snapshot.c: pc_tick through the vsync boundary, where a save state cuts
 * the stack (the game's frames below, the host's above). Weak: the GTE probe
 * links this unit with its own pc_tick. */
extern void pc_vsync_boundary(void) __attribute__((weak));
extern void pc_hwc_vsync_boundary(void) __attribute__((weak)); /* hw_cmd.c: the renderer's side of the boundary */
void pc_loading_screen_vsync(void); /* draw_items.c */
void pc_frame_kept_close(void); /* draw_items.c */
void pc_loading_screen_end(void);
/* Advance the game field clock and enter the host field step. */
static int pc_load_trace_on(void);
static void pc_load_slow_check(void);
/* Keep the save-state return site in this game frame. */
__attribute__((noinline, optimize("no-optimize-sibling-calls"))) void pc_vblank_wait(void)
{
    if (pc_load_trace_on())
        pc_load_slow_check();
    pc_frame_kept_close(); /* (the game frame closes: the draws at once kept as items drawn and given back, before the renderer takes it) */
    ++ticks;
    pc_loading_screen_vsync(); /* (the loading screen's record in this vsync's frame: the game draws none while it loads) */
    if (pc_hwc_vsync_boundary)
        pc_hwc_vsync_boundary();
    if (pc_vsync_boundary)
        pc_vsync_boundary();
    else
        pc_tick();
}
/* ROOD_LOAD_TRACE=1: "[load] <label> tick=<vsyncs> ms=<since the first mark>" at the marks the game's load paths place (main.c). */
/* read once at load of the program: the game's frames call pc_load_mark often, and a first-call getenv would leave a host return address
 * in a dead part of the game's stack (snapshot_resume_smoke compares that stack between two builds of the host) */
static int load_trace __attribute__((section(".data.rood_host")));
__attribute__((constructor)) static void pc_load_trace_init(void) { load_trace = getenv("ROOD_LOAD_TRACE") != 0; }
static int pc_load_trace_on(void) { return load_trace; }
extern float pc_load_screen_delay_seconds(void); /* project_settings.cpp */
static double load_clock_start __attribute__((section(".data.rood_host")));
void pc_load_clock_begin(void) { load_clock_start = pc_host_seconds(); }
int pc_load_clock_due(void) { return pc_host_seconds() - load_clock_start >= pc_load_screen_delay_seconds(); }
/* ROOD_LOAD_TRACE: a vsync that took over 40 ms is a real cost. (A function of its own: pc_vblank_wait's frame, and the host calls under it, keep
 * their place on the game's stack, which snapshot_resume_smoke compares between two builds.) */
__attribute__((noinline)) static void pc_load_slow_check(void)
{
    static double last_t __attribute__((section(".data.rood_host")));
    double t = pc_host_seconds() * 1000.0;
    if (last_t != 0 && t - last_t > 40) {
        char line[96];
        pc_format(line, sizeof line, "[load] slow vsync tick=%d took %.0f ms", ticks, t - last_t);
        pc_log_line(line);
    }
    last_t = t;
}
void pc_load_mark(const char* label)
{
    static double t0 __attribute__((section(".data.rood_host")));
    char line[96];
    if (!pc_load_trace_on())
        return;
    double t = pc_host_seconds() * 1000.0;
    if (t0 == 0)
        t0 = t;
    pc_format(line, sizeof line, "[load] %-28s tick=%d ms=%.0f", label, ticks, t - t0);
    pc_log_line(line);
}
/* ROOD_LOAD_TRACE=1: the life of a queue slot, "[queue] <A|E|R|F> <file> slot=<n> tick=<vsyncs> ..." (allocated, enqueued, read, freed:
 * main.c's queue, plans/2026-11-29-t9-disc-assets.md). */
void pc_queue_trace(const char* event, const char* file, int slot, int detail)
{
    char line[160];
    if (!pc_load_trace_on())
        return;
    pc_format(line, sizeof line, "[queue] %s %s slot=%d tick=%d %d", event, file ? file : "?", slot, ticks, detail);
    pc_log_line(line);
}
int vs_main_frameCount(void)
{
    return ticks;
}

int vs_main_elapsedTicks(void)
{
    return vs_core_elapsedFrameCounterTicks();
}

int vs_main_waitFrames(int frames)
{
    if (frames < 0)
        return vs_main_frameCount();
    int elapsed = vs_main_elapsedTicks();
    if (frames == 1)
        return elapsed;
    int count = frames > 1 ? frames : 1;
    while (count--)
        pc_vblank_wait();
    return elapsed;
}

extern void pc_display_env(int frame, const int area[4]); /* boot_runtime.c */
extern int pc_display_movie;
int pc_load_watch; /* the next vs_main_setDisplay calls to put in the load trace */
extern void pc_draw_frame(int frame, const int area[4]);
static void frame_local(int frame, const RECT* area, int local[4])
{
    local[0] = local[1] = 0;
    if (area)
        local[0] = area->x, local[1] = area->y, local[2] = area->w, local[3] = area->h;
    else
        pc_frames_size(frame, &local[2], &local[3]);
}
static void frame_area(int frame, const RECT* area, int out[4])
{
    pc_frames_use(frame);
    int local[4];
    frame_local(frame, area, local);
    if (!pc_frames_place(frame, local, out))
        out[0] = out[1] = out[2] = out[3] = 0;
}
/* The frame on show and the part of it shown, in the frame's units (frames.h: where it lies is the presenter's). screenHeight is the
 * visible lines of a frame (224 of the 240 or 256 drawn: the picture's top and bottom rows are not shown); a frame drawn twice as high
 * shows twice as many. */
void vs_main_setDisplay(int frame, const RECT* area, int screenHeight, int interlaced)
{
    pc_frames_use(frame);
    int local[4];
    frame_local(frame, area, local);
    const int height = local[3], shown = screenHeight * (interlaced ? 2 : 1);
    if (pc_load_watch > 0) {
        --pc_load_watch;
        pc_load_mark("vs_main_setDisplay after load");
    }
    pc_display_movie = 0; /* the movie's picture (movie.c) is on show until the game's next display */
    local[3] = screenHeight > 0 && shown < height ? shown : height;
    pc_display_env(frame, local);
}
/* There is no CD drive: movie.c plays TITLE.STR and xa_audio.c the ending's XA, both from the asset catalog. */
void vs_main_seedRandom(unsigned seed) { rng = seed; }
int vs_main_nextRandom15(void)
{
    rng = rng * 1103515245u + 12345u;
    return (rng >> 16) & 32767;
}

/* The game's projection at its start (the projection record, gte_value.cpp): depth averages a third and a quarter of 0x400, distance
 * 1000, the depth cue the game's own, the origin at 0, 0. */
void vs_gte_reset_projection(void)
{
    vs_gte_set_depth_scale(0x155, 0x100);
    vs_gte_set_projection_distance(1000);
    vs_gte_set_depth_cue(-0x1062, 0x1400000);
    vs_gte_set_projection_origin(0, 0);
}
/* The depth cue full at `near` for the projection distance `projection` (the map menu's). */
void vs_gte_set_near_depth_cue(int near, int projection)
{
    if (projection == 0 || projection == -1)
        pc_unimplemented("invalid projection distance for depth cue");
    vs_gte_set_depth_cue((-320 * near) / projection, 0x1400000);
}

extern void pc_draw_env(int frame, const int local[4], const int offset[2], int tpage);
extern void pc_draw_table(const void*);
/* A diagnostic clear fills the hardware target so an uncovered pixel stays
 * visible. It takes precedence over the field's production background. */
int pc_undrawn_debug = -1;
extern void pc_draw_area_clear(int r, int g, int b);
void vs_main_setDrawArea(int frame, const RECT* clip, int tpage, int bg, int r, int g, int b)
{
    int at[4], local[4];
    frame_area(frame, clip, at);
    frame_local(frame, clip, local);
    pc_draw_frame(frame, local); /* (what a checkpoint's picture takes) */
    const int x = at[0], y = at[1], width = at[2], height = at[3];
    pc_draw_env(frame, local, local, tpage); /* (the draw offset: the area's corner) */
    if (pc_undrawn_debug < 0)
        pc_undrawn_debug = getenv("ROOD_UNDRAWN_DEBUG") && *getenv("ROOD_UNDRAWN_DEBUG") == '1';
    if (bg)
        pc_vram_clear(x, y, width, height, r, g, b);
    else if (pc_undrawn_debug)
        pc_draw_area_clear(255, 0, 255);
}
/* Each drawn ordering table ends a frame for the GTE's projection log
 * (widescreen 2D/3D classification in the hardware rasterizer). */
extern void pc_gte_new_generation(void);
extern void pc_hwc_frame_room(void); /* hw_cmd.c */
extern void pc_hwc_begin_ot(void); /* hw_cmd.c */
extern void pc_hwc_end_ot(void);
/* The frame's table drawn: the item runs placed in the table `p` lies in, from `p` on. */
void pc_frame_table_draw(u_long* p)
{
    pc_loading_screen_end(); /* (a frame of the game's: the loading screen is over) */
    pc_hwc_frame_room(); /* (the room this frame is drawn in: emissive scopes) */
    pc_hwc_begin_ot();
    pc_draw_table(p);
    pc_hwc_end_ot();
    pc_gte_new_generation();
}
/* The sky is the field frame's background layer. Clear its target before
 * drawing it, so any uncovered pixels start black. A field frame without
 * that layer uses the held picture, as on an overlay that stopped the scene.
 * Both use the regular hardware stream, including under the renderer thread. */
extern int pc_frame_has_sky(void);
extern void pc_draw_area_background(pc_view_background background);
void pc_field_frame_draw(u_long* p)
{
    pc_draw_area_background(!pc_undrawn_debug && pc_frame_has_sky()
        ? PC_VIEW_BACKGROUND_SKY : PC_VIEW_BACKGROUND_HELD);
    pc_frame_table_draw(p);
}
/* Audio driver timer event descriptors. */
static struct {
    int open;
} events[32];
static int event_count;
/* Root counter 2 (0xF2000002) with a handler clocks the sound driver; it is
 * run from the frame loop (pc_audio_frame). Other handlers stay fail-fast. */
static psx_long sound_event;
psx_long OpenEvent(psx_ulong event, psx_long spec, psx_long mode, psx_long (*fn)())
{
    (void)spec;
    (void)mode;
    int slot = 0;
    while (slot < event_count && events[slot].open)
        ++slot;
    if (slot == 32 || (fn && event != 0xF2000002))
        pc_unimplemented("event callback/table full");
    if (slot == event_count)
        ++event_count;
    events[slot].open = 1;
    if (fn) {
        if (!pc_audio_set_tick)
            pc_unimplemented("sound clock without the audio objects");
        pc_audio_set_tick((psx_long (*)(void))fn);
        sound_event = slot + 1;
    }
    return slot + 1;
}
psx_long EnableEvent(psx_long id)
{
    if (id < 1 || id > event_count)
        return 0;
    if (id == sound_event && pc_audio_enable_tick)
        pc_audio_enable_tick(1);
    return 1;
}
psx_long DisableEvent(psx_long id)
{
    if (id < 1 || id > event_count)
        return 0;
    if (id == sound_event && pc_audio_enable_tick)
        pc_audio_enable_tick(0);
    return 1;
}
psx_long CloseEvent(psx_long id)
{
    if (!DisableEvent(id))
        return 0;
    events[id - 1].open = 0;
    if (id == sound_event)
        sound_event = 0;
    return 1;
}
void pc_insert_tpage(int after, int page)
{
    /* the draw mode (GP0 E1) for what draws after it, as an item at slot `after` of the ordering table */
    unsigned int* ot = PC_OT_BASE;
    unsigned int* cursor = PC_PACKET_CURSOR;
    pc_item* item = pc_frame_poly_at(after, PC_ITEM_MODE_SET, 0, 0, ot, &cursor);
    if (item)
        item->mode = (unsigned short)(0x200 | (page & 0x1ff));
    PC_PACKET_CURSOR = cursor;
}

/* An ordering table made for the frame (what ClearOTag and ClearOTagR made): registered (pc_frame_table: the runs placed in it are ordered by their
 * slots; `reverse` is a table drawn from its last slot) and empty: its entries hold no link, and a link found in one at the draw is a packet written
 * into it by hand (pc_frame_table_check). */
void pc_frame_table_clear(u_long* ot, int n, int reverse)
{
    if (n <= 0)
        pc_unimplemented("empty ordering table");
    pc_frame_table(ot, n, reverse);
    memset(ot, 0, (size_t)n * sizeof *ot);
}

/* pc/src/game/SLUS_010.40/32154.s: vs_core_mathNormalizeVector, shared by vs_core_mathNormalizeVectorQ12,
 * VectorNormalS and vs_core_mathNormalizeShortVectorQ12. Normalizes (x, y, z) in place to 4096
 * and returns the squared length. Keeps the original reciprocal-square-root
 * table and fixed-point rounding. */
extern short vs_core_mathReciprocalSqrtTable[192];
extern short vs_core_mathSqrtTable[192];
extern u_char vs_core_mathArcTangentTable[516];
/* The square-root tables of 32154.s are 192 entries each (the argument is normalized to 64..255 and indexed minus 64), laid side by side:
 * the arctangent table (516 bytes), the root table vs_core_mathSqrtTable, the reciprocal table vs_core_mathReciprocalSqrtTable. The original's index goes to -64 when the
 * normalized argument is 0 (a zero vector: normalize3 has no early out; screff2_warp's tiny radii shift by a masked count), and reads the
 * 64 entries before the table: the end of the table before it. Those reads are named here; any other index is refused and logged. */
int pc_root_table(int index)
{
    if (index >= 0 && index < 192)
        return (unsigned short)vs_core_mathSqrtTable[index];
    if (index >= -64 && index < 0) {
        const u_char* tail = vs_core_mathArcTangentTable + 516 + 2 * index;
        return tail[0] | tail[1] << 8;
    }
    pc_table_index_ok("square root table", index, 192, "normalized argument", 0, 0);
    return 0;
}
int pc_reciprocal_table(int index)
{
    if (index >= 0 && index < 192)
        return vs_core_mathReciprocalSqrtTable[index];
    if (index >= -64 && index < 0)
        return (unsigned short)vs_core_mathSqrtTable[192 + index];
    pc_table_index_ok("reciprocal table", index, 192, "normalized argument", 0, 0);
    return 0;
}
static unsigned leading_zeroes(unsigned value)
{
    return value ? __builtin_clz(value) : 32;
}

static unsigned normalize3(int* x, int* y, int* z)
{
    int vx = (short)*x, vy = (short)*y, vz = (short)*z;
    unsigned sum = (unsigned)(vx * vx) + (unsigned)(vy * vy) + (unsigned)(vz * vz);
    unsigned leading = leading_zeroes(sum) & ~1u;
    unsigned scaled = leading >= 24 ? sum << ((leading - 24) & 31)
                                    : (unsigned)((int)sum >> ((24 - leading) & 31));
    int reciprocal = (short)pc_reciprocal_table((int)scaled - 64);
    unsigned shift = ((31 - (int)leading) >> 1) & 31;
    *x = (vx * reciprocal) >> shift;
    *y = (vy * reciprocal) >> shift;
    *z = (vz * reciprocal) >> shift;
    return sum;
}
psx_long vs_core_mathNormalizeVectorQ12(VECTOR* input, VECTOR* output)
{
    int x = input->vx, y = input->vy, z = input->vz;
    long sum = (long)normalize3(&x, &y, &z);
    output->vx = x;
    output->vy = y;
    output->vz = z;
    return sum;
}
/* SVECTOR in and out (pad untouched). */
psx_long vs_core_mathNormalizeShortVectorQ12(SVECTOR* input, SVECTOR* output)
{
    int x = input->vx, y = input->vy, z = input->vz;
    long sum = (long)normalize3(&x, &y, &z);
    output->vx = x;
    output->vy = y;
    output->vz = z;
    return sum;
}

/* 32154.s composes rotation only, columns 2,1,0, retaining translation.
 * The result may be either operand. */
static MATRIX* compose_rotation(MATRIX* a, MATRIX* b, MATRIX* result)
{
    MATRIX right = *b;
    gte_SetRotMatrix(a);
    for (int column = 2; column >= 0; --column) {
        SVECTOR v = { right.m[0][column], right.m[1][column], right.m[2][column], 0 };
        gte_ldv0(&v);
        gte_rtv0();
        result->m[0][column] = MFC2(9);
        result->m[1][column] = MFC2(10);
        result->m[2][column] = MFC2(11);
    }
    return result;
}
MATRIX* vs_core_mathMultiplyMatrixIntoRight(MATRIX* a, MATRIX* b) { return compose_rotation(a, b, b); }
MATRIX* vs_core_mathMultiplyRotationIntoLeft(MATRIX* a, MATRIX* b) { return compose_rotation(a, b, a); }

/* YXZ rotation with the original Q12 rounding between products. */
MATRIX* vs_core_mathRotationYXZ(SVECTOR* angles, MATRIX* result)
{
    const int sx = vs_core_mathSineQ12(angles->vx), cx = vs_core_mathCosineQ12(angles->vx);
    const int sy = 2 * vs_core_mathSineQ12(angles->vy), cy = 2 * vs_core_mathCosineQ12(angles->vy);
    const int sz = 2 * vs_core_mathSineQ12(angles->vz), cz = 2 * vs_core_mathCosineQ12(angles->vz);
    const int sy_sz = (sy * sz) >> 12;
    const int cy_sz = (cy * sz) >> 12;
    const int sy_cz = (sy * cz) >> 12;
    const int cy_cz = (cy * cz) >> 12;
    result->m[0][0] = (((sx * sy_sz) >> 12) + cy_cz) >> 2;
    result->m[0][1] = (((sx * sy_cz) >> 12) - cy_sz) >> 2;
    result->m[0][2] = (cx * sy) >> 13;
    result->m[1][0] = (cx * sz) >> 13;
    result->m[1][1] = (cx * cz) >> 13;
    result->m[1][2] = -sx;
    result->m[2][0] = (((sx * cy_sz) >> 12) - sy_cz) >> 2;
    result->m[2][1] = (((sx * cy_cz) >> 12) + sy_sz) >> 2;
    result->m[2][2] = (cx * cy) >> 13;
    return result;
}

/* XYZ rotation with the original Q12 rounding between products. */
MATRIX* vs_core_mathRotationXYZ(SVECTOR* angles, MATRIX* result)
{
    const int sy = vs_core_mathSineQ12(angles->vy), cy = vs_core_mathCosineQ12(angles->vy);
    const int sx = 2 * vs_core_mathSineQ12(angles->vx), cx = 2 * vs_core_mathCosineQ12(angles->vx);
    const int sz = 2 * vs_core_mathSineQ12(angles->vz), cz = 2 * vs_core_mathCosineQ12(angles->vz);
    const int sx_sz = (sx * sz) >> 12;
    const int cx_sz = (cx * sz) >> 12;
    const int sx_cz = (sx * cz) >> 12;
    const int cx_cz = (cx * cz) >> 12;
    result->m[0][0] = (cy * cz) >> 13;
    result->m[0][1] = -((cy * sz) >> 13);
    result->m[0][2] = sy;
    result->m[1][0] = (((sy * sx_cz) >> 12) + cx_sz) >> 2;
    result->m[1][1] = (cx_cz - ((sy * sx_sz) >> 12)) >> 2;
    result->m[1][2] = -((cy * sx) >> 13);
    result->m[2][0] = (sx_sz - ((sy * cx_cz) >> 12)) >> 2;
    result->m[2][1] = (((sy * cx_sz) >> 12) + sx_cz) >> 2;
    result->m[2][2] = (cy * cx) >> 13;
    return result;
}

MATRIX* vs_core_mathBuildEulerRotationMatrixQuadrant(SVECTOR* angles, MATRIX* result);

MATRIX* vs_core_mathPremultiplyRotationMatrix(MATRIX* a, MATRIX* b);

MATRIX* vs_core_mathScaleMatrixColumns(MATRIX* matrix, VECTOR* scale);


/* 32154.s: table-based square roots, with the original leading-zero scaling. */
psx_long vs_core_mathSqrtQ12(psx_long value)
{
    unsigned leading = leading_zeroes((unsigned)value);
    if (leading >> 5)
        return 0;
    leading &= 30;
    unsigned scaled = leading >= 24 ? (unsigned)value << ((leading - 24) & 31)
                                    : (unsigned)(value >> ((24 - leading) & 31));
    unsigned root = (unsigned)pc_root_table((int)scaled - 64);
    int exponent = (19 - (int)leading) >> 1;
    return exponent > 0 ? root << (exponent & 31) : root >> ((-exponent) & 31);
}
int vs_gte_rsqrt(int value)
{
    unsigned leading = leading_zeroes((unsigned)value);
    if (leading >> 5)
        return 0;
    leading &= 30;
    unsigned scaled = leading >= 24 ? (unsigned)value << ((leading - 24) & 31)
                                    : (unsigned)(value >> ((24 - leading) & 31));
    unsigned root = (unsigned)pc_root_table((int)scaled - 64);
    return (root << (((31 - leading) >> 1) & 31)) >> 12;
}

void vs_core_mathCrossProductQ12(VECTOR* a, VECTOR* b, VECTOR* result)
{
    const int ax = (short)a->vx, ay = (short)a->vy, az = (short)a->vz;
    const int bx = (short)b->vx, by = (short)b->vy, bz = (short)b->vz;
    result->vx = (ay * bz - az * by) >> 12;
    result->vy = (az * bx - ax * bz) >> 12;
    result->vz = (ax * by - ay * bx) >> 12;
}

/* 2EA3C.s: local YXZ rotation followed by the scratchpad camera rotation.
 * Translation is the camera's rotation of the position plus `translation` (the GTE's TR registers in the original:
 * the frame view's, passed), not camera->t. */
void pc_room_transform(VECTOR* position, VECTOR* angles, MATRIX* camera, MATRIX* result, const int translation[3])
{
    SVECTOR rotation = { angles->vx, angles->vy, angles->vz, 0 };
    vs_core_mathRotationYXZ(&rotation, result);
    compose_rotation(camera, result, result);
    vs_gte_view view = vs_gte_view_of(camera, VS_GTE_NO_SCREEN);
    view.t[0] = translation[0];
    view.t[1] = translation[1];
    view.t[2] = translation[2];
    SVECTOR vector = { (short)position->vx, (short)position->vy, (short)position->vz, 0 };
    vs_gte_result r = vs_gte_transform(&view, &vector);
    result->t[0] = r.mac[1];
    result->t[1] = r.mac[2];
    result->t[2] = r.mac[3];
}
void vs_render_buildRoomGeometryViewMatrix(VECTOR* position, VECTOR* angles, MATRIX* result); /* with the frame view's translation (room_transform.zig) */


/* 2EA3C.s 98648: inverse far-clip scale precedes camera/local rotation.
 * Keep the original signed-halfword scale and GTE translation registers. */
void pc_scaled_room_transform(
    VECTOR* position, VECTOR* angles, MATRIX* camera, int far_clip, MATRIX* result, const int translation[3])
{
    MATRIX scale = { 0 }, scaled_camera = *camera;
    /* `div $zero` has no zero check: the R3000 leaves LO = -1 for the
     * positive dividend. */
    short factor = far_clip ? 0x1000000 / far_clip : -1;
    scale.m[0][0] = scale.m[1][1] = scale.m[2][2] = factor;
    compose_rotation(&scale, &scaled_camera, &scaled_camera);
    pc_room_transform(position, angles, &scaled_camera, result, translation);
}
void vs_render_buildScaleCompensatedRoomView(VECTOR* position, VECTOR* angles, MATRIX* result);


/* The room's sky is the renderer's (draw_items.c, sky_native.inc): the game hands over which sky and its colours. The gradient sphere
 * was here: 34 packed vertices and 64 indexed G3 triangles transformed without perspective, drawn as 2D behind everything (the field's
 * only clear; the game never clears the frame buffer, vs_main_setDrawArea bg 0). Its mesh is now data (pc/assets/environment/sky_dome.txt). */

void vs_render_updateRoomGroupTransforms(void* geometry);

int vs_core_mathSquaredVectorLength(int x, int y, int z);
