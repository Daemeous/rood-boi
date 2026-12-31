#define _GNU_SOURCE
#define ROOD_ARENA_OWNER /* psx_types.h: this unit defines rood_heap_base, rood_heap_committed and rood_port_base */
#include "snapshot.h"
#include "tex_window.h"
#include "asset_catalog.h"
#include "setup_disc.h"
#include "event_import.h"
#include "audio.h"
#include "view_state.h"
#include "present_service.h"
#include "render_jitter.h"
#include "pc_paths.h"
#include "psx_types.h"
#include "platform.h" /* pc_replace_file */
#include "frame_cost.h" /* ROOD_PERF sections */
#include "game_clock.h"
#include "host_format.h" /* pc_host_seconds */
#include "hw_meter.h"
#include "tex_provider.h" /* pc_renderer_tex_view */
#include "image_table.h" /* the owners of the texture space (T5) */
#include "images.h" /* the images' places, for the state digest by name */
#include "hw_cmd.h" /* the walk records the renderer calls that need no answer (T1 R1) */ /* ROOD_HW_METER: the renderer hooks counted (T1 plan R0) */
#include "photo_effects.h"
#include "host_thread.h" /* the game on its own thread, the main thread the window's (T1 W1) */
#include "draw_items.h" /* the draw items the walk draws from their fields (pc_draw_item_poly) */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <time.h>
#include <signal.h>
#include <unistd.h>
#ifdef _WIN32
#include <io.h>
#else
#include <sys/mman.h>
#include <execinfo.h>
#include <ucontext.h>
#endif
/* snapshot.c: the host resumes the game's saved field continuation after sampling input. */
extern void pc_snapshot_run_fields(void (*start_game)(void)) __attribute__((weak));
extern void pc_game_exec(void) __attribute__((weak));
/* engine_host.c (build_boot.py --engine-library only): load the engine
 * library before the first call into it; reload it at a vsync. */
extern void pc_engine_start(void) __attribute__((weak));
extern void pc_engine_vsync(void) __attribute__((weak));
/* Save states and rewind marks (snapshot.c, state_rewind.c): the texture memory to hold, and a held one put back. The owner of the texture memory is the renderer's
 * provider (its 16-bit layers; the null renderer keeps them too): a state holds it as its own cell-sparse chunk (state_cells.h), and a restore's resync
 * rebuilds the layers from the chunk's cells. These two are where a state meets the owner: nothing in the files knows what it is. */
static void win_reload(const uint16_t* image); /* (the read windows, below) */
static uint16_t* texmem_view __attribute__((section(".bss.rood_host"))); /* (what a state holds, as the provider gave it: heap, not one of the saved statics, and not host data an engine reload scans for addresses) */
const uint16_t* pc_texmem_state_view(void)
{
    if (!texmem_view && !(texmem_view = malloc(1024 * 512 * sizeof *texmem_view)))
        abort();
    if (!pc_hwc_texmem_view(texmem_view)) /* (the renderer's texture memory is there in every mode: the null renderer keeps it) */
        memset(texmem_view, 0, 1024 * 512 * sizeof *texmem_view);
    return texmem_view;
}
void pc_texmem_state_restore(const uint16_t* image) { win_reload(image); } /* (the renderer's store is rebuilt from the same image by the resync that follows) */
/* Where the renderer drew (T5-6): the game's array holds only what transfers wrote and what read-backs copied from the target, so a cell
 * (64 x 16 pixels; bit `band` of column `c`) a primitive's pixels fell in is not the game's to compare until a transfer covers it whole
 * again. The oracle digest (snapshot.c) leaves those cells out. Saved state (it is what the digest is computed over, so a restore, a restart and a rewind must
 * bring it back with the array: the digest of the restored state is the saved one). */
static uint32_t vram_drawn[16];
/* Where the texture memory holds the target's pixels a read of the frame brought (the renderer's VRAM is the one image: a frame read lands in it, which the old
 * game array never saw): the same cells, with the same rule (a transfer covering a cell whole makes it exact again, a copy out of one carries it), and the digest leaves
 * them out too. Saved state, like the mask above. */
static uint32_t vram_readback[16];
/* A primitive's pixels, inclusive, inside the drawing area (the walk, boot_gpu_polygons.inc, boot_gpu_lines.inc and the rectangle code). */
void pc_vram_census_raster(int x0, int y0, int x1, int y1);
static void win_note_drawn(int x0, int y0, int x1, int y1); /* (the read windows, below) */
static void vram_note_drawn(int x0, int y0, int x1, int y1)
{
    pc_vram_census_raster(x0, y0, x1, y1);
    win_note_drawn(x0, y0, x1, y1);
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0, x1 = x1 > 1023 ? 1023 : x1, y1 = y1 > 511 ? 511 : y1;
    for (int c = x0 >> 6; x0 <= x1 && y0 <= y1 && c <= x1 >> 6; c++)
        for (int b = y0 >> 4; b <= y1 >> 4; b++)
            vram_drawn[c] |= 1u << b;
}
static void vram_note_readback(int x0, int y0, int x1, int y1)
{
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0, x1 = x1 > 1023 ? 1023 : x1, y1 = y1 > 511 ? 511 : y1;
    for (int c = x0 >> 6; x0 <= x1 && y0 <= y1 && c <= x1 >> 6; c++)
        for (int b = y0 >> 4; b <= y1 >> 4; b++)
            vram_readback[c] |= 1u << b;
}
/* A transfer wrote this rectangle: the cells it covers whole are exact again. */
static void vram_note_written(int x, int y, int w, int h)
{
    int c0 = (x + 63) >> 6, c1 = (x + w) >> 6, b0 = (y + 15) >> 4, b1 = (y + h) >> 4; /* [c0, c1) x [b0, b1) */
    for (int c = c0; c < c1 && c < 16; c++)
        for (int b = b0; b < b1 && b < 32; b++)
            vram_drawn[c] &= ~(1u << b), vram_readback[c] &= ~(1u << b);
}
/* The reader of the digest of the texture memory by image name (image_table.c pc_vram_images_digest): a rectangle of the saved state's
 * words, FNV-1a, less the cells a primitive drew in or a frame read brought and the words `skip` marks (a bit a word, 1024 x 512 words;
 * NULL: none). */
static int vram_cell_kept(int x, int y) { return !((vram_drawn[x >> 6] | vram_readback[x >> 6]) >> (y >> 4) & 1); }
uint64_t pc_vram_rect_digest(int x0, int y0, int w, int h, const unsigned char* skip)
{
    const uint16_t* vram = pc_texmem_state_view();
    uint64_t d = 14695981039346656037ull;
    for (int y = y0; y < y0 + h && y < 512; y++)
        for (int x = x0; x < x0 + w && x < 1024; x++) {
            if (!vram_cell_kept(x, y) || (skip && skip[(y * 1024 + x) >> 3] >> (x & 7) & 1))
                continue;
            uint16_t word = vram[y * 1024 + x];
            d = (d ^ (word & 0xFF)) * 1099511628211ull;
            d = (d ^ (word >> 8)) * 1099511628211ull;
        }
    return d;
}
extern int pc_hw_active __attribute__((weak));
extern int pc_hw_store __attribute__((weak)); /* gpu_hw.c: the null renderer keeps the texture memory too */
/* The same with its versions (tex_provider.h): what the readers that go through the provider's resources ask for. renderer_side: the caller is the
 * renderer's own (the emissive sync); else a game-side caller gets a copy as of every record made so far. */
extern pc_tex_view pc_hw_emissive_tex_view(int renderer_side) __attribute__((weak));
pc_tex_view pc_renderer_tex_view(int renderer_side)
{
    pc_tex_view view = { NULL, NULL };
    if ((&pc_hw_active && pc_hw_active || &pc_hw_store && pc_hw_store) && pc_hw_emissive_tex_view)
        view = pc_hw_emissive_tex_view(renderer_side);
    return view;
}
/* RPC vram poke: a rectangle set to one value, as a stream upload. */
void pc_vram_transfer(int x, int y, int w, int h, const void* data);
void pc_vram_poke(int x, int y, int w, int h, unsigned value)
{
    uint16_t* rows = malloc((size_t)w * (size_t)h * sizeof *rows);
    if (!rows)
        return;
    for (int i = 0; i < w * h; i++)
        rows[i] = (uint16_t)value;
    pc_image_name(x, y, w, h, rows, PC_IMAGE_TEXTURE, "rpc.poke");
    pc_vram_transfer(x, y, w, h, rows);
    free(rows);
}
/* Hardware rasterizer mirror (gpu_hw.c); no-ops until a GL context exists. */
/* The R4 harness (render_jitter.h): ROOD_RENDER_JITTER seeds sleeps where the game hands work to the renderer side. */
extern int pc_jitter_json(char*, int) __attribute__((weak));
extern void pc_jitter(int) __attribute__((weak));
extern int pc_hw_triangle(const int*, const int*, const int*, unsigned, unsigned, unsigned,
    pc_tex_window, const int*, int, int);
extern void pc_hw_rect(int, int, int, int, int, int, unsigned, unsigned, unsigned, unsigned,
    pc_tex_window, const int*, int, int);
extern void pc_hw_line(int, int, int, int, unsigned, unsigned, int, unsigned, const int*, int);
/* Display captures and game reads may be absent in unit probes. */
extern void pc_hwc_capture_view(pc_rq_readback*, int, int, int, int) __attribute__((weak));
extern int pc_hwc_frame_read(int, int, int, int, uint16_t*) __attribute__((weak));
extern void pc_hw_sample_texture(unsigned, unsigned, pc_tex_window, int, int, int, int, const int*) __attribute__((weak));
/* What a VRAM write replaces, kept for frame interpolation (gpu_hw.c). */
extern void pc_hw_set_2d(int);
extern void pc_hw_set_packet(const void*);
extern int pc_ui_precise_lookup(int, const unsigned*, int, float*) __attribute__((weak)); /* ui_upscale.c */
extern int pc_ui_precise_find(int, const unsigned*, int, float*) __attribute__((weak)); /* ui_upscale.c */
/* ui_text.c: battle number popups at the UI text scale. */
extern int pc_ui_text_popup_place_item(int, float*) __attribute__((weak));
extern int pc_frame_key_item(const void*) __attribute__((weak));
/* Widescreen HUD anchoring of the packet about to draw (gpu_hw.c). */
#include "gpu_attr.h"
#include "frames.h"
extern void pc_hw_resolve(const void*, pc_hw_attr*) __attribute__((weak)); /* gpu_hw.c (absent in unit probes) */
extern void pc_hw_set_attr(const pc_hw_attr*, int, int) __attribute__((weak));
extern int pc_ui_precise_slot(const void*) __attribute__((weak)); /* ui_upscale.c */
static void attr_none(pc_hw_attr* a)
{
    *a = (pc_hw_attr) { .effect = -1, .span = -1, .opacity = 256, .precise = -1 };
}
/* Everything the walk asks about the packet whose tag word is at `tag`, settled once (the registries are keyed by address). */
static void resolve_attr(const void* tag, pc_hw_attr* a)
{
    attr_none(a);
    if (pc_hw_resolve)
        pc_hw_resolve(tag, a);
    if (pc_ui_precise_slot)
        a->precise = (short)pc_ui_precise_slot((const uint32_t*)tag + 1); /* (a glyph's command follows its tag) */
}
extern int pc_gte_projected(int, int);
extern int pc_gte_projected_depth(int, int, int*);
extern void pc_hw_set_depth(const int*);
extern void pc_hw_set_precise(const float*);
extern void pc_hw_set_flipped_uv(const int*, const int*);
extern int pc_view_n(void) __attribute__((weak));
extern void pc_hw_set_narrowed(void) __attribute__((weak));
/* Widescreen: whether every vertex was projected (narrowed) this frame (the GTE
 * records projections in widescreen only). */
static int ot_front; /* (below: the packet being drawn is linked in front of the scene's slots) */
static int narrowed_2d(const int (*xy)[2], int count)
{
    if (!&pc_view_n || !pc_view_n() || !pc_hw_set_narrowed || ot_front)
        return 0;
    for (int i = 0; i < count; ++i) {
        int found = pc_gte_projected(xy[i][0], xy[i][1]);
        /* Lines: within a pixel (the targeting sphere nudges each segment's
         * start by its slope, BATTLE 573B8.c vs_battle_drawSphereWireLine). */
        for (int k = 0; count == 2 && !found && k < 9; ++k)
            found = k != 4 && pc_gte_projected(xy[i][0] + k % 3 - 1, xy[i][1] + k / 3 - 1);
        if (!found)
            return 0;
    }
    return 1;
}
extern int pc_scene_game_projection(float*, float*, float*);
static int stop_at_loading, stop_at_title, stop_at_opening, opening_ready;
static unsigned opening_frames, battle_frames, stop_at_battle_frame;
extern void pc_window_init(int, int);
extern void pc_window_poll_events(void);
extern void pc_window_pace_field(void);
extern void pc_window_frame(const pc_present_display* display);
int pc_skip_movies;
/* The publisher and developer logos before the first title (TITLE's
 * _displayPublisherAndDeveloper); skipped with the intro movie when the
 * skip_intro setting is on, for the first title only (pc_title_menu_ready). */
int pc_skip_logos;
static int intro_skipped_by_setting; /* 1: logos skipped; 2: and the movie (no --skip-movies) */
extern int pc_skip_intro __attribute__((weak)); /* project_settings.cpp */
extern int pc_display_movie; /* (below) */
/* The display (present_service.h): the frame on show and the part of it shown, in its logical units (pc_display_env), what the present
 * request carries and a screenshot takes; frame -1: none yet (the area in the target's units). */
static pc_present_display display = { -1, { 0, 0, PC_VIEW_BASE_W, PC_VIEW_BASE_H }, { 0, 320, 240 } };
static void display_set(int frame, const int area[4])
{
    display.frame = frame;
    memcpy(display.area, area, sizeof display.area);
    pc_frames_state_now(&display.frames);
}
/* The frame drawn into and the area of it drawn (pc_draw_frame), what a checkpoint's picture takes: the frame just drawn. */
static int drawn_frame = -1, drawn_area[4], shot_drawn;
void pc_draw_frame(int frame, const int area[4])
{
    drawn_frame = frame;
    memcpy(drawn_area, area, sizeof drawn_area);
}
int pc_display_frame_shown(void) { return pc_display_movie ? -1 : display.frame; }
/* What a screenshot takes (x, y, w, h where it lies now): the frame on show, or the movie's picture while the movie is the layer shown. */
static void shown_rect(int r[4])
{
    if (shot_drawn && drawn_frame >= 0 && pc_frames_place(drawn_frame, drawn_area, r) && r[2] > 0 && r[3] > 0)
        return;
    if (!pc_display_movie && display.frame >= 0 && pc_frames_place(display.frame, display.area, r) && r[2] > 0 && r[3] > 0)
        return;
    r[0] = r[1] = 0, r[2] = PC_VIEW_BASE_W, r[3] = PC_VIEW_BASE_H;
}
/* The drawing area (hw_cmd.h): the frame drawn into, the area and the draw offset in its logical units, and where the area lies. The walk
 * draws in the frame's units: it adds the offset (draw_area.offset) to every vertex, and the renderer adds the frame's place. Set by
 * draw_area_set and draw_area_where alone; area_now names it (the walk asks before a primitive, so its vertices are in the frame's units). */
static pc_hwc_draw_area draw_area = { -1, { 0, 0, 1024, 512 }, { 0, 0 }, { 0, 0, 1024, 512 } };
static int tpage;
/* The draw mode's semi-transparency (its bits 5-6), what an untextured packet blends with: set wherever the draw mode is (pc_draw_env, E1, a
 * textured polygon's page: boot_gpu_polygons.inc), for the shapes published from the packets (pc_frame_published_blend). */
static int drawn_blend;
/* An area set by where it lies (draw_area_where) is named by its frame at its first use (area_now): the raw commands set the corners and the
 * offset one word at a time, and the frame is looked up once for what is drawn. `area_prefer`: the frame it was in before. */
static int area_unnamed, area_prefer = -1;
/* The frame in use (frames.h) that holds the whole rectangle (x, y, w, h where it lies), `prefer` first; its place in `place`. -1: none. */
static int frame_holding(const int r[4], int prefer, int place[4])
{
    pc_frames_state state;
    pc_frames_state_now(&state);
    return pc_frames_holding_in(&state, r, prefer, place);
}
/* The drawing area set in `frame`'s logical units (a frame the game names). The renderer is told at once (a record when it changed), so it
 * maps the area with the frames as they are now. */
static void draw_area_set(int frame, const int local[4], const int offset[2])
{
    pc_hwc_draw_area a = { frame, { local[0], local[1], local[2], local[3] }, { offset[0], offset[1] }, { 0, 0, 0, 0 } };
    if (!pc_frames_place(frame, local, a.clip))
        a = (pc_hwc_draw_area) { -1, { 0, 0, 0, 0 }, { 0, 0 }, { 0, 0, 0, 0 } };
    draw_area = a;
    area_unnamed = 0;
    pc_hwc_set_draw_area(&draw_area);
}
/* The drawing area set by where it lies (the raw GPU commands, the RPC): named by its frame at its first use. */
static void draw_area_where(const int clip[4], const int offset[2])
{
    if (!area_unnamed)
        area_prefer = draw_area.frame;
    area_unnamed = 1;
    draw_area = (pc_hwc_draw_area) { -1, { clip[0], clip[1], clip[2], clip[3] }, { offset[0], offset[1] }, { clip[0], clip[1], clip[2], clip[3] } };
}
/* The drawing area, named by the frame in use that holds it whole (-1: none) and in that frame's units; the renderer has it (a record when
 * it changed, or was not sent since a restore) before the primitive drawn in it. */
static const pc_hwc_draw_area* area_now(void)
{
    if (area_unnamed) {
        int place[4];
        area_unnamed = 0;
        draw_area.frame = frame_holding(draw_area.clip, area_prefer, place);
        if (draw_area.frame >= 0)
            for (int i = 0; i < 2; i++)
                draw_area.local[i] = draw_area.clip[i] - place[i], draw_area.offset[i] -= place[i];
    }
    pc_hwc_set_draw_area(&draw_area);
    return &draw_area;
}
/* The frame a VRAM fill lies in (x, y, w, h where it lies): the drawing area's first (a screen cleared in the frame just named). */
static int fill_frame(int x, int y, int w, int h)
{
    int place[4];
    return frame_holding((const int[4]) { x, y, w, h }, area_unnamed ? area_prefer : draw_area.frame, place);
}
/* Where the draw offset lies (x, y): the offset and the frame's place. */
static void area_origin(int origin[2])
{
    for (int i = 0; i < 2; i++)
        origin[i] = draw_area.offset[i] + draw_area.clip[i] - draw_area.local[i];
}
/* A primitive's pixels (inclusive, in the frame's units) as far as they are inside the drawing area: vram_note_drawn, where they lie. */
static void area_note_drawn(int x0, int y0, int x1, int y1)
{
    const int *c = draw_area.local, dx = draw_area.clip[0] - c[0], dy = draw_area.clip[1] - c[1];
    vram_note_drawn((x0 > c[0] ? x0 : c[0]) + dx, (y0 > c[1] ? y0 : c[1]) + dy, (x1 < c[0] + c[2] - 1 ? x1 : c[0] + c[2] - 1) + dx,
        (y1 < c[1] + c[3] - 1 ? y1 : c[1] + c[3] - 1) + dy);
}
static unsigned int frames;
static pc_tex_window texture_window; /* (the box: tex_window.h) */
static unsigned mask_set, mask_check;

void vs_main_exec(void);
/* Overlay statics restart on each overlay load (overlay_modules.c). */
extern void pc_overlay_modules_init(void);
extern void pc_import_data_load(void); /* import_data.c */
/* Plugins (pc/src/lua, pc/docs/Extensions.md "Where Lua runs"); weak: probes link this file alone. */
extern void pc_lua_init(void) __attribute__((weak));
extern void pc_lua_tick(void) __attribute__((weak));
static void pc_dump_stack(int sig);
void pc_unimplemented(const char* name)
{
    fprintf(stderr, "[UNIMPLEMENTED] %s (battle frame %u)\n", name, battle_frames);
    pc_dump_stack(0); /* where it was reached: pc/tools/where.sh resolve */
    exit(2);
}
void pc_log(const char* message) { fprintf(stderr, "[boot] %s\n", message); }
/* A table index the data should not produce (a table declared with the extent the disc's data needs, pc/tools/event_table_scan.py): the access is refused
 * by the caller; this logs it once per table, with where it came from. */
void pc_table_index_refused(const char* table, long index, long length, const char* where, unsigned long first, unsigned long second)
{
    static const char* seen[16] __attribute__((section(".data.rood_host")));
    for (int i = 0; i < 16; i++) {
        if (seen[i] == table)
            return;
        if (!seen[i]) {
            seen[i] = table;
            break;
        }
    }
    fprintf(stderr, "[table] %s: index %ld is outside 0..%ld (%s %#lx, %#lx): refused\n", table, index, length - 1, where, first, second);
}
int pc_table_index_ok(const char* table, long index, long length, const char* where, unsigned long first, unsigned long second)
{
    if (index >= 0 && index < length)
        return 1;
    pc_table_index_refused(table, index, length, where, first, second);
    return 0;
}
/* An effect script's command byte past the table's 49 (vs_effects_runScript): the cursor is not on a command. The script ends;
 * reported at most once per 60 battle frames. */
void pc_effect_bad_opcode(int opcode, int cursor)
{
    static unsigned last __attribute__((section(".data.rood_host"))) = ~0u;
    if (last == ~0u || battle_frames - last >= 60) {
        fprintf(stderr, "[effect] command opcode %d at cursor %#x is out of range: the script ends (battle frame %u)\n", opcode, cursor,
            battle_frames);
        last = battle_frames;
    }
}
/* ROOD_SYNC_DEBUG: who reads VRAM back (StoreImage callers). */
void pc_store_image_debug(int x, int y, int w, int h, const void* caller)
{
    static int debug __attribute__((section(".data.rood_host"))) = -1; /* host setting: not saved state */
    if (debug < 0)
        debug = getenv("ROOD_SYNC_DEBUG") != NULL;
    if (debug)
        fprintf(stderr, "[sync] StoreImage %d,%d %dx%d from %p\n", x, y, w, h, caller);
}
/* The VRAM stream's digest (T5 S0, pc/docs/plans/2026-11-12-t5-vram-survey.md): every event that changes or reads VRAM
 * through a command (upload, readback, fill, copy) hashed with its rectangle, its payload and the number of draw packets
 * walked before it in the frame. The digest of a frame and the running one are what RPC vram_stream replies and
 * build_compare --stream folds into each sampled frame: two builds that feed the renderer the same writes in the same
 * order against the same draws agree. Host state, empty after a restore (a snapshot cuts at the vsync boundary). */
static struct {
    uint64_t frame, total, last;
    unsigned events, total_events, last_events, draws, frames;
} stream __attribute__((section(".data.rood_host"))) = { 0xcbf29ce484222325ull, 0xcbf29ce484222325ull, 0xcbf29ce484222325ull };
static void stream_mix(const void* data, size_t bytes)
{
    const unsigned char* p = data;
    for (size_t i = 0; i < bytes; i++) {
        stream.frame = (stream.frame ^ p[i]) * 0x100000001b3ull;
        stream.total = (stream.total ^ p[i]) * 0x100000001b3ull;
    }
}
/* The VRAM role census (T5-0, pc/docs/plans/2026-11-17-vram.md; RPC vram_census, pc/tools/vram_census.py): what touches each 64 x 64 block of the
 * array, by the call that does it: uploads, fills, copies (written to / read from), StoreImage reads, the rectangles the primitives drew ("raster"),
 * texel pages and CLUT rows the primitives sample, and the display rectangle (one count per vsync). The roles (texture, CLUT, frame, movie,
 * scratch) are read off the counts by the tool. Off until asked; a count is one event or primitive, not a pixel. Host state. */
enum { VC_UPLOAD, VC_FILL, VC_COPY_DST, VC_COPY_SRC, VC_STORE, VC_RASTER, VC_TEXEL, VC_CLUT, VC_DISPLAY, VC_KINDS };
static const char* const vcen_names[VC_KINDS] = { "upload", "fill", "copy_dst", "copy_src", "store", "raster", "texel", "clut", "display" };
static struct {
    int on;
    unsigned frames;
    unsigned long long cell[VC_KINDS][128];
} vcen __attribute__((section(".data.rood_host")));
static void vcen_rect(int kind, int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0)
        return;
    int x1 = x + w - 1, y1 = y + h - 1;
    x = x < 0 ? 0 : x, y = y < 0 ? 0 : y, x1 = x1 > 1023 ? 1023 : x1, y1 = y1 > 511 ? 511 : y1;
    for (int cy = y / 64; cy <= y1 / 64; cy++)
        for (int cx = x / 64; cx <= x1 / 64; cx++)
            ++vcen.cell[kind][cy * 16 + cx];
}
/* A primitive samples texels of the page `tpage` between (u0, v0) and (u1, v1) and, in a paletted mode, the CLUT row `clut`. */
void pc_vram_census_sample(unsigned tpage, unsigned clut, int u0, int v0, int u1, int v1)
{
    if (!vcen.on)
        return;
    int mode = (int)(tpage >> 7 & 3), div = mode == 0 ? 4 : mode == 1 ? 2 : 1, px = (int)(tpage & 15) * 64, py = (int)(tpage >> 4 & 1) * 256;
    if (u0 > u1)
        u0 ^= u1, u1 ^= u0, u0 ^= u1;
    if (v0 > v1)
        v0 ^= v1, v1 ^= v0, v0 ^= v1;
    u0 = u0 < 0 ? 0 : u0, v0 = v0 < 0 ? 0 : v0, u1 = u1 > 255 ? 255 : u1, v1 = v1 > 255 ? 255 : v1;
    vcen_rect(VC_TEXEL, px + u0 / div, py + v0, (u1 - u0) / div + 1, v1 - v0 + 1);
    if (mode < 2)
        vcen_rect(VC_CLUT, (int)(clut & 63) * 16, (int)(clut >> 6 & 511), mode == 0 ? 16 : 256, 1);
}
/* A primitive was drawn (by the renderer) over [x0, x1] x [y0, y1], inside its drawing area. */
void pc_vram_census_raster(int x0, int y0, int x1, int y1)
{
    if (vcen.on)
        vcen_rect(VC_RASTER, x0, y0, x1 - x0 + 1, y1 - y0 + 1);
}
int pc_vram_census_json(char* out, int size, int on, int reset)
{
    int n = 0;
    if (on >= 0)
        vcen.on = on;
    n += snprintf(out + n, (size_t)(size - n), "{\"on\":%d,\"frames\":%u,\"cells\":{", vcen.on, vcen.frames);
    for (int c = 0, first = 1; c < 128; c++) {
        int any = 0;
        for (int k = 0; k < VC_KINDS; k++)
            any |= vcen.cell[k][c] != 0;
        if (!any || n > size - 400)
            continue;
        n += snprintf(out + n, (size_t)(size - n), "%s\"%d,%d\":{", first ? "" : ",", c % 16 * 64, c / 16 * 64);
        first = 0;
        for (int k = 0, f = 1; k < VC_KINDS; k++)
            if (vcen.cell[k][c])
                n += snprintf(out + n, (size_t)(size - n), "%s\"%s\":%llu", f ? "" : ",", vcen_names[k], vcen.cell[k][c]), f = 0;
        n += snprintf(out + n, (size_t)(size - n), "}");
    }
    n += snprintf(out + n, (size_t)(size - n), "}}");
    if (reset) {
        int keep = vcen.on;
        memset(&vcen, 0, sizeof vcen);
        vcen.on = keep;
    }
    return n;
}
/* The images of the stream (native renderer plan K2): what the game writes into VRAM, each write with the content id of its payload (FNV-1a of the
 * words; a copy: of its source's place), kept while RPC `images` has it on. An id names what was uploaded whatever the build or the run: the converter
 * (K3) is right when it gives the id the loader's upload had. `digest` adds the events' mixed ids (the order does not matter: two runs that write
 * the same things in a different order, or on other frames, have the same one). Host state, not the game's. */
struct image_event { unsigned frame; int kind, x, y, w, h; unsigned bytes; unsigned long long id; };
static struct {
    int on;
    unsigned events, uploads, bytes;
    unsigned long long digest;
    unsigned head;
    struct image_event ring[4096];
} images __attribute__((section(".data.rood_host")));
static void image_note(int kind, int x, int y, int w, int h, const void* payload, size_t bytes)
{
    unsigned long long id = pc_image_content_id(payload, bytes);
    unsigned long long mix = id ^ ((unsigned long long)(unsigned)x << 48 ^ (unsigned long long)(unsigned)y << 32 ^ (unsigned long long)(unsigned)w << 16 ^ (unsigned)h) ^ (unsigned long long)kind << 60;
    mix *= 0x9e3779b97f4a7c15ull;
    mix ^= mix >> 29;
    images.digest += mix;
    ++images.events, images.uploads += kind == 1, images.bytes += (unsigned)bytes;
    unsigned at = images.head++ % 4096;
    images.ring[at].frame = stream.frames, images.ring[at].kind = kind, images.ring[at].x = x, images.ring[at].y = y, images.ring[at].w = w, images.ring[at].h = h;
    images.ring[at].bytes = (unsigned)bytes, images.ring[at].id = id;
}
/* RPC images {on, reset, from, limit}: the counters and, from event `from` on (the ring holds the last 4096), up to `limit` events. */
int pc_images_json(char* out, int size, int on, int reset, int from, int limit)
{
    if (on >= 0)
        images.on = on;
    if (reset)
        memset(&images.events, 0, (char*)&images.head + sizeof images.head - (char*)&images.events), images.head = 0;
    int n = snprintf(out, (size_t)size, "{\"on\":%d,\"events\":%u,\"uploads\":%u,\"bytes\":%u,\"digest\":\"%016llx\",\"entries\":[", images.on, images.events,
        images.uploads, images.bytes, images.digest);
    unsigned first = images.head > 4096 ? images.head - 4096 : 0;
    for (unsigned i = (unsigned)from > first ? (unsigned)from : first; i < images.head && limit > 0 && n + 160 < size; i++, limit--) {
        const struct image_event* e = &images.ring[i % 4096];
        n += snprintf(out + n, (size_t)(size - n), "%s{\"frame\":%u,\"kind\":%d,\"rect\":[%d,%d,%d,%d],\"bytes\":%u,\"id\":\"%016llx\"}", i > (unsigned)(from > (int)first ? from : (int)first) ? "," : "",
            e->frame, e->kind, e->x, e->y, e->w, e->h, e->bytes, e->id);
    }
    return n + snprintf(out + n, (size_t)(size - n), "]}");
}
static void stream_event(int kind, int x, int y, int w, int h, const void* payload, size_t bytes)
{
    if (images.on && kind != 6 && kind != 2)
        image_note(kind, x, y, w, h, payload, bytes);
    if (kind == 1) /* the image table: who owns what the write fills (image_table.h) */
        pc_image_table_write(x, y, w, h, payload, stream.frames);
    else if (kind == 3 || kind == 4)
        pc_image_table_fill(x, y, w, h);
    else if (kind == 5)
        pc_image_table_copy(((const int*)payload)[0], ((const int*)payload)[1], x, y, w, h);
    int head[7] = { kind, x, y, w, h, (int)stream.draws, (int)bytes };
    if (kind != 6) { /* (a fence, kind 6, is a read-back the renderer made for a read: it is counted and logged, not part of what the game wrote; the digest is of the writes, so two builds that write alike have one digest whatever they read back) */
        stream_mix(head, sizeof head);
        if (payload && bytes)
            stream_mix(payload, bytes);
    }
    ++stream.events, ++stream.total_events;
    {   /* ROOD_VRAM_STREAM_LOG=<path>: every event of the process, one line each (the frame, kind, rectangle, draws before it, the payload's hash): where two runs' digests part */
        static FILE* log __attribute__((section(".data.rood_host")));
        static int tried __attribute__((section(".data.rood_host")));
        if (!tried) {
            const char* path = getenv("ROOD_VRAM_STREAM_LOG");
            char name[512];
            tried = 1;
            if (path) {
                snprintf(name, sizeof name, "%s.%d", path, (int)getpid());
                log = fopen(name, "w");
            }
        }
        if (log) {
            unsigned long long fh = 1469598103934665603ull;
            for (size_t i = 0; payload && i < bytes; i++)
                fh = (fh ^ ((const unsigned char*)payload)[i]) * 1099511628211ull;
            fprintf(log, "%u %d %d %d %d %d %u %zu %016llx", stream.frames, kind, x, y, w, h, stream.draws, bytes, fh);
#ifndef _WIN32
            {   /* the callers (return addresses, the writer's function and what called it): pc/tools/vram_upload_census.py names them from the binary's symbols */
                void* frames[12];
                int depth = backtrace(frames, 12);
                for (int i = 1; i < depth; i++) /* (by the binary's own addresses) */
                    fprintf(log, " %lx", (unsigned long)((uintptr_t)frames[i] - pc_image_load_bias()));
            }
#endif
            fputc('\n', log);
            fflush(log);
        }
    }
    if (vcen.on) {
        if (kind == 1)
            vcen_rect(VC_UPLOAD, x, y, w, h);
        else if (kind == 2)
            vcen_rect(VC_STORE, x, y, w, h);
        else if (kind == 3 || kind == 4)
            vcen_rect(VC_FILL, x, y, w, h);
        else if (kind == 5 && payload)
            vcen_rect(VC_COPY_DST, x, y, w, h), vcen_rect(VC_COPY_SRC, ((const int*)payload)[0], ((const int*)payload)[1], w, h);
    }
}
/* Each vsync (pc_tick, before the RPC poll): the completed frame's digest is latched. */
static void stream_vsync(void)
{
    pc_hwc_post(); /* (the renderer has the records before the frame is presented: the present request posts them anyway) */
    if (vcen.on) {
        int r[4];
        pc_present_display_place(&display, r);
        vcen_rect(VC_DISPLAY, r[0], r[1], r[2], r[3]), ++vcen.frames;
    }
    stream.last = stream.frame, stream.last_events = stream.events;
    stream.frame = 0xcbf29ce484222325ull, stream.events = 0, stream.draws = 0, ++stream.frames;
}
/* RPC vram_stream {reset}: the running digest starts again (a route whose first frames are not exact, a game reaching its scene unpaced, takes its digest from where it is). */
void pc_vram_stream_reset(void)
{
    stream.total = 0xcbf29ce484222325ull, stream.total_events = 0;
}
/* RPC vram_stream: {frames, frame: {events, hash} (the last completed frame), total: {events, hash}}. */
int pc_vram_stream_json(char* out, int size)
{
    extern struct { unsigned long long replays, valid, invalid_overlap, invalid_count; } pc_hw_stats __attribute__((weak));
    int n = snprintf(out, (size_t)size,
        "{\"frames\":%u,\"frame\":{\"events\":%u,\"hash\":\"%016llx\"},\"total\":{\"events\":%u,\"hash\":\"%016llx\"}}",
        stream.frames, stream.last_events, (unsigned long long)stream.last, stream.total_events,
        (unsigned long long)stream.total);
    if (n > 2 && &pc_hw_stats && n + 280 < size) { /* + "renderer": the replay statistics (gpu_hw.c) */
        n -= 1;
        n += snprintf(out + n, (size_t)(size - n),
            ",\"renderer\":{\"replays\":%llu,"
            "\"valid\":%llu,\"invalid_overlap\":%llu,\"invalid_count\":%llu}}",
            pc_hw_stats.replays,
            pc_hw_stats.valid, pc_hw_stats.invalid_overlap, pc_hw_stats.invalid_count);
    }
    extern struct { unsigned long long upload[2], fill[2], copy[3]; } pc_hw_space __attribute__((weak));
    if (n > 2 && &pc_hw_space && n + 260 < size) { /* + "spaces": the writes by space (gpu_hw.c) */
        n -= 1;
        n += snprintf(out + n, (size_t)(size - n),
            ",\"spaces\":{\"upload\":[%llu,%llu],\"fill\":[%llu,%llu],\"copy\":[%llu,%llu,%llu]}}", pc_hw_space.upload[0],
            pc_hw_space.upload[1], pc_hw_space.fill[0], pc_hw_space.fill[1], pc_hw_space.copy[0], pc_hw_space.copy[1], pc_hw_space.copy[2]);
    }
    if (n > 2 && n + 40 + 32 * PC_FRAME_COUNT < size) { /* + "frames": the places of the frames in use (x, y, w, h), frames.h */
        pc_frames_state frames;
        pc_frames_state_now(&frames);
        n -= 1;
        n += snprintf(out + n, (size_t)(size - n), ",\"frames\":[");
        for (int frame = 0, first = 1; frame < PC_FRAME_COUNT; frame++) {
            int local[4] = { 0, 0, 0, 0 }, r[4];
            if (!(frames.live & 1u << frame))
                continue;
            pc_frames_size_in(&frames, frame, &local[2], &local[3]);
            if (pc_frames_place_in(&frames, frame, local, r))
                n += snprintf(out + n, (size_t)(size - n), "%s[%d,%d,%d,%d]", first ? "" : ",", r[0], r[1], r[2], r[3]), first = 0;
        }
        n += snprintf(out + n, (size_t)(size - n), "]}");
    }
    if (n > 2 && pc_jitter_json && n + 160 < size) { /* + "jitter" (render_jitter.c) */
        n -= 1;
        n += pc_jitter_json(out + n, size - n);
        out[n++] = '}', out[n] = 0;
    }
    return n;
}
/* Read windows (K9 step 2): the rectangles of the texture memory that the game reads back as data, kept as they are written, so that a read of
 * one is not a read of the array. What the game reads, by site (the census of ROOD_VRAM_STREAM_LOG over the title, main menu, data and map routes,
 * the menus' reads: pc/docs/plans/2026-11-27-native-renderer.md "K9 step 2"):
 *   CLUT row 768,227 (256 x 1)   the memory card menu's file elements (TITLE _drawFileMenuElement, MENU7's, the classic draw's image_store) read the
 *                                staged palette row, change some colours and upload it again: a read-modify-write of one palette, 2,940 reads in the routes;
 *   CLUT row 640,511 (256 x 1)   MENU7's file menu reads its palette row once and stages it again (vs_main_loadClut);
 *   font cells (832.., 0..143)   the battle font's 12 x 12 glyphs, 3 words by 12 rows (vs_render_blendGlyphIntoPixels, the dynamic text's glyphs
 *                                blended into a 16-bit image), written once by the system load and never drawn into;
 *   the button cells (776, 128, 8 x 16)  the field UI sheet's ○ and ×: button_roles.c's polygon walk asks whether both cells hold a picture.
 * All four are areas no primitive draws into. A window is filled from what the write's own pixels say (an upload's rows, a fill's colour); a copy
 * into one has its destination rows read from the renderer's texture memory once the copy is applied there (win_load; none in the routes). A read of a rectangle
 * that lies inside a window is served from it unless a primitive's pixels have been in that window since a write covered all of it (win_hit); anything
 * else is read from the renderer's texture memory. */
/* A fifth window holds the palette objects' rows (tex_provider.h): what the renderer has there, so that a write into them sets only the palettes whose
 * colours it changes (palette_rows_changed). It comes last: a read of row 227 is still the first window's (one primitive drawn in the 32 rows does not
 * make that row's reads go to the renderer). */
enum { WIN_CLUT_227, WIN_CLUT_511, WIN_FONT, WIN_BUTTONS, WIN_PALETTES, WINDOWS };
static const struct { int x, y, w, h; } win_rect[WINDOWS] = { { 768, 227, 256, 1 }, { 640, 511, 256, 1 }, { 832, 0, 64, 144 }, { 776, 128, 8, 16 },
    { PC_TEX_PALETTE_X, PC_TEX_PALETTE_Y, 1024 - PC_TEX_PALETTE_X, PC_TEX_PALETTE_OBJECTS } };
#define WIN_WORDS (256 + 256 + 64 * 144 + 8 * 16 + (1024 - PC_TEX_PALETTE_X) * PC_TEX_PALETTE_OBJECTS)
static uint16_t win_store[WIN_WORDS] __attribute__((section(".bss.rood_host")));
static unsigned char win_hit[WINDOWS] __attribute__((section(".bss.rood_host"))); /* a primitive drew into the window's pixels (the array and the target part there) */
static uint16_t* win_px(int i)
{
    static const int at[WINDOWS] = { 0, 256, 512, 512 + 64 * 144, 512 + 64 * 144 + 8 * 16 };
    return win_store + at[i];
}
/* The ○ and × cells' words, 8 a row, 16 rows (button_roles.c reads them in place of the array). */
const uint16_t* pc_vram_button_cells(void) { return win_px(WIN_BUTTONS); }
/* A primitive's pixels (inclusive): a window they meet is not what a read may serve until a write covers all of it. */
static void win_note_drawn(int x0, int y0, int x1, int y1)
{
    for (int i = 0; i < WINDOWS; i++)
        if (x0 < win_rect[i].x + win_rect[i].w && x1 >= win_rect[i].x && y0 < win_rect[i].y + win_rect[i].h && y1 >= win_rect[i].y)
            win_hit[i] = 1;
}
/* The rectangle (x, y, w, h) was written: its rows (`rows`, w apart) or one colour, into every window it meets. */
static void win_write(int x, int y, int w, int h, const uint16_t* rows, int colour)
{
    for (int i = 0; i < WINDOWS; i++) {
        int x0 = x > win_rect[i].x ? x : win_rect[i].x, x1 = x + w < win_rect[i].x + win_rect[i].w ? x + w : win_rect[i].x + win_rect[i].w;
        int y0 = y > win_rect[i].y ? y : win_rect[i].y, y1 = y + h < win_rect[i].y + win_rect[i].h ? y + h : win_rect[i].y + win_rect[i].h;
        if (x0 >= x1 || y0 >= y1)
            continue;
        if (x0 == win_rect[i].x && x1 == win_rect[i].x + win_rect[i].w && y0 == win_rect[i].y && y1 == win_rect[i].y + win_rect[i].h)
            win_hit[i] = 0; /* (the whole window written: the primitives' pixels there are gone) */
        for (int row = y0; row < y1; row++) {
            uint16_t* dst = win_px(i) + (size_t)(row - win_rect[i].y) * (size_t)win_rect[i].w + (size_t)(x0 - win_rect[i].x);
            for (int col = x0; col < x1; col++, dst++)
                *dst = rows ? rows[(size_t)(row - y) * (size_t)w + (size_t)(col - x)] : (uint16_t)colour;
        }
    }
}
/* All windows again from an image (a restored state's texture memory); a window in cells the restored mask says a primitive drew in is held back
 * (the cells are stale, and a read of it is the array's with its read-back, as before) until a write covers it. */
static void win_reload(const uint16_t* image)
{
    for (int i = 0; i < WINDOWS; i++) {
        win_hit[i] = 0;
        for (int c = win_rect[i].x >> 6; c <= (win_rect[i].x + win_rect[i].w - 1) >> 6; c++)
            for (int b = win_rect[i].y >> 4; b <= (win_rect[i].y + win_rect[i].h - 1) >> 4; b++)
                win_hit[i] |= vram_drawn[c] >> b & 1;
        for (int row = 0; row < win_rect[i].h; row++)
            memcpy(win_px(i) + (size_t)row * (size_t)win_rect[i].w, image + (size_t)(win_rect[i].y + row) * 1024 + (size_t)win_rect[i].x,
                (size_t)win_rect[i].w * sizeof(uint16_t));
    }
}
/* A copy into the rectangle (x, y, w, h) was applied by the renderer (posted before this call): the windows it meets are read from the renderer's texture memory.
 * The copy's rectangle may wrap (a window is then read whatever the rectangle was). */
static void win_load(int x, int y, int w, int h, int wraps)
{
    for (int i = 0; i < WINDOWS; i++) {
        int whole = x <= win_rect[i].x && y <= win_rect[i].y && x + w >= win_rect[i].x + win_rect[i].w && y + h >= win_rect[i].y + win_rect[i].h;
        if (!wraps && (x >= win_rect[i].x + win_rect[i].w || x + w <= win_rect[i].x || y >= win_rect[i].y + win_rect[i].h || y + h <= win_rect[i].y))
            continue;
        if (!pc_hwc_texmem_read(win_rect[i].x, win_rect[i].y, win_rect[i].w, win_rect[i].h, win_px(i)))
            memset(win_px(i), 0, (size_t)win_rect[i].w * (size_t)win_rect[i].h * sizeof(uint16_t));
        if (whole)
            win_hit[i] = 0; /* (the whole window written: the primitives' pixels there are gone) */
        else if (wraps) { /* (a wrapping copy: held back where the mask says a primitive drew) */
            win_hit[i] = 0;
            for (int c = win_rect[i].x >> 6; c <= (win_rect[i].x + win_rect[i].w - 1) >> 6; c++)
                for (int b = win_rect[i].y >> 4; b <= (win_rect[i].y + win_rect[i].h - 1) >> 4; b++)
                    win_hit[i] |= vram_drawn[c] >> b & 1;
        }
    }
}
/* The window a read lies in, or -1 (also -1 while a primitive's pixels are in that window: the array and the target part there). */
static int win_of(int x, int y, int w, int h)
{
    for (int i = 0; i < WINDOWS; i++)
        if (x >= win_rect[i].x && y >= win_rect[i].y && x + w <= win_rect[i].x + win_rect[i].w && y + h <= win_rect[i].y + win_rect[i].h)
            return win_hit[i] ? -1 : i;
    return -1;
}
/* Serve a read from its window into `data`: 1 when it did. */
static int win_read(int x, int y, int w, int h, uint16_t* data)
{
    int i = win_of(x, y, w, h);
    if (i < 0)
        return 0;
    for (int row = 0; row < h; row++)
        memcpy(data + (size_t)row * (size_t)w, win_px(i) + (size_t)(y + row - win_rect[i].y) * (size_t)win_rect[i].w + (size_t)(x - win_rect[i].x),
            (size_t)w * sizeof(uint16_t));
    return 1;
}
/* Whether (x, y, w, h) lies inside the palette objects' rows. */
static int in_palette_rows(int x, int y, int w, int h)
{
    return x >= PC_TEX_PALETTE_X && y >= PC_TEX_PALETTE_Y && x + w <= 1024 && y + h <= PC_TEX_PALETTE_Y + PC_TEX_PALETTE_OBJECTS;
}
/* Of a write inside the palette rows, the objects (a bit each) whose colours it changes from what the renderer holds (the window, before the write
 * reaches it); every row of the write while a primitive's pixels may be in the rows. */
static uint32_t palette_rows_changed(int x, int y, int w, int h, const uint16_t* rows)
{
    uint32_t changed = 0;
    for (int row = 0; row < h; row++) {
        const uint16_t* held = win_px(WIN_PALETTES) + (size_t)(y + row - PC_TEX_PALETTE_Y) * (size_t)(1024 - PC_TEX_PALETTE_X) + (size_t)(x - PC_TEX_PALETTE_X);
        if (win_hit[WIN_PALETTES] || memcmp(held, rows + (size_t)row * (size_t)w, (size_t)w * sizeof *rows))
            changed |= 1u << (y + row - PC_TEX_PALETTE_Y);
    }
    return changed;
}
extern void pc_frame_kept_flush(void) __attribute__((weak)); /* draw_items.c: the draws at once kept as items drawn first */
#define KEPT_FLUSH() (pc_frame_kept_flush ? pc_frame_kept_flush() : (void)0)
static void vram_transfer(int x, int y, int w, int h, void* data, int write, int fenced, pc_upload_role role)
{
    KEPT_FLUSH();
    if (x < 0 || y < 0 || w < 0 || h < 0 || x + w > 1024 || y + h > 512) {
        fprintf(stderr, "VRAM transfer: %d,%d %dx%d\n", x, y, w, h);
        pc_unimplemented("VRAM rectangle out of bounds");
    }
    stream_event(write ? 1 : 2, x, y, w, h, write ? data : NULL, write ? (size_t)w * (size_t)h * 2 : 0);
    if (!write && win_read(x, y, w, h, data))
        return; /* (an area no primitive draws into: nothing to fetch from the renderer) */
    if (!write && fenced && pc_hwc_frame_read && w > 0 && h > 0 && pc_hwc_frame_read(x, y, w, h, data)) {
        vram_note_readback(x, y, x + w - 1, y + h - 1); /* a read of the frame: the renderer has everything before it, and the target's pixels of exactly this rectangle are the answer (and now in its texture memory) */
        return;
    }
    if (!write) {
        if (w > 0 && h > 0 && !pc_hwc_texmem_read(x, y, w, h, data)) /* the renderer's texture memory is the owner (the null renderer's too): the provider's layers answer */
            memset(data, 0, (size_t)w * (size_t)h * 2);
        return;
    }
    /* A write inside the palette rows is a set of each palette object it changes (the palette bank's commit: the slots whose colours moved, not all 14);
     * the stream above has it whole, as the game made it. */
    int palettes = in_palette_rows(x, y, w, h);
    uint32_t changed = palettes ? palette_rows_changed(x, y, w, h, data) : 0;
    win_write(x, y, w, h, data, -1);
    vram_note_written(x, y, w, h);
    if (!palettes) {
        pc_hwc_vram_upload(x, y, w, h, data, role);
        return;
    }
    for (int row = 0; row < h; row++)
        if (changed >> (y + row - PC_TEX_PALETTE_Y) & 1)
            pc_hwc_palette_set(y + row - PC_TEX_PALETTE_Y, x - PC_TEX_PALETTE_X, w, (const uint16_t*)data + (size_t)row * (size_t)w, role);
}
/* The host's upload of a rectangle of texture words (LoadImage's, for the RPC, the native model's loaders, the classic draws). */
void pc_vram_transfer(int x, int y, int w, int h, const void* data) { vram_transfer(x, y, w, h, (void*)data, 1, 0, PC_UPLOAD_TEXTURE); }
/* The game's read of a frame it drew (frames.c pc_frames_capture, through boot_sdk.c pc_frame_read_area): the target's pixels, the cells marked
 * read back (vram_readback, saved state). The only read of the frame: no host or plugin read can change the game's state (theirs is
 * pc_vram_read_area, the texture memory). */
void pc_vram_frame_read(int x, int y, int w, int h, void* data) { vram_transfer(x, y, w, h, data, 0, 1, PC_UPLOAD_TEXTURE); }
void pc_vram_upload(int x, int y, int w, int h, const void* pixels, pc_upload_role role)
{
    vram_transfer(x, y, w, h, (void*)pixels, 1, 1, role);
}
/* A write the host makes into the renderer's texture memory while the game is held (the studio's model over a paused game): named and logged like
 * the game's writes (the image table, the stream and its log), with none of the game's own bookkeeping (its windows and drawn cells stay the game's:
 * the renderer puts the game's texture memory back when the studio lets it go). */
void pc_vram_upload_held(int x, int y, int w, int h, const void* pixels, pc_image_kind kind, const char* name)
{
    if (w <= 0 || h <= 0)
        return;
    pc_image_name(x, y, w, h, pixels, kind, name);
    stream_event(1, x, y, w, h, pixels, (size_t)w * (size_t)h * 2);
    pc_hwc_vram_upload(x, y, w, h, pixels, PC_UPLOAD_TEXTURE);
}
/* A read of an area no primitive draws into (a CLUT row, a menu strip the game uploaded): the texture memory holds it exactly, so the target is not read. */
void pc_vram_read_area(int x, int y, int w, int h, void* data) { vram_transfer(x, y, w, h, data, 0, 0, PC_UPLOAD_TEXTURE); }
/* GPU fill (GP0 0x02) as the hardware does it: x is rounded down to 16
 * pixels, the width rounded up to 16, both wrapped to VRAM (1024 x 512).
 * Out-of-range requests are logged once, not rejected. */
void pc_vram_clear(int x, int y, int w, int h, int r, int g, int b)
{
    KEPT_FLUSH();
    stream_event(3, x, y, w, h, (int[]) { r, g, b }, 3 * sizeof(int));
    static int reported;
    if ((x < 0 || y < 0 || w < 0 || h < 0 || x + w > 1024 || y + h > 512) && !reported++)
        fprintf(stderr, "[gpu] VRAM fill %d,%d %dx%d wraps (hardware fill semantics)\n", x, y,
            w, h);
    uint16_t color = (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10);
    x &= 0x3f0;
    y &= 0x1ff;
    w = ((w & 0x3ff) + 0xf) & ~0xf;
    h &= 0x1ff;
    /* Mirror as up to four in-range pieces of the wrapped rectangle. */
    for (int part = 0; part < 4; part++) {
        int px = part & 1 ? 0 : x, py = part & 2 ? 0 : y;
        int pw = part & 1 ? x + w - 1024 : (x + w > 1024 ? 1024 - x : w);
        int ph = part & 2 ? y + h - 512 : (y + h > 512 ? 512 - y : h);
        if (pw > 0 && ph > 0) {
            win_write(px, py, pw, ph, NULL, color);
            vram_note_written(px, py, pw, ph);
            pc_hwc_vram_filled(px, py, pw, ph, r, g, b, color, fill_frame(px, py, pw, ph));
        }
    }
}
/* Flat rectangle (GP0 0x60) at its exact size, clipped to VRAM (libgpu's
 * ClearImage draws one for areas that aren't 64-pixel aligned). */
void pc_vram_rect(int x, int y, int w, int h, int r, int g, int b)
{
    KEPT_FLUSH();
    stream_event(4, x, y, w, h, (int[]) { r, g, b }, 3 * sizeof(int));
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > 1024 ? 1024 : x + w, y1 = y + h > 512 ? 512 : y + h;
    if (x1 <= x0 || y1 <= y0)
        return;
    uint16_t color = (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10);
    win_write(x0, y0, x1 - x0, y1 - y0, NULL, color);
    vram_note_written(x0, y0, x1 - x0, y1 - y0);
    pc_hwc_vram_filled(x0, y0, x1 - x0, y1 - y0, r, g, b, color, fill_frame(x0, y0, x1 - x0, y1 - y0));
}
static void copy_file(const char* from, const char* to)
{
    FILE *src = fopen(from, "rb"), *dst = fopen(to, "wb");
    if (src && dst) {
        int c;
        while ((c = fgetc(src)) != EOF)
            fputc(c, dst);
    }
    if (src)
        fclose(src);
    if (dst)
        fclose(dst);
}
/* Displayed pixel (x, y) as 8-bit RGB: BGR555, or while the intro movie is on show (pc_display_movie, set by movie.c) its picture's
 * RGB bytes (its own layer: the texture memory never holds it). */
int pc_display_movie;
/* A screenshot or checkpoint reads the captured display rectangle. Pixels outside it come from the texture provider. */
static pc_rq_readback* display_view __attribute__((section(".data.rood_host"))) = NULL; /* host */
const unsigned char* pc_movie_picture(void);
static int display_row_at __attribute__((section(".data.rood_host"))) = -1;
static uint16_t display_row[1024] __attribute__((section(".bss.rood_host")));
/* engine_host.c's reload scan reads the host's writable data for words that address the old engine library; these stores hold
 * pixels (words of one picture side by side land anywhere, inside a big buffer of the library too), never a pointer. */
extern int pc_movie_picture_holds(const void*);
int pc_host_pixels_hold(const void* p)
{
    const char* c = p;
    return (c >= (const char*)win_store && c < (const char*)(win_store + WIN_WORDS))
        || (c >= (const char*)display_row && c < (const char*)(display_row + 1024)) || pc_movie_picture_holds(p);
}
/* Path characters can form an integer inside the engine's mapped address range. */
int pc_host_paths_hold(const void* p)
{
    return pc_path_buffer_holds(p);
}

static uint16_t display_word(int y, int x)
{
    y &= 511, x &= 1023;
    if (display_view)
        for (int i = 0; i < display_view->count; i++) {
            const int* r = &display_view->rect[i].x; /* x, y, w, h */
            if (x >= r[0] && x < r[0] + r[2] && y >= r[1] && y < r[1] + r[3])
                return display_view->rect[i].pixels[(size_t)(y - r[1]) * (size_t)r[2] + (size_t)(x - r[0])];
        }
    if (display_row_at != y) { /* the texture memory's row, read once for the pixels of a picture's row (display_pixel starts each row afresh) */
        if (!pc_hwc_texmem_read(0, y, 1024, 1, display_row))
            memset(display_row, 0, sizeof display_row);
        display_row_at = y;
    }
    return display_row[x];
}
static void display_pixel(int x, int y, unsigned char* rgb)
{
    if (x == 0)
        display_row_at = -1;
    if (pc_display_movie) {
        const unsigned char* picture = pc_movie_picture(); /* (shown, so decoded: movie.c show) */
        if (picture && x < 320 && y < 224)
            memcpy(rgb, picture + ((size_t)y * 320 + x) * 3, 3);
        else
            rgb[0] = rgb[1] = rgb[2] = 0;
        return;
    }
    int r[4];
    shown_rect(r);
    uint16_t p = display_word(y + r[1], x + r[0]);
    rgb[0] = ((p & 31) * 255) / 31;
    rgb[1] = (((p >> 5) & 31) * 255) / 31;
    rgb[2] = (((p >> 10) & 31) * 255) / 31;
}
/* loading.ppm is written when something copies it (the checkpoints, the
 * ROOD_SNAP_EVERY and frame-100/400 copies, the first frame), else only
 * when ROOD_DISPLAY_PPM_EVERY=N asks for every Nth presented frame (by the
 * frame count, not the clock: the game's own path buffers rotate with each
 * write, saved state), and at exit when a newer frame was presented since.
 * It was once written every 64th frame always: each write read the picture
 * back from the GPU a row at a time and took 10 to 40 ms, a hitch every two
 * seconds of play (player report: lag in the Keep, issue 28). */
static int display_unwritten __attribute__((section(".data.rood_host"))) = 0; /* host: a frame not in the file yet */
static void write_display(void)
{
    uint64_t cost = pc_cost_begin();
    FILE* f = fopen(pc_out_path("loading.ppm"), "wb");
    if (!f) {
        /* A debug picture that cannot be written (ROOD_OUT missing or read-only) is skipped, never fatal: this also runs from an atexit
         * hook, and exiting there again (exit inside exit) crashed the game on its way out. */
        static int reported __attribute__((section(".data.rood_host"))) = 0; /* host */
        if (!reported++)
            fprintf(stderr, "[boot] cannot write %s (%s): the display picture is not kept\n", pc_out_path("loading.ppm"), strerror(errno));
        display_unwritten = 0;
        return;
    }
    int shown[4];
    shown_rect(shown);
    fprintf(f, "P6\n%d %d\n255\n", shown[2], shown[3]);
    for (int y = 0; y < shown[3]; y++) {
        unsigned char row[1024 * 3];
        for (int x = 0; x < shown[2] && x < 1024; x++)
            display_pixel(x, y, row + x * 3);
        fwrite(row, 3, shown[2] < 1024 ? shown[2] : 1024, f);
    }
    fclose(f);
    display_unwritten = 0;
    pc_cost_end(PC_COST_DEBUG_PPM, cost);
    pc_cost_count(PC_COUNT_DEBUG_PPM, 1);
}
static void write_display_at_exit(void)
{
    if (display_unwritten)
        write_display();
}
/* A displayed frame (vs_main_setDisplay, vs_main_setDisplayOn(1), the checkpoints). */
void pc_present(void)
{
    static int exit_hook __attribute__((section(".data.rood_host"))) = 0; /* host */
    if (!exit_hook) {
        exit_hook = 1;
        atexit(write_display_at_exit);
    }
    /* Debug aid: ROOD_SNAP_EVERY=N copies the displayed frame to
     * snap-<battle frame>.ppm in ROOD_OUT (pc/build/boot) every N battle frames. */
    static int snap_every __attribute__((section(".data.rood_host"))) = -1; /* host setting */
    static unsigned snapped;
    if (snap_every < 0)
        snap_every = getenv("ROOD_SNAP_EVERY") ? atoi(getenv("ROOD_SNAP_EVERY")) : 0;
    int snap = snap_every > 0
        && (battle_frames ? battle_frames % snap_every == 0 && snapped != battle_frames : frames % snap_every == 0);
    static int ppm_every __attribute__((section(".data.rood_host"))) = -1; /* host setting */
    if (ppm_every < 0)
        ppm_every = getenv("ROOD_DISPLAY_PPM_EVERY") ? atoi(getenv("ROOD_DISPLAY_PPM_EVERY")) : 0;
    display_unwritten = 1;
    if (snap || (ppm_every > 0 && frames % (unsigned)ppm_every == 0) || frames == 100 || frames == 400 || stop_at_loading)
        write_display();
    if (snap_every > 0 && battle_frames && battle_frames % snap_every == 0
        && snapped != battle_frames) {
        char name[24];
        snapped = battle_frames;
        snprintf(name, sizeof name, "snap-%05u.ppm", battle_frames);
        copy_file(pc_out_path("loading.ppm"), pc_out_path(name));
    } else if (snap_every > 0 && !battle_frames && frames % snap_every == 0) {
        /* Before the battle loop (title, load screen) count presented frames. */
        char name[24];
        snprintf(name, sizeof name, "title-%05u.ppm", frames);
        copy_file(pc_out_path("loading.ppm"), pc_out_path(name));
    }
    if (frames == 100 || frames == 400) {
        char name[24];
        snprintf(name, sizeof name, "frame-%u.ppm", frames);
        copy_file(pc_out_path("loading.ppm"), pc_out_path(name));
    }
    if (frames++ == 0)
        fprintf(stderr, "[boot] original game submitted display frame: %s\n", pc_out_path("loading.ppm"));
    if (stop_at_loading) {
        pc_log("loading-screen checkpoint reached (not title boot)");
        exit(0);
    }
}
/* A displayed frame that is copied or renamed right after (the checkpoints). */
static void pc_present_now(void)
{
    pc_present();
    if (display_unwritten)
        write_display();
}
/* Checkpoints present the frame, then use a capture of the display rectangle for the saved picture. */
static void present_checkpoint(void)
{
    pc_present_now();
    if (pc_hwc_capture_view) {
        pc_rq_readback capture = { 0 };
        int shown[4];
        shown_rect(shown);
        pc_hwc_capture_view(&capture, shown[0], shown[1], shown[2], shown[3]);
        display_view = &capture;
        pc_present_now();
        display_view = NULL;
        pc_rq_readback_free(&capture);
    }
}
/* Debug aid: `kill -USR1 <pid>` prints the native call stack; resolve the
 * addresses with pc/tools/where.sh. */
/* ROOD_STACK_SELFTEST=1: libc calls made on the game's stack, from the game's entry and from the host tick the game calls (the
 * string, number and sort routines the host uses: SIMD versions that fault when the stack is misaligned). */
static void stack_selftest(const char* where)
{
    char text[64] = "seed:2500:350", number[32];
    volatile unsigned long long sink = 0;
    sink += (unsigned long long)(uintptr_t)strchr(text, ':') + strlen(text) + strtoull("123", NULL, 10);
    snprintf(number, sizeof number, "%f %d", 1.5, (int)sink);
    float v[4] = { 3, 1, 2, 4 };
    qsort(v, 4, sizeof v[0], (int (*)(const void*, const void*))strcmp);
    memcpy(text, number, 8);
    fprintf(stderr, "[stack] selftest at %s: rsp %% 16 = %lu, ok (%s)\n", where, (unsigned long)((uintptr_t)__builtin_frame_address(0) % 16), number);
}
static void pc_dump_stack(int sig)
{
    void* frames[64];
#ifdef _WIN32
    int n = CaptureStackBackTrace(0, 62, frames, NULL);
#else
    /* The frame-pointer chain (the build keeps frame pointers), each link checked: backtrace() unwinds by CFI, which the game's
     * own stack (reserve_game_stack, run_game_on_low_stack) does not describe past its first frame: it ran off the stack and
     * the report of a stop (pc_unimplemented) died of a segmentation fault instead of printing. */
    int n = 0;
    void** fp = __builtin_frame_address(0);
    while (n < 64 && fp && ((uintptr_t)fp & 7) == 0) {
        frames[n++] = fp[1];
        void** next = fp[0];
        if (next <= fp || (uintptr_t)next - (uintptr_t)fp > (1u << 20))
            break;
        fp = next;
    }
#endif
#ifndef _WIN32
    if (sig == SIGUSR1 && pc_host_signal_to_game(SIGUSR1))
        return; /* the stack asked for from outside is the game thread's (host_thread.c), wherever the signal landed */
#endif
    char line[32];
    (void)sig;
    /* Each frame as linked (addr2line reads the file): the image is position-independent, so where it loaded is taken off. */
#ifdef _WIN32
    extern char __ImageBase[];
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(__ImageBase + ((const IMAGE_DOS_HEADER*)__ImageBase)->e_lfanew);
    const uintptr_t start = (uintptr_t)__ImageBase, end = start + nt->OptionalHeader.SizeOfImage,
                    bias = start - (uintptr_t)nt->OptionalHeader.ImageBase;
#else
    extern char __executable_start[], _end[];
    uint16_t type; /* the ELF header's e_type: 3, a position-independent executable, linked at 0 */
    memcpy(&type, __executable_start + 16, sizeof type);
    const uintptr_t start = (uintptr_t)__executable_start, end = (uintptr_t)_end, bias = type == 3 ? start : 0;
#endif
    write(2, "[stack]", 7);
    for (int i = 0; i < n; i++) {
        const uintptr_t at = (uintptr_t)frames[i];
        int len = snprintf(line, sizeof line, " %p", (void*)(at >= start && at < end ? at - bias : at));
        write(2, line, len);
    }
    write(2, "\n", 1);
}
/* Every exit() the process makes says so on stderr (a quit, a checkpoint, an error exit): a game that is
 * gone without a [crash] line then either took a signal that cannot be caught (SIGKILL, SIGTERM and SIGINT:
 * SDL's own handlers are off) or left through _exit/abort. */
static void pc_exit_note(void) { fputs("[exit] process ending (exit)\n", stderr); }
#ifndef _WIN32
/* A signal from outside that ends the game (SIGTERM, SIGINT, SIGHUP, SIGPIPE) names its sender's pid on
 * stderr, then takes its default action: the log says who stopped the game. */
static void pc_signal_note(int sig, siginfo_t* info, void* context)
{
    (void)context;
    char line[96];
    int len = snprintf(line, sizeof line, "[exit] signal %d from pid %d (uid %d, code %d)\n", sig,
        (int)info->si_pid, (int)info->si_uid, info->si_code);
    write(2, line, len);
    signal(sig, SIG_DFL);
    raise(sig);
}
static void pc_signal_notes(void)
{
    struct sigaction action = {0};
    action.sa_sigaction = pc_signal_note;
    action.sa_flags = SA_SIGINFO | SA_RESETHAND;
    sigemptyset(&action.sa_mask);
    static const int signals[] = {SIGTERM, SIGINT, SIGHUP, SIGPIPE};
    for (unsigned i = 0; i < sizeof signals / sizeof *signals; i++)
        sigaction(signals[i], &action, NULL);
}
#endif
/* Fatal signals print the native call stack (resolve it with
 * pc/tools/where.sh resolve) and the faulting battle frame, then re-raise. */
static void pc_crash(int sig)
{
    char line[96];
    int len = snprintf(line, sizeof line, "[crash] signal %d (%s) at battle frame %u\n", sig,
        sig == SIGSEGV ? "segmentation fault" : sig == SIGFPE ? "arithmetic" : "fatal",
        battle_frames);
    write(2, line, len);
    pc_dump_stack(sig);
    signal(sig, SIG_DFL);
    raise(sig);
}
/* The game's stack: the game thread runs on a stack of its own (reserve_game_stack). */
static void run_game(void)
{
    if (getenv("ROOD_STACK_SELFTEST"))
        stack_selftest("game entry");
    if (pc_game_exec)
        pc_game_exec();
    else
        vs_main_exec();
}
#ifdef _WIN32
/* Windows cannot place a thread's or a fiber's stack, so the main thread
 * switches to one of its own: rood_call_on_stack(top, fn) calls
 * fn with rsp = top. Its unwind info (frame pointer rbp) lets stack walks
 * and exception dispatch cross back to the original stack. */
extern void rood_call_on_stack(void* top, void (*fn)(void));
__asm__(".text\n"
        ".globl rood_call_on_stack\n"
        ".def rood_call_on_stack; .scl 2; .type 32; .endef\n"
        ".seh_proc rood_call_on_stack\n"
        "rood_call_on_stack:\n"
        "    pushq %rbp\n"
        "    .seh_pushreg %rbp\n"
        "    movq %rsp, %rbp\n"
        "    .seh_setframe %rbp, 0\n"
        "    .seh_endprologue\n"
        "    movq %rcx, %rsp\n"
        "    subq $32, %rsp\n" /* the callee's register home area */
        "    callq *%rdx\n"
        "    movq %rbp, %rsp\n"
        "    popq %rbp\n"
        "    ret\n"
        ".seh_endproc\n");
/* Fatal exceptions in the game's own code print [crash] and the stack like
 * the Linux signal handler. A vectored handler runs before the frame-based
 * search (which cannot leave the switched stack); exceptions elsewhere (a
 * driver's own handled ones) are left alone. */
extern char __ImageBase[];
static uintptr_t image_size(void)
{
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)__ImageBase;
    return ((const IMAGE_NT_HEADERS*)(__ImageBase + dos->e_lfanew))->OptionalHeader.SizeOfImage;
}
static LONG WINAPI pc_exception(EXCEPTION_POINTERS* info)
{
    DWORD code = info->ExceptionRecord->ExceptionCode;
    uintptr_t at = (uintptr_t)info->ExceptionRecord->ExceptionAddress;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION
        && code != EXCEPTION_INT_DIVIDE_BY_ZERO && code != EXCEPTION_PRIV_INSTRUCTION
        && code != EXCEPTION_STACK_OVERFLOW)
        return EXCEPTION_CONTINUE_SEARCH;
    if (at < (uintptr_t)__ImageBase || at >= (uintptr_t)__ImageBase + image_size())
        return EXCEPTION_CONTINUE_SEARCH;
    char line[160];
    int len = snprintf(line, sizeof line,
        "[crash] exception 0x%08lx (%s) at %p, address %p, battle frame %u\n", (unsigned long)code,
        code == EXCEPTION_ACCESS_VIOLATION ? "access violation" : code == EXCEPTION_INT_DIVIDE_BY_ZERO ? "arithmetic" : "fatal",
        (void*)at, code == EXCEPTION_ACCESS_VIOLATION ? (void*)info->ExceptionRecord->ExceptionInformation[1] : NULL,
        battle_frames);
    write(2, line, len);
    /* The faulting frame first: the backtrace below starts in this handler. */
    pc_dump_stack(0);
    _exit(3);
}
/* The game's stack, where the system places it (a save state holds no stack). The mapping belongs to the current host. */
static char* game_stack __attribute__((section(".data.rood_host"))) = NULL;
static const size_t game_stack_size = ROOD_STACK_SIZE;
static int reserve_game_stack(void)
{
    game_stack = VirtualAlloc(NULL, game_stack_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    return game_stack != NULL;
}
/* snapshot.c: the stack's range. */
char* pc_game_stack(size_t* size)
{
    *size = game_stack_size;
    return game_stack;
}
/* Stack bounds in the thread information block, for code that checks them
 * (exception dispatch, drivers): the game stack's, while it runs. */
void pc_game_stack_entered(void)
{
    NT_TIB* tib = (NT_TIB*)NtCurrentTeb();
    tib->StackBase = game_stack + game_stack_size;
    tib->StackLimit = game_stack;
}
static void* host_stack_base __attribute__((section(".data.rood_host")));
static void* host_stack_limit __attribute__((section(".data.rood_host")));

void pc_host_stack_remember(void)
{
    NT_TIB* tib = (NT_TIB*)NtCurrentTeb();
    host_stack_base = tib->StackBase;
    host_stack_limit = tib->StackLimit;
}

void pc_host_stack_entered(void)
{
    NT_TIB* tib = (NT_TIB*)NtCurrentTeb();
    tib->StackBase = host_stack_base;
    tib->StackLimit = host_stack_limit;
}

static void run_game_on_low_stack(void)
{
    pc_game_stack_entered();
    rood_call_on_stack(game_stack + game_stack_size - 64, run_game);
    pc_host_stack_entered();
}
#else
/* The switch between the host and the game's stack: host state (the registers and stack addresses of this process), not the
 * game's, so not in a save state or its hash. */
static ucontext_t game_context __attribute__((section(".data.rood_host"))), host_context __attribute__((section(".data.rood_host")));
/* The game's stack, where the system places it (a save state holds no stack). The destination process owns this mapping
 * even after guest state is installed. */
#define GAME_STACK_SIZE ROOD_STACK_SIZE
static char* game_stack __attribute__((section(".data.rood_host"))) = NULL;
static int reserve_game_stack(void)
{
    void* p = mmap(NULL, GAME_STACK_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    game_stack = p == MAP_FAILED ? NULL : p;
    return game_stack != NULL;
}
/* snapshot.c: the stack's range. */
char* pc_game_stack(size_t* size)
{
    *size = GAME_STACK_SIZE;
    return game_stack;
}
void pc_game_stack_entered(void) { } /* Windows keeps stack bounds per thread */
static void run_game_on_low_stack(void)
{
    getcontext(&game_context);
    game_context.uc_stack.ss_sp = game_stack;
    game_context.uc_stack.ss_size = GAME_STACK_SIZE;
    game_context.uc_link = &host_context;
    makecontext(&game_context, run_game, 0);
#ifdef __x86_64__
    /* The game starts with the callee-saved registers the host had (a host stack address in rbp, host values in r12-r15). They
     * would travel into the game's frames and into the jump buffers the game takes (the phase jump main.c takes: its
     * frame-pointer word), which are game state: a save state then differs from run to run by host addresses. The game
     * starts from zeroed ones. */
    game_context.uc_mcontext.gregs[REG_RBP] = game_context.uc_mcontext.gregs[REG_R12] = 0;
    game_context.uc_mcontext.gregs[REG_R13] = game_context.uc_mcontext.gregs[REG_R14] = game_context.uc_mcontext.gregs[REG_R15] = 0;
#endif
    swapcontext(&host_context, &game_context);
}
#endif
/* The game's arenas (psx_types.h): the heap's reservation, of which the first rood_heap_committed bytes are usable, and
 * the port arena (game/common/port_arena.zig reads its place). Host state: where this process put them. */
uintptr_t rood_heap_base __attribute__((section(".data.rood_host")));
uintptr_t rood_heap_committed __attribute__((section(".data.rood_host")));
rood_port_arena* rood_port_base __attribute__((section(".data.rood_host")));
const unsigned rood_port_size = ROOD_PORT_SIZE;
/* The heap is made usable in steps of this many bytes (the first covers the original's capacity). */
#define HEAP_COMMIT_STEP 0x100000u

unsigned int rood_address_token(const void* place)
{
#ifdef _WIN32
    const uintptr_t image_start = (uintptr_t)__ImageBase;
#else
    extern char __executable_start[];
    const uintptr_t image_start = (uintptr_t)__executable_start;
#endif
    const uintptr_t at = (uintptr_t)place, heap = at - ROOD_HEAP_BASE, port = at - ROOD_PORT_BASE, image = at - image_start;
    if (!place)
        return 0;
    if (heap < ROOD_HEAP_RESERVE)
        return (unsigned)heap + 1u;
    if (port < ROOD_PORT_SIZE)
        return 0x20000000u + (unsigned)port;
    return image < 0xC0000000u ? 0x40000000u + (unsigned)image : (unsigned)at; /* (a place in the image: its offset) */
}

/* Reserve `size` bytes where the system chooses, usable now if `usable`; NULL if there is no room. */
static void* map_game_range(size_t size, int usable)
{
#ifdef _WIN32
    return VirtualAlloc(NULL, size, MEM_RESERVE | (usable ? MEM_COMMIT : 0), usable ? PAGE_READWRITE : PAGE_NOACCESS);
#else
    void* p = mmap(NULL, size, usable ? PROT_READ | PROT_WRITE : PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    return p == MAP_FAILED ? NULL : p;
#endif
}

/* Make the heap's first `bytes` usable (rounded up to a commit step); 0 when they pass the reservation or the system
 * refuses. What is usable stays so for the process (a rewind to a smaller capacity finds its bytes there). */
int pc_heap_commit(size_t bytes)
{
    if (bytes > ROOD_HEAP_RESERVE)
        return 0;
    size_t want = (bytes + HEAP_COMMIT_STEP - 1) / HEAP_COMMIT_STEP * HEAP_COMMIT_STEP;
    if (want > ROOD_HEAP_RESERVE)
        want = ROOD_HEAP_RESERVE;
    if (want <= rood_heap_committed)
        return 1;
    char* from = (char*)rood_heap_base + rood_heap_committed;
#ifdef _WIN32
    if (!VirtualAlloc(from, want - rood_heap_committed, MEM_COMMIT, PAGE_READWRITE))
        return 0;
#else
    if (mprotect(from, want - rood_heap_committed, PROT_READ | PROT_WRITE))
        return 0;
#endif
    rood_heap_committed = want;
    return 1;
}

/* The heap's growth (main.c _growHeap), for the log and the RPC `heap`: host counts, not game state. */
unsigned rood_heap_grows __attribute__((section(".data.rood_host"))), rood_heap_refusals __attribute__((section(".data.rood_host")));
void pc_heap_grown(unsigned from, unsigned to, unsigned request)
{
    ++rood_heap_grows;
    fprintf(stderr, "[heap] grew from 0x%x to 0x%x bytes for a request of %u bytes\n", from, to, request);
}
void pc_heap_exhausted(unsigned request)
{
    if (!rood_heap_refusals++ || !(rood_heap_refusals & (rood_heap_refusals - 1))) /* (the first, then at powers of two) */
        fprintf(stderr, "[heap] a request of %u bytes does not fit even the heap's reservation (0x%llx bytes): refused "
                        "(%u so far)\n", request, (unsigned long long)ROOD_HEAP_RESERVE, rood_heap_refusals);
}
/* The rest of the start and the game, on the game's own thread (host_thread.c): the main thread is the window's. */
static int start_window __attribute__((section(".data.rood_host"))), start_events_import __attribute__((section(".data.rood_host")));
extern void pc_gl_thread_release(void) __attribute__((weak)); /* gl_present.c */
extern void pc_gl_thread_acquire(void) __attribute__((weak));
static void game_start(void)
{
    if (pc_gl_thread_acquire)
        pc_gl_thread_acquire();
    if (pc_lua_init)
        pc_lua_init(); /* after the settings (their plugin order and grants), on the game's thread (its plugins run there) */
    pc_audio_output_start();
    int exe = pc_asset_find("SLUS_010.40");
    if (exe < 0 || !pc_asset_source_present()) {
        fprintf(stderr, "SLUS_010.40: original executable unavailable (the disc image, or its unpacked files: --setup unpack IMAGE FOLDER)\n");
        exit(1);
    }
    unsigned char header[2048];
    if (!pc_asset_read(exe, 0, sizeof header, header) || memcmp(header, "PS-X EXE", 8)) {
        fprintf(stderr, "rood: SLUS_010.40 has an invalid executable header\n");
        exit(1);
    }
    if (start_events_import)
        exit(pc_events_import_command());
    pc_log(sizeof(void*) == 8
            ? "64-bit native game startup; MIPS code is non-executable"
            : "32-bit native game startup; MIPS code is non-executable");
    pc_log(start_window ? "backend: keyboard/gamepad input, file-backed memory cards (pc/save)"
                        : "backend: disconnected controllers, file-backed memory cards (pc/save)");
    pc_import_data_load(); /* the data imports' starting values, from the disc: before the overlay modules take their initial statics */
    pc_overlay_modules_init();
    if (pc_snapshot_run_fields) {
        pc_snapshot_run_fields(run_game_on_low_stack);
    } else {
#ifdef _WIN32
        pc_host_stack_remember();
#endif
        run_game_on_low_stack();
    }
}
int main(int argc, char** argv)
{
#ifdef _WIN32
    AddVectoredExceptionHandler(1, pc_exception);
    setvbuf(stderr, NULL, _IONBF, 0); /* the log, as on Linux */
#else
    signal(SIGUSR1, pc_dump_stack);
    signal(SIGBUS, pc_crash);
    pc_signal_notes();
#endif
    atexit(pc_exit_note);
    signal(SIGSEGV, pc_crash);
    signal(SIGFPE, pc_crash);
    signal(SIGILL, pc_crash);
    signal(SIGABRT, pc_crash); /* e.g. stack protector failures */
    int window = 0, fast = 0, studio_app = 0, events_import = 0, setup = 0; /* setup: the index of --setup's own arguments */
    {   /* rood-studio (rood_studio.c): this executable started as `rood-studio`, or with --rood-studio and the studio's own options */
        const char* name = strrchr(argv[0], '/');
        name = name ? name + 1 : argv[0];
        studio_app = !strncmp(name, "rood-studio", 11);
    }
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--setup") && !studio_app) { /* the disc image checked or unpacked, no game (setup_disc.h): the rest is its own */
            setup = i + 1;
            break;
        } else if (!strcmp(argv[i], "--rood-studio"))
            studio_app = 1;
        else if (studio_app && !strncmp(argv[i], "--", 2) && strcmp(argv[i], "--window") && strcmp(argv[i], "--fast") && strcmp(argv[i], "--skip-movies")) {
            if (++i < argc && !strncmp(argv[i], "--", 2))
                --i; /* (an option without a value) */
        } else if (studio_app && strncmp(argv[i], "--", 2)) {
            continue;
        } else if (!strcmp(argv[i], "--loading-checkpoint"))
            stop_at_loading = 1;
        else if (!strcmp(argv[i], "--title-checkpoint"))
            stop_at_title = 1;
        else if (!strcmp(argv[i], "--opening-checkpoint"))
            stop_at_opening = 1;
        else if (!strcmp(argv[i], "--battle-frame-checkpoint")) {
            char* end;
            if (++i == argc) {
                fprintf(stderr, "--battle-frame-checkpoint requires a frame number\n");
                return 1;
            }
            unsigned long value = strtoul(argv[i], &end, 10);
            if (*end || !value || value > 1000000) {
                fprintf(stderr, "invalid battle checkpoint frame: %s\n", argv[i]);
                return 1;
            }
            stop_at_battle_frame = value;
        } else if (!strcmp(argv[i], "--skip-movies"))
            pc_skip_movies = 1;
        else if (!strcmp(argv[i], "--window"))
            window = 1;
        else if (!strcmp(argv[i], "--fast"))
            fast = 1;
        else if (!strcmp(argv[i], "--events-import"))
            events_import = 1; /* import every event script into the content tree and exit (event_import.h) */
        else {
            fprintf(stderr, "unknown option: %s\n", argv[i]);
            return 1;
        }
    }
    /* The pictures these checkpoints dump are drawn by the renderer only (the software rasterizer is gone: T5-6): without a window nothing is drawn and
     * the dump would be an empty frame that looks like a failure of the game. */
    if (!window && (stop_at_title || stop_at_opening || stop_at_battle_frame)) {
        fprintf(stderr, "this checkpoint dumps the picture the renderer draws: pass --window (ROOD_HEADLESS=egl or xvfb needs no display)\n");
        return 1;
    }
    /* Reserve the game memory before the graphics driver maps its own, where the system places it: a save state names its
     * places (region and offset), so no address is the game's. */
    void* heap = map_game_range(ROOD_HEAP_RESERVE, 0);
    void* port = map_game_range(ROOD_PORT_SIZE, 1);
    if (!heap || !port) {
        fprintf(stderr, "game memory: no room for the %s\n", heap ? "port arena" : "game heap");
        return 1;
    }
    rood_heap_base = (uintptr_t)heap;
    rood_port_base = port;
    if (!pc_heap_commit(ROOD_HEAP_ORIGINAL)) {
        fprintf(stderr, "game memory: the game heap cannot be made usable\n");
        return 1;
    }
    if (!reserve_game_stack()) {
        fprintf(stderr, "game stack: no free range\n");
        return 1;
    }
    if (pc_engine_start)
        pc_engine_start(); /* the engine library, once the game ranges are mapped */
    if (setup) {
        int code = pc_setup_command(argc - setup, argv + setup);
        fflush(stdout);
        exit(code);
    }
    if (studio_app) {
        window = 1;
        extern int pc_studio_app_window(int*, int*) __attribute__((weak));
        int w, h;
        char size[32];
        if (!getenv("ROOD_WINDOW") && pc_studio_app_window && pc_studio_app_window(&w, &h)) { /* the studio's window size is data (studio.json render) */
            snprintf(size, sizeof size, "%dx%d", w, h);
            pc_setenv("ROOD_WINDOW", size);
        }
    }
    pc_window_init(window, fast); /* loads the settings (dev_overlay.cpp) */
    if (studio_app) { /* no game: the studio's app takes over (rood_studio.c) */
        extern int pc_rood_studio_run(int, char**) __attribute__((weak));
        extern void pc_audio_output_start(void);
        int code = pc_rood_studio_run ? pc_rood_studio_run(argc - 1, argv + 1) : 1;
        fflush(stderr);
        exit(code);
    }
    if (&pc_skip_intro && pc_skip_intro) {
        intro_skipped_by_setting = pc_skip_movies ? 1 : 2;
        pc_skip_movies = pc_skip_logos = 1;
        pc_log("skip_intro: starting at the title (no logos, no intro movie)");
    }
    start_window = window, start_events_import = events_import;
    if (pc_gl_thread_release)
        pc_gl_thread_release(); /* (current on the game's thread from its start) */
    pc_host_run_game(game_start); /* this thread is the window's from here (host_thread.c) */
    return 0;
}
/* The stream digest (T4 slice S0, pc/docs/plans/2026-11-12-t4-survey.md): FNV-1a over every word the walk hands to
 * commands(), a record for each native marker draw (list, run, clip, offset) and each draw or display environment set,
 * closed at every vsync into a ring. Two builds that describe each frame the same way give the same digests,
 * whatever builds the description (packets, items, native lists): the meter of the drawing-list migration. Read over
 * the dev RPC `stream` (dev_rpc.c); `on` 0 stops hashing. */
enum { stream_ring_size = 256 };
typedef struct {
    unsigned vsync, words, records;
    uint64_t digest;
} stream_frame;
/* (the digest and the adopted table are the host's: not saved state, which would restore another process's heap pointers) */
#define PC_HOST __attribute__((section(".data.rood_host")))
static stream_frame stream_ring[stream_ring_size] PC_HOST;
static unsigned stream_closed PC_HOST;
static uint64_t stream_acc PC_HOST = 1469598103934665603ull, stream_chain PC_HOST = 1469598103934665603ull;
static unsigned stream_words PC_HOST, stream_records PC_HOST;
/* The draw stream's digest (RPC stream, build_compare --stream): a test meter, off unless asked (ROOD_STREAM_DIGEST=1, or RPC stream {on: true}). */
int pc_stream_on PC_HOST = 0; /* the producer's: the walk records digest events while it is on */
static int stream_on_c PC_HOST = 0; /* the renderer's copy (the C_STREAM_ON record): what the digest's own functions and the renderer's notes go by */
static int stream_tracing(void);
__attribute__((constructor)) static void stream_digest_env(void)
{
    const char* v = getenv("ROOD_STREAM_DIGEST");
    if (v && *v && *v != '0')
        pc_stream_on = stream_on_c = 1;
}
static void digest_mix(uint32_t w)
{
    {   /* ROOD_STREAM_WORDS=<path>: every word the digest takes, with the frame it goes into (the index of the frame being built), in <path>.<pid>: where two runs' digests part without the stderr trace (which changes the run) */
        static FILE* wlog __attribute__((section(".data.rood_host")));
        static int wtried __attribute__((section(".data.rood_host")));
        if (!wtried) {
            const char* path = getenv("ROOD_STREAM_WORDS");
            char name[512];
            wtried = 1;
            if (path) {
                snprintf(name, sizeof name, "%s.%d", path, (int)getpid());
                wlog = fopen(name, "wb");
            }
        }
        if (wlog) {
            uint32_t rec[2] = { stream_closed, w };
            fwrite(rec, sizeof rec, 1, wlog);
        }
    }
    if (stream_tracing())
        fprintf(stderr, "[stream mix] %08x acc %016llx\n", w, (unsigned long long)stream_acc);
    for (int i = 0; i < 4; i++) {
        stream_acc = (stream_acc ^ (w & 0xff)) * 1099511628211ull;
        w >>= 8;
    }
}
static unsigned vsyncs;
static int stream_trace PC_HOST = -2; /* ROOD_STREAM_TRACE=V: the records of the frame closed at vsync V, on stderr (to find where two builds part) */
/* What does not change the picture by itself waits until something draws, so that how a producer splits its commands into packets
 * (a draw mode and a texture window as one packet or two, a packet that sets state and nothing else) does not show: the state
 * words (GP0 E1 to E6, the last of each code, hashed in code order: they commute) and the hardware path's per-packet notes
 * (the last of each kind) are hashed just before the next primitive word, no-op words never. */
static uint32_t stream_state[6] PC_HOST, stream_current[6] PC_HOST; /* (waiting; the GPU's own) */
static unsigned stream_state_mask PC_HOST, stream_known PC_HOST;
enum { stream_deferred_kinds = 2 };
static struct {
    int set, n;
    uint32_t tag;
    int v[12];
} stream_deferred[stream_deferred_kinds] PC_HOST;
static int stream_tracing(void)
{
    if (stream_trace == -2)
        stream_trace = getenv("ROOD_STREAM_TRACE") ? atoi(getenv("ROOD_STREAM_TRACE")) : -1;
    static int index = -2;
    if (index == -2)
        index = getenv("ROOD_STREAM_TRACE_IDX") ? atoi(getenv("ROOD_STREAM_TRACE_IDX")) : -1;
    if (index >= 0) /* (ROOD_STREAM_TRACE_IDX=N: the Nth frame the digest closes, wherever its events are applied) */
        return (unsigned)index == stream_closed;
    return stream_trace >= 0 && (unsigned)stream_trace == vsyncs + 1;
}
static void stream_trace_record(uint32_t tag, const int* v, int n)
{
    if (stream_trace == -2)
        stream_trace = getenv("ROOD_STREAM_TRACE") ? atoi(getenv("ROOD_STREAM_TRACE")) : -1;
    if (stream_tracing()) {
        fprintf(stderr, "[stream %u] tag %x:", vsyncs + 1, tag);
        for (int i = 0; i < n && i < 12; i++)
            fprintf(stderr, " %x", v[i]);
        fprintf(stderr, "\n");
    }
}
/* The digest's state is the renderer's side of the stream (T1 R4e): the walk's events (a record, a deferred note, a packet's words, a frame's close,
 * the digest being switched on or off) are records, applied in order with the renderer's own notes (gpu_hw.c pc_stream_note: the packet's
 * attributes, a triangle's result), so the digest is what the inline run's was and the walk never waits for the renderer. */
void pc_hwc_stream(int op, unsigned tag, const int* v, int n);          /* hw_cmd.c: a digest event as a record */
void pc_hwc_stream_words(const uint32_t* p, unsigned n);               /* a packet's words */
static void stream_flush_pending(void)
{
    for (int k = 0; k < 6; k++)
        if (stream_state_mask >> k & 1) {
            digest_mix(stream_state[k]);
            if (stream_tracing())
                fprintf(stderr, "[stream %u] state %08x\n", vsyncs + 1, stream_state[k]);
        }
    stream_state_mask = 0;
    for (int k = 0; k < stream_deferred_kinds; k++)
        if (stream_deferred[k].set) {
            stream_trace_record(stream_deferred[k].tag, stream_deferred[k].v, stream_deferred[k].n);
            digest_mix(0x5e5e0000u | stream_deferred[k].tag);
            for (int i = 0; i < stream_deferred[k].n; i++)
                digest_mix((uint32_t)stream_deferred[k].v[i]);
            ++stream_records;
            stream_deferred[k].set = 0;
        }
}
static void stream_record_now(uint32_t tag, const int* v, int n)
{
    if (!stream_on_c)
        return;
    stream_flush_pending();
    stream_trace_record(tag, v, n);
    digest_mix(0x5e5e0000u | tag);
    for (int i = 0; i < n; i++)
        digest_mix((uint32_t)v[i]);
    ++stream_records;
}
/* A note that waits for the next primitive (kind 0: the packet's anchor, opacity and screen; 1: its bubble's suppression). */
static void stream_defer_now(int kind, uint32_t tag, const int* v, int n)
{
    if (!stream_on_c)
        return;
    stream_deferred[kind].set = 1, stream_deferred[kind].tag = tag, stream_deferred[kind].n = n > 12 ? 12 : n;
    memcpy(stream_deferred[kind].v, v, (size_t)stream_deferred[kind].n * sizeof *v);
}
static void stream_commands_now(const uint32_t* p, unsigned n);
static void stream_close_now(unsigned vsync);
/* The walk's side: a digest event while the digest is on is a record. */
/* ROOD_STREAM_SYNC=1: the digest as it was, each event applying what is pending first and running at once (to compare the two). */
static int stream_direct(void)
{
    static int mode = -1;
    if (mode < 0)
        mode = getenv("ROOD_STREAM_SYNC") != NULL;
    return mode;
}
static void stream_record(uint32_t tag, const int* v, int n)
{
    if (!pc_stream_on)
        return;
    if (stream_direct())
        PC_HWC_SYNC(), stream_record_now(tag, v, n);
    else
        pc_hwc_stream(0, tag, v, n);
}
static void stream_defer(int kind, uint32_t tag, const int* v, int n)
{
    if (!pc_stream_on)
        return;
    if (stream_direct())
        PC_HWC_SYNC(), stream_defer_now(kind, tag, v, n);
    else
        pc_hwc_stream(1 + kind, tag, v, n);
}
static void stream_set_on(int on)
{
    if (stream_direct())
        PC_HWC_SYNC(), stream_on_c = on != 0;
    pc_stream_on = on != 0;
    if (!stream_direct())
        pc_hwc_stream(4, 0, &on, 1);
}
/* The renderer's side of the records (hw_cmd.c applies them): op 0 a record, 1 and 2 a deferred note of kind 0 and 1, 3 a frame's close, 4 on or off. */
void pc_stream_apply(int op, unsigned tag, const int* v, int n)
{
    switch (op) {
    case 0: stream_record_now(tag, v, n); break;
    case 1: stream_defer_now(0, tag, v, n); break;
    case 2: stream_defer_now(1, tag, v, n); break;
    case 3: stream_close_now(tag); break;
    case 4: stream_on_c = v[0] != 0; break;
    }
}
void pc_stream_apply_words(const uint32_t* p, unsigned n)
{
    if (!stream_on_c)
        return;
    if (stream_tracing()) { /* (ROOD_STREAM_TRACE: the words too) */
        fprintf(stderr, "[stream %u] words %u:", vsyncs + 1, n);
        for (unsigned k = 0; k < n; k++)
            fprintf(stderr, " %08x", p[k]);
        fprintf(stderr, "\n");
    }
    stream_commands_now(p, n);
    stream_words += n;
}
/* The hardware path's decisions about a packet (gpu_hw.c: anchor, opacity, coverage, bubbles, text placement): what the
 * words alone do not say, so the digest sees them too. Called by the renderer, in order with the walk's own events. */
void pc_stream_note(unsigned tag, const int* v, int n)
{
    if (tag == 3)
        stream_defer_now(0, 0x103, v, n);
    else
        stream_record_now(0x100 | tag, v, n);
}
static void stream_close_now(unsigned vsync)
{
    stream_flush_pending();
    stream_known = 0; /* (a frame's digest stands alone: the state the GPU was left in is not part of it) */
    stream_frame* f = &stream_ring[stream_closed++ % stream_ring_size];
    f->vsync = vsync, f->words = stream_words, f->records = stream_records, f->digest = stream_acc;
    if (stream_tracing())
        fprintf(stderr, "[stream %u] close at vsync %u: %u words, %u records, digest %016llx\n", vsyncs, vsync, stream_words, stream_records, (unsigned long long)stream_acc);
    stream_chain = (stream_chain ^ stream_acc) * 1099511628211ull;
    stream_acc = 1469598103934665603ull, stream_words = stream_records = 0;
}
static void stream_close(unsigned vsync)
{
    if (stream_direct())
        PC_HWC_SYNC(), stream_close_now(vsync);
    else
        pc_hwc_stream(3, vsync, NULL, 0);
}
/* The ring, oldest first (at most `max`), the chain over every closed frame, and how many frames closed. */
int pc_stream_read(int on, int reset, unsigned* closed, uint64_t* chain, unsigned* vs, unsigned* words, unsigned* records,
    uint64_t* digests, int max)
{
    pc_hwc_flush(); /* (every event of the walk is applied: the digest's state is the renderer's) */
    if (on >= 0)
        pc_stream_on = on != 0, stream_on_c = pc_stream_on;
    if (reset) {
        stream_closed = 0, stream_chain = 1469598103934665603ull, stream_acc = 1469598103934665603ull;
        stream_words = stream_records = 0;
    }
    int n = stream_closed < stream_ring_size ? (int)stream_closed : stream_ring_size;
    if (n > max)
        n = max;
    for (int i = 0; i < n; i++) {
        const stream_frame* f = &stream_ring[(stream_closed - (unsigned)n + (unsigned)i) % stream_ring_size];
        vs[i] = f->vsync, words[i] = f->words, records[i] = f->records, digests[i] = f->digest;
    }
    *closed = stream_closed, *chain = stream_chain;
    return n;
}
/* The display environment: the frame on show and the part of it shown, in its logical units (frame -1: the target's units). */
void pc_display_env(int frame, const int area[4])
{
    if (area[2] <= 0 || area[3] <= 0 || area[2] > 1024 || area[3] > 512)
        pc_unimplemented("display dimensions");
    display_set(frame, area);
    { int v[5] = { frame, area[0], area[1], area[2], area[3] }; stream_record(1, v, 5); }
    if (frames)
        pc_present();
}
/* The drawing environment: the drawing area in `frame`'s logical units (frame -1: where it lies, the frame that holds it looked up), the
 * draw offset in the same units, the texture page. */
void pc_draw_env(int frame, const int local[4], const int offset[2], int tp)
{
    if (frame >= 0)
        draw_area_set(frame, local, offset);
    else
        draw_area_where(local, offset);
    tpage = tp;
    drawn_blend = (int)(tp >> 5 & 3);
    const pc_hwc_draw_area* a = area_now();
    { int v[8] = { a->frame, a->local[0], a->local[1], a->local[2], a->local[3], a->offset[0], a->offset[1], tp };
      stream_record(2, v, 8); }
}
void pc_draw_area_clear(int r, int g, int b)
{
    pc_hwc_vram_fill(draw_area.clip[0], draw_area.clip[1], draw_area.clip[2], draw_area.clip[3], r, g, b,
        fill_frame(draw_area.clip[0], draw_area.clip[1], draw_area.clip[2], draw_area.clip[3]));
}
void pc_draw_area_background(pc_view_background background)
{
    KEPT_FLUSH();
    pc_hwc_frame_background(background, area_now());
}
/* The command word of the sprite or polygon the hardware path is being
 * handed (gpu_hw.c: which game string a glyph belongs to, ui_text.c). Host
 * scratch, not saved state (as pc_gpu_immediate): read while a packet is
 * drawn, and the presenters at the display's rate set them too. */
const void* pc_gpu_command __attribute__((section(".data.rood_host")));
/* Set while a packet DrawPrim hands over is drawn (not an ordering table):
 * ui_text.c tells the memory card screens' signs from the info style's. */
int pc_gpu_immediate __attribute__((section(".data.rood_host")));
/* The ordering table's packet being drawn (its tag word; NULL for DrawPrim's single packets and for a draw item): its first command is
 * the one the table's adoption found the sub-pixel corners of (precise_slot_for). */
static const uint32_t* drawing_tag;
/* The sub-pixel corners recorded for the command being drawn (ui_upscale.c): the slot the table's adoption found for its packet
 * (an adopted table's first command), -2 to ask by the command's address (a packet drawn where it lies). */
static int walk_precise PC_HOST = -2;
static int precise_slot_for(const uint32_t* p);
/* The walk's key for a packet it reads a copy of: the copy's address is not the registries' (key_delta: guest - copy; 0 for
 * a single packet drawn where it lies). */
static intptr_t key_delta PC_HOST;
#define GUEST(q) ((const void*)((uintptr_t)(q) + (uintptr_t)key_delta))
/* The key of the draw item being drawn from its fields (item_enter .. item_end: draw_items.h pc_frame_item_key; a cell's that has no slot of
 * its own), else NULL. KEY: what a primitive is known by to the registries and lookups: the item's key while one is drawn, else the
 * packet's guest address. */
static const void* drawing_key;
#define KEY(q) (drawing_key ? drawing_key : GUEST(q))

/* (which sparse register of guest memory a link names: the 32-bit build also followed native addresses) */
static int round_px(float v)
{
    int i = (int)v;
    return v - (float)i >= 0.5f ? i + 1 : v - (float)i < -0.5f ? i - 1 : i;
}
/* button_roles.c (battle builds): how far across a primitive samples the
 * game's ○ / × button where Circle and Cross are exchanged (0: as drawn). */
extern int pc_button_roles_texels(const uint16_t* cells, unsigned tpage, unsigned clut, int u0, int v0, int u1, int v1)
    __attribute__((weak));
#include "boot_gpu_polygons.inc"
#include "boot_gpu_lines.inc"

/* The words a packet hands the GPU, into the digest. Only what the GPU ignores is left out: a textured primitive with the raw
 * bit (code bit 0) is not modulated, so its colour bytes are never read (in an old packet they were whatever the memory held,
 * an item sets none); a modulated textured primitive keeps its colour. The top halves of a polygon's third and fourth texel
 * words are padding the GPU does not read either. */
static void stream_commands_now(const uint32_t* p, unsigned n)
{
    unsigned i = 0;
    while (i < n) {
        unsigned code = p[i] >> 24, len = 1;
        if (code >= 0xe1 && code <= 0xe6) { /* a state word: waits (the last of its code) until something draws; one that sets
                                              * what the GPU already has is no change and is left out */
            unsigned k = code - 0xe1;
            if (!(stream_known & 1u << k) || stream_current[k] != p[i]) {
                stream_state[k] = p[i], stream_state_mask |= 1u << k;
                stream_current[k] = p[i], stream_known |= 1u << k;
            }
            ++i;
            continue;
        }
        if (code == 0) { /* a no-op word */
            ++i;
            continue;
        }
        stream_flush_pending();
        if ((code & 0xe0) == 0x20) { /* polygons */
            unsigned v = code & 8 ? 4 : 3, tex = code >> 2 & 1, shade = code >> 4 & 1;
            len = 1 + v * (1 + tex) + (shade ? v - 1 : 0);
        } else if ((code & 0xe0) == 0x60) { /* sprites and rectangles */
            len = 2 + (code >> 2 & 1) + ((code & 0x18) == 0);
        }
        if (len > n - i)
            len = n - i;
        if ((code & 0xe0) == 0x20 && (code & 4) && stream_known & 1u) { /* a textured polygon's own page word (its second corner's texel word) sets the GPU's page bits */
            unsigned at = 4 + (code >> 4 & 1);
            if (at < len)
                stream_current[0] = (stream_current[0] & ~0x1ffu) | ((p[i + at] >> 16) & 0x1ffu);
        }
        int raw_textured = ((code & 0xe0) == 0x20 || (code & 0xe0) == 0x60) && (code & 4) && (code & 1);
        /* (a line's command byte uses bits 4 (shaded), 3 (poly-line) and 1 (semi-transparent) only: line_command, boot_gpu_lines.inc) */
        digest_mix(raw_textured ? p[i] & 0xff000000u : (code >= 0x40 && code <= 0x5f) ? p[i] & ~0x05000000u : p[i]);
        for (unsigned k = 1; k < len; k++) {
            uint32_t w = p[i + k];
            /* (the second to fourth corners' colour words of a shaded polygon have no code: their top bytes are leftovers) */
            if ((code & 0xe0) == 0x20 && (code & 0x10)) {
                unsigned tex = code >> 2 & 1, corners = code & 8 ? 4 : 3;
                for (unsigned c = 1; c < corners; c++)
                    if (k == (tex ? 3 : 2) * c)
                        w &= 0xffffffu;
            }
            /* (the third and fourth corners' texel words have nothing in their top halves: the packet memory's leftovers) */
            if ((code & 0xe0) == 0x20 && (code & 4)) {
                unsigned shade = code >> 4 & 1, corners = code & 8 ? 4 : 3;
                for (unsigned c = 2; c < corners; c++)
                    if (k == 2 + (2 + shade) * c)
                        w &= 0xffffu;
            }
            digest_mix(w);
        }
        i += len;
    }
}

static void copy_texture_region(int sx, int sy, int dx, int dy, int w, int h)
{
    stream_event(5, dx, dy, w, h, (int[]) { sx, sy }, 2 * sizeof(int));

    /* A copy inherits the source cells' draw and readback state. */
    int drawn = 0, read_back = 0;
    for (int c = sx >> 6; c <= (sx + w - 1) >> 6 && c < 16; c++) {
        for (int b = sy >> 4; b <= (sy + h - 1) >> 4 && b < 32; b++) {
            drawn |= (vram_drawn[c] >> b) & 1;
            read_back |= (vram_readback[c] >> b) & 1;
        }
    }
    if (drawn)
        vram_note_drawn(dx, dy, dx + w - 1, dy + h - 1);
    else
        vram_note_written(dx, dy, w, h);
    if (read_back)
        vram_note_readback(dx, dy, dx + w - 1, dy + h - 1);
    pc_hwc_vram_copy(sx, sy, dx, dy, w, h, mask_set, mask_check != 0);
    win_load(dx, dy, w, h, dx + w > 1024 || dy + h > 512);
}

/* Update the live texture or palette slot from an atlas region. Horizontal
 * coordinates and widths count packed 16-bit words. */
void pc_texture_copy(int sx, int sy, int dx, int dy, int w, int h)
{
    if (w <= 0 || h <= 0)
        return;
    sx &= 1023;
    sy &= 511;
    dx &= 1023;
    dy &= 511;
    w = ((w - 1) & 1023) + 1;
    h = ((h - 1) & 511) + 1;

    /* Count the copy at its original position in the transfer trace. */
    ++stream.draws;
    /* The drawing digest records the transfer's region and masks directly. */
    stream_record(5, (int[]) { sx, sy, dx, dy, w, h, mask_set, mask_check != 0 }, 8);
    copy_texture_region(sx, sy, dx, dy, w, h);
}

extern void pc_frame_published_blend(int) __attribute__((weak)); /* draw_items.c */
/* The draw mode (GP0 E1's bits: the page, the blend, dither and the display bits), from the decoder or an item. */
static void draw_mode_set(unsigned mode)
{
    drawn_blend = (int)(mode >> 5 & 3);
    tpage = (int)(mode & 0x7ff);
}
/* The draw items drawn from their fields (RPC draw_state item_draws; host counts), by class: state (pc_draw_state_*), rectangles, polygons,
 * lines and native lists' markers. No word is decoded for an item (B9 S5): the decoder (commands) is reached from DrawPrim's packets
 * (chain 0) and the ordering tables' (chain 1) alone. */
enum { DRAWN_STATE, DRAWN_RECT, DRAWN_POLY, DRAWN_LINE, DRAWN_NATIVE, DRAWN_CLASSES };
static unsigned long long item_draws[DRAWN_CLASSES] PC_HOST;
/* The draw modes the item being drawn sets around its primitive (item_begin): before it (a bracketed primitive's), after it (the
 * bracket's end, the mode an AFTER item leaves). Applied as values; the stream digest takes them with the primitive's words, as one packet. */
static const unsigned* item_lead PC_HOST;
static const unsigned* item_tail PC_HOST;
static int item_leads PC_HOST, item_tails PC_HOST;
/* The stream digest's part of a packet: its words, and an item's modes around them (as one packet). */
static void stream_packet(const uint32_t* p, unsigned n, int modes)
{
    if (pc_stream_on) {
        uint32_t with[256];
        const uint32_t* words = p;
        unsigned count = n;
        if (modes && n + (unsigned)(item_leads + item_tails) <= 256) {
            count = 0;
            for (int k = 0; k < item_leads; k++)
                with[count++] = 0xe1000000u | (item_lead[k] & 0xffffffu);
            memcpy(with + count, p, n * sizeof *p), count += n;
            for (int k = 0; k < item_tails; k++)
                with[count++] = 0xe1000000u | (item_tail[k] & 0xffffffu);
            words = with;
        }
        if (stream_direct())
            PC_HWC_SYNC(), pc_stream_apply_words(words, count);
        else
            pc_hwc_stream_words(words, count);
    }
}
static void rect_draw(int x, int y, unsigned wh, unsigned uv, unsigned rgb, unsigned code, const void* command);
static void commands(uint32_t* p, unsigned n)
{
    unsigned i = 0;
    stream_packet(p, n, 0);
    while (i < n) {
        unsigned code = p[i] >> 24;
        if (code == 0xe1) {
            draw_mode_set(p[i++]);
            continue;
        }
        if (code == 0xe2) {
            texture_window = pc_tex_window_from_e2(p[i]); /* (the host's box: tex_window.h) */
            ++i;
            continue;
        }
        if (code == 0xe6) {
            mask_set = p[i] & 1;
            mask_check = p[i] & 2;
            ++i;
            continue;
        }
        if ((code & 0xe0) == 0x80) {
            if (n - i < 4)
                pc_unimplemented("truncated VRAM copy");
            unsigned sx = p[i + 1] & 1023, sy = (p[i + 1] >> 16) & 511;
            unsigned dx = p[i + 2] & 1023, dy = (p[i + 2] >> 16) & 511;
            unsigned w = ((p[i + 3] - 1) & 1023) + 1;
            unsigned h = (((p[i + 3] >> 16) - 1) & 511) + 1;
            copy_texture_region(sx, sy, dx, dy, w, h);
            i += 4;
            continue;
        }
        /* GP0 0x00/0x01 and the undocumented 0x03-0x1E occupy one FIFO word
         * and draw nothing (PSX-SPX); 0x02 (fill) remains unsupported. */
        if (code == 0x00 || code == 0x01 || (code >= 0x03 && code <= 0x1e)) {
            ++i;
            continue;
        }
        /* GP0 0xE0, 0xE7-0xEF and the undefined 0xF0-0xFF also take one word
         * and draw nothing (as DuckStation decodes them). The memory-card
         * screen sends 0xFF when its fade colour overflows the command byte. */
        if (code == 0xe0 || (code >= 0xe7 && code <= 0xff)) {
            static int reported;
            if (code >= 0xf0 && !reported++)
                fprintf(stderr, "[gpu] undefined GP0 0x%02x ignored as on hardware\n", code);
            ++i;
            continue;
        }
        if (code >= 0x20 && code <= 0x7f && pc_frame_published_blend) /* (a drawing packet: what a published item's untextured shapes blend with) */
            pc_frame_published_blend(drawn_blend);
        if (code >= 0x20 && code <= 0x3f) {
            i += polygon_command(p + i, n - i);
            continue;
        }
        if (code >= 0x40 && code <= 0x5f) {
            i += line_command(p + i, n - i);
            continue;
        }
        /* The drawing area's corners and the draw offset, where they lie (the frame that holds them is named at their first use: area_now). */
        if (code == 0xe3) {
            const int* c = draw_area.clip;
            const int x = p[i] & 1023, y = (p[i] >> 10) & 511, r[4] = { x, y, c[0] + c[2] - x, c[1] + c[3] - y };
            int origin[2];
            area_origin(origin);
            draw_area_where(r, origin);
            ++i;
            continue;
        }
        if (code == 0xe4) {
            const int* c = draw_area.clip;
            const int r[4] = { c[0], c[1], (p[i] & 1023) + 1 - c[0], ((p[i] >> 10) & 511) + 1 - c[1] };
            int origin[2];
            area_origin(origin);
            draw_area_where(r, origin);
            ++i;
            continue;
        }
        if (code == 0xe5) {
            const int clip[4] = { draw_area.clip[0], draw_area.clip[1], draw_area.clip[2], draw_area.clip[3] };
            draw_area_where(clip, (const int[2]) { (int32_t)(p[i] << 21) >> 21, (int32_t)(p[i] << 10) >> 21 });
            ++i;
            continue;
        }
        /* Rectangles: GP0 0x60-0x7F. Bits 3-4 select variable size (from a
         * size word), 1x1, 8x8 or 16x16; bit 2 textured, bit 1 semi, bit 0 raw. */
        if ((code & 0xe0) == 0x60) {
            int tex = (code & 4) != 0, size = (code >> 3) & 3;
            unsigned words = 2 + tex + (size == 0);
            if (n - i < words)
                pc_unimplemented("truncated sprite packet");
            const pc_hwc_draw_area* area = area_now(); /* (the rectangle in the frame's units) */
            rect_draw((int16_t)p[i + 1] + area->offset[0], (int16_t)(p[i + 1] >> 16) + area->offset[1],
                size == 0 ? p[i + words - 1] : size == 1 ? 0x10001u : size == 2 ? 0x80008u : 0x100010u, tex ? p[i + 2] : 0, p[i] & 0xffffff, code,
                GUEST(p + i));
            i += words;
            continue;
        }
        fprintf(stderr, "GPU opcode 0x%02x (%u words remain)\n", code, n - i);
        pc_unimplemented("GPU command");
    }
}
/* A rectangle (a sprite or a tile) at x, y in the frame's units: `wh` its size word, `uv` its texels and palette (u | v << 8 | palette << 16;
 * 0 for a tile), `code` its GP0 command byte (bit 2 textured, bit 1 semi-transparent, bit 0 raw), `command` the key of what drew it (the
 * printers' strings and the status words are found by it: ui_text.c). Decoded from a packet (commands()) or given by a draw item
 * (pc_draw_item_rect). */
static void rect_draw(int x, int y, unsigned wh, unsigned uv, unsigned rgb, unsigned code, const void* command)
{
    const int tex = (code & 4) != 0;
    /* The GPU keeps 10 bits of the width and 9 of the height (PSX-SPX,
     * as DuckStation decodes them). The game relies on it: MENU0's LV
     * picker overwrites a "--" sprite's texpage word with 0x64602000
     * (84.c, levelledSpell), so the GPU reads a sprite from there whose
     * size word is the real one's UV/CLUT (0x37FE70C0: 192x510, at
     * y 0x6400, off screen). */
    unsigned w = wh & 0x3ff, h = (wh >> 16) & 0x1ff;
    if (w != (wh & 0xffff) || h != wh >> 16) {
        static int reported;
        if (!reported++)
            fprintf(stderr, "[gpu] sprite size 0x%08x masked to %ux%u as on hardware\n", wh, w, h);
    }
    if (tex && pc_button_roles_texels) /* the game's ○ / × follow the button roles */
        uv += (unsigned)pc_button_roles_texels(pc_vram_button_cells(), tpage, uv >> 16, (int)(uv & 255), (int)((uv >> 8) & 255),
            (int)(uv & 255) + (int)w - 1, (int)((uv >> 8) & 255) + (int)h - 1);
    if (tex && pc_hw_sample_texture) {
        pc_hwc_texture_sample(tpage, uv >> 16, texture_window, uv & 255, (uv >> 8) & 255,
            (int)(uv & 255) + (int)w - 1, (int)((uv >> 8) & 255) + (int)h - 1, area_now());
    }
    area_note_drawn(x, y, x + (int)w - 1, y + (int)h - 1);
    pc_hwc_set_2d(1); /* sprites and tiles are screen-space */
    int texels[4] = { (int)(uv & 255), (int)((uv >> 8) & 255), (int)(uv & 255) + (int)w - 1, (int)((uv >> 8) & 255) + (int)h - 1 };
    pc_hwc_set_bounds(x, y, x + (int)w, y + (int)h, code, tpage, tex ? texels : NULL, area_now(), pc_hwc_next_2d_order());
    pc_gpu_command = command;
    pc_hwc_rect(x, y, (int)w, (int)h, uv & 255, (uv >> 8) & 255, rgb, code,
        tpage, uv >> 16, texture_window, area_now(), mask_set, mask_check);
    pc_gpu_command = NULL;
}
/* Native draw lists (render.c) sit in the ordering table as marker packets:
 * GPU no-ops here, drawn by the hardware path at their place. */
extern int render_is_marker(const uint32_t*) __attribute__((weak));
extern void pc_hw_native_marker(uint32_t, int, int, const int*, pc_tex_window, int) __attribute__((weak));
extern int render_translucent_marker(const uint32_t*, uint32_t*, int*, int*) __attribute__((weak));
extern void pc_hw_native_translucent(uint32_t, int, int, int, int, const int*, pc_tex_window, int) __attribute__((weak));
extern int pc_hw_suppress __attribute__((weak)); /* gpu_hw.c: the packet is left out of the hardware picture */
extern int pc_frame_drawing_hidden __attribute__((weak)); /* draw_items.c */
extern const pc_item* pc_frame_drawing_item __attribute__((weak)); /* draw_items.c */
extern int pc_frame_drawing_immediate __attribute__((weak)); /* draw_items.c: the item drawn is a kept draw at once */
extern pc_view_placement pc_frame_drawing_placement __attribute__((weak));
extern int pc_frame_drawing_opacity __attribute__((weak));
extern pc_view_placement pc_frame_immediate_placement(void) __attribute__((weak));
extern float pc_frame_drawing_fade[5] __attribute__((weak));
extern int pc_frame_drawing_screen __attribute__((weak));
extern const float* pc_frame_drawing_span __attribute__((weak));
extern const float* pc_frame_drawing_wire __attribute__((weak));
extern int pc_frame_drawing_sphere __attribute__((weak));
extern int pc_frame_drawing_picture __attribute__((weak)); /* draw_items.c */
extern const float* pc_frame_drawing_sub __attribute__((weak));
/* Typed draw items (draw_items.c) placed in the ordering table by marker packets: drawn where the marker is. */
extern int pc_frame_marker(const uint32_t*, int*, int*) __attribute__((weak));
extern void pc_frame_draw_run(int, int) __attribute__((weak));
extern int pc_frame_run_pages(int, int, unsigned, int (*)(unsigned)) __attribute__((weak));
extern int pc_frame_run_has_native(int, int) __attribute__((weak));
extern void pc_frame_splice_table(const void*, const void*) __attribute__((weak));
extern int pc_frame_table_order(const void*) __attribute__((weak));
extern void pc_frame_table_run(int, const void**, const void**, const void**) __attribute__((weak));
extern void pc_frame_table_photo_patches(const void*) __attribute__((weak));
extern const int64_t* pc_frame_table_keys(int, int, int*, int64_t*) __attribute__((weak));
extern int pc_frame_table_check(const void*) __attribute__((weak));
/* gpu_hw.c: the ordering table about to be drawn holds native draws, and
 * starts in drawing area `clip` (x, y, w, h). */
extern void pc_hw_ot_native_area(const int*) __attribute__((weak));
/* The ordering table of a DrawOTag, adopted: every packet on its chain copied, once, at the start of the walk (T4 slice S1,
 * pc/docs/plans/2026-11-12-t4-survey.md). The walk then reads this frame, not the guest memory the game built it in: what
 * a packet is (its words), where it came from (`guest`, the key the address-keyed registries and readers still use until
 * they take attributes) and what the layers said about it are all settled here. */
typedef struct {
    uintptr_t guest;  /* the packet's address in guest memory (a key: the registries of gpu_hw.c, ui_text and the bubbles) */
    uint32_t off;     /* where its tag word is in `words` */
    uint8_t front;    /* its layer: 1 linked in front of the scene's slots (menus, HUD: 2D whatever its vertices), 0 in the scene */
    uint8_t g2d_known; /* photo mode: the entry is an ordering table slot of a frame (game2d_entry) */
    uint8_t g2d_hidden; /* photo mode: the game's 2D is hidden here (the last slot seen lies below the hidden ones) */
    pc_hw_attr attr;  /* the hardware path's ranges it lies in (gpu_hw.c pc_hw_resolve) */
} walk_entry;
static struct {
    walk_entry* entry;
    unsigned count, capacity;
    uint32_t* words;
    size_t used, word_capacity;
    int placement;
    int scene_from_head;
} frame PC_HOST = { 0 };
static int game2d_entry(const uint32_t* p, int* hidden);
/* A table drawn where an entry of another is (the text boxes' page of the table, after its slot in the frame's): draw_items.c orders its runs
 * there. */
void pc_frame_table_after(const void* at, const void* head, const void* last)
{
    (void)last;
    if (pc_frame_splice_table)
        pc_frame_splice_table(at, head);
}
static const uint32_t *ot_scene, *ot_top; /* (below: the table's scene base and top) */
/* The frame's entry for packet `p`: its words, where it came from, its layer and what the layers said about it. */
static void adopt_push(const uint32_t* p, int photo, int front, int* hidden, const uint32_t* ref)
{
    unsigned len = *p >> 24;
    if (frame.count == frame.capacity) {
        frame.capacity = frame.capacity ? frame.capacity * 2 : 4096;
        frame.entry = realloc(frame.entry, frame.capacity * sizeof *frame.entry);
    }
    if (frame.used + 1 + len > frame.word_capacity) {
        frame.word_capacity = (frame.used + 1 + len) * 2 + 65536;
        frame.words = realloc(frame.words, frame.word_capacity * sizeof *frame.words);
    }
    if (!frame.entry || !frame.words)
        pc_unimplemented("out of memory adopting an ordering table");
    walk_entry* e = &frame.entry[frame.count++];
    memset(e, 0, sizeof *e);
    e->guest = (uintptr_t)p;
    e->off = (uint32_t)frame.used;
    memcpy(frame.words + frame.used, p, (1 + (size_t)len) * sizeof *p);
    frame.used += 1 + len;
    e->front = (uint8_t)front;
    resolve_attr(p, &e->attr);
    if (photo) {
        e->g2d_known = (uint8_t)game2d_entry(p, hidden);
        e->g2d_hidden = (uint8_t)*hidden;
    }
    (void)ref;
}
/* The ordering table of a DrawOTag, taken in: the frame is the runs placed in it, in the order their slots give (draw_items.c
 * pc_frame_table_order), each run's marker packet copied once at the start of the draw (T4 slice S1, pc/docs/plans/2026-11-12-t4-survey.md): what a packet
 * is (its words), where it came from (`guest`, the key the address-keyed registries and readers still use until they take attributes) and
 * what the layers said about it are settled here. Nothing is linked: a table holds no packets (a link in one is the tripwire's). */
static void adopt(const void* head, int photo)
{
    int front = 0, hidden = 0, n;
    frame.count = 0, frame.used = 0;
    if (pc_frame_table_check)
        pc_frame_table_check(head);
    n = pc_frame_table_order ? pc_frame_table_order(head) : -1;
    if (n < 0)
        pc_unimplemented("an ordering table drawn that was not made");
    frame.placement = ot_scene && pc_frame_table_keys;
    if (frame.placement)
        frame.scene_from_head = (int)(ot_scene - (const uint32_t*)head);
    for (int k = 0; k < n; k++) {
        const void *packet, *entry, *at;
        pc_frame_table_run(k, &packet, &entry, &at);
        const uint32_t* ref = at ? at : entry; /* (the slot the run draws at: its layer and, in photo mode, the game 2D it belongs to) */
        if (ref && ot_scene && (const uint32_t*)ref <= ot_top && (const uint32_t*)ref >= ot_scene - 32)
            front = (const uint32_t*)ref < ot_scene;
        hidden = 0;
        if (photo && ref)
            game2d_entry(ref, &hidden);
        adopt_push(packet, photo, front, &hidden, ref);
    }
}
/* The entry after the one whose tag word is `tag` (a pointer into the frame's words): its tag, 1 for none, NULL when `tag` is
 * not in the frame. */
static int precise_slot_for(const uint32_t* p)
{
    if (drawing_key) /* (a draw item: found by its key, item_attr) */
        return walk_precise;
    if (walk_precise == -2)
        return pc_ui_precise_slot ? pc_ui_precise_slot(GUEST(p)) : -1;
    return drawing_tag && drawing_tag + 1 == p ? walk_precise : -1;
}
/* Whether the adopted table holds a native draw (a PC_ITEM_NATIVE item's marker). */
static int ot_has_native(void)
{
    for (unsigned i = 0; i < frame.count; i++) {
        const uint32_t* p = frame.words + frame.entry[i].off;
        int first, count;
        if (pc_frame_marker && pc_frame_marker(p, &first, &count) && pc_frame_run_has_native(first, count))
            return 1;
    }
    return 0;
}
static void draw_packet(void* data, int chain);
/* The ordering table's layers. The battle code (BATTLE 146C.c) clears an
 * ordering table of 0x822 entries and keeps its scene slots' base in the
 * scratchpad (vs_scratch_menu()->orderingTable, ot + 18; the screen transitions' ot + 16):
 * 3D (models, room, effects at projected points: the targeting sphere's
 * lines at ot + depth) links at or behind it, and the slots in front of it
 * hold screen furniture (menus, HUD: vs_battle_addTile and friends link at
 * unk4 - 12, unk8 = ot + 2). So a primitive in a front slot is 2D however
 * its vertices fall: the projection log (narrowed_2d) matches any pixel the
 * GTE projected to this frame, and with a model on screen (the menus'
 * Ashley) a menu's lines and bars landed on his vertices often enough that
 * pieces of them were taken for 3D and drawn uncompressed in widescreen
 * (bars came apart, slivers beside the screen). ot_scene: that base when
 * the ordering table being drawn has it (it lies below the table's last
 * entry, where DrawOTag starts, by at most ot_span entries), else NULL. */
static const uint32_t *ot_scene, *ot_top;
PC_SNAPSHOT_POINTERS(ot_scene, 1);
PC_SNAPSHOT_POINTERS(ot_top, 1);
enum { ot_span = 0x1000 };
static void ot_layers_begin(const void* top)
{
    uintptr_t scene = (uintptr_t)PC_OT_BASE;
    ot_top = top;
    ot_scene = scene <= (uintptr_t)top && (uintptr_t)top - scene < ot_span * 4u ? (const uint32_t*)scene : NULL;
    ot_front = 0;
}
extern int pc_photo_hide_game2d __attribute__((weak));
extern int pc_photo_game2d_slots __attribute__((weak));
void pc_draw_packet(void* data, int chain)
{
    KEPT_FLUSH();
    uint64_t cost = pc_cost_begin();
    if (chain == 1) {
        ot_layers_begin(data);
        adopt(data, &pc_photo_hide_game2d && pc_photo_hide_game2d && &pc_photo_game2d_slots);
    } else if (chain)
        ot_layers_begin(data);
    if (chain == 1 && pc_hw_ot_native_area && render_is_marker && ot_has_native()) {
        pc_hwc_ot_native_area(area_now());
    }
    if (chain == 1 && frame.placement && pc_frame_table_photo_patches)
        pc_frame_table_photo_patches(ot_scene);
    pc_hw_meter_walk(1);
    draw_packet(data, chain);
    if (chain == 1 && frame.placement)
        pc_hwc_photo_placement_end();
    pc_hw_meter_walk(0);
    if (chain)
        ot_scene = NULL, ot_front = 0;
    pc_cost_end(PC_COST_DRAW, cost);
}
/* An item that made only self-contained records (lines, triangles, state: hw_cmd.c `batchable`) stays pending: applied with the next hook's
 * sync, a full buffer or the walk's end, in batches (on the renderer thread one wait for many items instead of one per item, some 3000 a
 * picture on the classic map). Any other record (pc_hwc_reads_game: a rectangle's hook looks the item up in the game's text tables, ...) and
 * everything recorded is applied now, as after every item before. ROOD_ITEM_SYNC=1: after every item (as before); 0: never (wrong
 * pictures: for finding the readers); unset or anything else: only the items that need it. */
static void item_sync_after(void)
{
    static int item_sync = -1;
    if (item_sync < 0) {
        const char* v = getenv("ROOD_ITEM_SYNC");
        item_sync = v && (v[0] == '0' || v[0] == '1') && !v[1] ? v[0] - '0' : 2;
    }
    if (item_sync == 1 || (item_sync == 2 && pc_hwc_reads_game))
        PC_HWC_SYNC();
}
static void item_attr(const void* guest, pc_hw_attr* single);
/* The stream digest's part of a draw item (B9 S8): the item as its record, not the words it used to lower to. Its fields as drawn (as
 * traced_place placed it), what the draw makes of them (the placement its anchor resolves to under the settings, hidden from the hardware
 * picture, a picture set in a font, a sphere's line), in two records; the modes it draws with and leaves are state words before and after
 * it, as a packet's were. An item the words could not tell from another (an opacity, an anchor, a screen quad's flag) digests apart. */
static uint32_t float_bits(float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    return u;
}
static void stream_item(const pc_item* it, const unsigned* lead, int leads, const unsigned* tail, int tails)
{
    if (!pc_stream_on || !it)
        return;
    uint32_t modes[3];
    for (int k = 0; k < leads && k < 3; k++)
        modes[k] = 0xe1000000u | (lead[k] & 0xffffffu);
    if (leads)
        stream_packet(modes, (unsigned)(leads < 3 ? leads : 3), 0);
    int a[32], n = 0;
    a[n++] = it->kind | it->verts << 8 | it->has_sub << 16 | it->photo_layer << 24;
    a[n++] = it->flags | it->mode << 16;
    a[n++] = it->clut | it->call << 16;
    a[n++] = it->depth;
    for (int i = 0; i < 4; i++)
        a[n++] = (int)((uint16_t)it->x[i] | (uint32_t)(uint16_t)it->y[i] << 16);
    a[n++] = (int)((uint16_t)it->w | (uint32_t)(uint16_t)it->h << 16);
    a[n++] = (int)(it->u[0] | it->u[1] << 8 | it->u[2] << 16 | (uint32_t)it->u[3] << 24);
    a[n++] = (int)(it->v[0] | it->v[1] << 8 | it->v[2] << 16 | (uint32_t)it->v[3] << 24);
    for (int i = 0; i < 4; i++)
        a[n++] = it->rgb[i][0] | it->rgb[i][1] << 8 | it->rgb[i][2] << 16;
    a[n++] = (int)pc_tex_window_word(it->tw);
    a[n++] = (int)it->native_list, a[n++] = it->native_first, a[n++] = it->native_count;
    a[n++] = it->after | it->before << 16;
    a[n++] = it->opacity | it->fade_a[0] << 16 | it->fade_a[1] << 24;
    a[n++] = (int)float_bits(it->fade_y[0]), a[n++] = (int)float_bits(it->fade_y[1]);
    a[n++] = (int)(it->anchor[0] | it->anchor[1] << 8 | it->anchor[2] << 16 | (uint32_t)it->anchor[3] << 24);
    a[n++] = it->anchor[4] | it->anchor_span[0] << 16;
    a[n++] = it->anchor_span[1] | it->anchor_span[2] << 16;
    a[n++] = it->anchor_span[3] | it->anchor_span[4] << 16;
    for (int i = 0; i < 3; i++)
        a[n++] = (int)float_bits(it->sub[i]);
    stream_record(0x200, a, n);
    n = 0;
    for (int i = 0; i < 4; i++)
        a[n++] = (int)float_bits(it->wire[i]);
    for (int i = 0; i < 5; i++)
        a[n++] = (int)float_bits(it->span[i]);
    a[n++] = (int)it->text.codepoint, a[n++] = (int)it->text.string;
    a[n++] = (uint16_t)it->text.glyph | (int)(unsigned char)it->text.strip << 16 | it->text.set << 24;
    a[n++] = it->text.style | it->text.advance << 8 | it->text.align << 16;
    const pc_view_placement placed = &pc_frame_drawing_placement ? pc_frame_drawing_placement : (pc_view_placement){ PC_VIEW_UNPLACED, 0 };
    a[n++] = (int)placed.geometry | placed.exact << 16;
    a[n++] = (&pc_frame_drawing_hidden && pc_frame_drawing_hidden) | (&pc_frame_drawing_picture ? pc_frame_drawing_picture : 0) << 1;
    a[n++] = &pc_frame_drawing_sphere ? pc_frame_drawing_sphere : 0;
    stream_record(0x201, a, n);
    for (int k = 0; k < tails && k < 3; k++)
        modes[k] = 0xe1000000u | (tail[k] & 0xffffffu);
    if (tails)
        stream_packet(modes, (unsigned)(tails < 3 ? tails : 3), 0);
}
/* The walk's state around a primitive a draw item draws from its fields (pc_draw_item_rect, _poly, _line, _native): `key` is what the
 * registries know it by (draw_items.h pc_frame_item_key), its attributes the item's own, the modes it draws with and leaves applied
 * around it; the stream digest takes the item's record with those modes (stream_item). item_enter makes the renderer's attributes the
 * item's; item_primitive then hashes it and applies the modes it draws with (a native list's marker is drawn between the two). */
typedef struct {
    intptr_t outer_delta;
    int hidden_here, precise;
} item_drawing;
static item_drawing item_enter(const void* key)
{
    item_drawing was = { key_delta, 0, -1 };
    pc_hwc_reads_game = 0;
    pc_hw_meter_walk(1);
    key_delta = 0; /* (no packet: the item is known by `key`) */
    drawing_key = key;
    ++stream.draws;
    pc_hw_attr attr;
    item_attr(key, &attr);
    was.precise = attr.precise;
    pc_hwc_set_attr(&attr, area_now(), display.area[2]);
    was.hidden_here = pc_frame_drawing_hidden && &pc_hw_suppress && !pc_hw_suppress;
    if (was.hidden_here)
        pc_hw_suppress = 1;
    return was;
}
static void item_primitive(int precise, const unsigned* lead, int leads, const unsigned* tail, int tails, int drawing)
{
    pc_gpu_immediate = &pc_frame_drawing_immediate && pc_frame_drawing_immediate; /* (a kept draw at once) */
    walk_precise = precise; /* (found by the item's key: item_attr) */
    item_lead = lead, item_leads = leads, item_tail = tail, item_tails = tails;
    stream_item(&pc_frame_drawing_item ? pc_frame_drawing_item : NULL, lead, leads, tail, tails);
    for (int k = 0; k < leads; k++)
        draw_mode_set(lead[k]);
    if (drawing && pc_frame_published_blend) /* (what a published item's untextured shapes blend with: a marker draws none) */
        pc_frame_published_blend(drawn_blend);
}
static item_drawing item_begin(const void* key, const unsigned* lead, int leads, const unsigned* tail, int tails)
{
    item_drawing was = item_enter(key);
    item_primitive(was.precise, lead, leads, tail, tails, 1);
    return was;
}
static void item_end(item_drawing was)
{
    for (int k = 0; k < item_tails; k++)
        draw_mode_set(item_tail[k]);
    item_lead = item_tail = NULL, item_leads = item_tails = 0;
    if (was.hidden_here)
        pc_hw_suppress = 0;
    walk_precise = -2;
    drawing_tag = NULL;
    drawing_key = NULL;
    pc_gpu_immediate = 0;
    key_delta = was.outer_delta;
    item_sync_after();
    pc_hw_meter_walk(0);
}
/* A rectangle draw item (draw_items.c draw_one: a tile or a sprite) drawn from its fields, as the decoder drew its packet, with no word
 * decoded (B9 S3): x, y its top left in the drawing offset's units, `wh` its size (w | h << 16), `uv` its texels and palette, `rgb` its
 * colour, `code` the command byte its kind and flags make (tile 0x60, sprite 0x64, | 2 semi-transparent, | 1 raw), `lead` and `tail` the
 * modes it draws with and leaves (item_begin), `key` what the registries and the printers' strings know it by. */
void pc_draw_item_rect(const void* key, int x, int y, unsigned wh, unsigned uv, unsigned rgb, unsigned code, const unsigned* lead,
    int leads, const unsigned* tail, int tails)
{
    item_drawing was = item_begin(key, lead, leads, tail, tails);
    ++item_draws[DRAWN_RECT];
    const pc_hwc_draw_area* area = area_now();
    rect_draw(x + area->offset[0], y + area->offset[1], wh, uv, rgb, code, key);
    item_end(was);
}
/* A polygon draw item (draw_items.c draw_one: PC_ITEM_POLY, or a screen quad, PC_ITEM_SCREEN, drawn as the flat polygon it is; `it`
 * as placed there) drawn from its fields, as the decoder drew its packet (polygon_draw), with no word decoded (B9 S4). `key`, `lead` and
 * `tail` as pc_draw_item_rect's. */
void pc_draw_item_poly(const void* key, const pc_item* it, const unsigned* lead, int leads, const unsigned* tail, int tails)
{
    item_drawing was = item_begin(key, lead, leads, tail, tails);
    ++item_draws[DRAWN_POLY];
    polygon_draw(it, NULL);
    item_end(was);
}
/* A line draw item (PC_ITEM_LINE, `it` as placed) drawn from its fields, as the decoder drew its packet (line_draw), with no word decoded
 * (B9 S5). `key`, `lead` and `tail` as pc_draw_item_rect's. */
void pc_draw_item_line(const void* key, const pc_item* it, const unsigned* lead, int leads, const unsigned* tail, int tails)
{
    item_drawing was = item_begin(key, lead, leads, tail, tails);
    ++item_draws[DRAWN_LINE];
    line_draw(it);
    item_end(was);
}
/* A native list's draw item (PC_ITEM_NATIVE: render.c, a model, the room, an effects list; verts 1 a translucent run of its entries
 * first, count) handed to the renderer from its fields (B9 S5), not read back from a marker packet. `key`, `lead` and `tail` as
 * pc_draw_item_rect's. */
void pc_draw_item_native(const void* key, const pc_item* it, const unsigned* lead, int leads, const unsigned* tail, int tails)
{
    item_drawing was = item_enter(key);
    ++item_draws[DRAWN_NATIVE];
    const pc_hwc_draw_area* a = area_now();
    const unsigned list = it->native_list & 0xffffffu;
    if (!it->verts && pc_hw_native_marker) {
        int v[9] = { (int)list, a->frame, a->offset[0], a->offset[1], a->local[0], a->local[1], a->local[2], a->local[3],
            (int)pc_tex_window_word(texture_window) | (int)mask_set << 24 };
        stream_record(3, v, 9);
        pc_hwc_native_marker(list, a, texture_window, (int)mask_set);
    } else if (it->verts && pc_hw_native_translucent) {
        const int first = (int)((unsigned)it->native_first & 0xffffffu), count = (int)((unsigned)it->native_count & 0xffffffu);
        int v[10] = { (int)list, first, count, a->frame, a->offset[0], a->offset[1], a->local[0], a->local[1], a->local[2], a->local[3] };
        stream_record(4, v, 10);
        pc_hwc_native_translucent(list, first, count, a, texture_window, (int)mask_set);
    }
    item_primitive(was.precise, lead, leads, tail, tails, 0);
    item_end(was);
}
/* The draw state an item sets (draw_items.c draw_one: a state item, a draw mode, a texture window, the mode a bracketed primitive draws
 * with or leaves after it), applied as it is: no words are decoded for it (B9 S2). What it sets is the walk's running state, the statics
 * above (tpage, drawn_blend, texture_window, mask_set and mask_check, draw_area): saved state, so a state restored between two items draws
 * on with what the first left. The stream digest takes each as the state word it sets, as the walk's state words are taken (a state set to
 * what it already is is no change). */
static void stream_item_state(const uint32_t* w, unsigned n)
{
    ++item_draws[DRAWN_STATE];
    stream_packet(w, n, 0);
}
void pc_draw_state_mode(unsigned mode)
{
    draw_mode_set(mode);
    stream_item_state((const uint32_t[1]) { 0xe1000000u | (mode & 0xffffffu) }, 1);
}
void pc_draw_state_window(pc_tex_window window)
{
    texture_window = window;
    stream_item_state((const uint32_t[1]) { 0xe2000000u | pc_tex_window_e2(window) }, 1);
}
void pc_draw_state_mask(int set)
{
    mask_set = set ? 1u : 0u;
    mask_check = 0;
    stream_item_state((const uint32_t[1]) { 0xe6000000u | mask_set }, 1);
}
/* The drawing area's corners (left, top, right, bottom, inclusive, where they lie) and, with `offset`, the draw offset (else kept). */
void pc_draw_state_area(int left, int top, int right, int bottom, const int* offset)
{
    const uint32_t words[3] = { 0xe3000000u | ((uint32_t)top & 0x3ffu) << 10 | ((uint32_t)left & 0x3ffu),
        0xe4000000u | ((uint32_t)bottom & 0x3ffu) << 10 | ((uint32_t)right & 0x3ffu),
        offset ? 0xe5000000u | ((uint32_t)offset[1] & 0x7ffu) << 11 | ((uint32_t)offset[0] & 0x7ffu) : 0 };
    left &= 1023, right &= 1023, top &= 511, bottom &= 511;
    int origin[2];
    area_origin(origin);
    draw_area_where((const int[4]) { left, top, right + 1 - left, bottom + 1 - top }, origin);
    if (offset) {
        const int clip[4] = { draw_area.clip[0], draw_area.clip[1], draw_area.clip[2], draw_area.clip[3] };
        draw_area_where(clip, (const int[2]) { (int32_t)((uint32_t)offset[0] << 21) >> 21, (int32_t)((uint32_t)offset[1] << 21) >> 21 });
    }
    stream_item_state(words, offset ? 3 : 2);
}
/* A copy within VRAM (x, y, w, h to dx, dy, where they lie). */
void pc_draw_state_copy(int x, int y, int dx, int dy, int w, int h)
{
    const unsigned sx = (unsigned)x & 1023, sy = (unsigned)y & 511, tx = (unsigned)dx & 1023, ty = (unsigned)dy & 511;
    const unsigned cw = (((unsigned)w - 1) & 1023) + 1, ch = (((unsigned)h - 1) & 511) + 1;
    const uint32_t words[5] = { 0x01000000u, 0x80000000u, ((uint32_t)y & 0xffffu) << 16 | ((uint32_t)x & 0xffffu), ((uint32_t)dy & 0xffffu) << 16 | ((uint32_t)dx & 0xffffu),
        ((uint32_t)h & 0xffffu) << 16 | ((uint32_t)w & 0xffffu) };
    stream_item_state(words, 5); /* (with the no-op word SetDrawMove's packet began with) */
    copy_texture_region(sx, sy, tx, ty, cw, ch);
}
/* The draw state in `a` (the drawing area) and the walk's mode and mask bits (photo effects, RPC draw_state). */
static void draw_state_of(photo_effect_draw_state* state, const pc_hwc_draw_area* a)
{
    *state = (photo_effect_draw_state){ a->frame, { a->local[0], a->local[1], a->local[2], a->local[3] }, { a->offset[0], a->offset[1] },
        (unsigned)tpage, mask_set, mask_check, { 0, 0, 0 } };
}
/* RPC draw_state: the walk's running draw state and the items drawn from their fields by class ({reset}: the counts zeroed). */
int pc_draw_state_json(char* out, int size, int reset)
{
    const pc_hwc_draw_area* a = &draw_area; /* (as it is: an area not named yet is not named here) */
    photo_effect_draw_state st;
    draw_state_of(&st, a);
    const int n = snprintf(out, (size_t)size,
        "{\"mode\":%u,\"blend\":%d,\"window\":%u,\"mask_set\":%u,\"mask_check\":%u,\"area\":{\"frame\":%d,\"local\":[%d,%d,%d,%d],"
        "\"offset\":[%d,%d],\"clip\":[%d,%d,%d,%d]},\"item_draws\":{\"state\":%llu,\"rect\":%llu,\"poly\":%llu,\"line\":%llu,\"native\":%llu}",
        st.mode, drawn_blend, pc_tex_window_word(texture_window), st.mask_set, st.mask_check, a->frame, a->local[0], a->local[1], a->local[2],
        a->local[3], a->offset[0], a->offset[1], a->clip[0], a->clip[1], a->clip[2], a->clip[3], item_draws[DRAWN_STATE], item_draws[DRAWN_RECT],
        item_draws[DRAWN_POLY], item_draws[DRAWN_LINE], item_draws[DRAWN_NATIVE]);
    if (reset)
        memset(item_draws, 0, sizeof item_draws);
    return n;
}
/* The photo mode's hidden game 2D (photo.cpp, rood.ui.hide{game2d}): in the field's ordering tables
 * (vs_render_legacyOrderingTables, 0x822 entries each, drawn from the far end), the packets linked at entries below
 * pc_photo_game2d_slots (the HUD, text and window layer: vs_scratch_menu()->orderingTable is entry 18, the game's 2D
 * slots lie within 16 entries of it) are not drawn; native lists' markers and mode packets still are. */
extern int pc_photo_hide_game2d __attribute__((weak));
extern int pc_photo_game2d_slots __attribute__((weak));
extern void* vs_render_legacyOrderingTables[2] __attribute__((weak)); /* (absent in the GPU probe) */
static int game2d_entry(const uint32_t* p, int* hidden)
{
    if (!(uintptr_t)vs_render_legacyOrderingTables)
        return 0;
    for (int b = 0; b < 2; b++) {
        const uint32_t* ot = vs_render_legacyOrderingTables[b];
        if (ot && p >= ot && p < ot + 0x822) {
            *hidden = p - ot < pc_photo_game2d_slots;
            return 1;
        }
    }
    return 0;
}
/* The game's 2D anchored in the world (the bubbles over actors, ui_emotes.c; the status words and numbers
 * over heads, ui_labels.h): the battle page's images (VRAM (448, 256)), linked at the actors' depths, out
 * of reach of pc_photo_game2d_slots. A packet of primitives that draws from that page (its polygons' tpage,
 * a sprite's: the packet's or the draw mode's) is one of them; 1 when it is. */
static int battle_page(unsigned tp) { return (tp & 15) == 448 / 64 && (tp >> 4 & 1) == 1; }
static int world2d_packet(const uint32_t* p)
{
    unsigned n = p[0] >> 24, i = 1, tp = (unsigned)tpage;
    int found = 0;
    while (i <= n) {
        unsigned code = p[i] >> 24, words;
        if (code == 0xe1) {
            tp = p[i] & 0x7ff;
            i++;
            continue;
        }
        if ((code >= 0xe2 && code <= 0xe6) || code == 0)
            words = 1;
        else if ((code & 0xe0) == 0x20) { /* polygons */
            unsigned v = code & 8 ? 4 : 3, tex = code >> 2 & 1, shade = code >> 4 & 1;
            words = 1 + v * (1 + tex) + (shade ? v - 1 : 0);
            if (tex && i + 4 + shade <= n && battle_page(p[i + 4 + shade] >> 16))
                found = 1;
        } else if ((code & 0xe0) == 0x60) { /* sprites and rectangles */
            unsigned tex = code >> 2 & 1;
            words = 2 + tex + ((code & 0x18) == 0);
            if (tex && battle_page(tp))
                found = 1;
        } else
            return 0; /* lines, copies, anything else: drawn */
        i += words;
    }
    return found;
}
static int mode_packet(const uint32_t* p)
{
    unsigned n = p[0] >> 24;
    for (unsigned i = 1; i <= n; i++)
        if (!((p[i] >> 24) >= 0xE1 && (p[i] >> 24) <= 0xE6))
            return 0;
    return 1;
}
/* A draw item's attributes: the ranges its key (draw_items.h pc_frame_item_key) lies in (an effect's items), the sub-pixel corners recorded
 * for it, and what the item carries itself (its anchor, opacity, screen flag, fade, span, wire, sphere, picture and sub-pixel offset:
 * draw_items.c). */
static void item_attr(const void* key, pc_hw_attr* single)
{
    attr_none(single);
    if (pc_hw_resolve)
        pc_hw_resolve(key, single);
    if (pc_ui_precise_slot)
        single->precise = (short)pc_ui_precise_slot(key); /* (a printer records a glyph's corners by its item's key) */
    if (!&pc_frame_drawing_placement)
        return;
    if (pc_frame_drawing_placement.geometry != PC_VIEW_UNPLACED)
        single->placement = pc_frame_drawing_placement;
    if (pc_frame_drawing_opacity >= 0)
        single->opacity = (short)pc_frame_drawing_opacity;
    if (&pc_frame_drawing_screen && pc_frame_drawing_screen)
        single->screen = 1;
    if (&pc_frame_drawing_fade && pc_frame_drawing_fade[4])
        single->has_fade = 1, single->fade_y[0] = pc_frame_drawing_fade[0], single->fade_y[1] = pc_frame_drawing_fade[1],
            single->fade_a[0] = (unsigned char)pc_frame_drawing_fade[2], single->fade_a[1] = (unsigned char)pc_frame_drawing_fade[3];
    if (&pc_frame_drawing_span && pc_frame_drawing_span)
        single->has_span = 1, memcpy(single->span_shape, pc_frame_drawing_span, sizeof single->span_shape);
    if (&pc_frame_drawing_wire && pc_frame_drawing_wire)
        single->has_wire = 1, memcpy(single->wire, pc_frame_drawing_wire, sizeof single->wire);
    if (&pc_frame_drawing_sphere && pc_frame_drawing_sphere)
        single->sphere = pc_frame_drawing_sphere;
    if (&pc_frame_drawing_picture && pc_frame_drawing_picture)
        single->picture = (short)pc_frame_drawing_picture;
    if (&pc_frame_drawing_sub && pc_frame_drawing_sub)
        single->has_sub = 1, memcpy(single->sub, pc_frame_drawing_sub, sizeof single->sub);
}
/* chain: 1 an ordering table, walked by its links; 0 a single packet DrawPrim hands over. (A draw item is drawn from its fields: item_begin.) */
static void draw_packet(void* data, int chain)
{
    int hide2d = chain == 1 && &pc_photo_hide_game2d && pc_photo_hide_game2d && &pc_photo_game2d_slots, hidden = 0;
    unsigned count_entries = chain == 1 ? frame.count : 1;
    intptr_t outer_delta = key_delta;
    for (unsigned at = 0; at < count_entries; at++) {
        const walk_entry* en = chain == 1 ? &frame.entry[at] : NULL;
        uint32_t* p = en ? frame.words + en->off : data;
        const uint32_t* guest = en ? (const uint32_t*)en->guest : p;
        uint32_t tag = *p;
        key_delta = (intptr_t)((uintptr_t)guest - (uintptr_t)p);
        if (en)
            ot_front = en->front;
        ++stream.draws;
        uint32_t t_list;
        int t_first, t_count;
        int run_first, run_count;
        int world2d_run = hide2d && pc_frame_marker && pc_frame_marker(p, &run_first, &run_count)
            && pc_frame_run_pages(run_first, run_count, (unsigned)tpage, battle_page);
        hidden = en ? en->g2d_hidden : 0;
        int native_run = pc_frame_marker && pc_frame_marker(p, &run_first, &run_count) && pc_frame_run_has_native(run_first, run_count);
        if (hide2d && !en->g2d_known && (world2d_run || ((hidden || world2d_packet(p))
            && !(render_is_marker && render_is_marker(p))
            && !(render_translucent_marker && render_translucent_marker(p, &t_list, &t_first, &t_count))
            && !native_run
            && !mode_packet(p)))) {
            continue;
        }
        if (en && frame.placement) {
            int count;
            int64_t origin;
            const int64_t* keys = pc_frame_table_keys((int)at, frame.scene_from_head, &count, &origin);
            pc_hwc_photo_placement(keys, count, origin);
        }
        pc_hw_attr single;
        const pc_hw_attr* attr = en ? &en->attr : &single;
        if (!en)
            resolve_attr(guest, &single);
        if (!en && chain == 0 && pc_frame_immediate_placement) {
            pc_view_placement placement = pc_frame_immediate_placement();
            if (placement.geometry != PC_VIEW_UNPLACED)
                single.placement = placement;
        }
        /* An item marker is not a GPU packet: what it places is hashed as the items are drawn (stream_item), so a run's index
         * (which moves when a producer becomes items) and its packet's own notes are not part of the digest. */
        int marker_first, marker_count;
        int item_marker = pc_frame_marker && pc_frame_marker(p, &marker_first, &marker_count);
        int stream_was = pc_stream_on;
        if (item_marker)
            stream_set_on(0);
        pc_hwc_set_attr(attr, area_now(), display.area[2]);
        /* a draw item (or an immediate one) the hardware picture leaves out (a rain drop room geometry hides): for this packet alone (an immediate one
         * has no table to begin after it, which is where the flag is cleared: the logos', left set, hid the title's picture that followed) */
        const int hidden_here = chain == 0 && pc_frame_drawing_hidden && &pc_hw_suppress && !pc_hw_suppress;
        if (hidden_here)
            pc_hw_suppress = 1;
        if (render_is_marker && pc_hw_native_marker && render_is_marker(p)) {
            { const pc_hwc_draw_area* a = area_now();
              int v[9] = { (int)p[2], a->frame, a->offset[0], a->offset[1], a->local[0], a->local[1], a->local[2], a->local[3],
                  (int)pc_tex_window_word(texture_window) | (int)mask_set << 24 };
              stream_record(3, v, 9); }
            pc_hwc_native_marker(p[2], area_now(), texture_window, (int)mask_set);
        }
        {
            int run, run_count;
            if (pc_frame_marker && pc_frame_marker(p, &run, &run_count)) {
                intptr_t mine = key_delta;
                stream_set_on(stream_was);
                pc_frame_draw_run(run, run_count);
                stream_set_on(0);
                key_delta = mine;
            }
        }
        uint32_t list;
        int first, count;
        if (render_translucent_marker && pc_hw_native_translucent && render_translucent_marker(p, &list, &first, &count)) {
            { const pc_hwc_draw_area* a = area_now();
              int v[10] = { (int)list, first, count, a->frame, a->offset[0], a->offset[1], a->local[0], a->local[1], a->local[2], a->local[3] };
              stream_record(4, v, 10); }
            pc_hwc_native_translucent(list, first, count, area_now(), texture_window, (int)mask_set);
        }
        pc_gpu_immediate = !chain;
        drawing_tag = chain ? p : NULL; /* (the frame's copy: what follows it is the frame's next entry) */
        walk_precise = en ? attr->precise : -2;
        commands(p + 1, tag >> 24);
        if (hidden_here)
            pc_hw_suppress = 0;
        stream_set_on(stream_was);
        walk_precise = -2;
        drawing_tag = NULL;
        pc_gpu_immediate = 0;
        if (!chain) /* (an adopted table ends with its entries: a marker taken in by its slot has no link to follow) */
            break;
    }
    key_delta = outer_delta;
}

extern int pc_title_input_ready; /* (below) */
void pc_title_menu_ready(void)
{
    pc_title_input_ready = 1;
    pc_present_now();
    pc_log("TITLE MENU READY: original game entered title input loop");
    if (intro_skipped_by_setting) {
        /* Later titles (after the idle demo, the ending) play as the original. */
        if (intro_skipped_by_setting == 2)
            pc_skip_movies = 0;
        intro_skipped_by_setting = pc_skip_logos = 0;
    }
    if (stop_at_title) {
        pc_log("title checkpoint reached (stop at title): exit(0)");
        exit(0);
    }
}


extern void pc_rpc_poll(void);
void pc_movie_tick(void);
extern void pc_fog_vsync(void) __attribute__((weak)); /* atmosphere.cpp: the interactive fog steps */
static unsigned vsyncs;
unsigned pc_vsync_count(void) { return pc_rt_on_thread() ? pc_rt_frame_vsync() : vsyncs; }
unsigned pc_battle_frame_count(void) { return battle_frames; }
/* Developer RPC screenshot: the displayed frame as a binary PPM. */
int pc_capture_display(const char* path, int* width, int* height)
{
    /* Capture into the caller's reply so taking a screenshot preserves the game and texture state. */
    pc_rq_readback capture = { 0 };
    if (pc_hwc_capture_view) {
        int shown[4];
        shown_rect(shown);
        pc_hwc_capture_view(&capture, shown[0], shown[1], shown[2], shown[3]);
        display_view = &capture;
    }
    FILE* f = fopen(path, "wb");
    if (!f) {
        display_view = NULL;
        pc_rq_readback_free(&capture);
        return -1;
    }
    int shown[4];
    shown_rect(shown);
    fprintf(f, "P6\n%d %d\n255\n", shown[2], shown[3]);
    for (int y = 0; y < shown[3]; y++) {
        unsigned char row[1024 * 3];
        for (int x = 0; x < shown[2] && x < 1024; x++)
            display_pixel(x, y, row + x * 3);
        fwrite(row, 3, shown[2] < 1024 ? shown[2] : 1024, f);
    }
    *width = shown[2];
    *height = shown[3];
    display_view = NULL;
    pc_rq_readback_free(&capture);
    return fclose(f) ? -1 : 0;
}
/* Present the current frame again (paused developer view). */
void pc_window_redraw(void) { pc_window_frame(&display); }
/* A load past load_screen_delay (main.c _loadHeld), at one of its waits: the window's events and its image, at most one a field's time, as
 * the RPC's held loop redraws a paused game. No field passes and nothing of the game's changes: when this is called is the host's timing.
 * `picture`: the loading screen's record over the blanked display. */
extern int pc_display_masked __attribute__((weak)); /* boot_sdk.c (the studio links without it, and loads nothing) */
extern void pc_window_tick(void); /* boot_window.c */
void pc_loading_screen_vsync(void); /* draw_items.c */
static double held_at __attribute__((section(".data.rood_host")));
void pc_load_held_present(int picture)
{
    extern int pc_present_burst __attribute__((weak));
    const double now = pc_host_seconds();
    if (now - held_at < pc_clock_seconds(1))
        return;
    held_at = now;
    pc_window_tick();
    if (!picture && &pc_present_burst && pc_present_burst > 0)
        return; /* (an armed present_dump burst takes the fields' images only) */
    const int masked = pc_display_masked;
    if (picture) {
        pc_loading_screen_vsync();
        pc_display_masked = 0;
    }
    pc_hwc_vsync_boundary();
    pc_hwc_post();
    pc_window_redraw();
    pc_display_masked = masked;
}
/* Battle charging skip (charge_skip.c): this vsync judged (before its pacing),
 * and whether it is presented. */
extern void pc_charge_skip_vsync(void) __attribute__((weak));
extern int pc_charge_skip_hidden(void) __attribute__((weak));
extern void pc_state_diff_vsync(void) __attribute__((weak));
static uint64_t field_cost __attribute__((section(".data.rood_host")));

/* Exercise the game-stack ABI immediately before yielding the second field. */
void pc_game_field_stack_check(void)
{
    if (vsyncs == 1 && getenv("ROOD_STACK_SELFTEST"))
        stack_selftest("the host tick");
}

/* Account for the completed game field before servicing developer requests. */
void pc_field_begin(void)
{
    ++vsyncs;
    stream_close(vsyncs);
    stream_vsync();
    pc_hw_meter_vsync();
    pc_hwc_frame_room();
    pc_cost_vsync();
    if (pc_state_diff_vsync)
        pc_state_diff_vsync(); /* compare the completed frame before RPC changes */
}

void pc_field_rpc(void)
{
    pc_rpc_poll();
}

void pc_field_reload(void)
{
    if (pc_engine_vsync)
        pc_engine_vsync();
}

void pc_field_prepare(void)
{
    field_cost = pc_cost_begin();
}

void pc_field_charge_skip(void)
{
    if (pc_charge_skip_vsync)
        pc_charge_skip_vsync();
}

void pc_field_plugins(void)
{
    if (pc_lua_tick)
        pc_lua_tick(); /* plugins' tick handlers and game-time timers, after the RPC's changes */
}

void pc_field_fog(void)
{
    if (pc_fog_vsync)
        pc_fog_vsync(); /* once per game vsync, after the RPC's changes, before the frame */
}

void pc_field_media(void)
{
    pc_movie_tick();
    pc_audio_frame();
}

extern void render_frame_sync(void) __attribute__((weak)); /* render.c */
extern void pc_frame_boundary(void) __attribute__((weak)); /* draw_items.c: a game frame ends (the draws at once's clock) */
void pc_field_present(void)
{
    if (pc_frame_boundary)
        pc_frame_boundary(); /* (the renderer takes the game frame's picture) */
    if (render_frame_sync)
        render_frame_sync(); /* the frames the renderer finished: the native meshes they no longer name go, here on the game thread */
    if (!(pc_charge_skip_hidden && pc_charge_skip_hidden())) {
        pc_present_post(&(pc_present_request) { .display = display });
    } else if (&pc_hw_active && pc_hw_active) {
        /* Keep the last picture and close the field as at a present. */
        pc_hwc_skip_present();
    }
    pc_cost_game_resumes(field_cost);
}

/* Studio previews and the direct tick on platforms without a saved context. */
void pc_tick(void)
{
    pc_game_field_stack_check();
    pc_field_begin();
    pc_field_rpc();
    pc_field_reload();
    pc_field_prepare();
    pc_field_fog();
    pc_field_plugins();
    pc_field_charge_skip();
    pc_window_pace_field();
    pc_window_poll_events(); /* after the wait, as snapshot.c's field loop */
    pc_field_media();
    pc_field_present();
}

/* What the game is in, for host features that only belong in play (post.h:
 * depth of field): 1 the title (from boot, and again on every return to it,
 * main.c _enterPhase), 2 an attract demo (the title's idle
 * cutscenes, modes 3 and 4), 0 a game started from the title. */
int pc_game_phase = 1;
/* The title menu takes input (from pc_title_menu_ready until a mode starts): the cutscene player's
 * New Game recipe presses Start then (cutscene.cpp). */
int pc_title_input_ready;
void pc_title_start(int state)
{
    pc_title_input_ready = 0;
    fprintf(stderr, "[title] starting mode %d (0=new game, 3/4=idle cutscene)\n", state);
    pc_game_phase = state == 3 || state == 4 ? 2 : 0;
}
int pc_title_cursor; /* the title menu's item under the cursor (0 New Game, 1 Continue, ...) */
void pc_title_selection(int item)
{
    pc_title_cursor = item;
    fprintf(stderr, "[title] selected menu item %d\n", item);
}

/* The field's work counter: how much of its field the game has used, in work ticks. The game reads it as a per-field budget (the AI's
 * actor loop stops at vs_battle_aiFrameTickBudget, the credits' decoder at its budget, the content queue's peak) and seeds the AI's
 * random step with it. Each read costs a fixed step from the field's start, never the host's clock, so how much the game does in a field
 * depends on what it did, not on how fast the machine is. The values are game logic (the AI's choices and its random steps hang on
 * them): the step and the field's budget below are the game's own. */
#define WORK_TICKS_PER_READ 8
#define FIELD_WORK_TICKS 262 /* a field's whole budget: a read past it gives the budget */
/* The cutscene player's take (cutscene.cpp) logs what this returned per vsync and, replaying a part of
 * the take, returns the logged values instead (a frame that reads more than it did is counted as a divergence). */
extern int pc_take_work_ticks(int value) __attribute__((weak));
static unsigned work_ticks, work_ticks_field;
/* A wait for a vertical blank that a load does not sleep (main.c _loadSkipsVSync): the next read starts a new field's count, as the vblank
 * it stands for would have. Without it the first frame of a room reads the count the load's own reads left in the same field, and an
 * enemy's first AI step differs from the one after the original's waits. */
void pc_work_ticks_new_field(void)
{
    work_ticks = 0, work_ticks_field = vsyncs;
    if (pc_frame_boundary)
        pc_frame_boundary(); /* (a game frame ends at the wait, unslept) */
}
static int work_ticks_now(void)
{
    if (work_ticks_field != vsyncs) {
        work_ticks_field = vsyncs;
        work_ticks = 0;
    }
    work_ticks += WORK_TICKS_PER_READ;
    return work_ticks <= FIELD_WORK_TICKS ? (int)work_ticks : FIELD_WORK_TICKS;
}
int vs_core_elapsedFrameCounterTicks(void)
{
    int value = work_ticks_now();
    return pc_take_work_ticks ? pc_take_work_ticks(value) : value;
}

/* The game's code pinned for save states (64 bits: pc/tools/snapshot_layout.py). */
extern char __start_rood_game_text[] __attribute__((weak)), __stop_rood_game_text[] __attribute__((weak));
/* The executable's own code (its image), whatever its size: not a PS1 address. */
static int native_code(uintptr_t address)
{
#ifdef _WIN32
    return address >= (uintptr_t)__ImageBase && address < (uintptr_t)__ImageBase + image_size();
#else
    extern char __executable_start[], etext[];
    return address >= (uintptr_t)__executable_start && address < (uintptr_t)etext;
#endif
}
void pc_require_native_callback(const void* callback, const char* context, unsigned opcode)
{
    /* (the whole address: the image is position-independent and loads anywhere, so its low 32 bits name no place) */
    const uintptr_t address = (uintptr_t)callback;
    int pinned = __start_rood_game_text && address >= (uintptr_t)__start_rood_game_text
              && address < (uintptr_t)__stop_rood_game_text;
    if (!pinned && !native_code(address)) {
        fprintf(stderr, "[callback] %s: opcode 0x%02x, target %p\n", context, opcode, callback);
        pc_unimplemented(context);
    }
}

/* EFFPURGE's _configurePlg calls this for every 0 entry. The original table
 * has NULL entries on purpose (the PS1 stores NULL for that slot): only an
 * effect with an entry that has no native function stops here. */
extern unsigned char pc_plg_effect_unresolved[] __attribute__((weak));
extern unsigned pc_plg_effect_count __attribute__((weak));
void pc_effect_plugin_unimplemented(unsigned effect)
{
    if (&pc_plg_effect_count && effect < pc_plg_effect_count && !pc_plg_effect_unresolved[effect])
        return;
    fprintf(stderr, "[effect] native PLG renderer required for effect %u\n", effect);
    pc_unimplemented("effect-specific PLG callback relocation");
}

/* Observe the original opening card (GIM 26) at full brightness. No script,
 * visibility, camera or timing state is changed to reach this checkpoint. */
void pc_opening_image_ready(int image)
{
    if (image == 26)
        opening_ready = 1;
}
/* ui/ashley_bridge.c (battle builds): whether the ordering table just drawn
 * holds the modern menu's Ashley model; gpu_hw.c tags the frame with it. */
extern int pc_ui_ashley_ot_model(void) __attribute__((weak));
extern void pc_hwc_frame_menu_model(int on) __attribute__((weak));
void pc_battle_frame_complete(void)
{
    if (pc_ui_ashley_ot_model && pc_hwc_frame_menu_model)
        pc_hwc_frame_menu_model(pc_ui_ashley_ot_model());
    ++battle_frames;
    if (battle_frames % 300 == 0)
        fprintf(
            stderr, "[boot] original battle loop completed %u frames\n", battle_frames);
    if (stop_at_battle_frame && battle_frames >= stop_at_battle_frame) {
        display_set(draw_area.frame, draw_area.local); /* (presented: the frame just drawn) */
        shot_drawn = 1; /* (the picture: the frame just drawn) */
        present_checkpoint();
    if (pc_replace_file(pc_out_path("loading.ppm"), pc_out_path("battle-checkpoint.ppm"))) {
            perror("battle checkpoint");
            exit(1);
        }
        fprintf(stderr,
            "[boot] BATTLE FRAME CHECKPOINT: %u original frames rendered; not a gameplay completion claim\n",
            battle_frames);
        exit(0);
    }
    if (!stop_at_opening || !opening_ready)
        return;
    /* Allow the original caption fade to complete over normal battle frames. */
    if (++opening_frames < 60)
        return;
    display_set(draw_area.frame, draw_area.local); /* (presented: the frame just drawn) */
    shot_drawn = 1;
    present_checkpoint();
    if (pc_replace_file(pc_out_path("loading.ppm"), pc_out_path("opening-checkpoint.ppm"))) {
        perror("opening checkpoint");
        exit(1);
    }
    pc_log(
        "OPENING SCRIPT CHECKPOINT: original VKP Headquarters card rendered; not gameplay");
    exit(0);
}

void pc_photo_effect_draw_state(photo_effect_draw_state* state)
{
    draw_state_of(state, area_now());
    pc_frames_state_now(&state->frames);
}
