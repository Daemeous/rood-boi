#ifndef ROOD_IMAGES_H
#define ROOD_IMAGES_H

/* Images by name (T5 slice 6, pc/docs/plans/2026-12-22-t5-texture-space.md; boot_sdk.c, with the host's homes: image_homes.h). An image
 * is asked for by its public name ("subsystem.what") and size, and gives a handle (0: none); its words are written by handle at places in
 * the image, and a draw names it by its handle, its texels being the image's own (u, v). pc_image_page_word: a texture's page word for a
 * draw, with the blend mode; pc_image_palette_word: the palette word of the CLUT that starts at (x, y) in an image (a palette's colour x,
 * row 0, or a texture's own rows that hold CLUTs); pc_image_page_word_at: the page word of the page that holds the image's word (x, y), and
 * that texel's u, v in it (an image that is not a page's whole). (The words go when the draws carry handles: T8.) pc_image_read: the
 * image's words back (what lies at its place: a screen keeps what it borrows and puts it back). */
typedef int pc_image;
extern pc_image pc_image_create(const char* name, int w, int h);
extern pc_image pc_image_named(const char* name);
extern void pc_image_write(pc_image image, int x, int y, int w, int h, const void* words);
extern unsigned short pc_image_page_word(pc_image image, int blend);
extern unsigned short pc_image_palette_word(pc_image image, int x, int y);
extern unsigned short pc_image_page_word_at(pc_image image, int x, int y, int blend, int* u, int* v);
extern void pc_image_read(pc_image image, int x, int y, int w, int h, void* words);
/* The host's state digest by name (boot_runtime.c): image i's name and its place for now; 0 past the last. */
extern int pc_image_home_at(int i, const char** name, int* x, int* y, int* w, int* h);

#endif
