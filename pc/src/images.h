#ifndef ROOD_IMAGES_H
#define ROOD_IMAGES_H

/* Images by name (T5 slice 6, pc/docs/plans/2026-12-22-t5-texture-space.md; boot_sdk.c, with the host's homes: image_homes.h). An image
 * is asked for by its public name ("subsystem.what") and size, and gives a handle (0: none); its words are written by handle at places in
 * the image, and a draw names it by its handle, its texels being the image's own (u, v). pc_image_page_word: a texture's page word for a
 * draw, with the blend mode; pc_image_palette_word: the palette word of the CLUT that starts at (x, y) in an image (a palette's colour x,
 * row 0, or a texture's own rows that hold CLUTs); pc_image_page_word_at: the page word of the page that holds the image's word (x, y), and
 * that texel's u, v in it (an image that is not a page's whole). (The words go when the draws carry handles: T8.) pc_image_read: the
 * image's words back (what lies at its place: a screen keeps what it borrows and puts it back). */
#include "upload_mode.h"

typedef int pc_image;
extern pc_image pc_image_create(const char* name, int w, int h);
extern pc_image pc_image_named(const char* name);
extern void pc_image_write(pc_image image, int x, int y, int w, int h, const void* words);
extern unsigned short pc_image_page_word(pc_image image, int blend);
extern unsigned short pc_image_palette_word(pc_image image, int x, int y);
extern unsigned short pc_image_page_word_at(pc_image image, int x, int y, int blend, int* u, int* v);
extern void pc_image_read(pc_image image, int x, int y, int w, int h, void* words);
/* Every image there is, by i (the pinned homes, then the placed images): its name and its place; 0 past the last. The one walk names are
 * looked up by: pc_image_named, the host's state digest by name (boot_runtime.c), the Lua HUD's image places. */
extern int pc_image_home_at(int i, const char** name, int* x, int* y, int* w, int* h);

/* Images the host places (T5 slice 6 S4, pc/docs/plans/2026-12-25-t5-image-allocator.md): a loader that chooses a place at run time asks for
 * an image by name, size, kind and texel size (a texture's: 0 4-bit, 1 8-bit, 2 16-bit; others 0), and until the draws carry handles (T8)
 * says where it goes, the place it reserved (hint_x, hint_y: the place the game used, so the picture stays). pc_image_free gives the image
 * up: its handle names no image after (the next image in its slot has another generation). A place a pinned home or another placed image
 * holds, a name an image has already, a stale handle: an image fault (fatal in a test run). */
extern pc_image pc_image_alloc(const char* name, int w, int h, pc_image_kind kind, int depth, int hint_x, int hint_y);
extern void pc_image_free(pc_image image);
/* The same for the RPC: 0 with `why` instead of a fault. pc_image_allocations_json: {pinned: the homes' count, live: the placed images}. */
extern pc_image pc_image_place(const char* name, int w, int h, pc_image_kind kind, int depth, int x, int y, const char** why);
extern int pc_image_unplace(pc_image image, const char** why);
extern int pc_image_allocations_json(char* out, int size);

#endif
