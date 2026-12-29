#ifndef ROOD_IMAGES_H
#define ROOD_IMAGES_H

/* Images by name (T5 slice 6, pc/docs/plans/2026-12-22-t5-texture-space.md; boot_sdk.c, with the host's homes: image_homes.h). An image
 * is asked for by its public name ("subsystem.what") and size, and gives a handle (0: none); its words are written by handle at places in
 * the image, and a draw names it by its handle, its texels being the image's own (u, v). pc_image_page_word: a texture's page word for a
 * draw, with the blend mode; pc_image_palette_word: the palette word of the CLUT that starts at (x, y) in an image (a palette's colour x,
 * row 0, or a texture's own rows that hold CLUTs); pc_image_page_word_at: the page word of the page that holds the image's word (x, y), and
 * that texel's u, v in it (an image that is not a page's whole). (The words go when the draws carry handles: T8.) pc_image_read: the
 * image's words back (what lies at its place: a screen keeps what it borrows and puts it back). pc_image_create of a shared image
 * (image_homes.h pc_image_shared) places it at its home; an image drawn by handle still there moves to free pages first (boot_sdk.c
 * pc_image_move_tenants). */
#include "upload_mode.h"

typedef int pc_image;
extern pc_image pc_image_create(const char* name, int w, int h);
extern pc_image pc_image_named(const char* name);
extern void pc_image_write(pc_image image, int x, int y, int w, int h, const void* words);
extern unsigned short pc_image_page_word(pc_image image, int blend);
extern unsigned short pc_image_palette_word(pc_image image, int x, int y);
extern unsigned short pc_image_page_word_at(pc_image image, int x, int y, int blend, int* u, int* v);
/* pc_image_page_word_at with the texels read at `depth` (0 4-bit, 1 8-bit), not the image's own: a GIM picture's words hold layers of either size. */
extern unsigned short pc_image_page_word_as(pc_image image, int x, int y, int depth, int blend, int* u, int* v);
extern void pc_image_read(pc_image image, int x, int y, int w, int h, void* words);
/* Every image there is, by i (the pinned homes, then the placed images): its name and its place; 0 past the last. The one walk names are
 * looked up by: pc_image_named, the host's state digest by name (boot_runtime.c), the Lua HUD's image places. */
extern int pc_image_home_at(int i, const char** name, int* x, int* y, int* w, int* h);

/* Images the host places (T5 slice 6 S4, pc/docs/plans/2026-12-25-t5-image-allocator.md): a loader that chooses a place at run time asks for
 * an image by name, size, kind and texel size (a texture's: 0 4-bit, 1 8-bit, 2 16-bit; others 0), and until the draws carry handles (T8)
 * says where it goes, the place it reserved (hint_x, hint_y: the place the game used, so the picture stays). pc_image_free gives the image
 * up: its handle names no image after (the next image in its slot has another generation). A place a pinned home or another placed image
 * holds, a name an image has already, a stale handle: an image fault (fatal in a test run). An image of the name that is retiring (below), of
 * the same size, kind and texel size, is kept where it is instead. pc_image_alloc_near: the same, but where the hint is held only by
 * retiring images (the game's pages were given up, its last draws of them not yet run), the first of `places` (n x, y pairs: the places
 * the loader knows are free) that is free. */
extern pc_image pc_image_alloc(const char* name, int w, int h, pc_image_kind kind, int depth, int hint_x, int hint_y);
extern pc_image pc_image_alloc_near(const char* name, int w, int h, pc_image_kind kind, int depth, int hint_x, int hint_y, const short* places, int n);
extern void pc_image_free(pc_image image);
/* pc_image_alloc_at: the same, exactly at (x, y), for a loader whose draws name the place by its word (an effect's page: game/battle/
 * effect_images.zig): an image of the name retiring there, of the same size, kind and texel size, is kept; one retiring elsewhere is freed;
 * images of other names retiring where it goes are written over (the original's load wrote over pages it had given up). A place a live
 * image holds, or a live image of the name: a fault, as above. pc_image_fault: an image fault, named (fatal in a test run). */
extern pc_image pc_image_alloc_at(const char* name, int w, int h, pc_image_kind kind, int depth, int x, int y);
extern void pc_image_fault(const char* what, const char* name);
/* pc_image_model_at: the model's or weapon's texture image (not retiring) whose place starts at (x, y), 0 for none: a texture slot's image
 * found by the place its slot names (game/battle/model_images.zig); given_up: instead one that is parked (its place claimed with no lent
 * page free: its texels kept by the host until the place is clear, its entry of no width). Freeing a parked image drops its texels.
 * pc_image_held: the placed image of that name, 0 for none (no fault: a name a
 * loader may not hold). */
extern pc_image pc_image_model_at(int x, int y, int given_up);
/* pc_image_claim_from_models: the models' and weapons' textures in the rectangle moved off it, as under a shared image's claim (a GIM
 * picture's pages, before it is placed there). The claim holds the rectangle (nothing parked goes back into it, nothing moves into it)
 * until an image of the claimer's name is asked for (pc_image_alloc_at, pc_image_place_near and what calls them) or pc_image_unclaim gives
 * it up; pc_image_free_placed ends every claim. */
extern void pc_image_claim_from_models(const char* name, int x, int y, int w, int h);
extern void pc_image_unclaim(const char* name);
/* pc_image_parked_move: a texture move (the copy of rect, x y w h in the space, to (x, y)) made now into a parked image's kept texels, its
 * source its own kept texels when it lies in the image's place; 1 when `image` is parked (pc_image_model_at given_up). */
extern int pc_image_parked_move(pc_image image, const short* rect, int x, int y);
/* pc_image_kept_move: the same move into a placed image when its source lies in a parked image's place (an ETM under an effect's claim):
 * from the kept texels; 0 when no parked image holds the source. */
extern int pc_image_kept_move(pc_image image, const short* rect, int x, int y);
extern pc_image pc_image_held(const char* name);
/* An image given up where the game retires the pages it reserved for it (vs_render_retireTexturePages): still drawn from until the game's
 * own retirement frames have run (pc_image_advance_retirements, with vs_render_advanceTexturePageRetirements: two of them), then freed.
 * Asked for again before then, it is kept. pc_image_release_named: the placed image of that name, if there is
 * one (a set of which a screen may have loaded only some); pc_image_free_named frees it now (a screen that runs no page retirements: the
 * title). pc_image_free_placed: every placed image, where the game frees all its pages
 * (vs_render_initializeTexturePages). */
extern void pc_image_release_named(const char* name);
/* pc_image_release_at: the same for the placed image whose name starts with `prefix` and whose place starts at (x, y): a loader that knows
 * only the page it retires (vs_effects_releaseEffectPackageResources). */
extern void pc_image_release_at(const char* prefix, int x, int y);
extern void pc_image_free_named(const char* name);
extern void pc_image_advance_retirements(void);
extern void pc_image_free_placed(void);
/* Host images (pc/docs/plans/2026-12-29-actors-by-image-handle.md S1): an image with words and no place in the space, at most a page of the
 * 4-bit mode (64 words by 256 rows), its texels read at `depth` as a placed image's are. Its words are kept by the renderer (tex_provider.h
 * pc_tex_image_*) and written and read by handle (pc_image_write, pc_image_read); it is found by name (pc_image_named) and given up by
 * pc_image_free. It has no page or palette word (a draw names it by handle: S2) and lies in no page, so no claim, reservation or write into
 * the space reaches it. pc_image_free_placed leaves it: its loader gives it up. pc_image_host_place: the same for the RPC (0 with `why`). */
enum { PC_IMAGE_HOSTS = 64, PC_IMAGE_HOST_W = 64, PC_IMAGE_HOST_H = 256 }; /* (the renderer's: tex_provider.h PC_TEX_IMAGES, PC_TEX_IMAGE_W, PC_TEX_IMAGE_H) */
extern pc_image pc_image_host(const char* name, int w, int h, pc_image_kind kind, int depth);
extern pc_image pc_image_host_place(const char* name, int w, int h, pc_image_kind kind, int depth, const char** why);
/* Any image of this name (pinned, placed or host) and its size, or 0 (no fault: the RPC's lookup). */
extern pc_image pc_image_size_named(const char* name, int* w, int* h);
/* The same for the RPC: 0 with `why` instead of a fault. pc_image_allocations_json: {pinned: the homes' count, live: the placed images, host: the host images}. */
extern pc_image pc_image_place(const char* name, int w, int h, pc_image_kind kind, int depth, int x, int y, const char** why);
extern pc_image pc_image_place_near(const char* name, int w, int h, pc_image_kind kind, int depth, int hint_x, int hint_y, const short* places, int n,
    const char** why);
extern int pc_image_unplace(pc_image image, const char** why);
extern int pc_image_allocations_json(char* out, int size);

#endif
