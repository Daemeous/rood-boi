/* The end screen's words set in a font (ui_traced.c).
 *
 * The boss-clear screen (MENUF 3B8.c) draws its words as pictures from a TIM: anti-aliased lettering in a light fill
 * inside a dark outline, which a high resolution shows as blocks. Each picture the game names here with its words is
 * drawn in Rood Inscription instead, through the 2D atlas (ui_upscale.c) as distance texels (ui_text.h, direct colour):
 * the outline's width, its colour and the fill's colour by row measured from the picture, the letters laid out on its
 * body, anti-aliased at any resolution, the game's vertex colours (its gradient across the word) still applied. On with
 * the ui_text font setting; the look and the lines' spacing are data (pc/assets/ui/end_screen_font.json).
 *
 * Everything here is the host's: the names, the layout and the margins are presentation, never game memory nor the
 * saved draw items. The game draws its own layout and the classic presenter makes its items from it; the font's layout
 * (pc_ui_traced_present: the pictures where the font's letters want them, their boxes grown by the margin, from the
 * font's metrics alone, the same on every frame whatever ui_upscale has drawn) is applied as the quads are drawn. */
#ifndef ROOD_UI_TRACED_H
#define ROOD_UI_TRACED_H
#ifdef __cplusplus
extern "C" {
#endif

/* The game: picture `id` (0..127) is drawn from the texels (u, v, w x h) of the page and palette words it draws with;
 * `text` its words, set in the font (leading marks: ui_traced.c run_of; lower case: small capitals); `body` (or NULL:
 * measured from the texels when drawn) its lettering's rows and columns in its box, top, bottom, left, right: a picture
 * a line is laid out by needs it (or a figure, sign or comma mark), so its letters' place is known before it is drawn.
 * Called as it draws (cheap when nothing changed). */
void pc_ui_traced_text(int id, unsigned page_word, unsigned palette_word, int u, int v, int w, int h, const char* text,
    const short body[4]);
/* Draws through this palette stay the original's (the stat wheel's faded rows: drawn added, then subtracted). */
void pc_ui_traced_plain_palette(unsigned palette_word);
/* Whether the named pictures are the ones on screen (MENUF's boss-clear screen running): else none is set. */
void pc_ui_traced_active(int on);
/* The game's state was put back (a state loaded, a rewind): the names, the places and the screen's activity are another time's. */
void pc_ui_traced_restored(void);
/* The look (pc/assets/ui/end_screen_font.json), tuned live: its numbers by index (the key; NULL past the last), one set by key
 * (0: no such key, or not a finite number), several as one change (set_many: n, or -1 and none set if a key is unknown or a value
 * not finite), on (-1: as it is; returns it), its font file (1: the one in use; 0: read at the next start), the file read again
 * (its font with it: at the next start if another is in use) or written (whole or not at all; error: why not). */
int pc_ui_traced_look_count(void);
const char* pc_ui_traced_look_field(int i, float* value, float* lo, float* hi, const char** label, const char** help);
int pc_ui_traced_look_set(const char* key, float value);
int pc_ui_traced_look_set_many(int n, const char* const* keys, const float* values);
int pc_ui_traced_look_on(int on);
int pc_ui_traced_look_font(char* out, int size);
int pc_ui_traced_look_reload(void);
int pc_ui_traced_look_save(char* error, int size);
#ifndef ROOD_UI_TRACED_GAME_ONLY
#include "classic/classic_parity.h"
/* hud_bridge.c, MENUF's calls each frame (classic_parity.h): with the font on, the score, map and bonus lines laid out by their
 * letters (the font's JSON gaps), each picture the font sets drawn in its box with the margin, the stat wheel's rows at rest; kept
 * here and applied as the quads are drawn (pc_ui_traced_place). The calls and the items made from them stay the game's. */
void pc_ui_traced_present(const pc_classic_menuf* calls);
#ifndef ROOD_UI_TRACED_PRESENT_ONLY /* (the presenter's callers: game units' include paths, no tex_provider.h) */
#include <stdint.h>
#include "tex_provider.h"
/* draw_items.c: a textured quad's place as drawn, the quad of record call `call` (1 + its index, 0 none) from page `page_word`: 1
 * the box (x, y, w, h, u, v; 0 x 0: not drawn), 0 as it is; *picture 1 + the picture it is set in the font for (0 none). */
int pc_ui_traced_place(int call, unsigned page_word, int x, int y, int w, int h, int u, int v, int box[6], int* picture);
/* ui_upscale.c: the picture the regions classified and drawn next are drawn for (as draw_items.c named it: 1 + its id, 0 none). */
void pc_ui_traced_picture(int picture);
/* draw_items.c: a drawing area's lines as drawn, the area of record call `call` (1 + its index, as rood.classic drew it; 0: the
 * game's own, left as it is): the stat wheel's window at rest grown by the margin, so its row is whole. */
void pc_ui_traced_area(int call, int* top, int* bottom);
/* ui_upscale.c: whether the 2D region [u0, u1] x [v0, v1] drawn with these words is (inside the drawn box of) a named
 * picture; *key names its setting. */
int pc_ui_traced_classify(pc_tex_view view, unsigned page_word, unsigned palette_word, int u0, int v0, int u1, int v1,
    uint64_t* key);
/* Its distance texels at `factor` a texel ((u1 - u0 + 1) * factor wide); 0 when it cannot be drawn. */
int pc_ui_traced_render(pc_tex_view view, unsigned page_word, unsigned palette_word, int u0, int v0, int u1, int v1,
    int factor, uint64_t key, uint32_t* out);
#endif
#endif

#ifdef __cplusplus
}
#endif
#endif
