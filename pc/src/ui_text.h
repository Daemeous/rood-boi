/* Modern typography for the game's text (ui_text.c; README "2D / UI").
 *
 * ui_text original (default) keeps the PS1's glyphs. ui_text font draws the
 * game's own text with open-licensed fonts (pc/third_party/fonts, chosen
 * with pc/tools/font_match.py): the game still decides every character,
 * position, colour, brightness and timing; only the texels of a glyph's box
 * are replaced, from a signed distance field of the font's glyph placed on
 * the original glyph (its baseline, cap height and ink centre, measured from
 * the game's VRAM), as distance texels (below) coloured through the same
 * CLUT ramp the original glyph uses and drawn anti-aliased at whatever
 * resolution they land on (dialogue and menu lines set again with the font's
 * own spacing: ui_text_layout; at the window's resolution: ui_text_overlay).
 * It goes through the 2D atlas of ui_upscale.c (any internal resolution). */
#ifndef ROOD_UI_TEXT_H
#define ROOD_UI_TEXT_H
#include <stdint.h>
#include <stdio.h>
#include "classic/typeset.h"
#include "tex_provider.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { PC_UI_TEXT_ORIGINAL = 0, PC_UI_TEXT_FONT = 1 };
extern int pc_ui_text; /* PC_UI_TEXT_*; font (default) sets real typography; original keeps the PS1 glyphs */
extern const char* const pc_ui_text_names[2];

/* Text styles and their font settings: settings ui_text_<style>_<field>
 * (re-read live; RPC
 * ui_text; Graphics > 2D / UI > HUD typography). status: the battle's words
 * the game sets in the info style's capitals (BATTLE.PRG vs_battle_drawAbilityTimingResult's
 * SLOW! / COOL! ..., vs_battle_drawChainCount's 3 CHAINS: pc_text_status), set as whole
 * words. labels: words baked into the UI's images (HP, MP, INFORMATION, ...;
 * ui_labels.h). */
enum {
    PC_UI_TEXT_DIALOGUE,
    PC_UI_TEXT_MENU,
    PC_UI_TEXT_INFO,
    PC_UI_TEXT_DIGITS,
    PC_UI_TEXT_STATUS,
    PC_UI_TEXT_LABELS,
    PC_UI_TEXT_PICTURES, /* the words of the GIM pictures of text drawn as real text (gim_text.cpp; ui_text_pictures_*) */
    PC_UI_TEXT_STYLES
};
typedef struct {
    const char* name;  /* dialogue, menu, info, digits, status, labels */
    char font[256];    /* TrueType file (relative to the repository root) */
    float stretch;     /* horizontal scale of the glyphs */
    float slant;       /* added shear (x per y, original pixels) */
    float embolden;    /* distance-field offset in em (bolder > 0) */
    float aspect;      /* digits: least horizontal scale of the font's own proportions (0: any); a size whose
                        * widest digit needs more condensing than this is drawn smaller instead */
    int small_caps;    /* lower case drawn as small capitals (the upper-case glyph at the original's height) */
    int outline;       /* the original has an outline (CLUT index 1) around a body ramp */
    float size;        /* status, labels: cap height as a multiple of the original's */
    float stroke;      /* outlined styles: the outline's width in PS1 pixels (0: none) */
    float tracking;    /* status, labels: added letter spacing in em */
    int match_strokes; /* stroke matching applies (ui_text_stroke_match): off for a face whose thin and thick strokes are its design */
} pc_ui_text_style;
extern pc_ui_text_style pc_ui_text_styles[PC_UI_TEXT_STYLES];
/* A style's original cap height in PS1 pixels (the ink of its reference capital in VRAM) as ui_text last measured
 * it setting that style's glyphs; 0 before the first (ui_text original never measures). Port-added text drawn in a
 * style (the Option preview's readout, hud_draw.cpp) is sized by it. */
float pc_ui_text_original_cap(int style);
/* Bumped when a style changes (the atlas keeps glyphs per generation). */
extern unsigned pc_ui_text_generation;

/* Whether the 2D region [u0, u1] x [v0, v1] of page `tpage` / CLUT `clut`
 * is (part of) one glyph the font draws; then *key identifies the glyph
 * for the cache. */
int pc_ui_text_classify(pc_tex_view view, unsigned tpage, unsigned clut, int u0, int v0, int u1, int v1,
    uint64_t* key);
/* The region's texels at `factor` per texel, PS1 colours (0 transparent),
 * row by row ((u1 - u0 + 1) * factor wide); 0 when it cannot be drawn. */
int pc_ui_text_render(pc_tex_view view, unsigned tpage, unsigned clut, int u0, int v0, int u1, int v1,
    int factor, uint32_t* out);

/* String-level layout (ui_text_layout; README "2D / UI"). line: the glyphs
 * of each string a game printer sets (talk bubbles, menus, the information
 * box, the memory card screens) are set with the font's own advances and
 * kerning from where the game starts it, never past the game's own glyph
 * positions by more than a pixel (tightened, never overlapping, when the
 * font is wider). glyph: each glyph in its original cell
 * at the game's advance; also any glyph no printer reported in line layout.
 * Either way each glyph is drawn whole: descenders below the 12-pixel cell. */
enum { PC_UI_TEXT_LAYOUT_GLYPH = 0, PC_UI_TEXT_LAYOUT_LINE = 1 };
extern int pc_ui_text_layout;
extern const char* const pc_ui_text_layout_names[2];
/* ui_text_bubble_align (line layout, talk bubbles only; menus and the
 * information box stay left): left, each line starts where the game starts
 * it; centre (default), each line centred within the original line's extent
 * (the whole line, from the game's text box, while it types out). */
enum { PC_UI_TEXT_ALIGN_LEFT = 0, PC_UI_TEXT_ALIGN_CENTRE = 1 };
extern int pc_ui_text_bubble_align;
extern const char* const pc_ui_text_bubble_align_names[2];
/* ui_text_overlay (gpu_hw.c "text at the window's resolution"): auto
 * (default), text and icons from fonts drawn at the window's resolution over
 * the presented picture while the window is finer than the internal
 * resolution (and into the picture where anything comes over them); off,
 * into the picture at the internal resolution. */
enum { PC_UI_TEXT_OVERLAY_OFF = 0, PC_UI_TEXT_OVERLAY_AUTO = 1 };
extern int pc_ui_text_overlay;
extern const char* const pc_ui_text_overlay_names[2];
/* ui_text_field msdf (default) | sdf: the glyphs' distance fields. sdf: one channel (stb_truetype's, a corner rounded to
 * the field's resolution); msdf: three channels (msdfgen, ui_msdf.h), their median the distance, taken after the channels
 * are interpolated: sharp corners at any magnification. Coverage, the CLUT ramp, the outline and the translucency are the
 * same either way: only the distance a texel holds differs. */
enum { PC_UI_TEXT_FIELD_SDF = 0, PC_UI_TEXT_FIELD_MSDF = 1 };
extern int pc_ui_text_field;
extern const char* const pc_ui_text_field_names[2];
/* ui_text_snap 1 (default) | 0: the glyphs drawn at the window's resolution (the overlay) start on a whole window pixel (a glyph's
 * quad, its top-left corner, moves by under half a window pixel, x and y), so a thin stem of a letter is the same wherever the
 * letter falls in a line instead of splitting its coverage over two pixels by chance. */
extern int pc_ui_text_snap;
/* Whether dialogue and menu glyphs are laid out now (ui_text font, any
 * internal resolution, either ui_text_layout). */
int pc_ui_text_layout_on(int scale);

/* gpu_hw.c hands the layout every 2D sprite that is a whole-width piece of a
 * dialogue or menu glyph (a 12 x 12 cell, or one of the 12 x 1 strips menu
 * rows are drawn in), and every axis-aligned quad drawing a whole cell
 * scaled (a talk bubble's text while it zooms), while it is on, buffered
 * until something else is drawn: a run of pieces drawn one after another,
 * laid out together. */
int pc_ui_text_piece(pc_tex_view view, unsigned tpage, unsigned clut, int u, int v, int w, int h);
typedef struct {
    float x, y;        /* the piece's top-left on screen (drawing offset applied) */
    float k;           /* screen pixels per texel (1 for sprites) */
    int u, v, h;       /* its first texel, its height in texels */
    unsigned tpage, clut;
    int clip[4];       /* its drawing area */
    unsigned string;   /* the printer's string it belongs to (pc_text_glyph; 0: unknown, drawn glyph by glyph) */
    float advance;     /* the printer's advance after it (texels) */
    int align;         /* what the printer said of its string's alignment (pc_text_align_hint; PC_TEXT_ALIGN_*, 0: nothing) */
    int list;          /* which list, or which text box, the printer said its string is of (pc_text_list; PC_TEXT_LIST_*, 0: nothing) */
} pc_ui_text_piece_info;

/* The game's text printers (src/, ROOD_PC: vs_battle_printVariableWidthFontChar,
 * vs_mainMenu_renderRowLabel, MENU7's and TITLE's _printCharacter; fixed_font.c)
 * report each character they set: glyph >= 0 with its sprites' keys (an
 * item's: draw_items.h pc_frame_item_key; count: 1, or 12 one-row strips), glyph -1 for a space (no
 * packet); x, y the pen and next_x where it moves (16.16 pixels), advance in
 * texels. Characters set one after another on one line, each where the
 * previous one left the pen (or a few spaces on), are one string: line layout
 * sets a string's glyphs together and only glyphs a printer reported. */
void pc_text_glyph(void* const* commands, int count, int glyph, int x, int y, int next_x, int advance);
int pc_text_glyph_shown(void* const* commands, int count, int glyph, int x, int y, int next_x, int advance); /* the glyph shown */
/* A printer that knows how its string is aligned says so just before reporting the string's glyphs (each one: the hint is for the next
 * glyph only): PC_TEXT_ALIGN_LEFT, _CENTRE or _RIGHT, as the game set it (_printVariableWidthFont: the justify code is centre, any other
 * line left). Without one, line layout reads the alignment off the string's place in its box. */
enum { PC_TEXT_ALIGN_NONE = 0, PC_TEXT_ALIGN_LEFT = 1, PC_TEXT_ALIGN_CENTRE = 2, PC_TEXT_ALIGN_RIGHT = 3 };
void pc_text_align_hint(int hint);
/* The same for every glyph reported until it is called again with 0: a printer that sets a whole line (_printVariableWidthFont, by its
 * justify code) says so once; pc_text_line_align_now is what it said (0: nothing). */
void pc_text_line_align(int align);
int pc_text_line_align_now(void);
/* What the strings reported until the next call are of: rows of one of the game's menu lists, or the lines of one text box. Line layout finds
 * the columns a list is padded into (ui_text.c mark_columns) among strings of one of them only, so a sentence in the information box is never
 * set in the columns of the rows beside it, wherever either is drawn. The game numbers a menu's rows by list (vs_battle_menuItems: the command
 * list 0-9, a submenu 10-19, its lists from 20: vs_mainmenu_setMenuRows): PC_TEXT_LIST_ROWS and the row's tens. Returns what it was: a
 * printer gives that back when it is done. */
enum { PC_TEXT_LIST_NONE = 0, PC_TEXT_LIST_ROWS = 1, PC_TEXT_LIST_PLUGIN = 5 /* a plugin's rows (d.menu_item) */, PC_TEXT_LIST_BOX = 8 /* and the box's number, 0-7 */ };
int pc_text_list(int list);
int pc_text_list_now(void);
/* The string of the sprite whose key is `command` (gpu_hw.c, as
 * a piece is buffered; found by what it draws: its place and its texels):
 * info->string and info->advance; 0 when no printer reported it. */
int pc_ui_text_piece_call(const void* command, pc_ui_text_piece_info* info);
typedef struct {
    int image;      /* the glyph's image (pc_ui_text_image_*), -1: draw the original piece */
    float x, y;     /* the quad's top-left on screen (PS1 pixels); image -1: where the original piece is drawn (its own place, or where its
                     * line set it: a picture of the line, ui_text.c glyph_info) */
    float k;        /* screen pixels per image texel */
    int w, h;       /* its image's width and height in texels */
    int row0, row1; /* the image rows it draws: [row0, row1), screen y = y + (row - row0) * k */
    unsigned run;   /* the string it is set in (a segment of glyphs set together, line layout; 0: none, a glyph in its own cell): gpu_hw.c places the glyphs of a
                     * run on the target's pixels as one string, so the gaps inside it do not change as it moves */
} pc_ui_text_quad;
/* Lay out `count` pieces (in drawing order) as `mode` (PC_UI_TEXT_LAYOUT_*:
 * both are drawn, the option picks one when the frame is drawn); out[i] is
 * piece i's quad (unrounded: drawn anti-aliased). `scale`: internal resolution. */
void pc_ui_text_layout_run(pc_tex_view view, const pc_ui_text_piece_info* pieces, int count, int scale, int mode,
    pc_ui_text_quad* out);
extern float pc_ui_text_report_shift; /* (its places in the report: where the recorded frame's text is) */
extern int pc_ui_text_composed_run; /* set while a presented frame's own text is laid out (not a recorded frame's) */
void pc_ui_text_recording(void);    /* a recorded frame closed */
/* A laid-out glyph's image (valid until the next pc_ui_text_layout_run):
 * its content key and size in texels, and its texels at `factor` (PS1
 * colours, 0 transparent). */
int pc_ui_text_image_key(int image, uint64_t* key, int* w, int* h);
int pc_ui_text_image_render(int image, int factor, uint32_t* out);
/* Every glyph image id valid now (laid out, status words and labels, pictures), at most `max` into `out`: how many. An image whose id moved
 * since it was looked up is found again by its key (ui_upscale.c pc_ui_upscale_refactor). */
int pc_ui_text_images_now(int* out, int max);
/* A laid-out glyph's image kept beyond its layout: its description saved (0: a picture's, not kept so), and drawn from that at `factor`
 * as pc_ui_text_image_render draws it (ui_upscale.c: the atlas made again at another factor). */
#define PC_UI_TEXT_IMAGE_SAVED 64
int pc_ui_text_image_save(int image, unsigned char saved[PC_UI_TEXT_IMAGE_SAVED]);
int pc_ui_text_image_render_saved(const unsigned char saved[PC_UI_TEXT_IMAGE_SAVED], int factor, uint32_t* out);
/* A region is identified by what draws it as well as its page and place (an info sign between the map's digits is drawn by DrawPrim):
 * classify and render it from here on as drawn by DrawPrim (1) or an ordering table (0), as when it was drawn (-1: as it is drawn now).
 * Returns whether what draws now is DrawPrim. */
int pc_ui_text_immediate(int as);

/* The battle's status words (BATTLE.PRG vs_battle_drawAbilityTimingResult: SLOW!, COOL!, ...;
 * vs_battle_drawChainCount: 3 CHAINS; ROOD_PC hooks): the packets one call of
 * vs_battle_renderTextRawColor built, [first, end) (a texture page packet,
 * then a sprite per glyph). With ui_text font each glyph of the string is
 * drawn from the status style as one word (the font's advances, tracking,
 * size), centred where the game centres it. */
void pc_text_status(const void* first, const void* end);
/* The same with a classic draw's typography (pc/src/classic/typeset.h: the plugin's look
 * table decides; NULL or fields not set: the defaults, ui_text_edge_margin, ui_text_word_space). */
void pc_text_status_typeset(const void* first, const void* end, const pc_text_typeset* typeset);
/* Glyphs are reported as the printers set them, by their items' keys (pc_text_glyph; draw_items.h pc_frame_item_key). */
/* The same for the draw items [first, first + count) (draw_items.h). */
void pc_text_status_items(int first, int count, const pc_text_typeset* typeset);
/* gpu_hw.c: whether the sprite whose command word is at `command` (texels u,
 * v, w x h of page tpage, CLUT clut) is a status word's glyph; then its
 * image's quad, x and y from the sprite's own top-left (a whole image: row0
 * 0, row1 h). 0: draw it as any glyph. */
int pc_ui_text_status_quad(pc_tex_view view, const void* command, int u, int v, int w, int h, unsigned tpage,
    unsigned clut, pc_ui_text_quad* quad);
/* The same for a small-capital word's glyph (BATTLE vs_battle_renderTextRawColor's
 * strings in menus: WEAPON, HEAD, UNDEAD, ATTACK/STR, ...): with ui_text font and
 * ui_text_info_words 1 each such string is set as one word in the info style with
 * the font's own advances and kerning, within the game's width (condensed beyond
 * ui_text_info_slack, opened by up to ui_text_info_tracking a gap, centred), in
 * either ui_text_layout. Found from the sprite's packet in guest RAM (no hook). */
int pc_ui_text_word_quad(pc_tex_view view, const void* command, int u, int v, int w, int h, unsigned tpage,
    unsigned clut, pc_ui_text_quad* quad);
/* The same for a small-capital word the present pass draws from its published sprites (gpu_hw.c draw_screen_art: the OKs of the Workshop and Storage), not from
 * the game's packets: its glyphs in the order the string sets them (draw pixels, texels of page tpage), each one's quad set as the game's own
 * word is (image -1: a blank). 0 when the word is not set (ui_text font or info_words off, not the info style's capitals): draw the sprites. */
typedef struct {
    int x, y, u, v, w;
    unsigned clut;
} pc_ui_text_word_glyph;
int pc_ui_text_word_cells(pc_tex_view view, const pc_ui_text_word_glyph* glyphs, int count, unsigned tpage, pc_ui_text_quad* quads);
/* The same set in `style` (PC_UI_TEXT_INFO, or PC_UI_TEXT_STATUS: the battle's status words drawn from their record, gpu_hw.c
 * draw_hud_cells) with a classic draw's typography (NULL: the defaults). */
int pc_ui_text_word_cells_style(pc_tex_view view, int style, const pc_text_typeset* typeset, const pc_ui_text_word_glyph* glyphs,
    int count, unsigned tpage, pc_ui_text_quad* quads);
/* Pictures of words as one line of text in the labels style (gpu_hw.c draws their records so with ui_text font): a combat label over an
 * actor (BATTLE.PRG vs_battle_drawActorStatusLabel: one or two pieces of a 4-bit page side by side), the equipment stat-change label
 * (vs_battle_drawEquipmentStatChange: its slot and stat words measured, its sign and digits set with them) and the battle-mode word
 * (vs_battle_drawBattleHud). `text` its words, `piece` each measured piece's place from the line's left (game pixels) and its texels
 * (x, u, v, w), `h` their rows, `tpage` and `clut` as the game draws them (the outline's and the lettering's colours are its CLUT's),
 * `span` (NULL, or x0 < x1 from the line's left: the width to centre on, else the pieces' lettering). Its glyphs' quads (x from the
 * line's left, y from the pieces' top, game pixels) into `quads`; returns their count (0: not set: the pieces are drawn) and the line's
 * slot in *line, for pc_ui_text_label_line_placed (where the present pass put it: RPC ui_text label_lines). */
int pc_ui_text_label_line(pc_tex_view view, const char* text, unsigned tpage, unsigned clut, int count, const int (*piece)[4], int h,
    const float span[2], pc_ui_text_quad* quads, int max, int* line);
void pc_ui_text_label_line_placed(int line, float x0, float y0, float x1, float y1);
/* JSON (RPC ui_text {lines: true}): the lines laid out in the newest frame
 * that drew text: per glyph its character, the original glyph's position,
 * advance and ink, the laid-out pen and ink (screen PS1 pixels; ink per
 * image row as [row, x0, x1]), and per line its baseline; and the
 * small-capital words drawn lately (per letter its laid-out ink across, the
 * font's own and glyph by glyph's). */
int pc_ui_text_lines_json(char* out, int size);

/* The distance fields of the characters the styles can show, made ahead of use on the glyph worker
 * (glyph_worker.h) so text appearing later does not stall a frame making them: once per presented frame while
 * ui_text is font, it takes what the worker made and, when the text settings changed, posts the new list. It makes
 * no field itself. */
void pc_ui_text_warm(void);
/* RPC ui_text {verify: true}: the next pc_ui_text_warm makes every field in the table again on the drawing thread
 * and compares the bytes; pc_ui_text_verified gives how many it compared, how many of those the worker had made, and
 * how many differed (-1 each until it has run). */
void pc_ui_text_verify(void);
void pc_ui_text_verified(long* compared, long* from_worker, long* differ);

/* A new presented frame (ui_upscale.c): the next layout starts the lines report afresh. */
void pc_ui_text_frame(void);
extern int pc_ui_text_between; /* gpu_hw.c: the image presented now is not its game frame's first (mark_columns reads its memory, does not teach it) */
extern int pc_ui_text_untaught; /* gpu_hw.c: the frame drawn now was begun before a restore (not whole): mark_columns reads its memory, does not teach it */
void pc_ui_text_restored(void);  /* gpu_hw.c pc_hw_resync: the columns learned are another time's */

/* Settings lines (project_settings.cpp, re-read when the file changes; RPC
 * ui_text; the panel): 1 when `key` was one of ours: ui_text, ui_text_layout,
 * ..., each style's ui_text_<style>_<field> and the tunables below. Saved
 * only where they differ from the built-in values. */
int pc_ui_text_setting(const char* key, const char* value);
void pc_ui_text_settings_write(FILE* f);
/* The value of a ui_text_<style>_<field> key or a tunable as the settings have it (text,
 * under any plugin's override); 0 for none of ours. */
int pc_ui_text_setting_value(const char* key, char* out, int size);
/* Plugins' typography (rood.hud.typography): a style's field set for this run only, over
 * its setting (never saved; settings changes to it wait under it); 1 when understood.
 * The clear puts the settings' values back; the mask says which fields are overridden. */
int pc_ui_text_style_index(const char* name); /* PC_UI_TEXT_*, -1 unknown */
/* The label word (ui_labels.h) most of the texels u0..u1, v0..v1 of the 4-bit page at
 * (page_x, page_y) show; NULL for none (hud_bridge.c names the damage popups' stat icons). */
const char* pc_ui_text_label_at(int page_x, int page_y, int u0, int v0, int u1, int v1);
/* The game glyph a sprite of the page `tpage` (GP0 E1 bits) and CLUT word shows over the texels u0..u1, v0..v1: its code point, 0 for
 * none, with the style it is drawn in (PC_UI_TEXT_*: the text census, draw_items.c). */
unsigned pc_ui_text_glyph_style_at(unsigned tpage, unsigned clut, int u0, int v0, int u1, int v1, int* style);
int pc_ui_text_override(int style, const char* field, const char* value);
void pc_ui_text_override_clear(int style);
unsigned pc_ui_text_overridden(int style);
/* Tunables (settings): the font's space widened in line layout
 * (ui_text_word_space, 1.5), the PS1 pixels an outline's anti-aliased edge
 * keeps from the box it is drawn in (ui_text_edge_margin, 0.15), how much of
 * the room the HUD digits' descenders lack they take by rising into the room
 * above them before being squeezed (ui_text_descender_lift, 0..1, 1). */
extern float pc_ui_text_word_space, pc_ui_text_edge_margin, pc_ui_text_descender_lift;
/* Stem darkening (the shaders' text_darken, pc/shaders/vulkan/text_dist.glsl): small lettering's strokes grow by
 * ui_text_stem_darkening output pixels (half on each side; 0: off) at ui_text_darken_full pixels per em and below, by none
 * from ui_text_darken_none up, linearly between: thin strokes on few pixels read as ink, large text is unchanged. The
 * edge moves where it is drawn (the glyph fields and the atlas do not change). */
extern float pc_ui_text_stem_darkening, pc_ui_text_darken_full, pc_ui_text_darken_none;
/* The game's button symbols in text (△ □ ○ ×) drawn as the PlayStation outline icons with ui_text font: ui_text_icon_height of the
 * text's cap height, their strokes thickened by ui_text_icon_weight of their height each side (ui_text.c icon_metrics). */
extern float pc_ui_text_icon_height, pc_ui_text_icon_weight;
/* Stroke matching (ui_text.c stroke_match): a glyph's thinnest strokes emboldened toward its style's stems by ui_text_stroke_match of
 * the difference (0: off), at most ui_text_stroke_match_cap of an em each side. */
extern float pc_ui_text_stroke_match, pc_ui_text_stroke_match_cap, pc_ui_text_stroke_match_angle;
/* The three as drawn now (the published copy on the render thread and in the presenter): amount, full, none. */
void pc_ui_text_darkening(float out[3]);
/* The PS1 pixels distance texel `t` (bits 18-14 its em) gains drawn with edges `width` PS1 pixels wide (as text_darken). */
float pc_ui_text_darken_shift(uint32_t t, float width, const float darkening[3]);
/* The PS1 pixels of blank ink a space the game left keeps at least in line layout, whatever the words before it did (ui_text_word_gap, 3). */
extern float pc_ui_text_word_gap;
/* Line layout's limits (ui_text_line_slack ... ui_text_align_edge; PS1 pixels):
 *  line_slack      -1: a string may end anywhere inside its own box (window, bar, drawing area: noted from the primitives
 *                  drawn under it, pc_ui_text_box_note) and is condensed only where it would leave it; 0 and up: the old
 *                  bound, a letter's ink ends at most this far after the game's;
 *  min_gap         blank ink always kept between neighbouring letters (on every row they share);
 *  box_margin      room kept between a string's ink and its box's edge;
 *  unboxed_room    how far past the game's ink (each side) a string with no box found may reach;
 *  align_tolerance how far apart the gaps either side of a string in its box may be for it to be centred;
 *  align_edge      a string this near the box's right edge (and at least as much further from its left) is right-aligned. */
extern float pc_ui_text_line_slack, pc_ui_text_min_gap, pc_ui_text_box_margin, pc_ui_text_unboxed_room, pc_ui_text_align_tolerance,
    pc_ui_text_align_edge;
/* gpu_hw.c: a 2D primitive's bounds (PS1 pixels, exclusive ends) in its drawing area `clip`: the boxes strings are set inside. */
void pc_ui_text_box_note(const int* clip, int x0, int y0, int x1, int y1);
/* Small-capital words (pc_ui_text_word_quad): on (ui_text_info_words 1), the
 * PS1 pixels a word may run past the game's (ui_text_info_slack 0.5), the
 * most tracking opened a gap towards the game's width (ui_text_info_tracking
 * 0.75 PS1 pixels). */
extern float pc_ui_text_info_words, pc_ui_text_info_slack, pc_ui_text_info_tracking;
/* JSON object (RPC ui_text): option, styles, fonts loaded, glyphs cached,
 * regions drawn. */
int pc_ui_text_json(char* out, int size);
/* The json's signs_drawn, popups_drawn and popup_glyphs start again (RPC
 * ui_text forget_signs: tests). */
void pc_ui_text_forget_signs(void);

/* The UI text scale: 1 draws text at the original's size (ui_text_popup_scale:
 * a setting; RPC ui_text {scale}; 0.25-4). Applied to the battle
 * number popups (damage, heal, MP) with ui_text font. */
float pc_ui_text_scale(void);
/* The stored UI text scale alone (ui_text_popup_scale), without the Interface size: what a panel shows and sets. */
float pc_ui_text_scale_stored(void);
void pc_ui_text_set_scale(float scale);
/* boot_gpu_polygons.inc: a draw item's quad's corners (xy: 0 1 / 2 3, in pixels without the drawing offset) moved to the UI text scale
 * when the item (`item`: its index; the pieces after it are the quads made before it) is a popup digit; 0 otherwise. */
int pc_ui_text_popup_place_item(int item, float xy[8]);
typedef struct {
    long regions, failed; /* regions drawn from a font / that fell back to the original */
    long labels;          /* of those regions, fixed labels (text baked into images) */
    int fonts, glyphs;    /* fonts loaded, glyph distance fields made */
    double field_ms;      /* CPU time making them */
    long fields_render;   /* fields made at first use on the drawing thread (a glyph the worker had not made yet) */
    long fields_worker;   /* fields the glyph worker made ahead of use, taken into the table */
    long fields_dropped;  /* the worker's fields a first use had made meanwhile (or no room): freed */
} pc_ui_text_stats;
void pc_ui_text_get_stats(pc_ui_text_stats* s);

/* A game string (the vsString encoding, 0xE7-terminated, at most max_bytes
 * read) as UTF-8 into out (always terminated): charset codes, 0x8F space,
 * 0xFA n spacing and 0xE8 newline as one space (blanks collapsed, none
 * leading or trailing); other control bytes and pictographs are skipped.
 * Returns the UTF-8 length. For the modern menus (pc/src/ui). */
int pc_ui_text_decode(const unsigned char* text, int max_bytes, char* out, int out_size);

/* Lines of a picture of text drawn as real text (gim_text.cpp). The game's picture drawer (vs_render_drawGimTiles and the
 * scanline wipe) makes a sprite item per line (a carrier: 1 x 1, the texels PC_PICTURE_U / V and CLUT PC_PICTURE_CLUT) at the place the
 * picture is drawn in the ordering table and registers its command word with the line: the hardware path draws the line's glyph image
 * there instead (anti-aliased at any resolution, coloured by the fill, in the game's draw order: its brightness, the wipes and the fades
 * the game draws over the picture apply to it). A line of one picture, the screen's PS1 pixels (the picture's mapping, before the
 * window's); the fill runs in the same pixels. */
#define PC_PICTURE_U 254
#define PC_PICTURE_V 255
#define PC_PICTURE_CLUT 0xFFFE
typedef struct {
    char text[192];           /* UTF-8 */
    int plain;                /* ordinary case, not small capitals */
    float caps;               /* a small capital's height against a capital's (0: none) */
    float size;               /* the words' width against the line's box (1: as wide) */
    float box[4];             /* the line's box: x0, y0, x1, y1 */
    int linear, per_line;     /* fill: a gradient (else flat), the gradient per line (else across `block`) */
    float angle, strength;    /* degrees (0: left to right), 0 the average colour .. 1 the stops */
    int nstops;
    float pos[8];             /* stops: position 0..1 */
    unsigned colour[8];       /* 0xRRGGBB */
    float block[4];           /* the fill's block: all the picture's lines together */
    float clip[2];            /* a wide line is set as pieces (an image is at most 255 texels across): this piece's x range, PS1 pixels (clip[1] <= clip[0]: all) */
    int glow_pass;            /* this carrier is the line's glow (below the words): a soft halo image, not the words */
    float glow_radius;        /* PS1 pixels the halo reaches (about 1% at that distance), 0: none */
    float glow_strength;      /* 0..: how much of the halo shows (1: the halo's brightest part reaches about 98% of the colour near thick strokes) */
    unsigned glow_colour;     /* 0xRRGGBB */
    char font[128];           /* this line's own font file (the pack's `font=`; empty: the pictures style's) */
    float stretch;            /* its own horizontal stretch (`font_stretch=`; 0: the style's) */
    float embolden;           /* its own weight offset in ems (`font_embolden=`), used when embolden_set */
    int embolden_set;
} pc_ui_picture_line;
typedef struct {
    int image;                /* the line's glyph image (ui_upscale: pc_ui_text_image_*) */
    float x, y;               /* its top-left in PS1 pixels */
    int w, h;                 /* its texels */
    int col0, col1, row0, row1; /* the part of it this carrier draws (a wipe's slice of a scanline) */
} pc_ui_picture_quad;
/* The carrier whose command word is `command` draws `line` (the part [col0, col1) x [row0, row1) of its image; col1 <= col0: all). */
void pc_ui_text_picture_add(const void* command, const pc_ui_picture_line* line, int col0, int col1, int row0, int row1);
/* The image's box on screen for `line`, as the layout makes it (the caller sizes a wipe's slices by it); 0: the font cannot set it. */
int pc_ui_text_picture_extent(const pc_ui_picture_line* line, float* x, float* y, int* w, int* h);
/* `line`'s image without a carrier (the loading screen's record: ui_damage.h pc_ui_loading): its quad, the whole image; 0: the font cannot set it. A
 * line set before keeps its image (its job is found again). */
int pc_ui_text_picture_image(const pc_ui_picture_line* line, pc_ui_picture_quad* quad);
/* gpu_hw.c: the carrier sprite with this command word, texels and CLUT: its quad; 0: not a carrier (or too old). */
int pc_ui_text_picture_quad(const void* command, int u, int v, int w, int h, unsigned clut, pc_ui_picture_quad* quad);

/* Distance texels: what ui_text.c and button_prompts.c put in the 2D atlas
 * for text and icons (PS1 colours, 0..0xffff, are MMPX's), so the hardware
 * path draws them anti-aliased at whatever resolution they land on (the
 * shaders in gpu_hw.c and pc/shaders/vulkan/hw_frag.glsl decode them as
 * pc_ui_dist_colour does):
 *   bit 31     set: a distance texel
 *   bits 13-0  signed distance to the edge, PS1 pixels * 256 (positive inside)
 *   bit 30     direct colour: bits 28-14 a 5:5:5 colour, bit 29 its STP bit
 *   else       bits 29-28 PC_UI_DIST_*, bit 27 a label's outline, bits 26-23
 *              the CLUT index at full coverage (hi), bits 22-19 at the edge
 *              (lo; a label's outline index), bits 18-14 lettering's em in
 *              PS1 pixels (0: not lettering; stem darkening)
 * RAMP: coverage 0..1 picks CLUT index lo..hi (the original glyph's ramp),
 * the coverage its alpha. OUTLINED: that ramp inside a one-pixel outline of
 * CLUT index 1 (the outline's outer edge the alpha). LABEL: outline colour
 * lo (when bit 27) blended into body colour hi by coverage. SOFT (bit 30
 * clear): bits 27-14 a colour (r 5, g 5, b 4 bits), the distance bits an
 * alpha (0.5 + d / 64), for a glow's halo. */
enum { PC_UI_DIST_RAMP = 0, PC_UI_DIST_OUTLINED = 1, PC_UI_DIST_LABEL = 2, PC_UI_DIST_SOFT = 3 };
#define PC_UI_DIST_FAR (-32.0f) /* PS1 pixels: the farthest distance kept */
uint32_t pc_ui_dist_texel(float d, int mode, int lo, int hi, int outlined);
/* A lettering texel: as pc_ui_dist_texel with the glyph's em (PS1 pixels, rounded, 1..31) in bits 18-14, which sizes its stem
 * darkening (the other texels, icons and emotes, carry 0: none). */
uint32_t pc_ui_dist_text(float d, int mode, int lo, int hi, int outlined, float em);
uint32_t pc_ui_dist_direct(float d, uint16_t colour);
/* A soft texel (mode 3: a glow's halo): a colour (5:5:4 bits) and its own alpha 0..1, not an edge; the shaders and pc_ui_dist_colour read the alpha from
 * the distance bits as 0.5 + d / 64. */
uint32_t pc_ui_dist_soft(float alpha, uint16_t colour);
static inline float pc_ui_dist_of(uint32_t t)
{
    return (t >> 31) ? (float)((int32_t)(t << 18) >> 18) / 256.0f : PC_UI_DIST_FAR;
}
/* The PS1 colour (0: none) and coverage of distance texel `t` drawn with
 * edges `width` PS1 pixels wide, its distance `d` (sampled between texels;
 * pc_ui_dist_of for the texel's own), through CLUT `lut`. */
uint16_t pc_ui_dist_colour(uint32_t t, float d, const uint16_t* lut, float width, float* coverage);
/* Distance texels into PS1 colours in place (tests: RPC ui_text render,
 * button_prompts masks): as drawn at `factor` texels a PS1 pixel, those
 * covered more than `least` (< 0: as the glyphs were before they were drawn
 * anti-aliased, a fiftieth, a quarter for icons). */
void pc_ui_text_resolve(pc_tex_view view, unsigned clut, uint32_t* texels, int count, int factor, float least);

/* Icons from any TrueType file (button_prompts.c): the glyph's signed
 * distance field, made at first use and kept (NULL when the font or the
 * glyph is missing: *missing 1). Its box (x0, bottom, x1, top) and
 * distances are field pixels (positive inside; y up from the baseline). */
typedef struct pc_ui_icon pc_ui_icon;
const pc_ui_icon* pc_ui_icon_glyph(const char* font_path, unsigned codepoint, int* missing);
void pc_ui_icon_box(const pc_ui_icon* icon, float box[4]);
float pc_ui_icon_distance(const pc_ui_icon* icon, float x, float y);

#ifdef __cplusplus
}
#endif
#endif
