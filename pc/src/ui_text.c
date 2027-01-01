/* Modern typography for the game's text (ui_text.h; README "2D / UI").
 *
 * The game draws text as textured 2D primitives from its glyph pages, and
 * gpu_hw.c hands every 2D region to the 2D atlas (ui_upscale.c). Here a
 * region is recognised as a glyph by its page, CLUT and texel rectangle:
 *
 *   dialogue  font page (832, 0), 4-bit, CLUT row 222, 12 x 12 cells,
 *             glyphs 189-377 (talk bubbles' hand-lettered capitals)
 *   menu      the same page, glyphs 0-188 (menus, item names, the
 *             information box; menu rows come as 12 x 1 strips)
 *   info      the field UI page (768, 0), CLUT (864, 223), rows 76-95:
 *             wide outlined capitals (RISK ZERO, COMMAND, NEXT), found
 *             through the game's own tables of its widths and positions
 *   digits    the same page, CLUT (832, 223): the HUD numbers, 6 x 10 and
 *             7 x 12 boxes from row 0; the large ones also as the 8 x 12
 *             quads of the numbers that pop up in battle (damage, heal, MP)
 *
 * and its texels are drawn again at the atlas's resolution from the
 * style's font: a signed distance field per glyph (stb_truetype, made at
 * first use and kept), placed on the original glyph box with the
 * original's baseline and cap height (measured on its H, small capitals on
 * its x) and centred on the original glyph's ink, then mapped through the
 * original glyph's own CLUT ramp (coverage 0..1 -> CLUT index 1..max, or
 * 2..max inside a one-pixel outline of index 1), so colours, brightness,
 * gradients, translucency and the colour key are the game's. Line breaks and
 * timing never change. With ui_text_layout glyph (line is the default) the
 * positions and advances do not either (each glyph in its original cell,
 * descenders below it); with line dialogue and menu text is set string by
 * string with the font's own spacing ("string-level layout" below). Characters a font lacks, and the
 * pictographs (button symbols, arrows, notes), stay original.
 *
 * Words the game draws as pictures (HP, MP, COMMAND, MENU, INFORMATION,
 * BATTLE MODE, ...: ui_labels.h, by page, box and hash) are set in the labels
 * style in the word's original box and colours ("fixed labels" below); the
 * battle's status words (SLOW!, 3 CHAINS) as whole words in the status style
 * ("status words"). Every style field is a setting ("settings" below). */
#define _POSIX_C_SOURCE 200809L
#include "tex_provider.h"
#include "psx_types.h"
#include "ui_text.h"
#include "ui_draw_settings.h"
#include "draw_items.h"
#include "snapshot.h"
#include "ui_labels.h"
#include "ui_msdf.h"
#include "glyph_worker.h"
#include "button_prompts.h"
#include <math.h>
#include <pthread.h>
#include <stddef.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "imstb_truetype.h"

int pc_ui_text = PC_UI_TEXT_FONT; /* real typography by default; original keeps the PS1 glyphs */
const char* const pc_ui_text_names[2] = { "original", "font" };
unsigned pc_ui_text_generation = 1;

/* Defaults: the fonts picked from pc/tools/font_match.py's rankings (OFL or Apache
 * 2.0, vendored in pc/third_party/fonts; THIRD_PARTY.md) with the placement it fitted.
 * The HUD's digit boxes are narrow (5 texels of ink between outlines) and old-style
 * figures are round: fitted to the original's height the large size (7 x 12) would
 * be condensed to about 0.6 of the font's own width (stretched tall), the small one
 * (6 x 10) to about 0.75. DIGITS_ASPECT keeps both at least this proportion (the
 * large ones a little shorter instead; font_match.py digits). */
#define DIGITS_ASPECT 0.78f
/* The last column (match_strokes) is stroke matching's (stroke_match): on for the text and label faces, whose thin
 * standing strokes read pale beside their stems (Asap Condensed Bold's w); off for Alegreya (the digits, the pictures),
 * a face whose thin and thick strokes are its design. */
#define STYLE_DEFAULTS                                                                                           \
    {                                                                                                            \
        { "dialogue", "pc/third_party/fonts/PermanentMarker/PermanentMarker-Regular.ttf", 1.02f, 0.12f, -0.02f, \
            0.0f, 1, 0, 1.0f, 0.0f, 0.0f, 1 },                                                                   \
        { "menu", "pc/third_party/fonts/AsapCondensed/AsapCondensed-Bold.ttf", 1.18f, 0.0f, -0.02f, 0.0f, 0, 0, \
            1.0f, 0.0f, 0.0f, 1 },                                                                               \
        { "info", "pc/third_party/fonts/ChakraPetch/ChakraPetch-Bold.ttf", 1.26f, 0.0f, 0.0f, 0.0f, 0, 1, 1.0f, \
            1.0f, 0.0f, 1 },                                                                                     \
        { "digits", "pc/third_party/fonts/Alegreya/Alegreya[wght].ttf", 1.07f, 0.0f, 0.02f, DIGITS_ASPECT, 0, 1, \
            1.0f, 1.0f, 0.0f, 0 },                                                                               \
        { "status", "pc/third_party/fonts/ChakraPetch/ChakraPetch-Bold.ttf", 1.26f, 0.0f, 0.0f, 0.0f, 0, 1,     \
            1.0f, 1.0f, 0.02f, 1 },                                                                              \
        { "labels", "pc/third_party/fonts/ChakraPetch/ChakraPetch-Bold.ttf", 1.26f, 0.0f, 0.0f, 0.0f, 0, 1,     \
            1.0f, 1.0f, 0.0f, 1 },                                                                               \
        { "pictures", "pc/third_party/fonts/Alegreya/Alegreya[wght].ttf", 1.0f, 0.0f, 0.02f, 0.0f, 0, 0,        \
            1.0f, 0.0f, 0.0f, 0 },                                                                               \
    }
/* Image ids of the pictures' lines (below, after the status words' and the small-capital words' ids). */
#define PICTURE_JOBS 256
#define PICTURE_IMAGE_BASE ((1 << 20) + 16 * 24 + 64 * 24)
pc_ui_text_style pc_ui_text_styles[PC_UI_TEXT_STYLES] = STYLE_DEFAULTS;
static const pc_ui_text_style defaults[PC_UI_TEXT_STYLES] = STYLE_DEFAULTS; /* (settings save what differs) */

/* The game's character set for glyph indices 0..0xBB of a font table
 * (tools/etc/vsString.py); 0: not drawn from a font (pictographs, unused). */
static const uint16_t charset[189] = {
    '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'A', 'B', 'C', 'D', 'E', 'F', /* 0x00 */
    'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', /* 0x10 */
    'W', 'X', 'Y', 'Z', 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', /* 0x20 */
    'm', 'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z', 0x152, 0xC0, /* 0x30 */
    0xC1, 0xC2, 0xC4, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF, 0xD2, 0xD3, 0xD4, 0xD6, /* 0x40 */
    0xD9, 0xDA, 0xDB, 0xDC, 0xDF, 0x153, 0xE0, 0xE1, 0xE2, 0xE4, 0xE7, 0xE8, 0xE9, 0xEA, 0xEB, 0xEC, /* 0x50 */
    0xED, 0xEE, 0xEF, 0xF2, 0xF3, 0xF4, 0xF6, 0xF9, 0xFA, 0xFB, 0xFC, 0, 0, 0, 0, 0, /* 0x60 */
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, /* 0x70 */
    0, 0, 0, 0, 0, 0, 0x201E, 0, 0, 0, 0, 0, 0xB7, 0x2014, 0, 0, /* 0x80: „ ‼ ≠ ≦ ≧ ÷ · — ⋯ space */
    '!', '"', '#', '$', '%', '&', '\'', '(', ')', '=', '@', '[', ']', ';', ':', ',', /* 0x90 */
    '.', '/', '\\', '<', '>', '?', '_', '-', '+', '*', '`', '{', '}', 0, 0, 0, /* 0xA0: ♪ △ □ */
    0, 0, 0, 0, 0, 0, 0, 0, 0, '~', 0, 0, 0 /* 0xB0: ○ × ← → ↑ ↓ Lv. ★ ◼ ~ */
};

/* A game string as UTF-8 (ui_text.h; control bytes as tools/etc/vsString.py
 * decodes them). */
int pc_ui_text_decode(const unsigned char* text, int max_bytes, char* out, int out_size)
{
    int n = 0, i = 0;
    if (out_size <= 0)
        return 0;
    while (text && i < max_bytes) {
        unsigned c = text[i++], cp = 0;
        if (c == 0xE7)
            break;
        if (c == 0x8F || c == 0xE8) {
            cp = ' ';
        } else if (c == 0xFA) {
            cp = ' ';
            ++i; /* the spacing's operand */
        } else if (c >= 0xEC && c != 0xFC) {
            ++i; /* functions and Japanese tables: one operand byte, nothing drawn here (0xFC has none) */
        } else if (c < sizeof charset / sizeof charset[0]) {
            cp = charset[c];
        }
        if (!cp || (cp == ' ' && (n == 0 || out[n - 1] == ' ')))
            continue; /* not a character (0xEB padding, pictographs), or a repeated blank */
        char u[3];
        int len = 1;
        if (cp < 0x80) {
            u[0] = (char)cp;
        } else if (cp < 0x800) {
            u[0] = (char)(0xC0 | cp >> 6), u[1] = (char)(0x80 | (cp & 0x3F)), len = 2;
        } else {
            u[0] = (char)(0xE0 | cp >> 12), u[1] = (char)(0x80 | (cp >> 6 & 0x3F)), u[2] = (char)(0x80 | (cp & 0x3F)),
            len = 3;
        }
        if (n + len >= out_size)
            break;
        memcpy(out + n, u, (size_t)len);
        n += len;
    }
    while (n > 0 && out[n - 1] == ' ')
        --n;
    out[n] = 0;
    return n;
}

/* ---- distance texels (ui_text.h) ---- */

static uint32_t dist_bits(float d)
{
    long q = lrintf(fminf(fmaxf(d, PC_UI_DIST_FAR), -PC_UI_DIST_FAR - 1.0f / 256.0f) * 256.0f);
    return (uint32_t)q & 0x3fffu;
}
uint32_t pc_ui_dist_texel(float d, int mode, int lo, int hi, int outlined)
{
    return 0x80000000u | (uint32_t)(mode & 3) << 28 | (outlined ? 1u << 27 : 0) | (uint32_t)(hi & 15) << 23
         | (uint32_t)(lo & 15) << 19 | dist_bits(d);
}
uint32_t pc_ui_dist_text(float d, int mode, int lo, int hi, int outlined, float em)
{
    long e = lrintf(fminf(fmaxf(em, 1.0f), 31.0f));
    return pc_ui_dist_texel(d, mode, lo, hi, outlined) | (uint32_t)e << 14;
}
uint32_t pc_ui_dist_direct(float d, uint16_t colour)
{
    return 0xc0000000u | (uint32_t)(colour >> 15) << 29 | (uint32_t)(colour & 0x7fff) << 14 | dist_bits(d);
}

uint32_t pc_ui_dist_soft(float alpha, uint16_t colour)
{
    unsigned r = colour & 31, g = colour >> 5 & 31, b = (colour >> 10 & 31) >> 1;
    if (!(r | g | b))
        r = 1; /* (0 is the colour key) */
    return 0x80000000u | (uint32_t)PC_UI_DIST_SOFT << 28 | (r | g << 5 | b << 10) << 14 | dist_bits((alpha - 0.5f) * 64.0f);
}

static float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
/* As the shaders: colours mixed in 5-bit steps (blend555, below). */
static uint16_t blend555(uint16_t a, uint16_t b, float t);
/* Stem darkening (ui_text.h): 0.5 output pixels at 24 pixels per em and below, none from 72 up (the defaults keep text the
 * size of a 4K window's untouched). */
#define STEM_DARKENING_DEFAULT 0.5f
#define DARKEN_FULL_DEFAULT 24.0f
#define DARKEN_NONE_DEFAULT 72.0f
float pc_ui_text_stem_darkening = STEM_DARKENING_DEFAULT, pc_ui_text_darken_full = DARKEN_FULL_DEFAULT;
float pc_ui_text_darken_none = DARKEN_NONE_DEFAULT;
void pc_ui_text_darkening(float out[3])
{
    out[0] = PC_UI_DRAW_SETTING(stem_darkening, pc_ui_text_stem_darkening);
    out[1] = PC_UI_DRAW_SETTING(darken_full, pc_ui_text_darken_full);
    out[2] = PC_UI_DRAW_SETTING(darken_none, pc_ui_text_darken_none);
}
float pc_ui_text_darken_shift(uint32_t t, float width, const float darkening[3])
{
    unsigned em = t >> 14 & 31;
    if (!(t >> 31) || (t >> 30 & 1) || (t >> 28 & 3) == PC_UI_DIST_SOFT || !em || darkening[0] <= 0 || width <= 0)
        return 0.0f;
    float k = clamp01((darkening[2] - (float)em / width) / fmaxf(darkening[2] - darkening[1], 1e-3f));
    return 0.5f * darkening[0] * k * width;
}

uint16_t pc_ui_dist_colour(uint32_t t, float d, const uint16_t* lut, float width, float* coverage)
{
    float body = clamp01(0.5f + d / width), outer = clamp01(0.5f + (d + 1.0f) / width);
    *coverage = body;
    if (!(t >> 31))
        return (uint16_t)t;
    if (t >> 30 & 1) /* direct */
        return (uint16_t)((t >> 14 & 0x7fff) | (t >> 29 & 1) << 15);
    int mode = (int)(t >> 28 & 3), hi = (int)(t >> 23 & 15), lo = (int)(t >> 19 & 15);
    if (mode == PC_UI_DIST_SOFT) {
        unsigned r = t >> 14 & 31, g = t >> 19 & 31, b4 = t >> 24 & 15;
        *coverage = clamp01(0.5f + d / 64.0f);
        return (uint16_t)(r | g << 5 | (b4 << 1 | b4 >> 3) << 10);
    }
    if (mode == PC_UI_DIST_LABEL) {
        if (!(t >> 27 & 1))
            return lut[hi];
        *coverage = outer;
        return blend555(lut[lo], lut[hi], body);
    }
    uint16_t b = lut[lo + (int)floorf(body * (float)(hi - lo) + 0.5f)];
    if (mode == PC_UI_DIST_RAMP)
        return b;
    *coverage = outer;
    return blend555(lut[1], b, body);
}

void pc_ui_text_resolve(pc_tex_view view, unsigned clut, uint32_t* texels, int count, int factor, float least)
{
    uint16_t lut[16];
    float darkening[3];
    pc_tex_clut(view, clut, 0, lut);
    pc_ui_text_darkening(darkening);
    for (int i = 0; i < count; i++) {
        float c, width = 1.0f / (float)factor;
        uint32_t t = texels[i];
        if (!(t >> 31))
            continue;
        uint16_t colour = pc_ui_dist_colour(t, pc_ui_dist_of(t) + pc_ui_text_darken_shift(t, width, darkening), lut, width, &c);
        if (!(t >> 30 & 1) && (t >> 28 & 3) == PC_UI_DIST_SOFT) { /* (a halo has no colour-keyed form: this atlas draws none) */
            texels[i] = 0;
            continue;
        }
        texels[i] = c > (least >= 0 ? least : (t >> 30 & 1) ? 0.249f : 0.02f) ? colour : 0;
    }
}

/* An outlined texel's distance for an outline `stroke` PS1 pixels wide: the
 * shaders draw the outline's outer edge at -1 (the originals' one pixel),
 * so the distance outside the body is mapped to put the stroke's outer edge
 * there, its last half pixel unscaled (the anti-aliased edge stays one
 * output pixel wide); inside, as it is. */
static float stroke_distance(float d, float stroke)
{
    if (d >= 0 || stroke == 1.0f || stroke <= 0)
        return d;
    if (stroke < 1.0f)
        return d / stroke;
    float knee = 0.5f - stroke;
    return d <= knee ? d + stroke - 1.0f : d * 0.5f / (stroke - 0.5f);
}

/* Tunables over the styles (settings; ui_text.h). */
#define WORD_SPACE_DEFAULT 1.5f
#define EDGE_MARGIN_DEFAULT 0.15f
#define DESCENDER_LIFT_DEFAULT 1.0f
#define WORD_GAP_DEFAULT 3.0f
float pc_ui_text_word_space = WORD_SPACE_DEFAULT, pc_ui_text_edge_margin = EDGE_MARGIN_DEFAULT;
float pc_ui_text_word_gap = WORD_GAP_DEFAULT; /* PS1 pixels of blank ink a space the game left keeps at least (line layout) */
float pc_ui_text_descender_lift = DESCENDER_LIFT_DEFAULT;
/* Line layout's limits (ui_text.h): none on a string's end but its box (a negative slack), 0.5 pixels of blank ink between neighbours'
 * letters, 1 pixel kept from the box's edge, 4 pixels past the game's ink where no box is known, 1.5 and 8 pixels for deciding a
 * string's alignment. */
#define LINE_SLACK_DEFAULT -1.0f
#define MIN_GAP_DEFAULT 0.5f
#define BOX_MARGIN_DEFAULT 1.0f
#define UNBOXED_ROOM_DEFAULT 4.0f
#define ALIGN_TOLERANCE_DEFAULT 1.5f
#define ALIGN_EDGE_DEFAULT 8.0f
float pc_ui_text_line_slack = LINE_SLACK_DEFAULT, pc_ui_text_min_gap = MIN_GAP_DEFAULT, pc_ui_text_box_margin = BOX_MARGIN_DEFAULT;
float pc_ui_text_unboxed_room = UNBOXED_ROOM_DEFAULT, pc_ui_text_align_tolerance = ALIGN_TOLERANCE_DEFAULT;
float pc_ui_text_align_edge = ALIGN_EDGE_DEFAULT;
/* Small-capital words (info_words, below): on; the PS1 pixels a word set in
 * the font may run past the game's before it is condensed; the most tracking
 * (PS1 pixels between two letters) that widens a narrower word towards the
 * game's width (the rest is centred). */
#define INFO_WORDS_DEFAULT 1.0f
#define INFO_SLACK_DEFAULT 0.5f
#define INFO_TRACKING_DEFAULT 0.75f
float pc_ui_text_info_words = INFO_WORDS_DEFAULT, pc_ui_text_info_slack = INFO_SLACK_DEFAULT;
float pc_ui_text_info_tracking = INFO_TRACKING_DEFAULT;

static void text_field_default(void)
{
    static int done;
    if (done)
        return;
    done = 1;
    const char* option = getenv("ROOD_UI_TEXT_FIELD");
    if (option && *option)
        pc_ui_text_field = strcmp(option, "sdf") != 0;
}

void pc_ui_text_capture(pc_ui_draw_settings* out)
{
    text_field_default();
    out->text_field = pc_ui_text_field;
    out->text_generation = pc_ui_text_generation;
    memcpy(out->styles, pc_ui_text_styles, sizeof out->styles);
    out->bubble_align = pc_ui_text_bubble_align;
    out->word_space = pc_ui_text_word_space;
    out->edge_margin = pc_ui_text_edge_margin;
    out->word_gap = pc_ui_text_word_gap;
    out->descender_lift = pc_ui_text_descender_lift;
    out->line_slack = pc_ui_text_line_slack;
    out->min_gap = pc_ui_text_min_gap;
    out->box_margin = pc_ui_text_box_margin;
    out->unboxed_room = pc_ui_text_unboxed_room;
    out->align_tolerance = pc_ui_text_align_tolerance;
    out->align_edge = pc_ui_text_align_edge;
    out->info_words = pc_ui_text_info_words;
    out->info_slack = pc_ui_text_info_slack;
    out->info_tracking = pc_ui_text_info_tracking;
    out->stem_darkening = pc_ui_text_stem_darkening;
    out->darken_full = pc_ui_text_darken_full;
    out->darken_none = pc_ui_text_darken_none;
    out->icon_height = pc_ui_text_icon_height, out->icon_weight = pc_ui_text_icon_weight;
    out->stroke_match = pc_ui_text_stroke_match, out->stroke_match_cap = pc_ui_text_stroke_match_cap;
    out->stroke_match_angle = pc_ui_text_stroke_match_angle;
    out->text_scale = pc_ui_text_scale();
}

/* ---- fonts and glyph distance fields ---- */

#define SDF_EM 64   /* distance field pixels per em (cap height ~45: upsampled smoothly at 8x) */
#define SDF_PAD 16  /* field reaches this many of its pixels outside the outline (> one original pixel) */
#define SDF_SCALE (127.0f / SDF_PAD)
#define MSDF_NEAR PC_MSDF_NEAR /* field pixels outside the edge where the median is the distance, then blended to the exact one over as many */

/* What an outlined glyph needs beside its body inside the box it is drawn
 * in: the stroke, its anti-aliased edge (ui_text_edge_margin) and the
 * embolden's growth (PS1 pixels at scale s, PS1 pixels per field pixel). */
static float outline_room(const pc_ui_text_style* st, float s)
{
    float stroke = st->outline ? st->stroke : 0.0f;
    return stroke + PC_UI_DRAW_SETTING(edge_margin, pc_ui_text_edge_margin) + fmaxf(st->embolden, 0.0f) * SDF_EM * s;
}

typedef struct {
    char path[256];
    unsigned char* data;
    stbtt_fontinfo info;
    float scale; /* font units -> field pixels */
    int ok;
} font_file;
#define MAX_FONTS 64 /* the defaults and any tried through the settings (kept until exit) */
static font_file fonts[MAX_FONTS];
/* Each style's original cap height (its reference glyph's ink, PS1 pixels) as last measured from VRAM (0: not yet). */
static float original_cap[PC_UI_TEXT_STYLES];
float pc_ui_text_original_cap(int style)
{
    return style >= 0 && style < PC_UI_TEXT_STYLES ? original_cap[style] : 0.0f;
}
static int font_count;

typedef struct {
    uint32_t key;       /* style << 24 | codepoint (0: empty) */
    unsigned char* sdf; /* NULL: the font lacks it */
    unsigned char* msdf; /* ui_text_field msdf: the same field in three channels (ui_msdf.h), their median the distance; NULL: sdf's */
    int w, h, xoff, yoff;
    float x0, x1, top, bottom; /* outline box in field pixels (y up from the baseline) */
    float* profile;            /* ui_text_layout line: per field row from profile_y0 up, the ink's left and
                                * right (pairs; left > right: no ink), made at first use */
    int profile_y0, profile_rows;
    int from_worker; /* made ahead of use by the glyph worker (else at first use, here) */
    float thin;      /* its thinner standing strokes' width, field pixels (stroke_thin; -1: none), measured at thin_rule */
    float thin_rule; /* ... the steepness and x-height it was measured at (0: not yet) */
} glyph_field;
#define GLYPH_SLOTS 2048
static glyph_field glyphs[GLYPH_SLOTS];
static int glyph_count;
static unsigned glyph_generation;
static pc_ui_text_stats stats;

static font_file* font_for(const char* path)
{
    for (int i = 0; i < font_count; i++)
        if (!strcmp(fonts[i].path, path))
            return fonts[i].ok ? &fonts[i] : NULL;
    if (font_count == MAX_FONTS) {
        static int warned;
        if (!warned++)
            fprintf(stderr, "[ui] ui_text: more than %d fonts tried: %s stays original\n", MAX_FONTS, path);
        return NULL;
    }
    font_file* f = &fonts[font_count++];
    memset(f, 0, sizeof *f);
    snprintf(f->path, sizeof f->path, "%s", path);
    FILE* file = fopen(path, "rb");
    long size = 0;
    if (file && !fseek(file, 0, SEEK_END) && (size = ftell(file)) > 0 && !fseek(file, 0, SEEK_SET)) {
        f->data = malloc((size_t)size);
        if (f->data && fread(f->data, 1, (size_t)size, file) == (size_t)size) {
            int offset = stbtt_GetFontOffsetForIndex(f->data, 0);
            f->ok = offset >= 0 && stbtt_InitFont(&f->info, f->data, offset);
        }
    }
    if (file)
        fclose(file);
    if (!f->ok) {
        fprintf(stderr, "[ui] ui_text: cannot load font %s: those glyphs stay original\n", path);
        free(f->data);
        f->data = NULL;
        return NULL;
    }
    f->scale = stbtt_ScaleForMappingEmToPixels(&f->info, SDF_EM);
    ++stats.fonts;
    return f;
}

static void drop_glyphs(void)
{
    for (int i = 0; i < GLYPH_SLOTS; i++)
        if (glyphs[i].sdf) {
            stbtt_FreeSDF(glyphs[i].sdf, NULL);
            free(glyphs[i].msdf);
            free(glyphs[i].profile);
        }
    memset(glyphs, 0, sizeof glyphs);
    glyph_count = 0;
    stats.glyphs = 0;
}

/* The glyph's three-channel field (ui_msdf.h) in the pixels its single-channel one has (the bytes stbtt_GetGlyphSDF made,
 * g->w x g->h from g->xoff, g->yoff), from the same outline; NULL when the generator cannot take it. */
static unsigned char* msdf_of(const stbtt_fontinfo* info, float scale, int index, const glyph_field* g)
{
    int ix0, iy0, ix1, iy1;
    stbtt_GetGlyphBitmapBoxSubpixel(info, index, scale, scale, 0.0f, 0.0f, &ix0, &iy0, &ix1, &iy1);
    ix0 -= SDF_PAD, iy0 -= SDF_PAD, ix1 += SDF_PAD, iy1 += SDF_PAD;
    if (ix0 != g->xoff || iy0 != g->yoff || ix1 - ix0 != g->w || iy1 - iy0 != g->h)
        return NULL;
    stbtt_vertex* vertices = NULL;
    int count = stbtt_GetGlyphShape(info, index, &vertices);
    unsigned char* field = NULL;
    if (count > 0 && sizeof(stbtt_vertex) == sizeof(pc_msdf_vertex))
        field = pc_msdf_glyph((const pc_msdf_vertex*)vertices, count, scale, ix0, iy0, ix1, iy1, SDF_PAD, 128, SDF_SCALE, g->sdf,
            PC_MSDF_AGREE, 2.0f * MSDF_NEAR);
    if (vertices)
        stbtt_FreeShape(info, vertices);
    return field;
}

static const glyph_field* field_of(int slot, const char* font, unsigned codepoint);
/* The style's field of `codepoint` (NULL: no font, or the font lacks it). */
static const glyph_field* field(int style, unsigned codepoint)
{
    return field_of(style, PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[style].font, codepoint);
}

/* Stroke matching (ui_text_stroke_match; a style's match_strokes, STYLE_DEFAULTS): a glyph whose thinner standing strokes are thinner than its style's
 * stems (the reference glyph H's) is emboldened by that much of half the difference, each side, at most ui_text_stroke_match_cap of
 * an em. The same rule for every glyph, from its own outline: a w's inner diagonals (about half an n's stem in Asap Condensed Bold,
 * thinned again by the stretch and a negative embolden) come nearer the stems beside them; a letter of stems alone is unchanged.
 * Only standing strokes (upright or slanted, at least ui_text_stroke_match_angle degrees from the horizontal) are compared: a type's
 * horizontals are thinner than its stems by design (the hyphen, the bars of e, t, f, A stay as they are), and only across the middle
 * of the x-height (a comma, a full stop, quotes have no ink there). */
#define STROKE_MATCH_DEFAULT 0.25f
#define STROKE_MATCH_CAP_DEFAULT 0.03f
#define STROKE_MATCH_ANGLE_DEFAULT 30.0f
float pc_ui_text_stroke_match = STROKE_MATCH_DEFAULT, pc_ui_text_stroke_match_cap = STROKE_MATCH_CAP_DEFAULT,
      pc_ui_text_stroke_match_angle = STROKE_MATCH_ANGLE_DEFAULT;
/* The width of a field's thinner standing strokes (field pixels; -1: none): across each field row of the middle two fifths of the
 * x-height `x_height` (field pixels above the baseline), each stroke the row crosses, if the row's cut through it is no longer than a
 * stroke `angle` degrees from the horizontal would make it, as twice the deepest distance inside it (a slanted stroke's own width, not
 * the row's cut); their lower quartile. */
static float stroke_thin(glyph_field* g, float x_height, float angle)
{
    const float rule = angle * 1000.0f + x_height;
    if (g->thin_rule == rule)
        return g->thin;
    g->thin_rule = rule, g->thin = -1.0f;
    if (!g->sdf || x_height <= 0.0f)
        return g->thin;
    const float longest = 1.0f / sinf(fmaxf(angle, 1.0f) * 3.14159265f / 180.0f); /* (a row's cut over the stroke's width) */
    float widths[512];
    int n = 0;
    /* (a field row iy is at y = -(iy + yoff) - 0.5 above the baseline: distance_at) */
    const int top = (int)ceilf(-0.7f * x_height - g->yoff - 0.5f), bottom = (int)floorf(-0.3f * x_height - g->yoff - 0.5f);
    for (int y = top < 0 ? 0 : top; y <= bottom && y < g->h && n < 512; y++) {
        float deepest = 0.0f;
        int run = 0;
        for (int x = 0; x <= g->w && n < 512; x++) {
            int v = x < g->w ? g->sdf[y * g->w + x] : 0;
            if (v > 128)
                deepest = fmaxf(deepest, (v - 128) / SDF_SCALE), ++run;
            else if (run) {
                if (run <= longest * 2.0f * deepest + 1.0f) /* (standing: a horizontal's cut is far longer than it is thick) */
                    widths[n++] = 2.0f * deepest;
                deepest = 0.0f, run = 0;
            }
        }
    }
    if (!n)
        return g->thin;
    for (int i = 1; i < n; i++) /* (sorted: a few hundred at most) */
        for (int j = i; j > 0 && widths[j - 1] > widths[j]; j--) {
            float t = widths[j];
            widths[j] = widths[j - 1], widths[j - 1] = t;
        }
    return g->thin = widths[n / 4];
}
/* The embolden stroke matching adds to a glyph of `style` (field pixels each side; 0: off, the style's match_strokes off, or as thick
 * as the stems). */
static float stroke_match(int style, const glyph_field* f)
{
    const float match = PC_UI_DRAW_SETTING(stroke_match, pc_ui_text_stroke_match);
    if (match <= 0.0f || !f || !PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[style].match_strokes)
        return 0.0f;
    glyph_field* ref = (glyph_field*)field(style, 'H');
    const glyph_field* x = field(style, 'x');
    const float angle = PC_UI_DRAW_SETTING(stroke_match_angle, pc_ui_text_stroke_match_angle), x_height = x ? x->top : 0.0f;
    const float stem = ref ? stroke_thin(ref, x_height, angle) : -1.0f, thin = stroke_thin((glyph_field*)f, x_height, angle);
    if (stem <= 0.0f || thin <= 0.0f || thin >= stem)
        return 0.0f;
    return fminf(match * (stem - thin) * 0.5f, PC_UI_DRAW_SETTING(stroke_match_cap, pc_ui_text_stroke_match_cap) * SDF_EM);
}

/* The field of `codepoint` in `f` made into *g (g->sdf NULL: the font lacks it), with `msdf` its three channels too; *ms
 * what it took. The one function fields are made with, at first use on the render thread and ahead of use on the glyph
 * worker (glyph_worker.h): from the font (read only) and these arguments alone, so a field is the same bytes whichever
 * made it. */
static void field_make(const font_file* f, unsigned codepoint, int msdf, glyph_field* g, double* ms)
{
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int index = stbtt_FindGlyphIndex(&f->info, (int)codepoint), x0, y0, x1, y1;
    if (index && stbtt_GetGlyphBox(&f->info, index, &x0, &y0, &x1, &y1)) {
        g->sdf = stbtt_GetGlyphSDF(&f->info, f->scale, index, SDF_PAD, 128, SDF_SCALE, &g->w, &g->h, &g->xoff, &g->yoff);
        if (g->sdf) {
            if (msdf) /* (a glyph the generator cannot take keeps the single channel) */
                g->msdf = msdf_of(&f->info, f->scale, index, g);
            g->x0 = x0 * f->scale, g->x1 = x1 * f->scale, g->top = y1 * f->scale, g->bottom = y0 * f->scale;
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    *ms = (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
}

/* The table's slot for `key`: its own, else the empty one it goes in (key 0), else NULL (the table is as full as it gets). */
static glyph_field* glyph_slot(uint32_t key)
{
    unsigned s = (key * 2654435761u) >> 21 & (GLYPH_SLOTS - 1);
    for (int probe = 0; probe < GLYPH_SLOTS; probe++, s = (s + 1) & (GLYPH_SLOTS - 1)) {
        glyph_field* g = &glyphs[s];
        if (g->key == key)
            return g;
        if (!g->key)
            return glyph_count >= GLYPH_SLOTS * 3 / 4 ? NULL : g;
    }
    return NULL;
}

static void glyphs_follow_settings(void)
{
    if (!pc_ui_published_settings())
        text_field_default();
    if (glyph_generation != PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation)) {
        drop_glyphs();
        glyph_generation = PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation);
    }
}

/* The fields the worker made for this generation into the table. A glyph made at first use meanwhile keeps its slot
 * (the same bytes, glyph_worker.h) and the worker's is freed: one entry a key, written by this thread alone. */
static void warm_drop(void* made);
static void glyphs_take_made(void)
{
    pc_glyph_made made[64];
    int n;
    while ((n = pc_glyph_worker_take(made, 64, glyph_generation)) > 0)
        for (int i = 0; i < n; i++) {
            glyph_field* m = made[i].made;
            glyph_field* g = m ? glyph_slot(made[i].key) : NULL;
            if (!g || g->key) {
                if (m)
                    warm_drop(m);
                ++stats.fields_dropped;
                continue;
            }
            *g = *m, g->key = made[i].key, g->from_worker = 1;
            free(m);
            ++glyph_count;
            stats.field_ms += made[i].ms;
            stats.glyphs += g->sdf != NULL;
            ++stats.fields_worker;
        }
}

/* The field of `codepoint` in the font file `font`, cached under `slot` (a style, or PC_UI_TEXT_STYLES + the file's index for a font a line asks for). */
static const glyph_field* field_of(int slot, const char* font, unsigned codepoint)
{
    glyphs_follow_settings();
    uint32_t key = (uint32_t)(slot + 1) << 24 | (codepoint & 0xffffff);
    glyph_field* g = glyph_slot(key);
    if (g && !g->key) { /* (the worker may have it made) */
        glyphs_take_made();
        g = glyph_slot(key);
    }
    if (!g)
        return NULL;
    if (g->key)
        return g->sdf ? g : NULL;
    g->key = key;
    ++glyph_count;
    font_file* f = font_for(font);
    if (!f)
        return NULL;
    double ms;
    field_make(f, codepoint, PC_UI_DRAW_SETTING(text_field, pc_ui_text_field) == PC_UI_TEXT_FIELD_MSDF, g, &ms);
    stats.field_ms += ms;
    ++stats.fields_render;
    if (!g->sdf)
        return NULL;
    ++stats.glyphs;
    return g;
}

/* Signed distance (field pixels, positive inside) at field point (x, y),
 * x right from the origin and y up from the baseline. */
static float distance_at(const glyph_field* g, float x, float y)
{
    float fx = x - g->xoff - 0.5f, fy = -y - g->yoff - 0.5f;
    if (fx < 0 || fy < 0 || fx >= g->w - 1 || fy >= g->h - 1)
        return -1e4f; /* beyond the field: far outside */
    int ix = (int)fx, iy = (int)fy;
    float ax = fx - ix, ay = fy - iy;
    const unsigned char* p = g->sdf + iy * g->w + ix;
    if (!(p[0] | p[1] | p[g->w] | p[g->w + 1]))
        return -1e4f; /* the field's floor: at least SDF_PAD away */
    float top = p[0] + (p[1] - p[0]) * ax, bottom = p[g->w] + (p[g->w + 1] - p[g->w]) * ax;
    float plain = (top + (bottom - top) * ay - 128.0f) / SDF_SCALE;
    if (g->msdf) {
        /* The channels interpolated, their median the distance: a corner stays a corner at the glyph's edge. Outside a convex
         * corner the median is the distance to the edges' lines, not to the corner (it points: a stroke around an acute corner
         * a spike), so from MSDF_NEAR pixels out the exact distance (the single channel's) takes over, to the outline's
         * stroke: the edge sharp, the outline round. */
        const unsigned char *m = g->msdf + (iy * g->w + ix) * 3, *n = m + g->w * 3;
        float c[3];
        for (int k = 0; k < 3; k++) {
            float t = m[k] + (m[3 + k] - m[k]) * ax, b2 = n[k] + (n[3 + k] - n[k]) * ax;
            c[k] = t + (b2 - t) * ay;
        }
        float lo = fminf(c[0], c[1]), hi = fmaxf(c[0], c[1]);
        float median = (fmaxf(lo, fminf(hi, c[2])) - 128.0f) / SDF_SCALE;
        float away = fminf(fmaxf((-median - MSDF_NEAR) / MSDF_NEAR, 0.0f), 1.0f);
        return median + (plain - median) * away;
    }
    return plain;
}

/* ---- icons (button_prompts.c): any font's glyph, finer, kept until exit ---- */

#define ICON_EM 128 /* icons fill 16 x 16 sprites drawn at 8x: 128 pixels */
struct pc_ui_icon {
    glyph_field field;
    int font; /* index in fonts + 1 (0: empty slot) */
};
#define ICON_SLOTS 512
static struct pc_ui_icon icons[ICON_SLOTS];

const pc_ui_icon* pc_ui_icon_glyph(const char* font_path, unsigned codepoint, int* missing)
{
    font_file* f = font_for(font_path);
    *missing = 1;
    if (!f)
        return NULL;
    int font = (int)(f - fonts) + 1;
    unsigned s = ((unsigned)font * 40503u ^ codepoint * 2654435761u) & (ICON_SLOTS - 1);
    for (int probe = 0; probe < ICON_SLOTS; probe++, s = (s + 1) & (ICON_SLOTS - 1)) {
        struct pc_ui_icon* icon = &icons[s];
        if (icon->font == font && icon->field.key == codepoint) {
            *missing = !icon->field.sdf;
            return icon->field.sdf ? icon : NULL;
        }
        if (icon->font)
            continue;
        icon->font = font;
        icon->field.key = codepoint;
        int index = stbtt_FindGlyphIndex(&f->info, (int)codepoint), x0, y0, x1, y1;
        if (!index || !stbtt_GetGlyphBox(&f->info, index, &x0, &y0, &x1, &y1))
            return NULL;
        float scale = stbtt_ScaleForMappingEmToPixels(&f->info, ICON_EM);
        glyph_field* g = &icon->field;
        g->sdf = stbtt_GetGlyphSDF(&f->info, scale, index, SDF_PAD, 128, SDF_SCALE, &g->w, &g->h, &g->xoff, &g->yoff);
        if (!g->sdf)
            return NULL;
        g->x0 = x0 * scale, g->x1 = x1 * scale, g->top = y1 * scale, g->bottom = y0 * scale;
        *missing = 0;
        return icon;
    }
    return NULL;
}
void pc_ui_icon_box(const pc_ui_icon* icon, float box[4])
{
    box[0] = icon->field.x0, box[1] = icon->field.bottom, box[2] = icon->field.x1, box[3] = icon->field.top;
}
float pc_ui_icon_distance(const pc_ui_icon* icon, float x, float y) { return distance_at(&icon->field, x, y); }

/* ---- the game's glyphs ---- */

typedef struct {
    int style;
    unsigned codepoint;
    int box_u, box_v, box_w, box_h; /* the glyph's box in page texels */
    int advance;                    /* the game's advance (0: unknown) */
    int ref_u, ref_v, ref_w, ref_h; /* the style's reference glyph (H, or 0) for cap height and baseline */
    int small_u, small_v;           /* its small capital x (dialogue) */
    int threshold;                  /* CLUT index counted as ink */
    int symbol;                     /* a sign beside numbers: centred on the original's ink (no baseline of its own) */
    int popup;                      /* a battle number popup's glyph (BATTLE.PRG vs_battle_drawActorValueLabel: damage, heal, MP) */
    int picture;                    /* a cell of the font pages no font draws (a pictograph, codepoint its own, or a sign of the table no character
                                     * stands for, 0): a picture of its line, set as a glyph of its string (picture_metrics), its original drawn
                                     * where it is set */
} glyph_info;

/* Signs beside the HUD's numbers (ui_text_render's digits style): the memory
 * card screens' MAP:34% and TIME 09:41:35 (MENU7.PRG, TITLE.PRG) take their
 * ':' from the digits' page and their '%' (and the other signs a printer
 * draws there) from the info style's small capitals, drawn at once
 * (DrawPrim: pc_gpu_immediate) between the digits; the map screen's own
 * percentages, set in the small capitals throughout, go through the ordering
 * table and stay in the info style. Where the info style's own tables are
 * not loaded (the title), the signs' places in its page (the game's table,
 * BATTLE.PRG) are known here: */
static const struct {
    unsigned char code, u, v, w;
} info_signs[] = {
    { '%', 170, 76, 10 }, { ':', 224, 76, 4 }, { '/', 48, 76, 6 }, { '+', 162, 76, 8 },
    { '-', 154, 76, 7 }, { '.', 242, 86, 4 },
};
extern int pc_gpu_immediate __attribute__((weak)); /* boot_runtime.c: drawn by DrawPrim, not an ordering table */
static int immediate_as = -1; /* pc_ui_text_immediate: what a region is identified as drawn by, made again away from its draw (-1: now) */
int pc_ui_text_immediate(int as)
{
    const int now = &pc_gpu_immediate && pc_gpu_immediate;
    immediate_as = as;
    return now;
}
static int digits_sign(int code, int u, int v, int w, glyph_info* g)
{
    g->style = PC_UI_TEXT_DIGITS;
    g->codepoint = (unsigned)code;
    g->box_u = u, g->box_v = v, g->box_w = w, g->box_h = 10;
    g->advance = w;
    g->ref_u = 0, g->ref_v = 0, g->ref_w = 6, g->ref_h = 10; /* the small digits' 0 */
    g->threshold = 3;
    g->symbol = 1;
    return 1;
}

/* Not from the font: a disc the size and place of the original's (the HUD's
 * HP / MP separator), outlined like the digits. */
#define BULLET 0x2022u

static int page_index(pc_tex_view view, int page_x, int u, int v)
{
    return (int)pc_tex_layer(view, pc_tex_tpage4(page_x, 0))[(v & 255) * 256 + (u & 255)];
}
/* The CLUT index of a style's letters' bodies: the highest its reference glyph (H, the small digits' 0) uses. Every glyph of the style
 * is drawn up to it, not to its own original's highest: a thin letter's pixels (i, l, t, f, the comma) never reach the body's index, and
 * drawn to their own they were dimmer than the letters beside them; a pictograph's icon takes the text's colour. Colours that differ
 * (a dim row, a coloured word, fades) are the CLUT's, which every glyph keeps. */
static int body_index(pc_tex_view view, int page_x, int ref_u, int ref_v, int ref_w, int ref_h)
{
    int hi = 0;
    for (int y = 0; y < ref_h; y++)
        for (int x = 0; x < ref_w; x++) {
            int i = page_index(view, page_x, ref_u + x, ref_v + y);
            hi = i > hi ? i : hi;
        }
    return hi;
}
/* The game's small-capital tables (BATTLE.PRG's data, native objects the import link defines): 4-bit widths and page positions of ' '..'Z'. */
extern unsigned char vs_render_compactGlyphWidths[32], vs_render_compactGlyphIndices[0x3c], vs_battle_characterWidths[];
extern int pc_battle_overlay_loaded; /* main.c: slot 0 holds BATTLE.PRG, not TITLE or ENDING */
static int battle_resident(void) { return pc_battle_overlay_loaded; }
static const unsigned char* small_widths(void) { return vs_render_compactGlyphWidths; }
static const unsigned char* small_index(void) { return vs_render_compactGlyphIndices; }
static int small_find(int code, int* u, int* v, int* w)
{
    int c = code - 0x20;
    if (c < 0 || c >= 0x3b || c == 10)
        return 0;
    *w = (small_widths()[c >> 1] >> ((c << 2) & 4)) & 15;
    *u = small_index()[c] & 0xfe;
    *v = (small_index()[c] & 1) * 10 + 0x4c;
    return *w > 0;
}

/* The game's pictographs (0xAD..0xB8: ♪ △ □ ○ × ← → ↑ ↓ Lv. ★ ◼) as their codepoints (0: Lv., no one character). */
static const uint16_t pictograph_codepoint[12] = { 0x266A, 0x25B3, 0x25A1, 0x25CB, 0x00D7, 0x2190, 0x2192, 0x2191, 0x2193, 0, 0x2605, 0x25FC };

static int identify(unsigned tpage, unsigned clut, int u0, int v0, int u1, int v1, glyph_info* g)
{
    if ((tpage >> 7 & 3) != 0 || (tpage >> 4 & 1) != 0)
        return 0; /* 4-bit pages at y 0 */
    int page = (int)(tpage & 15), cx = (int)(clut & 63) * 16, cy = (int)(clut >> 6 & 511);
    memset(g, 0, sizeof *g);
    if (page == 13 && cy == 222 && cx >= 832 && cx < 960) {
        int col = u0 / 12, row = v0 / 12;
        if (u1 / 12 != col || v1 / 12 != row || col >= 21 || row >= 18)
            return 0;
        int index = row * 21 + col, table = index / 189, code = index % 189;
        unsigned cp = charset[code];
        if (!cp) { /* (a picture of its line: glyph_info's picture; the space is none) */
            if (code == 0x8F)
                return 0;
            g->picture = 1;
            cp = code >= 0xAD && code <= 0xB8 ? pictograph_codepoint[code - 0xAD] : 0;
        }
        g->style = table ? PC_UI_TEXT_DIALOGUE : PC_UI_TEXT_MENU;
        g->codepoint = cp;
        g->box_u = col * 12, g->box_v = row * 12, g->box_w = 12, g->box_h = 12;
        /* The game's advances (vs_battle_characterWidths): read where BATTLE.PRG is the overlay in its slot; the title's and the
         * ending's overlays hold other data there, which the original's address read took for no advance (0). */
        int advance = battle_resident() ? ((const unsigned char*)vs_battle_characterWidths)[index] : 0;
        g->advance = advance >= 3 && advance <= 12 ? advance : 0;
        int h = table * 189 + 0x11, x = table * 189 + 0x3b; /* H, x */
        g->ref_u = h % 21 * 12, g->ref_v = h / 21 * 12, g->ref_w = 12, g->ref_h = 12;
        g->small_u = x % 21 * 12, g->small_v = x / 21 * 12;
        g->threshold = 4; /* coverage 0.2 of 15 */
        return 1;
    }
    if (page == 12 && cy == 223 && cx == 864 && (v0 == 76 || v0 == 86) && v1 == v0 + 9) {
        int immediate = immediate_as >= 0 ? immediate_as : &pc_gpu_immediate && pc_gpu_immediate;
        for (size_t i = 0; i < sizeof info_signs / sizeof info_signs[0] && immediate; i++)
            if (info_signs[i].u == u0 && info_signs[i].v == v0 && u1 == u0 + info_signs[i].w - 1)
                return digits_sign(info_signs[i].code, u0, v0, info_signs[i].w, g);
        /* A stat change popping up in battle (BATTLE.PRG vs_battle_drawValueLabelCaption:
         * STR -12) draws its sign as an 8 x 10 quad: the '-' (7 wide) with
         * the column after it. */
        int stat_sign = u0 == 154 && v0 == 76 && u1 == u0 + 7;
        for (int code = 0x21; code <= 0x5a; code++) {
            int u, v, w;
            if (small_find(code, &u, &v, &w) && u == u0 && v == v0
                && (u1 == u0 + w - 1 || (stat_sign && code == '-'))) {
                g->style = PC_UI_TEXT_INFO;
                g->codepoint = (unsigned)code;
                g->box_u = u, g->box_v = v, g->box_w = w, g->box_h = 10;
                g->advance = w;
                if (!small_find('H', &g->ref_u, &g->ref_v, &g->ref_w))
                    return 0;
                g->ref_h = 10;
                g->threshold = 4;
                g->popup = stat_sign && code == '-';
                return 1;
            }
        }
        return 0;
    }
    if (page == 12 && cy == 223 && (cx == 912 || cx == 928) && (u0 == 216 || u0 == 224 || u0 == 232)
        && (v0 == 200 || v0 == 208 || v0 == 216) && u1 == u0 + 6 && v1 == v0 + 6) {
        /* An item's material letter beside its icon (MAINMENU.PRG's
         * _renderItemMaterial: 7 x 7, material - 1 down columns of three
         * from (216, 200)): Wood, Leather, Bronze, Iron, Hagane, Silver,
         * Damascus, outlined in CLUT index 1 as the info style. */
        int id = (u0 - 216) / 8 * 3 + (v0 - 200) / 8;
        if (id > 6)
            return 0;
        g->style = PC_UI_TEXT_INFO;
        g->codepoint = (unsigned char)"WLBIHSD"[id];
        g->box_u = g->ref_u = u0, g->box_v = g->ref_v = v0, g->box_w = g->ref_w = 7, g->box_h = g->ref_h = 7;
        g->advance = 7;
        g->threshold = 2;
        g->symbol = 1;
        return 1;
    }
    if (page == 12 && cy == 223 && cx == 832 && u0 == 248 && v0 == 8 && u1 == 250 && v1 == 15) {
        /* The digits' colon (3 x 8: the memory card screens' times). */
        digits_sign(':', 248, 8, 3, g);
        g->box_h = 8;
        return 1;
    }
    if (page == 12 && cy == 223 && cx == 832 && u0 == 32 && u1 == 36 && v1 == 15 && (v0 == 11 || v0 == 9)) {
        /* The dot between current and maximum HP / MP (_renderDigit's
         * font 2: 5 x 5 at (32, 11); also drawn from row 9). */
        g->style = PC_UI_TEXT_DIGITS;
        g->codepoint = BULLET;
        g->box_u = 32, g->box_v = v0, g->box_w = 5, g->box_h = 16 - v0;
        g->advance = 5;
        g->ref_u = 0, g->ref_v = 0, g->ref_w = 6, g->ref_h = 10;
        g->threshold = 3;
        return 1;
    }
    if (page == 12 && cy == 223 && cx == 832 && v0 == 0) {
        int digit = -1, w = 0, h = 0, ref = 0;
        if (u0 <= 60 && u0 % 6 == 0 && u1 == u0 + 5 && v1 == 9)
            digit = u0 / 6, w = 6, h = 10, ref = 0; /* 10: the small digits' slash */
        else if (u0 >= 64 && u0 < 144 && (u0 - 64) % 8 == 0 && (u1 == u0 + 6 || u1 == u0 + 7) && v1 == 11)
            digit = (u0 - 64) / 8, w = 7, h = 12, ref = 64;
        if (digit < 0)
            return 0;
        g->style = PC_UI_TEXT_DIGITS;
        g->codepoint = digit == 10 ? '/' : '0' + (unsigned)digit;
        g->box_u = u0, g->box_v = 0, g->box_w = w, g->box_h = h;
        g->advance = w;
        g->ref_u = ref, g->ref_v = 0, g->ref_w = w, g->ref_h = h;
        g->threshold = 3; /* coverage 0.2 of 9 */
        /* The numbers that pop up over Ashley and enemies (damage, heal, MP:
         * BATTLE.PRG vs_battle_drawActorValueLabel) draw the large digits as 8 x 12 quads
         * (the column after the glyph too); the HUD's sprites are 7 wide.
         * The same glyph, drawn into the wider region. */
        g->popup = ref == 64 && u1 == u0 + 7;
        return 1;
    }
    return 0;
}

/* Ink box of a glyph box (texels with index >= threshold): x0, y0, x1, y1
 * relative to the box, exclusive ends; 0 when empty. */
static int ink(pc_tex_view view, int page_x, int u, int v, int w, int h, int threshold, int box[4])
{
    box[0] = w, box[1] = h, box[2] = box[3] = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (page_index(view, page_x, u + x, v + y) >= threshold) {
                box[0] = x < box[0] ? x : box[0], box[1] = y < box[1] ? y : box[1];
                box[2] = x + 1 > box[2] ? x + 1 : box[2], box[3] = y + 1 > box[3] ? y + 1 : box[3];
            }
    return box[2] > box[0];
}

static unsigned upper(unsigned cp)
{
    if (cp >= 'a' && cp <= 'z')
        return cp - 32;
    if (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7)
        return cp - 32;
    if (cp == 0x153)
        return 0x152;
    return cp;
}

/* ---- fixed labels (text baked into the UI's images) ---- */

/* A 2D region is (part of) one or more known label words (ui_labels.h)
 * when it lies on their page, every word it touches still holds the same
 * texels (hash) and all the ink it covers belongs to those words. The
 * words are then drawn from the info style's font, fitted into the
 * original word's box: its cap height and baseline, its width (condensed
 * only where the font's word is wider), in the original's colours (the
 * outline's CLUT colour and the body's, row by row) with the info style's
 * one-pixel outline. Pictographs, icons and text in other scripts are not
 * labels and stay original. */
#define MAX_REGION_LABELS 8
static uint64_t labels_drawn[(LABEL_COUNT + 63) / 64]; /* which labels were drawn from the font (RPC) */
static char signs_drawn[32]; /* which signs (glyph_info.symbol) were drawn from the font (RPC) */
/* Battle number popups' glyphs drawn from the font (RPC): which characters,
 * and how many primitives (each frame's triangles) asked for one. */
static char popups_drawn[32];
static long popup_glyphs;
void pc_ui_text_forget_signs(void)
{
    memset(signs_drawn, 0, sizeof signs_drawn);
    memset(popups_drawn, 0, sizeof popups_drawn);
    popup_glyphs = 0;
}

static int texel4(pc_tex_view view, int page_x, int page_y, int u, int v)
{
    return (int)pc_tex_layer(view, pc_tex_tpage4(page_x, page_y))[(v & 255) * 256 + (u & 255)];
}

unsigned pc_ui_text_glyph_style_at(unsigned tpage, unsigned clut, int u0, int v0, int u1, int v1, int* style)
{
    glyph_info g;
    if (!identify(tpage, clut, u0, v0, u1, v1, &g) || g.picture)
        return 0;
    *style = g.style;
    return g.codepoint;
}

/* The label word most of a texel region shows (the HUD layer names a quad's image:
 * hud_bridge.c); NULL when it covers none. */
const char* pc_ui_text_label_at(int page_x, int page_y, int u0, int v0, int u1, int v1)
{
    const char* best = NULL;
    int most = 0;
    for (int i = 0; i < LABEL_COUNT; i++) {
        const pc_ui_label* l = &labels[i];
        if (l->page_x != page_x || l->page_y != page_y)
            continue;
        int w = (u1 < l->u1 ? u1 : l->u1) - (u0 > l->u0 ? u0 : l->u0) + 1;
        int h = (v1 < l->v1 ? v1 : l->v1) - (v0 > l->v0 ? v0 : l->v0) + 1;
        if (w > 0 && h > 0 && w * h > most)
            most = w * h, best = l->text;
    }
    return best;
}

static uint32_t label_hash(pc_tex_view view, const pc_ui_label* l)
{
    uint32_t h = 2166136261u;
    for (int v = l->v0; v <= l->v1; v++)
        for (int u = l->u0; u <= l->u1; u++)
            h = (h ^ (uint32_t)texel4(view, l->page_x, l->page_y, u, v)) * 16777619u;
    return h;
}

static int find_labels(pc_tex_view view, unsigned tpage, int u0, int v0, int u1, int v1,
    int found[MAX_REGION_LABELS])
{
    if ((tpage >> 7 & 3) != 0)
        return 0; /* 4-bit pages only */
    int page_x = (int)(tpage & 15) * 64, page_y = (int)(tpage >> 4 & 1) * 256, n = 0;
    for (int i = 0; i < LABEL_COUNT; i++) {
        const pc_ui_label* l = &labels[i];
        if (l->page_x != page_x || l->page_y != page_y || l->u0 > u1 || l->u1 < u0 || l->v0 > v1 || l->v1 < v0)
            continue;
        if (n == MAX_REGION_LABELS || label_hash(view, l) != l->hash)
            return 0;
        found[n++] = i;
    }
    if (!n)
        return 0;
    /* Nothing else in the region: all its ink is the words'. */
    for (int v = v0; v <= v1; v++)
        for (int u = u0; u <= u1; u++) {
            if (!texel4(view, page_x, page_y, u, v))
                continue;
            int inside = 0;
            for (int k = 0; k < n && !inside; k++) {
                const pc_ui_label* l = &labels[found[k]];
                inside = u >= l->u0 && u <= l->u1 && v >= l->v0 && v <= l->v1;
            }
            if (!inside)
                return 0;
        }
    return n;
}

#define LABEL_CHARS 32
typedef struct {
    const pc_ui_label* l;
    const glyph_field* glyph[LABEL_CHARS];
    float pen[LABEL_CHARS]; /* field pixels from the first glyph's origin */
    float match[LABEL_CHARS]; /* the embolden stroke matching adds to each (stroke_match) */
    int count;
    float s, sx, cx_t, cx_s, base;
    float sd;               /* the scale below the baseline (descenders squeezed into the box) */
    int disc;               /* a dot (LABEL_DOT): a disc, not letters */
    float disc_x, disc_y, disc_r;
    uint16_t outline;       /* CLUT colour of the original's outline (0: none) */
    uint16_t body;          /* CLUT colour of the original's lettering */
    int outline_index, body_index; /* their CLUT indices */
} label_layout;

static uint16_t blend555(uint16_t a, uint16_t b, float t)
{
    int r = (int)lrintf((a & 31) + ((b & 31) - (a & 31)) * t);
    int g = (int)lrintf((a >> 5 & 31) + ((b >> 5 & 31) - (a >> 5 & 31)) * t);
    int bl = (int)lrintf((a >> 10 & 31) + ((b >> 10 & 31) - (a >> 10 & 31)) * t);
    uint16_t c = (uint16_t)(r | g << 5 | bl << 10 | (b & 0x8000));
    return c ? c : 0x8000; /* never the colour key */
}

static int luma555(uint16_t c) { return (c & 31) * 299 + (c >> 5 & 31) * 587 + (c >> 10 & 31) * 114; }

/* Ink classes of the original words: indices 1-3 are the dark outline
 * (and its shading) of every label CLUT, 4 and up the lettering. */
#define LABEL_BODY 4
/* A label whose text is this (U+2022) is a dot, not a word (the L2
 * shortcut cross's connectors beside its labels): drawn as a disc the size
 * and place of the original dot's lettering, outlined like the labels. */
#define LABEL_DOT "\xe2\x80\xa2"

/* `region` (u0, v0, u1, v1): the texels the game draws the word in; with the
 * label's own box it bounds where the word's ink (and its outline) may go. */
static int label_layout_make(pc_tex_view view, unsigned clut, const pc_ui_label* l, const int region[4],
    label_layout* o)
{
    const pc_ui_text_style* st = &PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[PC_UI_TEXT_LABELS];
    font_file* f = font_for(st->font);
    uint16_t lut[16];
    pc_tex_clut(view, clut, 0, lut);
    memset(o, 0, sizeof *o);
    o->l = l;
    if (!f || l->v1 - l->v0 >= 32)
        return 0;
    /* The original: body box, cap top, baseline (the commonest bottom of
     * the body's columns: descenders are the exception), colours. */
    int bx0 = 256, bx1 = -1, top = 256, outline_count[4] = { 0 }, bottoms[32] = { 0 };
    for (int u = l->u0; u <= l->u1; u++) {
        int bottom = -1;
        for (int v = l->v0; v <= l->v1; v++) {
            int i = texel4(view, l->page_x, l->page_y, u, v);
            if (i >= LABEL_BODY) {
                bx0 = u < bx0 ? u : bx0, bx1 = u > bx1 ? u : bx1, top = v < top ? v : top;
                bottom = v;
            } else if (i)
                ++outline_count[i];
        }
        if (bottom >= 0)
            ++bottoms[bottom - l->v0];
    }
    if (bx1 < 0)
        return 0;
    int best = 0;
    for (int k = 1; k < 32; k++)
        best = bottoms[k] > bottoms[best] ? k : best;
    o->base = (float)(l->v0 + best + 1);
    int dark = outline_count[1] >= outline_count[2] ? 1 : 2;
    dark = outline_count[3] > outline_count[dark] ? 3 : dark;
    o->outline = outline_count[dark] ? lut[dark] : 0;
    o->outline_index = dark;
    /* The lettering's colour, not its bevel, shading or banding (a font's
     * letters do not fall on the original's rows): the brightest colour the
     * word uses at least a third as often as its commonest. */
    int counts[16] = { 0 }, mode = 0;
    for (int v = l->v0; v <= l->v1; v++)
        for (int u = l->u0; u <= l->u1; u++) {
            int i = texel4(view, l->page_x, l->page_y, u, v);
            if (i >= LABEL_BODY)
                ++counts[i];
        }
    for (int i = LABEL_BODY; i < 16; i++)
        mode = counts[i] > counts[mode] ? i : mode;
    int pick = mode;
    for (int i = LABEL_BODY; i < 16 && mode; i++)
        if (counts[i] * 3 >= counts[mode] && luma555(lut[i]) > luma555(lut[pick]))
            pick = i;
    if (!pick || !lut[pick])
        return 0;
    o->body = lut[pick];
    o->body_index = pick;
    if (!strcmp(l->text, LABEL_DOT)) {
        int by1 = top;
        for (int v = l->v0; v <= l->v1; v++)
            for (int u = l->u0; u <= l->u1; u++)
                if (texel4(view, l->page_x, l->page_y, u, v) >= LABEL_BODY)
                    by1 = v > by1 ? v : by1;
        o->disc = 1;
        o->disc_x = (bx0 + bx1 + 1) * 0.5f, o->disc_y = (top + by1 + 1) * 0.5f;
        o->disc_r = fmaxf((float)(bx1 + 1 - bx0), (float)(by1 + 1 - top)) * 0.5f;
        return 1;
    }
    /* The word in the font: pen positions with the font's advances, kerning
     * and the style's tracking, its ink extent, height above the baseline
     * and depth below it. */
    float pen = 0, x0 = 1e9f, x1 = -1e9f, height = 0, depth = 0;
    int previous = 0;
    for (const char* c = l->text; *c; c++) {
        int index = stbtt_FindGlyphIndex(&f->info, (unsigned char)*c);
        if (previous && index)
            pen += stbtt_GetGlyphKernAdvance(&f->info, previous, index) * f->scale + st->tracking * SDF_EM;
        if (*c != ' ') {
            const glyph_field* g = field(PC_UI_TEXT_LABELS, (unsigned char)*c);
            if (!g || o->count == LABEL_CHARS)
                return 0;
            o->glyph[o->count] = g, o->match[o->count] = stroke_match(PC_UI_TEXT_LABELS, g);
            o->pen[o->count++] = pen;
            x0 = fminf(x0, pen + g->x0), x1 = fmaxf(x1, pen + g->x1), height = fmaxf(height, g->top);
            depth = fmaxf(depth, -g->bottom);
        }
        int advance, bearing;
        stbtt_GetGlyphHMetrics(&f->info, index, &advance, &bearing);
        pen += advance * f->scale;
        previous = index;
    }
    if (!o->count || height <= 0 || x1 <= x0)
        return 0;
    /* Its height is the original's (cap top to baseline, or the tallest
     * letter's top) times the style's size, grown about its middle, its
     * width the font's own; condensed where the word, its outline and that
     * outline's anti-aliased edge would leave the room the original word has
     * (its box within the texels drawn: whatever the font, no ink is cut at
     * the box's edges), smaller where it would leave the box's rows. */
    float cap = o->base - (float)top, mid = o->base - cap * 0.5f;
    float s0 = cap / height, margin = PC_UI_DRAW_SETTING(edge_margin, pc_ui_text_edge_margin);
    float size = st->size > 0.1f ? st->size : 0.1f;
    float lo_u = 0, hi_u = 0, hi_v = 0;
    /* The field's distances are scaled by the smaller of the two scales, so
     * the outline is wider along the larger one (sx / s across a stretched
     * word, s / sx down a condensed one): each pass fits the word with the
     * ratios the previous one left (they only shrink: the last fit holds). */
    o->s = s0 * size, o->sx = o->s * st->stretch;
    for (int pass = 0; pass < 3; pass++) {
        float edge = outline_room(st, fmaxf(o->s, s0)) - margin;
        float down = pass && o->sx < o->s ? o->s / o->sx : 1.0f, across = o->sx > o->s ? o->sx / o->s : 1.0f;
        float lo_v = (float)(l->v0 > region[1] ? l->v0 : region[1]) + edge * down + margin;
        hi_v = (float)((l->v1 < region[3] ? l->v1 : region[3]) + 1) - edge * down - margin;
        float half_room = fminf(mid - lo_v, hi_v - mid), fit = size;
        if (cap * fit * 0.5f > half_room)
            fit = fmaxf(half_room * 2.0f / cap, 0.1f);
        o->s = fminf(o->s, s0 * fit);
        o->sx = fminf(o->sx, o->s * st->stretch);
        lo_u = (float)(l->u0 > region[0] ? l->u0 : region[0]) + edge * across + margin;
        hi_u = (float)((l->u1 < region[2] ? l->u1 : region[2]) + 1) - edge * across - margin;
        float room = fmaxf(hi_u - lo_u, 1.0f);
        if ((x1 - x0) * o->sx > room)
            o->sx = room / (x1 - x0);
    }
    o->base = mid + cap * (o->s / s0) * 0.5f;
    o->sd = o->s;
    if (depth * o->s > hi_v - o->base)
        o->sd = hi_v > o->base ? (hi_v - o->base) / depth : 0.0f;
    float half = (x1 - x0) * o->sx * 0.5f;
    o->cx_t = fminf(fmaxf((bx0 + bx1 + 1) * 0.5f, lo_u + half), hi_u - half);
    o->cx_s = (x0 + x1) * 0.5f;
    return 1;
}

static int render_labels(pc_tex_view view, unsigned tpage, unsigned clut, int u0, int v0, int u1, int v1,
    int factor, uint32_t* out)
{
    int found[MAX_REGION_LABELS];
    int n = find_labels(view, tpage, u0, v0, u1, v1, found);
    static label_layout layouts[MAX_REGION_LABELS];
    int region[4] = { u0, v0, u1, v1 };
    for (int k = 0; k < n; k++)
        if (!label_layout_make(view, clut, &labels[found[k]], region, &layouts[k]))
            return 0;
    if (n <= 0)
        return 0;
    const pc_ui_text_style* st = &PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[PC_UI_TEXT_LABELS];
    float bold = st->embolden * SDF_EM, inv = 1.0f / factor, stroke = st->outline ? st->stroke : 0.0f;
    int w = (u1 - u0 + 1) * factor, rows = (v1 - v0 + 1) * factor;
    for (int y = 0; y < rows; y++) {
        float yo = v0 + (y + 0.5f) * inv;
        for (int x = 0; x < w; x++) {
            float xo = u0 + (x + 0.5f) * inv;
            uint32_t texel = pc_ui_dist_texel(PC_UI_DIST_FAR, PC_UI_DIST_LABEL, 0, 0, 0);
            float best = -1e9f;
            for (int k = 0; k < n; k++) {
                const label_layout* o = &layouts[k];
                const pc_ui_label* l = o->l;
                if (xo < l->u0 || xo >= l->u1 + 1 || yo < l->v0 || yo >= l->v1 + 1)
                    continue;
                float d = -1e9f;
                if (o->disc)
                    d = o->disc_r - hypotf(xo - o->disc_x, yo - o->disc_y); /* original pixels */
                else {
                    float up = o->base - yo, ks = up >= 0 ? o->s : o->sd;
                    if (ks <= 0)
                        continue;
                    float fx = o->cx_s + (xo - o->cx_t) / o->sx, fy = up / ks;
                    for (int i = 0; i < o->count; i++) {
                        const glyph_field* g = o->glyph[i];
                        float gx = fx - o->pen[i];
                        if (gx < g->x0 - SDF_PAD || gx > g->x1 + SDF_PAD)
                            continue;
                        d = fmaxf(d, distance_at(g, gx, fy) + o->match[i]);
                    }
                    d = (d + bold) * fminf(o->s, o->sx); /* original pixels (the squeeze below moves rows, not the edge) */
                }
                if (d <= best)
                    continue;
                best = d;
                texel = pc_ui_dist_text(stroke_distance(d, stroke), PC_UI_DIST_LABEL, o->outline_index,
                    o->body_index, o->outline != 0 && stroke > 0, SDF_EM * fminf(o->s, o->sx));
            }
            out[y * w + x] = texel;
        }
    }
    for (int k = 0; k < n; k++)
        labels_drawn[found[k] >> 6] |= 1ull << (found[k] & 63);
    return 1;
}

int pc_ui_text_classify(pc_tex_view view, unsigned tpage, unsigned clut, int u0, int v0, int u1, int v1,
    uint64_t* key)
{
    glyph_info g;
    static int debug = -1;
    if (debug < 0)
        debug = getenv("ROOD_UI_DEBUG") ? atoi(getenv("ROOD_UI_DEBUG")) : 0;
    if (PC_UI_DRAW_SETTING(text, pc_ui_text) != PC_UI_TEXT_FONT || !pc_tex_view_valid(view))
        return 0;
    if (!identify(tpage, clut, u0, v0, u1, v1, &g) || g.picture) {
        int found[MAX_REGION_LABELS];
        int n = find_labels(view, tpage, u0, v0, u1, v1, found);
        if (n > 0 && field(PC_UI_TEXT_LABELS, 'H')) {
            if (debug > 2) /* ROOD_UI_DEBUG=3: labels drawn from the font */
                fprintf(stderr, "[ui] label %s%s: page %x clut %d,%d uv %d,%d..%d,%d\n", labels[found[0]].text,
                    n > 1 ? " ..." : "", tpage, (int)(clut & 63) * 16, (int)(clut >> 6 & 511), u0, v0, u1, v1);
            *key = (uint64_t)PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation) << 40 ^ (uint64_t)15 << 36 ^ (uint64_t)(found[0] + 1) << 8
                 ^ (uint64_t)n;
            return 1;
        }
        if (debug > 3) /* ROOD_UI_DEBUG=4: 2D regions that are not glyphs */
            fprintf(stderr, "[ui] not a glyph: page %x clut %d,%d uv %d,%d..%d,%d\n", tpage, (int)(clut & 63) * 16,
                (int)(clut >> 6 & 511), u0, v0, u1, v1);
        return 0;
    }
    const pc_ui_text_style* st = &PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[g.style];
    unsigned cp = st->small_caps ? upper(g.codepoint) : g.codepoint;
    if (cp != BULLET && !field(g.style, cp))
        return 0;
    if (g.symbol && !strchr(signs_drawn, (int)g.codepoint) && strlen(signs_drawn) < sizeof signs_drawn - 1) {
        signs_drawn[strlen(signs_drawn)] = (char)g.codepoint;
        if (debug > 2) /* ROOD_UI_DEBUG=3: each sign the first time */
            fprintf(stderr, "[ui] sign %c (%s): page %x clut %d,%d uv %d,%d..%d,%d\n", (char)g.codepoint, st->name,
                tpage, (int)(clut & 63) * 16, (int)(clut >> 6 & 511), u0, v0, u1, v1);
    }
    if (g.popup) {
        ++popup_glyphs;
        if (!strchr(popups_drawn, (int)g.codepoint) && strlen(popups_drawn) < sizeof popups_drawn - 1)
            popups_drawn[strlen(popups_drawn)] = (char)g.codepoint;
    }
    *key = (uint64_t)PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation) << 40 ^ (uint64_t)g.style << 36 ^ (uint64_t)g.codepoint << 8;
    return 1;
}

/* ---- battle popups at the UI text scale ----
 *
 * The UI text scale (1: the original's size) is read here only
 * (pc_ui_text_scale): a future setting sets it, the RPC ui_text {scale}
 * does for tests. With ui_text font and a scale other than 1, what pops up
 * over Ashley and enemies in battle is drawn that much larger about its
 * middle, each piece one after another in the ordering table:
 *
 *   numbers   (damage, heal, MP: BATTLE.PRG vs_battle_drawActorValueLabel) one 8 x 12 quad
 *             per digit, 6 pixels apart, left to right; a stat change
 *             (vs_battle_drawValueLabelCaption: STR -12) then its sign and its word, left of
 *             the digits;
 *   MISS      (vs_battle_drawLockedFloatingLabel) its letters from the info style's page, right
 *             to left, squashed and stretched vertically as it comes and goes.
 *
 * Where a popup's first piece is drawn, the pieces that follow it in the
 * ordering table give its extent: its middle across, and down the middle of
 * its last digit (the least of the bounce) or of its letters. Everything else
 * (where, when, colours, motion, brightness) stays the game's. */
static float text_scale = 1.0f;
/* (times the Interface size, ui_scale: one setting for the menus, the HUD and these; ui_draw.cpp) */
float pc_ui_layout_scale(void) __attribute__((weak));
float pc_ui_text_scale_stored(void) { return text_scale; }
float pc_ui_text_scale(void) { return text_scale * (pc_ui_layout_scale ? pc_ui_layout_scale() : 1.0f); }
void pc_ui_text_set_scale(float scale) { text_scale = scale >= 0.25f && scale <= 4.0f ? scale : 1.0f; }

enum { PIECE_NONE, PIECE_DIGIT, PIECE_SIGN, PIECE_WORD, PIECE_MISS };
/* What a textured flat quad (a draw item, or a packet as the item it describes: corners 0 1 / 2 3) draws of a popup, and its rectangle (r: x0,
 * y0, x1, y1, exclusive ends, the packet's pixels). */
static int popup_kind(const pc_item* it, int r[4])
{
    const unsigned page = it->mode & 0x19fu;
    const int u0 = it->u[0], v0 = it->v[0], u1 = it->u[3], v1 = it->v[3];
    r[0] = it->x[0], r[1] = it->y[0], r[2] = it->x[3], r[3] = it->y[3];
    if (it->x[1] != r[2] || it->y[1] != r[1] || it->x[2] != r[0] || it->y[2] != r[3] || r[2] <= r[0] || r[3] <= r[1])
        return PIECE_NONE; /* an upright rectangle */
    const unsigned digits = 223u << 6 | 832u >> 4, info = 223u << 6 | 864u >> 4;
    if (page == 12 && it->clut == digits && u0 >= 64 && u0 < 144 && (u0 - 64) % 8 == 0 && v0 == 0 && u1 == u0 + 8
        && v1 == 12 && r[2] - r[0] == 8 && r[3] - r[1] == 12)
        return PIECE_DIGIT;
    if (page == 12 && it->clut == info && (u0 == 154 || u0 == 162) && v0 == 76 && u1 == u0 + 8 && v1 == 86)
        return PIECE_SIGN;
    if (page == 0x17 && (it->clut == (220u << 6 | 976u >> 4) || it->clut == (220u << 6 | 960u >> 4)) && v1 == v0 + 12)
        return PIECE_WORD;
    if (page == 12 && it->clut == info && v0 == 86 && v1 == 96
        && ((u0 == 100 && u1 == 111) || (u0 == 70 && u1 == 74) || (u0 == 160 && u1 == 169)))
        return PIECE_MISS;
    return PIECE_NONE;
}
/* A piece of a popup: what it draws (PIECE_*; -1: not a textured flat quad), its rectangle and its first texel across (a digit's value),
 * and the key it is found again by (1 + its draw item's index). */
typedef struct {
    const void* id;
    int kind, r[4], u0;
} popup_part;
/* A draw item's: a textured quad, flat (as it is drawn: the item's fields). */
static int popup_piece_item(int item, popup_part* part)
{
    const pc_item* it = pc_frame_item(item);
    if (!it || it->kind != PC_ITEM_POLY || it->verts != 4 || (it->flags & (PC_ITEM_TEXTURED | PC_ITEM_SHADED)) != PC_ITEM_TEXTURED)
        return part->kind = -1;
    part->id = (const void*)(uintptr_t)(item + 1), part->u0 = it->u[0];
    return part->kind = popup_kind(it, part->r);
}

/* The popup digits the newest ordering table drew (RPC ui_text popups:
 * tests), whichever ui_text: the digit and the packet's top-left; and the
 * middle its quad was scaled about (RPC ui_text popup_anchors: the number's,
 * which its pieces found; unplaced: none). */
#define MAX_POPUP_DIGITS 16
static struct {
    char digit;
    int x, y, placed;
    float anchor[2];
} popup_digits[MAX_POPUP_DIGITS];
static int popup_digit_count;
static unsigned popup_digit_vsync;
extern unsigned pc_vsync_count(void) __attribute__((weak));

#define MAX_POPUP_PIECES 8
static int popup_place(const popup_part* first, int (*next)(const popup_part* from, popup_part* out), float xy[8])
{
    static const void* members[MAX_POPUP_PIECES];
    static int member_count;
    static float anchor[2];
    const int kind = first->kind, *r = first->r;
    int digit = -1; /* (this piece's entry in popup_digits) */
    if (kind == PIECE_NONE)
        return 0;
    if (kind == PIECE_DIGIT) {
        unsigned now = pc_vsync_count ? pc_vsync_count() : 0;
        if (now != popup_digit_vsync)
            popup_digit_count = 0, popup_digit_vsync = now;
        if (popup_digit_count < MAX_POPUP_DIGITS) {
            popup_digits[popup_digit_count].digit = (char)('0' + (first->u0 - 64) / 8);
            popup_digits[popup_digit_count].x = r[0], popup_digits[popup_digit_count].y = r[1];
            popup_digits[popup_digit_count].placed = 0;
            digit = popup_digit_count++;
        }
    }
    float scale = pc_ui_text_scale();
    if (scale == 1.0f || pc_ui_text != PC_UI_TEXT_FONT)
        return 0;
    static unsigned members_vsync;
    unsigned now = pc_vsync_count ? pc_vsync_count() : 0;
    if (now != members_vsync) /* (each frame finds its popups again: an item's place in the frame is not a packet's address) */
        member_count = 0, members_vsync = now;
    int known = 0;
    for (int i = 0; i < member_count && !known; i++)
        known = members[i] == first->id;
    if (!known) {
        if (kind != PIECE_DIGIT && kind != PIECE_MISS)
            return 0; /* (a sign or word drawn alone) */
        /* A popup's first piece: it and the pieces after it. */
        int box[4] = { r[0], r[1], r[2], r[3] }, last[4] = { r[0], r[1], r[2], r[3] };
        member_count = 0;
        members[member_count++] = first->id;
        popup_part at = *first, part;
        for (; member_count < MAX_POPUP_PIECES && next(&at, &part); at = part) {
            const int k = part.kind, *q = part.r;
            if (kind == PIECE_DIGIT && k == PIECE_DIGIT && q[0] == last[0] + 6 && abs(q[1] - last[1]) <= 16)
                memcpy(last, q, sizeof last); /* the next digit */
            else if (kind == PIECE_DIGIT && (k == PIECE_SIGN || k == PIECE_WORD) && q[2] <= box[0] + 1
                     && q[2] >= box[0] - 8)
                ; /* a stat change's sign, then its word, left of what came before */
            else if (kind == PIECE_MISS && k == PIECE_MISS && q[2] == box[0] && q[1] == box[1])
                ; /* the next letter, left of the previous */
            else
                break;
            members[member_count++] = part.id;
            box[0] = q[0] < box[0] ? q[0] : box[0], box[2] = q[2] > box[2] ? q[2] : box[2];
        }
        anchor[0] = (box[0] + box[2]) * 0.5f;
        anchor[1] = (last[1] + last[3]) * 0.5f;
    }
    if (digit >= 0)
        popup_digits[digit].placed = 1, popup_digits[digit].anchor[0] = anchor[0], popup_digits[digit].anchor[1] = anchor[1];
    for (int i = 0; i < 4; i++) {
        xy[i * 2] = anchor[0] + (xy[i * 2] - anchor[0]) * scale;
        xy[i * 2 + 1] = anchor[1] + (xy[i * 2 + 1] - anchor[1]) * scale;
    }
    return 1;
}


/* The popup pieces that are draw items (damage digits, MISS letters, a stat change's sign and word: the game's own, or a classic claim's),
 * read from the items' fields. The piece that follows one is the textured quad added just before it (items of a slot draw last added first;
 * a draw mode or two may lie between), and popup_kind's geometry says whether it belongs. */
static int popup_next_item(const popup_part* from, popup_part* out)
{
    const int item = (int)(uintptr_t)from->id - 1;
    for (int i = item - 1; i >= 0 && i >= item - 12; i--)
        if (popup_piece_item(i, out) >= 0)
            return 1;
    return 0;
}
/* The same placement for the draw item `item` (its quad's corners in xy, as the packet's). */
int pc_ui_text_popup_place_item(int item, float xy[8])
{
    popup_part first;
    if (popup_piece_item(item, &first) <= PIECE_NONE)
        return 0;
    return popup_place(&first, popup_next_item, xy);
}

/* The scale of one digit size (s: fitted to the original's height): all
 * ten digits share it, and the widest still fits `room` condensed to no
 * less than `aspect` of the font's proportions; else they are smaller. */
static float digit_scale(int style, float s, float aspect, float room)
{
    float widest = 0;
    for (unsigned d = '0'; d <= '9'; d++) {
        const glyph_field* q = field(style, d);
        if (q && q->x1 - q->x0 > widest)
            widest = q->x1 - q->x0;
    }
    if (widest > 0 && widest * s * aspect > room)
        s = room / (widest * aspect);
    return s;
}

int pc_ui_text_render(pc_tex_view view, unsigned tpage, unsigned clut, int u0, int v0, int u1, int v1,
    int factor, uint32_t* out)
{
    glyph_info g;
    if (!identify(tpage, clut, u0, v0, u1, v1, &g) || g.picture) {
        if (render_labels(view, tpage, clut, u0, v0, u1, v1, factor, out)) {
            ++stats.regions;
            ++stats.labels;
            return 1;
        }
        ++stats.failed;
        return 0;
    }
    const pc_ui_text_style* st = &PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[g.style];
    int page_x = (int)(tpage & 15) * 64;
    int small = st->small_caps && upper(g.codepoint) != g.codepoint;
    int bullet = g.codepoint == BULLET;
    const glyph_field* f = bullet ? field(g.style, '0') : field(g.style, small ? upper(g.codepoint) : g.codepoint);
    const glyph_field* h = field(g.style, 'H');
    int box[4], ref[4], xbox[4];
    if (!f || !h || !ink(view, page_x, g.box_u, g.box_v, g.box_w, g.box_h, g.threshold, box)
        || !ink(view, page_x, g.ref_u, g.ref_v, g.ref_w, g.ref_h, g.threshold, ref)) {
        ++stats.failed;
        return 0;
    }
    /* Vertical metrics: the original's cap height and baseline (small
     * capitals: its x's). */
    float base = (float)ref[3], height = (float)(ref[3] - ref[1]);
    original_cap[g.style] = height;
    float cap = g.style == PC_UI_TEXT_DIGITS ? (field(g.style, '0') ? field(g.style, '0')->top : h->top) : h->top;
    if (small && ink(view, page_x, g.small_u, g.small_v, 12, 12, g.threshold, xbox))
        base = (float)xbox[3], height = (float)(xbox[3] - xbox[1]);
    if (height < 1 || cap <= 0) {
        ++stats.failed;
        return 0;
    }
    float s = height / cap; /* original pixels per field pixel */
    /* Outlined: the ink, its outline and that outline's anti-aliased edge
     * stay inside the box (a popup's: the wider quad it is drawn in), so
     * nothing is cut at its edges. */
    float box_w = g.popup && u0 == g.box_u && u1 - u0 + 1 > g.box_w ? (float)(u1 - u0 + 1) : (float)g.box_w;
    float edge = st->outline ? outline_room(st, s) : 0.0f;
    float room = st->outline ? fmaxf(box_w - 2.0f * edge, 1.0f)
                             : fmaxf((float)(box[2] - box[0]), (float)g.advance) + 0.5f;
    if (g.style == PC_UI_TEXT_DIGITS && !bullet && st->aspect > 0) /* (a sign: the small digits' scale) */
        s = digit_scale(g.style, s, st->aspect, g.symbol ? g.ref_w + 0.5f : room);
    float sx = s * st->stretch;
    if ((f->x1 - f->x0) * sx > room)
        sx = room / (f->x1 - f->x0);
    /* Descenders: the PS1 faces have none, so the box has little room below
     * the baseline (the large HUD digits: 2 rows, less the outline's room).
     * The digits' figures are old style (3 4 5 7 9 descend): squeezed alone
     * their descenders flatten (a 5's bowl) while the rest keeps its scale.
     * So the digits of one size first rise together, by what their deepest
     * descender lacks, into the room above their tallest figure
     * (ui_text_descender_lift of it: 1 all it takes, 0 none); a descender
     * still too deep is squeezed. */
    float below = g.box_h - base - (st->outline ? edge : 0.1f), sd = s;
    if (g.style == PC_UI_TEXT_DIGITS && !bullet && !g.symbol && PC_UI_DRAW_SETTING(descender_lift, pc_ui_text_descender_lift) > 0) {
        float deepest = 0, tallest = 0;
        for (unsigned d = '0'; d <= '9'; d++) {
            const glyph_field* q = field(g.style, d);
            if (q)
                deepest = fmaxf(deepest, -q->bottom), tallest = fmaxf(tallest, q->top);
        }
        float lacks = deepest * s - below, above = base - tallest * s - (st->outline ? edge : 0.1f);
        float lift = fminf(lacks, fmaxf(above, 0.0f)) * PC_UI_DRAW_SETTING(descender_lift, pc_ui_text_descender_lift);
        if (lift > 0)
            base -= lift, below += lift;
    }
    if (-f->bottom * s > below && below > 0)
        sd = below / -f->bottom;
    if (g.symbol) {
        /* A sign: the digits' size, no taller than the original digits
         * (the font's figures are old style: a % at its cap height towers
         * over them) nor its own original ink, centred on that ink both
         * ways (no descender squeezed). */
        float tall = f->top - f->bottom, inked = fminf((float)(box[3] - box[1]), height) + 0.5f;
        if (tall * s > inked && tall > 0)
            s = inked / tall;
        sx = s * st->stretch;
        if ((f->x1 - f->x0) * sx > room)
            sx = room / (f->x1 - f->x0);
        sd = s;
        if (strchr(":+-", (int)g.codepoint)) /* (signs off the baseline) */
            base = (box[1] + box[3]) * 0.5f + (f->top + f->bottom) * 0.5f * s;
        else /* on the original's baseline: its ink's foot, as the figures beside it */
            base = (float)box[3] + f->bottom * s;
        if (st->outline) {
            /* The outline's rows stay inside the box too: the material
             * letter's original ink (threshold 2) spans all 7 rows, so
             * fitted to it alone the letter touched both edges and lost
             * its outline (a letter cut top and bottom). */
            float room_v = fmaxf((float)g.box_h - 2.0f * edge, 1.0f);
            if (tall * s > room_v && tall > 0) {
                s = room_v / tall;
                sx = s * st->stretch;
                if ((f->x1 - f->x0) * sx > room)
                    sx = room / (f->x1 - f->x0);
                sd = s;
            }
            float lowest = (float)g.box_h - edge + f->bottom * s, highest = edge + f->top * s;
            if (highest <= lowest)
                base = fminf(fmaxf(base, highest), lowest);
        }
    }
    float cx_t = (box[0] + box[2]) * 0.5f, cx_s = (f->x0 + f->x1) * 0.5f;
    if (st->outline) { /* the ink keeps its outline's room from the box's edges (neighbours overlap them) */
        /* Across, the outline is sx / s as wide (the distances are scaled by s). */
        float side = sx > s ? (edge - PC_UI_DRAW_SETTING(edge_margin, pc_ui_text_edge_margin)) * sx / s + PC_UI_DRAW_SETTING(edge_margin, pc_ui_text_edge_margin) : edge;
        if ((f->x1 - f->x0) * sx > box_w - 2.0f * side)
            sx = fmaxf(box_w - 2.0f * side, 0.5f) / (f->x1 - f->x0);
        float half = (f->x1 - f->x0) * sx * 0.5f;
        cx_t = fminf(fmaxf(cx_t, side + half), box_w - side - half);
    }
    float pivot = base - height * 0.5f, bold = st->embolden * SDF_EM + stroke_match(g.style, f);
    /* The disc: centred on the original dot's ink, its radius. */
    float disc_x = (box[0] + box[2]) * 0.5f, disc_y = (box[1] + box[3]) * 0.5f;
    float disc_r = fmaxf(box[2] - box[0], box[3] - box[1]) * 0.5f;
    /* The ramp: up to the style's body (body_index). */
    int hi = body_index(view, page_x, g.ref_u, g.ref_v, g.ref_w, g.ref_h);
    int lo = st->outline ? 2 : 1;
    if (hi < lo)
        hi = lo;
    float stroke = st->outline ? st->stroke : 0.0f;
    int mode = stroke > 0 ? PC_UI_DIST_OUTLINED : PC_UI_DIST_RAMP;
    if (g.symbol && g.style == PC_UI_TEXT_DIGITS) {
        /* A sign from another CLUT (the info style's %): the digits'
         * colours (their CLUT, 832,223: the small 0's brightest inside its
         * outline, index 1) as the nearest of its own, a label's texels
         * (outline into lettering). */
        uint16_t own[16], digits[16];
        pc_tex_clut(view, clut, 0, own);
        pc_tex_clut(view, 223u << 6 | 832 / 16, 0, digits);
        int top = 0;
        for (int y = 0; y < 10; y++)
            for (int x = 0; x < 6; x++) {
                int i = page_index(view, page_x, x, y);
                top = i > top ? i : top;
            }
        if ((clut & 0x7fff) != (223u << 6 | 832 / 16) && top > 1) {
            int pick[2] = { 1, hi };
            for (int k = 0; k < 2; k++) {
                int want = digits[k ? top : 1], best = 1 << 30;
                for (int i = 1; i < 16; i++) {
                    int c = own[i], d = 0;
                    if (!(c & 0x7fff) && c != want)
                        continue;
                    for (int b = 0; b < 15; b += 5) {
                        int e = (c >> b & 31) - (want >> b & 31);
                        d += e * e;
                    }
                    if (d < best)
                        best = d, pick[k] = i;
                }
            }
            mode = PC_UI_DIST_LABEL, lo = pick[0], hi = pick[1];
        }
    }
    int w = (u1 - u0 + 1) * factor, rows = (v1 - v0 + 1) * factor;
    float inv = 1.0f / factor;
    for (int y = 0; y < rows; y++) {
        float yo = (v0 - g.box_v) + (y + 0.5f) * inv;
        float up = base - yo;
        float fy = up >= 0 ? up / s : up / sd;
        float shift = st->slant * (pivot - yo);
        for (int x = 0; x < w; x++) {
            float xo = (u0 - g.box_u) + (x + 0.5f) * inv;
            float fx = cx_s + (xo - cx_t - shift) / sx;
            float d = bullet ? disc_r - hypotf(xo - disc_x, yo - disc_y) /* original pixels */
                             : (distance_at(f, fx, fy) + bold) * s;
            out[y * w + x] = pc_ui_dist_text(stroke_distance(d, stroke), mode, lo, hi,
                mode == PC_UI_DIST_LABEL && stroke > 0, SDF_EM * s);
        }
    }
    ++stats.regions;
    return 1;
}

/* ---- string-level layout (ui_text_layout line) ----
 *
 * The game sets its text glyph by glyph in 12 x 12 cells at its own
 * advances (vs_battle_characterWidths: about 6 pixels a letter for menus and
 * the information box, proportional for talk bubbles). A font's letters in
 * those slots are unevenly spaced (narrow letters float in wide slots) and
 * wide ones collide. Here the glyphs of each string the game prints are set
 * again with the font's own advances and kerning:
 *
 * - strings: the game's printers report each character they set
 *   (pc_text_glyph: its sprites' command words, its place and the printer's
 *   own advance); characters set one after another on a line, each where the
 *   previous one left the pen, are one string;
 * - a run: the glyph sprites gpu_hw.c buffers while nothing else is drawn
 *   (a text box's glyphs share one ordering-table slot; menu rows come as 12
 *   strips per glyph, one per row, each with its own brightness);
 * - glyphs: the strips of one cell at one place are one glyph, with its
 *   string (pc_ui_text_piece_call); a glyph no printer reported is placed in
 *   its own cell (place_in_cell, as ui_text_layout glyph places every glyph);
 * - lines: glyphs of one style at one cell top in one drawing area, by x;
 *   a segment is one string's glyphs (a gap of more than three spaces after
 *   the printer's advance, or an overlap, starts another: columns);
 * - a segment starts where the game's first glyph's ink starts; each next
 *   pen is the previous pen + the font's advance, + its kerning or the font's
 *   space (widened: ui_text_word_space) for every space the game left (a gap of 3
 *   pixels or more, 6 each);
 * - a string need not end where the game's did: it ends where the font's own advances put it, and is only condensed
 *   (fit_string) where it would leave its box: the window or bar drawn under it (pc_ui_text_box_note: found_box;
 *   where none is known it may reach ui_text_unboxed_room past the game's ink), less ui_text_box_margin, and the neighbouring
 *   strings of its line. Its alignment is the game's, read off the string's place in its box (fit_string: centred, right-aligned,
 *   else left), kept on its own new width: a centred string stays centred, a right-aligned one ends where the game's ended.
 *   ui_text_line_slack at 0 or more is the old bound instead (a glyph's ink ends at most that far after the original's, the
 *   font tightened where it is wider, every string left-aligned: fit_segment);
 * - letters never touch: on every row a glyph's ink stays ui_text_min_gap from the
 *   previous one's (row by row, so slanted and kerned pairs may share
 *   columns; at these sizes a script face's joins would otherwise run
 *   letters together); this wins over any tightening, and a segment that
 *   then leaves its room is condensed until it does not (fit_string);
 * - talk bubbles are set on their whole line (from the text box) and, with
 *   ui_text_bubble_align centre, centred on its original extent (bubble_segments);
 * - each glyph is drawn whole: below the cell (descenders) and beyond its
 *   slot, as the game's own sprite would (same colour, brightness, blending,
 *   rows of a strip-drawn glyph each with that strip's brightness, the rows
 *   below the cell with the last strip's).
 *
 * A glyph's place depends only on the glyphs before it on its line, so text
 * the game types out letter by letter never moves: each glyph appears where
 * it will stay, when the game draws it. Positions snap to the internal
 * resolution's pixels; images are cached in the 2D atlas by content. */
int pc_ui_text_layout = PC_UI_TEXT_LAYOUT_LINE;
const char* const pc_ui_text_layout_names[2] = { "glyph", "line" };
int pc_ui_text_bubble_align = PC_UI_TEXT_ALIGN_CENTRE;
int pc_ui_text_overlay = PC_UI_TEXT_OVERLAY_AUTO;
const char* const pc_ui_text_overlay_names[2] = { "off", "auto" };
int pc_ui_text_field = PC_UI_TEXT_FIELD_MSDF;
const char* const pc_ui_text_field_names[2] = { "sdf", "msdf" };
int pc_ui_text_snap = 1;
const char* const pc_ui_text_bubble_align_names[2] = { "left", "centre" };
/* (ui_text_line_slack, ui_text_min_gap: settings) */
#define MIN_GAP PC_UI_DRAW_SETTING(min_gap, pc_ui_text_min_gap) /* PS1 pixels at least between neighbours' ink on any row */
#define DESCENT_ROWS 6 /* rows below the 12-pixel cell a glyph may reach */
/* The font's space is widened (pc_ui_text_word_space, ui_text_word_space:
 * 1.5): the game's words stand a whole letter apart, and at these sizes
 * (8-pixel capitals) a text face's own space reads as none. */

int pc_ui_text_layout_on(int scale) { return PC_UI_DRAW_SETTING(text, pc_ui_text) == PC_UI_TEXT_FONT && scale >= 1; }

/* The printer's pen (pc_text_glyph, draw_items.h pc_text_pen). The game's printers' is saved state, so it lives on the host's side of the
 * engine boundary (draw_items.c pc_text_pen_game); a host draw through the printers (draw_items.h pc_frame_text_host) has its own, here,
 * good for the frame it was set in: the game's never moves for what the host draws. */
typedef pc_text_pen text_pen;
static text_pen pen_host;
static text_pen* pen_now(void)
{
    const int host = pc_frame_text_host();
    if (!host)
        return &pc_text_pen_game;
    if (pen_host.epoch != host)
        pen_host = (text_pen) { .epoch = host };
    return &pen_host;
}

/* The age of what a draw saw in the frames before (the status words', the popups'): a few vsyncs. */
#define CALL_AGE 16 /* vsyncs */
/* ROOD_TEST_VSYNC_STRIDE=n (tests): the clock this file's ages read advances n at a time, as one that ran on between a slow frame's draws would
 * (text_banner_steady_smoke: no layout may depend on how many counts lie between two draws). */
static unsigned call_now(void)
{
    static unsigned stride;
    if (!stride) {
        const char* v = getenv("ROOD_TEST_VSYNC_STRIDE");
        stride = v && atoi(v) > 0 ? (unsigned)atoi(v) : 1;
    }
    return pc_vsync_count ? pc_vsync_count() * stride : 0;
}

/* button_roles.c (battle builds): the glyph shown for the font's ○ and ×
 * where Circle and Cross are exchanged. */
extern int pc_button_roles_glyph(int glyph) __attribute__((weak));

/* Move a glyph's texels `du` across: its sprite, or the fixed font's quad
 * (fixed_font.c: u0 at words 2 and 6, u0 + 12 at 4 and 8). */
static void shift_texels(uint32_t* w, int du)
{
    unsigned code = w[0] >> 24, u = w[2] & 255;
    if ((code & 0xe4) == 0x64)
        w[2] = (w[2] & ~255u) | ((u + (unsigned)du) & 255);
    else if ((w[6] & 255) == u && (w[4] & 255) == u + 12 && (w[8] & 255) == u + 12)
        for (int k = 2; k <= 8; k += 2)
            w[k] = (w[k] & ~255u) | (((w[k] & 255) + (unsigned)du) & 255);
}

/* What the printer at work says its strings are of (pc_text_list): said and given back within its call. */
static int text_list;
int pc_text_list(int list)
{
    const int before = text_list;
    text_list = list;
    return before;
}
int pc_text_list_now(void) { return text_list; }

#include "oracle.h"
static int glyph_now(void* const* commands, int count, int glyph, int x, int y, int next_x, int advance)
{
    /* The game's ○ / × follow the button roles (button_roles.c): the
     * packets show the other glyph, as if the game had set it. */
    if (pc_button_roles_glyph && glyph >= 0) {
        int shown = pc_button_roles_glyph(glyph);
        if (shown != glyph) {
            for (int i = 0; i < count; i++) {
                int item = pc_frame_key_item(commands[i]);
                if (item >= 0) /* (an item: its fields, never words through its key) */
                    pc_frame_item(item)->u[0] = (unsigned char)(pc_frame_item(item)->u[0] + (shown - glyph) * 12);
                else
                    shift_texels(commands[i], (shown - glyph) * 12);
            }
            glyph = shown;
        }
    }
    /* One string: on the line the previous character was set on, where it
     * left the pen (a space or two of offset, 0xFA, allowed either way). */
    text_pen* pen = pen_now();
    int d = x - pen->next_x;
    const int hint = pen->align_hint ? pen->align_hint : pen->line_align;
    pen->align_hint = 0;
    if (!pen->valid || y != pen->y || d < -(3 << 16) || d > (30 << 16))
        pen->string = pc_frame_text_new();
    pen->valid = 1, pen->y = y, pen->next_x = next_x;
    for (int i = 0; i < count && glyph >= 0; i++) {
        const int item = commands ? pc_frame_key_item(commands[i]) : -1;
        if (item >= 0) { /* (the item carries what its printer said) */
            pc_frame_text_tag(item, charset[glyph % 189], glyph >= 189 ? PC_UI_TEXT_DIALOGUE : PC_UI_TEXT_MENU, pen->string, advance);
            pc_item_text* t = &pc_frame_item(item)->text;
            t->glyph = (short)glyph, t->strip = (signed char)(count > 1 ? i : -1), t->align = (unsigned char)hint, t->list = (unsigned char)text_list;
        }
    }
    return glyph;
}

void pc_text_align_hint(int hint)
{
    pen_now()->align_hint = hint;
}

void pc_text_line_align(int align)
{
    pen_now()->line_align = align;
}

int pc_text_line_align_now(void)
{
    return pen_now()->line_align;
}

void pc_text_glyph(void* const* commands, int count, int glyph, int x, int y, int next_x, int advance)
{
    glyph_now(commands, count, glyph, x, y, next_x, advance);
}

/* pc_text_glyph, and the glyph it was shown as (the button roles' ○ / ×, else `glyph`): a printer that also publishes the glyph to a
 * native presenter (draw_items.c pc_dialogue_glyph) publishes this one, so the one decision serves both. */
int pc_text_glyph_shown(void* const* commands, int count, int glyph, int x, int y, int next_x, int advance)
{
    return glyph_now(commands, count, glyph, x, y, next_x, advance);
}
static void status_now(const void* first, const void* end, const pc_text_typeset* typeset);

int pc_ui_text_piece_call(const void* command, pc_ui_text_piece_info* info)
{
    info->string = 0, info->advance = 0;
    const pc_item_text* t = command ? pc_frame_key_text(command) : NULL;
    if (!t || t->glyph < 0) /* (a font glyph's: its printer's string, advance and alignment, as its item carries them) */
        return 0;
    info->string = t->string, info->advance = (float)t->advance, info->align = t->align, info->list = t->list;
    return 1;
}

int pc_ui_text_piece(pc_tex_view view, unsigned tpage, unsigned clut, int u, int v, int w, int h)
{
    glyph_info g;
    if (!pc_tex_view_valid(view) || w != 12 || h < 1 || h > 12 || !identify(tpage, clut, u, v, u + w - 1, v + h - 1, &g) || g.picture)
        return 0;
    if ((g.style != PC_UI_TEXT_DIALOGUE && g.style != PC_UI_TEXT_MENU) || u != g.box_u)
        return 0;
    const pc_ui_text_style* st = &PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[g.style];
    return field(g.style, st->small_caps ? upper(g.codepoint) : g.codepoint) && field(g.style, 'H');
}

typedef struct {
    glyph_info g;
    const glyph_field* f;
    font_file* font;
    int index;               /* the font's glyph (advance, kerning) */
    unsigned drawn;          /* its codepoint (the capital for a small capital) */
    float s, sx;             /* vertical / horizontal scale (PS1 pixels per field pixel) */
    float base, pivot;       /* baseline and slant pivot rows in the cell */
    float adv, x0, x1, desc; /* advance, ink extent from the pen and depth below the baseline (PS1 pixels) */
    int ink[4];              /* the original glyph's ink in its cell */
    int hi;                  /* the CLUT index of its style's bodies (body_index) */
    int picture;             /* a picture of its line (glyph_info picture): no font's glyph, its original drawn where the line sets it */
    int icon;                /* a pictograph drawn as an icon (icon_metrics): f the icon's field or the font's arrow, not the original */
    float bold_scale;        /* ... the text's embolden in its field's pixels (the style's is in the font's) */
    float weight;            /* ... its strokes thickened to the text's stems (its field's pixels, each side) */
} glyph_metrics;

static int picture_metrics(pc_tex_view view, int page_x, glyph_metrics* m);
static int metrics(pc_tex_view view, unsigned tpage, unsigned clut, int u, int v, int h, glyph_metrics* m)
{
    memset(m, 0, sizeof *m);
    if (!identify(tpage, clut, u, v, u + 11, v + h - 1, &m->g))
        return 0;
    const glyph_info* g = &m->g;
    const int page_x = (int)(tpage & 15) * 64;
    if (g->picture)
        return picture_metrics(view, page_x, m);
    const pc_ui_text_style* st = &PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[g->style];
    int small = st->small_caps && upper(g->codepoint) != g->codepoint;
    m->drawn = small ? upper(g->codepoint) : g->codepoint;
    m->f = field(g->style, m->drawn);
    const glyph_field* cap = field(g->style, 'H');
    m->font = font_for(st->font);
    int ref[4], xbox[4];
    if (!m->f || !cap || !m->font || cap->top <= 0
        || !ink(view, page_x, g->box_u, g->box_v, g->box_w, g->box_h, g->threshold, m->ink)
        || !ink(view, page_x, g->ref_u, g->ref_v, g->ref_w, g->ref_h, g->threshold, ref))
        return 0;
    float base = (float)ref[3], height = (float)(ref[3] - ref[1]);
    original_cap[g->style] = height;
    if (small && ink(view, page_x, g->small_u, g->small_v, 12, 12, g->threshold, xbox))
        base = (float)xbox[3], height = (float)(xbox[3] - xbox[1]);
    if (height < 1)
        return 0;
    m->s = height / cap->top;
    m->sx = m->s * st->stretch;
    m->base = base;
    m->pivot = base - height * 0.5f;
    m->index = stbtt_FindGlyphIndex(&m->font->info, (int)m->drawn);
    int advance, bearing;
    stbtt_GetGlyphHMetrics(&m->font->info, m->index, &advance, &bearing);
    m->adv = advance * m->font->scale * m->sx;
    m->x0 = m->f->x0 * m->sx, m->x1 = m->f->x1 * m->sx;
    m->desc = m->f->bottom < 0 ? -m->f->bottom * m->s : 0.0f;
    m->hi = body_index(view, page_x, g->ref_u, g->ref_v, g->ref_w, g->ref_h);
    return 1;
}

/* The game's button symbols △ □ ○ × (0xAE..0xB1) drawn as the PlayStation outline icons (button_prompts.c
 * pc_button_prompts_text_icon: the device's button when the prompts are on) and its arrows ← → ↑ ↓ (0xB2..0xB5) as the text font's: glyphs of the upgraded typography, in its
 * colours (the CLUT ramp, fades), weight and shadow as the letters beside them. An icon is ui_text_icon_height of the text's cap
 * height, centred on it, its strokes thickened by ui_text_icon_weight of its height each side (the outline icons' strokes are
 * thinner than the text's stems); an arrow is the font's at the text's size. The button roles (Cross confirms) have exchanged
 * ○ and × in the game's cells already (glyph_now). ♪, Lv., ★ and ◼ stay the game's pictures (picture_metrics). */
#define ICON_DRAWN 0x1000000u /* text_image.drawn: an icon (family << ICON_FAMILY | its codepoint), not the font's codepoint */
#define ICON_FAMILY 21
#define ICON_HEIGHT_DEFAULT 1.12f
#define ICON_WEIGHT_DEFAULT 0.03f
float pc_ui_text_icon_height = ICON_HEIGHT_DEFAULT, pc_ui_text_icon_weight = ICON_WEIGHT_DEFAULT;
static int icon_metrics(pc_tex_view view, int page_x, glyph_metrics* m)
{
    const glyph_info* g = &m->g;
    const int code = (g->box_v / 12 * 21 + g->box_u / 12) % 189;
    if (code < 0xAE || code > 0xB5)
        return 0;
    const pc_ui_text_style* st = &PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[g->style];
    const glyph_field *f = NULL, *cap = field(g->style, 'H');
    const int icon = code <= 0xB1;
    int family = 0;
    unsigned codepoint = 0;
    if (icon) { /* (the device's button in its prompts, else the PlayStation symbol) */
        codepoint = pc_button_prompts_text_icon(code, &family);
        const pc_ui_icon* i = pc_button_prompts_icon(family, codepoint);
        f = i ? &i->field : NULL;
    } else
        f = field(g->style, g->codepoint);
    font_file* font = icon ? NULL : font_for(st->font);
    int ref[4];
    if (!f || !cap || cap->top <= 0 || (!icon && !font) || f->top <= f->bottom
        || !ink(view, page_x, g->box_u, g->box_v, g->box_w, g->box_h, g->threshold, m->ink)
        || !ink(view, page_x, g->ref_u, g->ref_v, g->ref_w, g->ref_h, g->threshold, ref))
        return 0;
    const float base = (float)ref[3], height = (float)(ref[3] - ref[1]), text_s = height / cap->top;
    if (height < 1)
        return 0;
    m->f = f, m->font = font, m->drawn = icon ? ICON_DRAWN | (unsigned)family << ICON_FAMILY | codepoint : g->codepoint;
    m->s = icon ? height * PC_UI_DRAW_SETTING(icon_height, pc_ui_text_icon_height) / (f->top - f->bottom) : text_s;
    m->sx = icon ? m->s : m->s * st->stretch;
    m->pivot = base - height * 0.5f;
    m->base = icon ? m->pivot + (f->bottom + f->top) * 0.5f * m->s : base;
    m->x0 = f->x0 * m->sx, m->x1 = f->x1 * m->sx;
    if (icon)
        m->adv = m->x1 + m->x0;
    else {
        int advance, bearing;
        m->index = stbtt_FindGlyphIndex(&font->info, (int)m->drawn);
        stbtt_GetGlyphHMetrics(&font->info, m->index, &advance, &bearing);
        m->adv = advance * font->scale * m->sx;
    }
    m->desc = f->bottom < 0 ? -f->bottom * m->s : 0.0f;
    m->hi = body_index(view, page_x, g->ref_u, g->ref_v, g->ref_w, g->ref_h);
    m->bold_scale = text_s / m->s;
    m->weight = icon ? PC_UI_DRAW_SETTING(icon_weight, pc_ui_text_icon_weight) * (f->top - f->bottom) : 0.0f;
    m->icon = 1;
    return 1;
}

/* An image's field: the style's font's glyph, or a pictograph's icon (icon_metrics). */
static const glyph_field* drawn_field(int style, unsigned drawn)
{
    if (drawn & ICON_DRAWN) {
        const pc_ui_icon* i = pc_button_prompts_icon((int)(drawn >> ICON_FAMILY & 7), drawn & ((1u << ICON_FAMILY) - 1));
        return i ? &i->field : NULL;
    }
    return field(style, drawn);
}

/* A picture's metrics (glyph_info picture): an icon's (icon_metrics), else the original's own, at its size (s, sx 1): its ink with
 * a bearing of PICTURE_BEARING each side (a letter's sides: the spaces either side of it are the line's word spaces), its cell drawn
 * from pen + x0 - ink[0]. */
#define PICTURE_BEARING 0.5f
static int picture_metrics(pc_tex_view view, int page_x, glyph_metrics* m)
{
    const glyph_info* g = &m->g;
    if (icon_metrics(view, page_x, m))
        return 1;
    if (!ink(view, page_x, g->box_u, g->box_v, g->box_w, g->box_h, g->threshold, m->ink))
        return 0; /* (blank: nothing to set) */
    m->picture = 1;
    m->s = m->sx = 1.0f;
    m->x0 = PICTURE_BEARING, m->x1 = PICTURE_BEARING + (float)(m->ink[2] - m->ink[0]);
    m->adv = m->x1 + PICTURE_BEARING;
    m->base = (float)m->ink[3], m->pivot = (m->ink[1] + m->ink[3]) * 0.5f;
    return 1;
}

/* A picture's advance as the game's: from its pen to its cell's right edge plus what the game's advance leaves after it. */
static float picture_advance(const glyph_metrics* m)
{
    return fmaxf(m->adv, (float)((m->g.advance ? m->g.advance : 12) - m->ink[0]) + m->x0);
}

/* A laid-out glyph's image: the glyph at its pen (texel column `left`), cell
 * rows from the top (rows below 12: under the cell). */
typedef struct {
    int style;
    unsigned drawn;
    float s, sx, base, pivot, slant, bold;
    int left, w, h, lo, hi;
    float stroke; /* an outline this wide (PS1 pixels) of CLUT index 1, the ramp from lo inside (0: none) */
    int label;    /* a label's colours (PC_UI_DIST_LABEL): lo its outline's CLUT index (1: drawn as an outline), hi its lettering's */
    float em;     /* PS1 pixels per em of its text (an icon's: the text's, not its field's; 0: SDF_EM * s) */
} text_image;

#define RUN_GLYPHS 1024
typedef struct {
    glyph_metrics m;
    float x, top, k;   /* the original glyph's left and its cell's top on screen, screen pixels per texel */
    int clip[4];
    unsigned tpage, clut;
    int ok;            /* metrics known */
    unsigned string;   /* the printer's string (0: unknown: drawn glyph by glyph) */
    float advance;     /* the printer's advance after it (texels) */
    float pen;         /* laid out (screen pixels) */
    float sx;          /* its horizontal scale as laid out (PS1 pixels per field pixel) */
    int image;
    int seg;           /* its segment in the line (set_pens; 0: placed in its own cell) */
    unsigned run;      /* its segment's number in the layout call (the line's first glyph's place in the order, and seg; 0: none): pc_ui_text_quad.run */
    int column;        /* it starts a column of a list (mark_columns): a segment starts here */
    int list;          /* which list or text box its printer said it is of (PC_TEXT_LIST_*; 0: not said) */
    int told;          /* what its printer said of its string's alignment (PC_TEXT_ALIGN_*; 0: nothing) */
    int boxed, align;  /* its string's box was found (box: x0, y0, x1, y1), and its alignment (ALIGN_*) */
    float box[4], room[2]; /* ... and the room it was set in (screen pixels, left and right limit of its ink) */
} run_glyph;
static run_glyph run[RUN_GLYPHS];
static text_image images[RUN_GLYPHS];
static int image_count;

/* The lines report (RPC ui_text lines): the newest frame's laid-out glyphs. */
#define REPORT_GLYPHS 1024
typedef struct {
    int line, segment;     /* line and segment (a run of glyphs set together) numbers in the frame */
    int composed;          /* laid out when presented (speech), not when the frame was recorded (menus) */
    unsigned codepoint;
    float x, top, k;       /* the original glyph: left, cell top, scale */
    float advance;         /* the printer's advance (texels) */
    unsigned string;       /* the printer's string */
    float ink[4];          /* its ink (screen) */
    int list;              /* which list or text box it is of (PC_TEXT_LIST_*) */
    int boxed, align, told; /* its string's box found, its alignment (ALIGN_*), what its printer said of it (PC_TEXT_ALIGN_*) */
    float box[4], room[2]; /* the box (screen), the limits its string's ink was set within */
    float pen, quad_x;     /* laid out: the pen and the image's left edge on screen (a picture: its cell's left) */
    int picture;           /* a picture of its line (glyph_info picture): its original drawn at quad_x, codepoint the pictograph's */
    int icon;              /* a pictograph drawn as an icon or the font's arrow (icon_metrics), codepoint the pictograph's */
    text_image image;
} report_glyph;
static report_glyph report[REPORT_GLYPHS];
static int report_count, report_lines, report_segments;
static int report_stale[2] = { 1, 1 }; /* by source: recorded frames' text, presented (composed) text */
int pc_ui_text_composed_run;           /* gpu_hw.c: the layout run now is a presented frame's own */
float pc_ui_text_report_shift;         /* ... and the report places it where the recorded frame's text is (its buffer) */
static int report_unexplained; /* glyphs no printer reported (drawn glyph by glyph) */
/* mark_columns' memory is the game frames' own: aged by game frames (pc_ui_text_recording) and taught only by a game frame's own picture,
 * by its recorded text and the first image presented after it arrived (its tick image), never by the images after it (pc_ui_text_between: their
 * composed text reads it). A game frame's columns are then the same however many images a display
 * shows between frames: taught by the in-betweens, Rename's grid going out was set with other columns at the game's rate than in its own picture. */
static unsigned column_frame = 100; /* (the zeroed records are stale) */
static int column_active;         /* ... a record was made or kept since */
int pc_ui_text_between;
int pc_ui_text_untaught;
static void report_drop(int composed)
{
    int kept = 0;
    for (int i = 0; i < report_count; i++)
        if (report[i].composed != composed)
            report[kept++] = report[i];
    report_count = kept;
    if (!kept)
        report_lines = report_segments = report_unexplained = 0;
}
/* Game frames since presented text was last laid out: two, and the report keeps none. An image shown again is not laid out again (its
 * picture is kept), but every game frame that shows presented text lays it out. The file menu's panels are laid out by the present pass while
 * they slide in (window records) and are the recorded frame's text at rest: the last composed run stayed in the report for good, laid out with
 * the settings of then (ui_text_smoke read its LOAD past the ui_text_line_slack bound the screen's own LOAD kept). */
static int composed_idle;
void pc_ui_text_frame(void)
{
    report_stale[1] = 1; /* (a presented image: composed text is laid out again, a recorded frame's is not) */
}

/* The boxes strings are set inside: the bounds of the 2D primitives drawn lately (windows, bars, gradients; gpu_hw.c reports each
 * one, pc_ui_text_box_note), in their drawing area. A string's box is the smallest of them that holds the game's ink of it and
 * the height of its cell; of boxes as small, the one drawn last (the one on top: a menu row's band, not its shadow, the same size 2
 * pixels down and right; each box's serial, not the ring slot it fell in, which turns as the ring wraps: a row's label as wide as
 * its row was set left on its shadow, centred on its band, every so often). A window is redrawn every frame; one that moved is the new one. They are kept for BOX_AGE recorded frames (pc_ui_text_recording counts the frames that drew something), not
 * for a time: a string and its window are of one game frame, however many clock counts a slow frame took between their draws. */
#define BOX_SLOTS 512
#define BOX_AGE 3 /* recorded frames: the window's draw, the text's, and the flush of the text after the frame closed */
#define BOX_MIN_W 16
#define BOX_MIN_H 10
static struct {
    int x0, y0, x1, y1, clip[4];
    unsigned stamp, serial; /* (serial: box_next as it was noted) */
} boxes[BOX_SLOTS];
static unsigned box_next, box_frame; /* (box_frame: recorded frames closed so far) */
static pthread_mutex_t box_lock = PTHREAD_MUTEX_INITIALIZER;
void pc_ui_text_recording(void)
{
    pthread_mutex_lock(&box_lock);
    ++box_frame;
    pthread_mutex_unlock(&box_lock);
    column_frame += column_active, column_active = 0; /* (a game frame that laid out no text is not an age) */
    if (++composed_idle == 2)
        report_drop(1);
    report_stale[0] = 1; /* a recorded frame closed: its menus' text is new */
}
void pc_ui_text_box_note(const int* clip, int x0, int y0, int x1, int y1)
{
    if (x1 - x0 < BOX_MIN_W || y1 - y0 < BOX_MIN_H)
        return;
    pthread_mutex_lock(&box_lock);
    unsigned i = box_next % BOX_SLOTS;
    boxes[i].serial = box_next++;
    boxes[i].x0 = x0, boxes[i].y0 = y0, boxes[i].x1 = x1, boxes[i].y1 = y1;
    memcpy(boxes[i].clip, clip, sizeof boxes[i].clip);
    boxes[i].stamp = box_frame + 1; /* (0: never) */
    pthread_mutex_unlock(&box_lock);
}
/* The box holding x in [x0, x1] and the cell rows [top, top + 12 k] in drawing area `clip`: 1 and box[4] (x0, y0, x1, y1), else 0
 * (a primitive covering the whole drawing area is a backdrop: none). */
static int found_box(const int* clip, float x0, float x1, float top, float k, float* box)
{
    float best = 1e30f;
    unsigned newest = 0;
    int found = 0;
    pthread_mutex_lock(&box_lock);
    const unsigned now = box_frame + 1;
    for (int i = 0; i < BOX_SLOTS; i++) {
        if (!boxes[i].stamp || now - boxes[i].stamp > BOX_AGE || memcmp(boxes[i].clip, clip, sizeof boxes[i].clip))
            continue;
        if (boxes[i].x0 > x0 + 1.0f || boxes[i].x1 < x1 - 1.0f || boxes[i].y0 > top + 3 * k || boxes[i].y1 < top + 9 * k)
            continue;
        if (boxes[i].x0 <= clip[0] + 1 && boxes[i].x1 >= clip[0] + clip[2] - 1 && boxes[i].y0 <= clip[1] + 1
            && boxes[i].y1 >= clip[1] + clip[3] - 1)
            continue; /* (the drawing area itself: a backdrop, no box) */
        float area = (float)(boxes[i].x1 - boxes[i].x0) * (float)(boxes[i].y1 - boxes[i].y0);
        if (area < best || (area == best && (int)(boxes[i].serial - newest) > 0))
            best = area, newest = boxes[i].serial, found = 1, box[0] = (float)boxes[i].x0, box[1] = (float)boxes[i].y0,
            box[2] = (float)boxes[i].x1, box[3] = (float)boxes[i].y1;
    }
    pthread_mutex_unlock(&box_lock);
    return found;
}

/* A glyph's ink per field row (field pixels from its origin). */
static const float* profile(glyph_field* g)
{
    if (!g->profile) {
        int y0 = (int)floorf(g->bottom) - 1, rows = (int)ceilf(g->top) + 2 - y0;
        float* p = malloc(sizeof *p * 2 * (size_t)(rows > 0 ? rows : 1));
        if (!p)
            return NULL;
        for (int r = 0; r < rows; r++) {
            float lo = 1e9f, hi = -1e9f;
            for (float x = g->x0 - 2; x <= g->x1 + 2; x += 0.25f)
                if (distance_at(g, x, y0 + r + 0.5f) > 0)
                    lo = fminf(lo, x), hi = fmaxf(hi, x);
            p[r * 2] = lo, p[r * 2 + 1] = hi;
        }
        g->profile_y0 = y0, g->profile_rows = rows;
        g->profile = p;
    }
    return g->profile;
}
/* The least pen distance (texels) from glyph p to the next glyph q at which
 * their ink stays MIN_GAP apart on every row (both sheared alike: the slant
 * cancels on a row, only the rows' places in each glyph differ). */
static float apart(const glyph_metrics* p, const glyph_metrics* q, float slant)
{
    glyph_field *fp = (glyph_field*)p->f, *fq = (glyph_field*)q->f;
    const float *a = fp ? profile(fp) : NULL, *b = fq ? profile(fq) : NULL; /* (a picture: its box) */
    float need = p->x1 - q->x0 + MIN_GAP; /* (without profiles: the boxes) */
    if (!a || !b)
        return need;
    need = -1e9f;
    for (float yo = 0.125f; yo < 12 + DESCENT_ROWS; yo += 0.25f) {
        int ra = (int)floorf((p->base - yo) / p->s) - fp->profile_y0;
        int rb = (int)floorf((q->base - yo) / q->s) - fq->profile_y0;
        if (ra < 0 || rb < 0 || ra >= fp->profile_rows || rb >= fq->profile_rows || a[ra * 2] > a[ra * 2 + 1]
            || b[rb * 2] > b[rb * 2 + 1])
            continue;
        float shift_p = slant * (p->pivot - yo), shift_q = slant * (q->pivot - yo);
        float right = a[ra * 2 + 1] * p->sx + shift_p, left = b[rb * 2] * q->sx + shift_q;
        need = fmaxf(need, right - left + MIN_GAP);
    }
    return need > -1e8f ? need : p->x1 - q->x0 + MIN_GAP;
}

/* Columns of a list: the game pads the names of a list with spaces so that the next field starts at one place in every row
 * ("WARLOCK   (ATT)", "SHAMAN    (REC)": the class list). A segment starts after a gap of more than three spaces only, so
 * a row padded by fewer was set after its name in the font's advances and its field drifted off the column. A glyph that
 * starts after spaces (a gap of one or more) in one string, at the same offset from its row's first glyph (and style and size) as
 * in other rows of its list, some of them padded (a gap of more than two spaces: words of text that happen to start at one offset are not a
 * column), starts a column: its row's segment starts at its original x (run_glyph.column). Offsets, not x: a list sliding in has its rows
 * staggered. Which rows are one list is therefore not seen in where they are but said by their printers (pc_text_list): "yet" in the
 * information box's "Ashley has yet to learn" starts at the offset of the class list's "(ATT)", and is no row of it.
 * - The rows of a menu: COLUMN_ROWS of one list, one of them padded. They come in runs of their own (each row is drawn between other
 *   things), so the candidates are kept for the last few game frames (pc_ui_text_recording): a row sees the rows drawn after it a frame ago.
 *   A row once in its list's column stays in it while it is drawn (the chosen row goes up to be the heading of the next list as the
 *   others leave).
 * - The lines of a text box (text_column): a text holds tables and sentences both, so the rows are lines directly under one another. */
#define COLUMN_ROWS 3
#define COLUMN_PADDING 15.0f /* texels: a gap of more than two spaces is padding (a space between words is one) */
#define COLUMN_SAME 0.75f /* texels: the same offset */
#define COLUMN_RECORDS 256
#define COLUMN_AGE 6 /* game frames a record lives */
static struct {
    float offset, start, top, k; /* (start: the row's first glyph's x) */
    int style, wide, list;
    int column; /* the row was in its list's column */
    unsigned frame;
    uint32_t row; /* which row: its letters up to the column (row_key) */
} column_record[COLUMN_RECORDS];
/* A row by its letters before the glyph `j` of `order` (from `start`): the same row wherever it is drawn (a page scrolling draws a row
 * at another height each frame, and the game draws each frame into the other half of VRAM, by another printer call: one row, not a
 * list's rows). A list's rows are other words. */
static uint32_t row_key(const int* order, int start, int j)
{
    uint32_t h = 2166136261u;
    for (int i = start; i < j; i++)
        h = (h ^ run[order[i]].m.g.codepoint) * 16777619u;
    return h;
}
/* A restore: the rows the columns were learned from are another time's (the game's frames after the state's), forgotten as if aged out. */
void pc_ui_text_restored(void) { column_frame += COLUMN_AGE + 1, column_active = 0; }

/* The lines of the text boxes as last drawn, each with where its words start, for the tables in them (text_column). A box's lines come in
 * runs of any number of lines (something drawn between two lines ends a run), so a line is looked up among the lines of its own picture so far
 * and of the pictures just before: by its letters, as the text scrolls. */
#define TEXT_PITCH 13.0f /* texels from a line of a text box to the next (the game's printers) */
#define TEXT_LINES 96
#define TEXT_LINE_WORDS 24
#define TEXT_AGE 3 /* game frames a line lives */
static struct text_line {
    int list, style, composed, words;
    float k, top;
    uint32_t letters; /* row_key of the whole line */
    unsigned frame;
    float word[TEXT_LINE_WORDS]; /* texels from the line's first glyph to a word after spaces */
    unsigned char padded[TEXT_LINE_WORDS]; /* ... which are more than two spaces */
} text_lines[TEXT_LINES];

static void text_line_note(const int* order, int a, int b, int composed)
{
    const run_glyph* first = &run[order[a]];
    const uint32_t letters = row_key(order, a, b);
    struct text_line* l = &text_lines[0];
    for (int i = 0; i < TEXT_LINES; i++) {
        struct text_line* o = &text_lines[i];
        if (o->frame == column_frame && o->composed == composed && o->list == first->list && o->style == first->m.g.style && o->k == first->k
            && o->top == first->top && o->letters == letters) {
            l = o;
            break;
        }
        if (o->frame < l->frame)
            l = o; /* (the oldest) */
    }
    *l = (struct text_line){ .list = first->list, .style = first->m.g.style, .composed = composed, .k = first->k, .top = first->top,
        .letters = letters, .frame = column_frame };
    for (int j = a + 1; j < b && l->words < TEXT_LINE_WORDS; j++) {
        const run_glyph *prev = &run[order[j - 1]], *r = &run[order[j]];
        const float gap = (r->x - prev->x) / r->k - prev->advance;
        if (gap < 2.5f || !prev->ok || !r->ok || prev->m.picture || r->m.picture || prev->m.icon || r->m.icon)
            continue;
        l->word[l->words] = (r->x - first->x) / r->k, l->padded[l->words++] = gap >= COLUMN_PADDING;
    }
}

/* Whether line `l` has a word at `offset`: 0 no, 1 yes, 2 padded to it. */
static int text_line_word(const struct text_line* l, float offset)
{
    for (int i = 0; i < l->words; i++)
        if (fabsf(l->word[i] - offset) <= COLUMN_SAME)
            return 1 + l->padded[i];
    return 0;
}

/* The line of l's picture `way` (-1 above, 1 below) it in its box; NULL: none. */
static const struct text_line* text_line_beside(const struct text_line* l, int way)
{
    for (int i = 0; i < TEXT_LINES; i++) {
        const struct text_line* o = &text_lines[i];
        if (o->frame == l->frame && o->composed == l->composed && o->list == l->list && o->style == l->style && o->k == l->k
            && fabsf(o->top - l->top - (float)way * TEXT_PITCH * l->k) <= 0.5f)
            return o;
    }
    return NULL;
}

/* Whether the word `offset` texels into the line [a, b) of a text box starts a column of a table in the text: of the lines one directly under
 * another that each have a word at that offset, its own among them, two are padded to it. (One is not enough: the manual leaves room in its
 * sentences for a button's picture, "or the    button at".) */
static int text_column(const int* order, int a, int b, int composed, float offset)
{
    const run_glyph* first = &run[order[a]];
    const uint32_t letters = row_key(order, a, b);
    for (unsigned age = 0; age < TEXT_AGE; age++) {
        const struct text_line* own = NULL; /* (the same letters twice in a text: the nearer) */
        for (int i = 0; i < TEXT_LINES; i++) {
            const struct text_line* o = &text_lines[i];
            if (o->frame + age == column_frame && o->composed == composed && o->list == first->list && o->style == first->m.g.style
                && o->k == first->k && o->letters == letters && (!own || fabsf(o->top - first->top) < fabsf(own->top - first->top)))
                own = o;
        }
        if (!own)
            continue;
        int padded = text_line_word(own, offset) == 2;
        for (int way = -1; way <= 1; way += 2)
            for (const struct text_line* l = text_line_beside(own, way); l && text_line_word(l, offset); l = text_line_beside(l, way))
                padded += text_line_word(l, offset) == 2;
        if (padded >= 2)
            return 1;
    }
    return 0;
}

static int same_row(const run_glyph* p, const run_glyph* q)
{
    return p->m.g.style == q->m.g.style && p->top == q->top && p->k == q->k && !memcmp(p->clip, q->clip, sizeof p->clip);
}
static int row_end(const int* order, int start, int glyphs)
{
    int end = start + 1;
    while (end < glyphs && same_row(&run[order[start]], &run[order[end]]))
        ++end;
    return end;
}

static void mark_columns(const int* order, int glyphs)
{
    const int learn = !(pc_ui_text_composed_run && pc_ui_text_between) && !pc_ui_text_untaught;
    for (int a = 0, b; learn && a < glyphs; a = b) { /* (every line of the run first: a line sees those above and below it) */
        b = row_end(order, a, glyphs);
        if (run[order[a]].list >= PC_TEXT_LIST_BOX)
            text_line_note(order, a, b, pc_ui_text_composed_run != 0);
    }
    for (int j = 1, start = 0; j < glyphs; j++) {
        run_glyph *prev = &run[order[j - 1]], *r = &run[order[j]];
        if (!same_row(r, prev)) {
            start = j; /* another row */
            continue;
        }
        if (!prev->ok || !r->ok || !r->string || prev->string != r->string || r->m.g.style == PC_UI_TEXT_DIALOGUE
            || prev->m.picture || r->m.picture || prev->m.icon || r->m.icon)
            continue; /* (a list's columns are its words': pictures set apart by the game's art, the manual's arrows between its icons, are not) */
        float gap = (r->x - prev->x) / r->k - prev->advance;
        if (gap < 2.5f)
            continue;
        float offset = (r->x - run[order[start]].x) / r->k;
        column_active |= learn;
        if (r->list >= PC_TEXT_LIST_BOX) {
            r->column = text_column(order, start, row_end(order, start, glyphs), pc_ui_text_composed_run != 0, offset);
            continue;
        }
        int free_slot = 0, found = 0, rows = 0, wide = gap >= COLUMN_PADDING, column = 0;
        const uint32_t row = row_key(order, start, j);
        for (int i = 0; i < COLUMN_RECORDS; i++) {
            if (column_record[i].frame + COLUMN_AGE < column_frame) /* (stale) */
                free_slot = i;
            else if (column_record[i].list == r->list && column_record[i].style == r->m.g.style && column_record[i].k == r->k
                && fabsf(column_record[i].offset - offset) <= COLUMN_SAME) {
                /* (the offset within the row, not where the row is: a list sliding in has its rows staggered, row by row) */
                wide |= column_record[i].wide;
                column |= column_record[i].row == row && column_record[i].column;
                /* (a row's padding is what it is now: a row once set as one line, a window's records sliding in, is not padded for ever) */
                if (column_record[i].top == r->top || column_record[i].row == row) { /* (this row, here or a moment ago elsewhere) */
                    if (learn)
                        column_record[i].frame = column_frame, column_record[i].wide = gap >= COLUMN_PADDING, column_record[i].top = r->top,
                        column_record[i].row = row;
                    found = 1;
                } else
                    ++rows; /* another row of the list */
            }
        }
        ++rows; /* (this one) */
        if (!found && learn) {
            column_record[free_slot].offset = offset, column_record[free_slot].top = r->top;
            column_record[free_slot].start = run[order[start]].x;
            column_record[free_slot].k = r->k, column_record[free_slot].style = r->m.g.style;
            column_record[free_slot].list = r->list;
            column_record[free_slot].frame = column_frame;
            column_record[free_slot].wide = gap >= COLUMN_PADDING, column_record[free_slot].row = row;
        }
        column |= rows >= COLUMN_ROWS && wide;
        r->column = column;
        for (int i = 0; learn && i < COLUMN_RECORDS; i++)
            if (column_record[i].frame == column_frame && column_record[i].list == r->list && column_record[i].style == r->m.g.style
                && column_record[i].k == r->k && column_record[i].row == row && fabsf(column_record[i].offset - offset) <= COLUMN_SAME)
                column_record[i].column = column;
    }
}

static int glyph_order(const void* a, const void* b)
{
    const run_glyph *p = &run[*(const int*)a], *q = &run[*(const int*)b];
    if (p->m.g.style != q->m.g.style)
        return p->m.g.style - q->m.g.style;
    if (p->k != q->k)
        return p->k < q->k ? -1 : 1;
    if (p->top != q->top)
        return p->top < q->top ? -1 : 1;
    int c = memcmp(p->clip, q->clip, sizeof p->clip);
    if (c)
        return c;
    if (p->x != q->x)
        return p->x < q->x ? -1 : 1;
    return *(const int*)a - *(const int*)b;
}

/* A glyph in its own cell (ui_text_layout glyph, and glyphs no printer
 * reported): placed as pc_ui_text_render places it (centred on the
 * original's ink, condensed to the game's advance where wider), but drawn
 * whole: its descenders below the cell. */
/* Where a picture's cell is drawn, as its line set it. */
static float picture_left(const run_glyph* r)
{
    return r->pen + (r->m.x0 - r->m.ink[0]) * r->k;
}

static void place_in_cell(run_glyph* r)
{
    const glyph_metrics* m = &r->m;
    if (m->picture) { /* (the original, where it is) */
        r->sx = 1.0f, r->pen = r->x + (m->ink[0] - m->x0) * r->k, r->seg = 0;
        return;
    }
    float advance = r->advance > 0 ? r->advance : m->g.advance ? (float)m->g.advance : 12.0f;
    float room = fmaxf((float)(m->ink[2] - m->ink[0]), advance) + 0.5f, wide = m->f->x1 - m->f->x0;
    r->sx = wide * m->sx > room ? room / wide : m->sx;
    float cx_t = (m->ink[0] + m->ink[2]) * 0.5f, cx_s = (m->f->x0 + m->f->x1) * 0.5f;
    r->pen = r->x + (cx_t - cx_s * r->sx) * r->k;
    r->seg = 0;
}

/* The pens of one line's glyphs (by x), segment by segment (r->seg, from
 * seg0 + 1); PC_UI_TEXT_LAYOUT_GLYPH: each in its own cell. */
static void set_pens(run_glyph* const* line, int n, float slant, int mode, int seg0)
{
    run_glyph* prev = NULL;
    int segment = seg0;
    for (int j = 0; j < n; j++) {
        run_glyph* r = line[j];
        if (!r->ok)
            continue;
        if (!r->string || mode == PC_UI_TEXT_LAYOUT_GLYPH) {
            prev = NULL; /* in its cell: the next glyph starts afresh */
            place_in_cell(r);
            continue;
        }
        r->sx = r->m.sx;
        const glyph_metrics* m = &r->m;
        float k = r->k;
        /* With ui_text_line_slack 0 or more: ink ends at most that far after the original's. */
        float slack = PC_UI_DRAW_SETTING(line_slack, pc_ui_text_line_slack);
        float cap = slack >= 0 ? r->x + (m->ink[2] + slack - m->x1) * k : 1e30f;
        if (prev) {
            const glyph_metrics* q = &prev->m;
            /* The printer's own advance: what is left over are its spaces. */
            float gap = (r->x - prev->x) / k - prev->advance;
            if (prev->string != r->string || gap < -1.5f || gap > 18.5f || r->column)
                prev = NULL; /* another string or a column */
            else {
                int spaces = gap >= 2.5f ? (int)lrintf(gap / 6.0f) : 0;
                /* (After a picture with no space between, the game's own distance: the text it touches, the manual's "★Note", starts
                 * where the game's does, under it the lines it indents to; with a space, the line's word space.) */
                float pen = prev->pen + (q->picture && !spaces ? picture_advance(q) : q->adv) * k;
                /* (A space beside a picture is the letter's font's: a picture has none; between two pictures, the game's.) */
                const font_file* font = m->font ? m->font : q->font;
                if (spaces && font) {
                    int space = stbtt_FindGlyphIndex(&font->info, ' '), w, lsb;
                    stbtt_GetGlyphHMetrics(&font->info, space, &w, &lsb);
                    const float sx = m->font && q->font ? fmaxf(q->sx, m->sx) : m->font ? m->sx : q->sx;
                    pen += spaces * w * font->scale * sx * PC_UI_DRAW_SETTING(word_space, pc_ui_text_word_space) * k;
                } else if (spaces)
                    pen += spaces * 6.0f * k;
                else if (q->font && q->font == m->font)
                    pen += stbtt_GetGlyphKernAdvance(&m->font->info, q->index, m->index) * m->font->scale
                         * (q->sx + m->sx) * 0.5f * k;
                /* Tightened where the bound (ui_text_line_slack) runs ahead, never into the previous glyph, and a space the game left
                 * stays a space (ui_text_word_gap of blank ink, not just ui_text_min_gap: the font's capitals are wider than the game's,
                 * a long word ate the space after it); the segment is condensed afterwards (fit_string, fit_segment) where it leaves its room. */
                float floor_ = prev->pen + (apart(q, m, slant) + (spaces ? fmaxf(PC_UI_DRAW_SETTING(word_gap, pc_ui_text_word_gap) - MIN_GAP, 0.0f) : 0.0f)) * k;
                r->pen = fmaxf(fminf(pen, cap), floor_);
            }
        }
        if (!prev) { /* a segment's first glyph: its ink starts where the original's does */
            r->pen = r->x + (m->ink[0] - m->x0) * k;
            ++segment;
        }
        r->seg = segment;
        prev = r;
    }
}

/* ui_text_bubble_align centre: the shift that centres glyphs [a, b) (one
 * segment, set) within the original's extent of the same glyphs. */
static float centring(run_glyph* const* line, int a, int b)
{
    const run_glyph *p = line[a], *q = line[b - 1];
    float o0 = p->x + p->m.ink[0] * p->k, o1 = q->x + q->m.ink[2] * q->k;
    float l0 = p->pen + p->m.x0 * p->k, l1 = q->pen + q->m.x1 * q->k;
    return ((o0 + o1) - (l0 + l1)) * 0.5f;
}

/* A glyph's metrics `c` times as wide. */
static void condense(glyph_metrics* m, float c)
{
    if (m->picture)
        return; /* (the original, at its size) */
    m->sx *= c, m->adv *= c, m->x0 *= c, m->x1 *= c;
}

/* ui_text_line_slack 0 or more (the old bound). Segment [a, b) (set) condensed until its ink
 * ends at most that far after the original's: where the font's letters are wider than the game's, keeping them from touching
 * (apart) can run a line long. */
static void fit_segment(run_glyph* const* line, int a, int b, float slant)
{
    float slack = PC_UI_DRAW_SETTING(line_slack, pc_ui_text_line_slack);
    for (int pass = 0; pass < 6; pass++) {
        const run_glyph *p = line[a], *q = line[b - 1];
        float end = q->x + (q->m.ink[2] + slack) * q->k;
        float l0 = p->pen + p->m.x0 * p->k, l1 = q->pen + q->m.x1 * q->k;
        if (l1 <= end + 0.01f || l1 <= l0)
            return;
        float c = fmaxf((end - l0) / (l1 - l0), 0.5f);
        for (int j = a; j < b; j++)
            condense(&line[j]->m, c);
        set_pens(line + a, b - a, slant, PC_UI_TEXT_LAYOUT_LINE, line[a]->seg - 1);
    }
}

/* A string's alignment, read off the game's placement of it in its box. */
enum { ALIGN_LEFT = 0, ALIGN_CENTRE = 1, ALIGN_RIGHT = 2 };
static const char* const align_names[3] = { "left", "centre", "right" };

/* Segment [a, b) of the `n` glyphs of `line` (set, from the game's start of it) kept inside its room: the box found under it (less
 * ui_text_box_margin; where none, ui_text_unboxed_room past the game's ink each side) and the neighbouring segments
 * of the line. It is condensed only if the room is narrower than it (fit_segment's way, never below half), then placed as the game
 * placed it: left (its first ink where the game's starts), centred (on the game's centre) or right (its last ink where the game's
 * ends); `force` (an ALIGN_*, or -1) is the caller's alignment, else it is read off the string's place in its box (ui_text_align_*).
 * Returns how far the glyphs were moved. */
static float fit_string(run_glyph* const* line, int n, int a, int b, float slant, int force)
{
    run_glyph *first = line[a], *last = line[b - 1];
    const float k = first->k;
    const float o0 = first->x + first->m.ink[0] * k, o1 = last->x + last->m.ink[2] * k;
    const float margin = PC_UI_DRAW_SETTING(box_margin, pc_ui_text_box_margin);
    const float gap = PC_UI_DRAW_SETTING(word_gap, pc_ui_text_word_gap);
    float box[4], left, right;
    int boxed = found_box(first->clip, o0, o1, first->top, k, box);
    if (boxed)
        left = box[0] + margin, right = box[2] - margin;
    else {
        float room = PC_UI_DRAW_SETTING(unboxed_room, pc_ui_text_unboxed_room);
        left = o0 - room, right = o1 + room;
    }
    /* (Not clipped to the drawing area: a window sliding in or out is cut by it for a few frames, and the string in it must keep
     * its gaps while it moves; its box is as far as the string goes.) */
    left = fminf(left, o0), right = fmaxf(right, o1); /* (the game's own ink is always inside) */
    if (a > 0 && line[a - 1]->ok && line[a - 1]->seg && line[a - 1]->seg != first->seg) {
        const run_glyph* p = line[a - 1];
        left = fmaxf(left, fminf(p->pen + p->m.x1 * p->k + gap, o0));
    }
    if (b < n && line[b]->ok && line[b]->seg && line[b]->seg != first->seg) {
        const run_glyph* q = line[b];
        right = fminf(right, fmaxf(q->x + q->m.ink[0] * q->k - gap, o1));
    }
    int align = force;
    /* A printer that knows its string's alignment says so (pc_text_align_hint): the game's own mark (the text boxes' justify code, a
     * plugin's align), not the string's gaps to its box, which a left-aligned line as wide as the box shows as equal. */
    const int told = first->told;
    if (align < 0 && told >= PC_TEXT_ALIGN_LEFT && told <= PC_TEXT_ALIGN_RIGHT)
        align = told - PC_TEXT_ALIGN_LEFT;
    if (align < 0) {
        align = ALIGN_LEFT;
        if (boxed) {
            const float lg = o0 - box[0], rg = box[2] - o1;
            int others = 0; /* the other strings of this line in the same box */
            for (int j = 0; j < n; j++) {
                const run_glyph* r = line[j];
                if (r->ok && r->seg && r->seg != first->seg && (j == 0 || line[j - 1]->seg != r->seg)
                    && r->x + r->m.ink[0] * r->k >= box[0] && r->x + r->m.ink[2] * r->k <= box[2])
                    ++others;
            }
            if (!others && fabsf(lg - rg) <= PC_UI_DRAW_SETTING(align_tolerance, pc_ui_text_align_tolerance))
                align = ALIGN_CENTRE;
            else if (rg <= PC_UI_DRAW_SETTING(align_edge, pc_ui_text_align_edge) && lg >= rg + PC_UI_DRAW_SETTING(align_edge, pc_ui_text_align_edge))
                align = ALIGN_RIGHT;
        }
    }
    float l0 = 0, l1 = 0;
    for (int pass = 0; pass < 7; pass++) {
        l0 = first->pen + first->m.x0 * k, l1 = last->pen + last->m.x1 * k;
        const float centre = (o0 + o1) * 0.5f;
        const float allowed = align == ALIGN_LEFT ? right - l0 : align == ALIGN_RIGHT ? o1 - left : 2.0f * fminf(centre - left, right - centre);
        if (pass == 6 || l1 - l0 <= allowed + 0.01f || l1 <= l0)
            break;
        float c = fmaxf(allowed / (l1 - l0), 0.5f);
        for (int j = a; j < b; j++)
            condense(&line[j]->m, c);
        set_pens(line + a, b - a, slant, PC_UI_TEXT_LAYOUT_LINE, first->seg - 1);
    }
    float shift = align == ALIGN_LEFT ? 0.0f : align == ALIGN_RIGHT ? o1 - l1 : (o0 + o1 - l0 - l1) * 0.5f;
    for (int j = a; j < b; j++) {
        line[j]->pen += shift;
        line[j]->boxed = boxed, line[j]->align = align;
        if (boxed)
            memcpy(line[j]->box, box, sizeof box);
        line[j]->room[0] = left, line[j]->room[1] = right;
    }
    return shift;
}

/* The game's whole line (text_lines.c, battle builds): each glyph's index
 * and x, from the text box that draws it. */
extern int pc_text_box_line(int x, int y, int glyph, int* glyphs, int* xs, int max) __attribute__((weak));

/* Talk bubbles: each segment of a line fitted (fit_segment) and, with
 * ui_text_bubble_align centre, centred within the original's extent of its
 * glyphs. A bubble types its page out letter by letter, so the glyphs drawn
 * are often only the start of the line: the whole line comes from the
 * game's text box (the page walked as the game walks it) and is set and
 * fitted in full, so each letter is drawn where it will stay. A line no box
 * explains (a zooming bubble draws whole lines) is set as drawn. */
static void bubble_segments(pc_tex_view view, run_glyph* const* line, int n, float slant, int centre)
{
    static run_glyph whole[128];
    static run_glyph* list[128];
    const int legacy = PC_UI_DRAW_SETTING(line_slack, pc_ui_text_line_slack) >= 0;
    for (int a = 0; a < n;) {
        if (!line[a]->ok || !line[a]->seg) {
            ++a;
            continue;
        }
        int b = a + 1;
        while (b < n && line[b]->ok && line[b]->seg == line[a]->seg)
            ++b;
        const run_glyph* first = line[a];
        int ids[128], xs[128], count = 0, done = 0;
        float shift = 0;
        if (pc_text_box_line && first->k == 1.0f && a == 0)
            count = pc_text_box_line((int)first->x - first->clip[0], (int)first->top - first->clip[1],
                first->m.g.box_v / 12 * 21 + first->m.g.box_u / 12, ids, xs, 128);
        int prefix = count >= b - a;
        for (int j = 0; prefix && j < b - a; j++)
            prefix = ids[j] == line[a + j]->m.g.box_v / 12 * 21 + line[a + j]->m.g.box_u / 12
                  && xs[j] + first->clip[0] == (int)line[a + j]->x;
        if (prefix) {
            /* The whole line, set as the drawn glyphs are. */
            int m = 0;
            for (int j = 0; j < count; j++) {
                run_glyph* r = &whole[m];
                if (j < b - a)
                    *r = *line[a + j];
                else {
                    memset(r, 0, sizeof *r);
                    r->ok = metrics(view, first->tpage, first->clut, ids[j] % 21 * 12, ids[j] / 21 * 12, 12, &r->m);
                    r->x = (float)(xs[j] + first->clip[0]), r->top = first->top, r->k = 1.0f;
                    r->string = first->string;
                    r->advance = r->m.g.advance ? (float)r->m.g.advance : 12.0f; /* (the game's table: a text box) */
                    if (!r->ok)
                        break; /* (a blank cell: the line as far as it is set) */
                }
                list[m++] = r;
            }
            set_pens(list, m, slant, PC_UI_TEXT_LAYOUT_LINE, 0);
            int end = 1;
            while (end < m && list[end]->seg == list[0]->seg)
                ++end;
            if (end >= b - a) {
                if (legacy)
                    fit_segment(list, 0, end, slant);
                else
                    fit_string(list, m, 0, end, slant, centre ? ALIGN_CENTRE : ALIGN_LEFT);
                for (int j = 0; j < b - a; j++) {
                    line[a + j]->m = list[j]->m;
                    line[a + j]->sx = list[j]->sx;
                    line[a + j]->pen = list[j]->pen;
                    line[a + j]->boxed = list[j]->boxed, line[a + j]->align = list[j]->align;
                    memcpy(line[a + j]->box, list[j]->box, sizeof list[j]->box);
                    memcpy(line[a + j]->room, list[j]->room, sizeof list[j]->room);
                }
                shift = legacy && centre ? centring(list, 0, end) : 0.0f;
                done = 1;
            }
        }
        if (!done) {
            if (legacy) {
                fit_segment(line, a, b, slant);
                shift = centre ? centring(line, a, b) : 0.0f;
            } else
                fit_string(line, n, a, b, slant, centre ? ALIGN_CENTRE : ALIGN_LEFT);
        }
        for (int j = a; j < b; j++)
            line[j]->pen += shift;
        a = b;
    }
}

void pc_ui_text_layout_run(pc_tex_view view, const pc_ui_text_piece_info* pieces, int count, int scale, int mode,
    pc_ui_text_quad* out)
{
    int glyphs = 0, last = -1;
    static int of_piece[4096];
    int reported = mode == (PC_UI_DRAW_SETTING(layout, pc_ui_text_layout) ? PC_UI_TEXT_LAYOUT_LINE : PC_UI_TEXT_LAYOUT_GLYPH);
    image_count = 0;
    if (report_stale[pc_ui_text_composed_run != 0] && reported) {
        /* The report keeps the newest recorded frame's text and the newest presented frame's, each replaced by
         * its own source (menus are laid out when recorded, speech each time it is presented). */
        report_drop(pc_ui_text_composed_run != 0);
        report_stale[pc_ui_text_composed_run != 0] = 0;
        if (pc_ui_text_composed_run)
            composed_idle = 0;
    }
    /* Glyphs: the pieces of one cell at one place. */
    for (int i = 0; i < count; i++) {
        const pc_ui_text_piece_info* p = &pieces[i];
        out[i].image = -1;
        out[i].run = 0;
        out[i].x = p->x, out[i].y = p->y; /* (the original, where it is: a picture's moved below when its line sets it) */
        of_piece[i & 4095] = -1;
        glyph_info g;
        if (i >= 4096 || !identify(p->tpage, p->clut, p->u, p->v, p->u + 11, p->v + p->h - 1, &g))
            continue;
        float top = p->y - (p->v - g.box_v) * p->k;
        int found = -1;
        for (int k = last >= 0 ? last : glyphs - 1, n = 0; n < glyphs; n++, k = k ? k - 1 : glyphs - 1) {
            const run_glyph* r = &run[k];
            if (r->x == p->x && r->top == top && r->k == p->k && r->m.g.box_u == g.box_u && r->m.g.box_v == g.box_v
                && r->m.g.style == g.style && r->clut == p->clut && r->tpage == p->tpage
                && !memcmp(r->clip, p->clip, sizeof r->clip)) {
                found = k;
                break;
            }
        }
        if (found < 0) {
            if (glyphs == RUN_GLYPHS)
                continue;
            run_glyph* r = &run[glyphs];
            memset(r, 0, sizeof *r);
            r->ok = metrics(view, p->tpage, p->clut, g.box_u, g.box_v, 12, &r->m);
            r->x = p->x, r->top = top, r->k = p->k, r->tpage = p->tpage, r->clut = p->clut;
            r->string = p->string, r->advance = p->advance, r->told = p->align, r->list = p->list;
            r->m.g = g; /* (identity even when the metrics failed) */
            memcpy(r->clip, p->clip, sizeof r->clip);
            r->image = -1;
            found = glyphs++;
        }
        if (run[found].string != p->string)
            run[found].string = 0; /* its pieces disagree: glyph by glyph */
        if (run[found].told != p->align)
            run[found].told = 0;
        if (run[found].list != p->list)
            run[found].list = 0;
        last = found;
        of_piece[i] = found;
    }
    /* Lines and segments, each set from its start (in texels of the
     * glyphs' cells: k screen pixels each). */
    static int order[RUN_GLYPHS];
    static run_glyph* line[RUN_GLYPHS];
    for (int k = 0; k < glyphs; k++)
        order[k] = k;
    qsort(order, (size_t)glyphs, sizeof *order, glyph_order);
    if (mode == PC_UI_TEXT_LAYOUT_LINE)
        mark_columns(order, glyphs);
    for (int a = 0; a < glyphs;) {
        int b = a + 1;
        const run_glyph* first = &run[order[a]];
        while (b < glyphs && run[order[b]].m.g.style == first->m.g.style && run[order[b]].top == first->top
            && run[order[b]].k == first->k && !memcmp(run[order[b]].clip, first->clip, sizeof first->clip))
            ++b;
        const pc_ui_text_style* st = &PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[first->m.g.style];
        float bold = st->embolden * SDF_EM, k = first->k;
        for (int j = a; j < b; j++)
            line[j - a] = &run[order[j]];
        set_pens(line, b - a, st->slant, mode, 0);
        if (mode == PC_UI_TEXT_LAYOUT_LINE && first->m.g.style == PC_UI_TEXT_DIALOGUE)
            bubble_segments(view, line, b - a, st->slant, PC_UI_DRAW_SETTING(bubble_align, pc_ui_text_bubble_align) == PC_UI_TEXT_ALIGN_CENTRE);
        else if (mode == PC_UI_TEXT_LAYOUT_LINE)
            for (int j = 0; j < b - a;) { /* each segment fitted */
                int e = j + 1;
                if (line[j]->ok && line[j]->seg) {
                    while (e < b - a && line[e]->ok && line[e]->seg == line[j]->seg)
                        ++e;
                    if (PC_UI_DRAW_SETTING(line_slack, pc_ui_text_line_slack) >= 0)
                        fit_segment(line, j, e, st->slant);
                    else
                        fit_string(line, b - a, j, e, st->slant, -1);
                }
                j = e;
            }
        int segment = -1;
        for (int j = a; j < b; j++) {
            run_glyph* r = &run[order[j]];
            if (r->ok && !r->string && reported)
                ++report_unexplained;
            if (!r->ok)
                continue; /* (not identified: its pieces draw the original) */
            if (r->seg != segment || !r->seg)
                segment = r->seg, ++report_segments;
            const glyph_metrics* m = &r->m;
            if (m->picture) { /* its pieces draw the original where the line set it (below), no image */
                r->run = mode == PC_UI_TEXT_LAYOUT_LINE && r->seg ? ((unsigned)a << 12 | (unsigned)r->seg) + 1 : 0;
                if (reported && report_count < REPORT_GLYPHS) {
                    report_glyph* e = &report[report_count++];
                    memset(e, 0, sizeof *e);
                    e->line = report_lines, e->segment = report_segments, e->composed = pc_ui_text_composed_run != 0;
                    e->picture = 1, e->codepoint = m->g.codepoint;
                    const float at = pc_ui_text_composed_run ? pc_ui_text_report_shift : 0.0f;
                    e->x = r->x + at, e->top = r->top, e->k = k, e->advance = r->advance, e->string = r->string;
                    for (int c = 0; c < 4; c++)
                        e->ink[c] = (c % 2 ? r->top : r->x + at) + m->ink[c] * k;
                    e->boxed = r->boxed, e->align = r->align, e->told = r->told, e->list = r->list;
                    for (int c = 0; c < 4; c++)
                        e->box[c] = r->box[c] + (c % 2 ? 0.0f : at);
                    for (int c = 0; c < 2; c++)
                        e->room[c] = r->room[c] + at;
                    e->pen = r->pen + at;
                    e->quad_x = picture_left(r) + at;
                    e->image.style = m->g.style, e->image.h = 12;
                }
                continue;
            }
            /* Its image. */
            text_image* im = &images[image_count];
            memset(im, 0, sizeof *im);
            im->style = m->g.style;
            im->drawn = m->drawn;
            im->s = m->s, im->sx = r->sx, im->base = m->base, im->pivot = m->pivot;
            im->slant = st->slant, im->bold = m->icon ? bold * m->bold_scale + m->weight : bold + stroke_match(m->g.style, m->f);
            im->em = m->icon ? SDF_EM * m->s * m->bold_scale : 0.0f;
            float lean_lo = fminf(0.0f, st->slant * (m->pivot - (12 + DESCENT_ROWS))),
                  lean_hi = fmaxf(0.0f, st->slant * m->pivot);
            im->left = (int)ceilf(-(m->f->x0 * r->sx + lean_lo)) + 2;
            im->w = im->left + (int)ceilf(m->f->x1 * r->sx + lean_hi) + 2;
            im->h = (int)ceilf(m->base + m->desc + 1.0f);
            im->h = im->h < 12 ? 12 : im->h > 12 + DESCENT_ROWS ? 12 + DESCENT_ROWS : im->h;
            im->lo = 1;
            im->hi = m->hi < 1 ? 1 : m->hi;
            if (im->w <= 0 || im->w > 255)
                continue;
            r->run = mode == PC_UI_TEXT_LAYOUT_LINE && r->seg ? ((unsigned)a << 12 | (unsigned)r->seg) + 1 : 0;
            r->image = image_count++;
            if (reported && report_count < REPORT_GLYPHS) {
                report_glyph* e = &report[report_count++];
                e->line = report_lines, e->segment = report_segments, e->composed = pc_ui_text_composed_run != 0;
                e->codepoint = m->g.codepoint, e->picture = 0, e->icon = m->icon;
                const float at = pc_ui_text_composed_run ? pc_ui_text_report_shift : 0.0f;
                e->x = r->x + at, e->top = r->top, e->k = k, e->advance = r->advance, e->string = r->string;
                e->ink[0] = r->x + at + m->ink[0] * k, e->ink[1] = r->top + m->ink[1] * k;
                e->ink[2] = r->x + at + m->ink[2] * k, e->ink[3] = r->top + m->ink[3] * k;
                e->boxed = r->boxed, e->align = r->align, e->told = r->told, e->list = r->list;
                for (int c = 0; c < 4; c++)
                    e->box[c] = r->box[c] + (c % 2 ? 0.0f : at);
                for (int c = 0; c < 2; c++)
                    e->room[c] = r->room[c] + at;
                e->pen = r->pen + at;
                e->quad_x = r->pen + at - im->left * k;
                e->image = *im;
            }
        }
        report_lines += reported;
        a = b;
    }

    /* Each piece's quad: its rows of its glyph's image (the cell's last row
     * also draws the rows below the cell). */
    for (int i = 0; i < count && i < 4096; i++) {
        int j = of_piece[i];
        if (j >= 0 && run[j].ok && run[j].m.picture) { /* a picture: its original, moved with its line */
            out[i].x = pieces[i].x + (picture_left(&run[j]) - run[j].x);
            out[i].run = run[j].run;
            continue;
        }
        if (j < 0 || run[j].image < 0)
            continue;
        const run_glyph* r = &run[j];
        const text_image* im = &images[r->image];
        pc_ui_text_quad* q = &out[i];
        q->image = r->image;
        q->run = r->run;
        q->k = r->k;
        q->x = r->pen - im->left * r->k;
        q->y = pieces[i].y;
        q->w = im->w, q->h = im->h;
        q->row0 = pieces[i].v - r->m.g.box_v;
        q->row1 = q->row0 + pieces[i].h;
        if (q->row1 >= 12)
            q->row1 = im->h;
    }
}

static uint64_t image_hash(const text_image* im)
{
    const unsigned char* b = (const unsigned char*)im;
    uint64_t h = 1469598103934665603ull ^ PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation);
    for (size_t i = 0; i < sizeof *im; i++)
        h = (h ^ b[i]) * 1099511628211ull;
    return h | 1;
}

static const text_image* status_image(int image);
static int picture_image_key(int image, uint64_t* key, int* w, int* h);
static int picture_image_render(int image, int factor, uint32_t* out);
int pc_ui_text_image_key(int image, uint64_t* key, int* w, int* h)
{
    if (picture_image_key(image, key, w, h))
        return 1;
    const text_image* im = status_image(image);
    if (!im && (image < 0 || image >= image_count))
        return 0;
    if (!im)
        im = &images[image];
    *key = image_hash(im);
    *w = im->w, *h = im->h;
    return 1;
}

/* Coverage of image `im` at texel point (xo, yo) as a signed distance (PS1 pixels, positive inside). */
static float image_distance(const text_image* im, const glyph_field* f, float xo, float yo)
{
    float up = im->base - yo, shift = im->slant * (im->pivot - yo);
    float fx = (xo - im->left - shift) / im->sx, fy = up / im->s;
    return (distance_at(f, fx, fy) + im->bold) * im->s;
}

static int draw_image(const text_image* im, int factor, uint32_t* out)
{
    const glyph_field* f = drawn_field(im->style, im->drawn);
    if (!f)
        return 0;
    int w = im->w * factor, rows = im->h * factor;
    float inv = 1.0f / factor;
    int mode = im->label ? PC_UI_DIST_LABEL : im->stroke > 0 ? PC_UI_DIST_OUTLINED : PC_UI_DIST_RAMP;
    int outlined = im->label > 0 && im->stroke > 0;
    for (int y = 0; y < rows; y++) {
        float yo = (y + 0.5f) * inv;
        for (int x = 0; x < w; x++)
            out[y * w + x] = pc_ui_dist_text(stroke_distance(image_distance(im, f, (x + 0.5f) * inv, yo), im->stroke),
                mode, im->lo, im->hi, outlined, im->em > 0 ? im->em : SDF_EM * im->s);
    }
    return 1;
}

static const text_image* status_image(int image);
int pc_ui_text_image_render(int image, int factor, uint32_t* out)
{
    if (image >= PICTURE_IMAGE_BASE && image < PICTURE_IMAGE_BASE + PICTURE_JOBS)
        return picture_image_render(image, factor, out);
    const text_image* status = status_image(image);
    if (status) {
        if (!draw_image(status, factor, out)) {
            ++stats.failed;
            return 0;
        }
        ++stats.regions;
        return 1;
    }
    if (image < 0 || image >= image_count || !draw_image(&images[image], factor, out)) {
        ++stats.failed;
        return 0;
    }
    ++stats.regions;
    return 1;
}

/* ---- the battle's status words (pc_text_status) ----
 *
 * BATTLE.PRG prints its timing words (vs_battle_drawAbilityTimingResult: TOO FAST!, FAST!,
 * SLOW!, TOO SLOW!, and COOL!, GOOD!, ... for a well-timed chain) and the
 * chain count (vs_battle_drawChainCount: 3 CHAINS) with vs_battle_renderTextRawColor:
 * a sprite per glyph (spaces too, blank) of the info style's capitals, in
 * the game's colour, centred on a point. Its ROOD_PC hooks hand over the
 * packets of each call; with ui_text font the string is set as one word in
 * the status style (font, size, stretch, slant, embolden, stroke, tracking:
 * settings), centred on the original glyphs' ink, and each glyph's
 * sprite draws its glyph's image there (gpu_hw.c), above and below its
 * 10-row box as the size needs. Colours, brightness, places, timing and
 * motion stay the game's. */
#define STATUS_STRINGS 16
#define STATUS_GLYPHS 24
#define STATUS_SCREEN_W 320.0f       /* the field's display width (the words' place is the game's, on it) */
#define STATUS_IMAGE_BASE (1 << 20) /* image ids: STATUS_IMAGE_BASE + string * STATUS_GLYPHS + glyph */
typedef struct {
    unsigned stamp; /* vsync it was printed at */
    unsigned frame; /* the frame its items were made in (pc_frame_serial): an item's key names its slot in that frame alone */
    int count;
    unsigned tpage;
    struct {
        const void* command; /* its sprite's: a packet's command word, or an item's key (pc_frame_item_key) */
        int x, y, u, v, w;
        unsigned clut;
        int space;
    } glyph[STATUS_GLYPHS];
    unsigned generation; /* laid out for this style generation (0: not yet) */
    int ok;
    float dx[STATUS_GLYPHS], dy; /* each glyph's image's top-left from its sprite's */
    text_image image[STATUS_GLYPHS];
    char text[STATUS_GLYPHS + 1];
    float extent[4], original[4]; /* laid-out and original ink (x0, y0, x1, y1) from the first sprite's place */
    pc_text_typeset typeset;      /* a classic draw's (pc/src/classic/typeset.h); set 0: the defaults below */
    int style;                    /* PC_UI_TEXT_STATUS, or PC_UI_TEXT_INFO: a small-capital word (info_words) */
    /* Each letter's ink across as laid out, as the font's own advances and
     * kerning alone would set it (scaled as laid out), and as it is drawn in
     * its own box (glyph by glyph: pc_ui_text_render), from the first
     * sprite's place (RPC ui_text words: tests). */
    float ink_x[STATUS_GLYPHS][2], font_x[STATUS_GLYPHS][2], cell_x[STATUS_GLYPHS][2];
    float tracking, condensed;    /* the tracking added (PS1 pixels a gap) and the condensing (x) of a small-capital word */
} status_string;
static status_string statuses[STATUS_STRINGS];
static int status_next;
static long status_glyphs_drawn; /* glyph quads handed to gpu_hw (RPC) */

void pc_text_status(const void* first, const void* end) { pc_text_status_typeset(first, end, NULL); }
void pc_text_status_typeset(const void* first, const void* end, const pc_text_typeset* typeset)
{
    status_now(first, end, typeset);
}
static void status_now(const void* first, const void* end, const pc_text_typeset* typeset)
{
    const uint32_t *w = first, *stop = end;
    if (!w || !stop || stop <= w || stop - w > 8 * STATUS_GLYPHS)
        return;
    status_string* s = &statuses[status_next];
    memset(s, 0, sizeof *s);
    if (typeset)
        s->typeset = *typeset;
    s->style = PC_UI_TEXT_STATUS;
    s->tpage = 12;
    while (w + 1 < stop && s->count < STATUS_GLYPHS) {
        unsigned len = w[0] >> 24, code = w[1] >> 24;
        int run, run_count;
        if (pc_frame_marker(w, &run, &run_count)) { /* (a printer's items, placed here by a marker) */
            pc_text_status_items(run, run_count, typeset);
            return;
        }
        if (len && code == 0xe1)
            s->tpage = w[1] & 0x7ff;
        else if (len == 4 && (code & 0xfc) == 0x64 && w + 5 <= stop) {
            s->glyph[s->count].command = w + 1;
            s->glyph[s->count].x = (int16_t)(w[2] & 0xffff), s->glyph[s->count].y = (int16_t)(w[2] >> 16);
            s->glyph[s->count].u = (int)(w[3] & 255), s->glyph[s->count].v = (int)(w[3] >> 8 & 255);
            s->glyph[s->count].clut = w[3] >> 16, s->glyph[s->count].w = (int)(w[4] & 0xffff);
            ++s->count;
        }
        w += 1 + len;
    }
    if (!s->count)
        return;
    s->stamp = call_now();
    status_next = (status_next + 1) % STATUS_STRINGS;
}

/* The same from draw items [first, first + count) (a claim's, converted from the printer's packets): in draw order, the
 * highest index first. */
void pc_text_status_items(int first, int count, const pc_text_typeset* typeset)
{
    status_string* s = &statuses[status_next];
    memset(s, 0, sizeof *s);
    if (typeset)
        s->typeset = *typeset;
    s->style = PC_UI_TEXT_STATUS;
    s->tpage = 12;
    s->frame = pc_frame_serial();
    for (int i = first + count - 1; i >= first && s->count < STATUS_GLYPHS; i--) {
        const pc_item* it = pc_frame_item(i);
        if (!it || it->kind != PC_ITEM_SPRITE)
            continue;
        s->tpage = it->mode & 0x7ff;
        s->glyph[s->count].command = pc_frame_item_key(i);
        s->glyph[s->count].x = it->x[0], s->glyph[s->count].y = it->y[0];
        s->glyph[s->count].u = it->u[0], s->glyph[s->count].v = it->v[0];
        s->glyph[s->count].clut = it->clut, s->glyph[s->count].w = it->w;
        ++s->count;
    }
    if (!s->count)
        return;
    s->stamp = call_now();
    status_next = (status_next + 1) % STATUS_STRINGS;
}

/* Small-capital words (info_words): every string the game's small-capital
 * printer (BATTLE.PRG vs_battle_renderTextRawColor: menu labels and
 * headings such as WEAPON, HEAD, UNDEAD, ATTACK/STR, ORG/EQP) sets is a
 * word, found from any of its sprites (find_word), set as the status
 * words are in the info style, and kept within the game's width. */
#define WORDS 64
#define WORD_IMAGE_BASE (STATUS_IMAGE_BASE + STATUS_STRINGS * STATUS_GLYPHS)
static status_string words[WORDS];
static int word_next;
static long word_glyphs_drawn; /* glyph quads handed to gpu_hw (RPC) */

static const text_image* label_line_image(int image);
static const text_image* status_image(int image)
{
    const text_image* line = label_line_image(image);
    if (line)
        return line;
    int i = image - STATUS_IMAGE_BASE;
    if (i >= STATUS_STRINGS * STATUS_GLYPHS && i - STATUS_STRINGS * STATUS_GLYPHS < WORDS * STATUS_GLYPHS) {
        i -= STATUS_STRINGS * STATUS_GLYPHS;
        const status_string* s = &words[i / STATUS_GLYPHS];
        return s->ok && i % STATUS_GLYPHS < s->count && !s->glyph[i % STATUS_GLYPHS].space
                 ? &s->image[i % STATUS_GLYPHS]
                 : NULL;
    }
    if (i < 0 || i >= STATUS_STRINGS * STATUS_GLYPHS)
        return NULL;
    const status_string* s = &statuses[i / STATUS_GLYPHS];
    return s->ok && i % STATUS_GLYPHS < s->count && !s->glyph[i % STATUS_GLYPHS].space ? &s->image[i % STATUS_GLYPHS]
                                                                                       : NULL;
}

static int status_layout(pc_tex_view view, status_string* s)
{
    int style = s->style, word = style == PC_UI_TEXT_INFO;
    const pc_ui_text_style* st = &PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[style];
    font_file* f = font_for(st->font);
    const glyph_field* cap = field(style, 'H');
    if (!f || !cap || cap->top <= 0)
        return 0;
    int page_x = (int)(s->tpage & 15) * 64, prev = 0, n = 0;
    float base = 0, height = 0, pen[STATUS_GLYPHS] = { 0 }, x = 0, top = 0, depth = 0;
    float l0 = 1e9f, l1 = -1e9f, o0 = 1e9f, o1 = -1e9f, oy0 = 1e9f, oy1 = -1e9f;
    float s0 = 0, sc = 0, sx = 0, track = 0;
    const glyph_field* fl[STATUS_GLYPHS] = { 0 };
    int hi[STATUS_GLYPHS] = { 0 }, chars = 0;
    unsigned drawn[STATUS_GLYPHS] = { 0 };
    int space_u, space_v, space_w;
    int have_space = small_find(' ', &space_u, &space_v, &space_w);
    /* The decisions: a classic draw's (its plugin's look table), else these
     * defaults (the game's own drawing: the fallback). */
    const pc_text_typeset* ts = &s->typeset;
    int blanks_one = ts->set & PC_TYPESET_BLANKS ? ts->blanks != 0 : 1;          /* look-default */
    int keep_on_screen = ts->set & PC_TYPESET_KEEP ? ts->keep_on_screen != 0 : !word; /* look-default */
    float cell_cx[STATUS_GLYPHS] = { 0 }; /* a small-capital word's letters: the original's ink middle */
    float screen_w = ts->set & PC_TYPESET_SCREEN_W ? ts->screen_w : STATUS_SCREEN_W;
    float margin = ts->set & PC_TYPESET_MARGIN ? ts->margin : PC_UI_DRAW_SETTING(edge_margin, pc_ui_text_edge_margin);
    float word_space = ts->set & PC_TYPESET_WORD_SPACE ? ts->word_space : PC_UI_DRAW_SETTING(word_space, pc_ui_text_word_space);
    for (int i = 0; i < s->count; i++) {
        glyph_info g;
        int box[4], u = s->glyph[i].u, v = s->glyph[i].v, w = s->glyph[i].w;
        float rel = (float)(s->glyph[i].x - s->glyph[0].x);
        if (have_space && u == space_u && v == space_v && w == space_w) {
            s->glyph[i].space = 1;
            if (!prev && blanks_one)
                continue; /* the game pads its words with narrow blanks (3 between WELL and TIMED!): one space */
            int space = stbtt_FindGlyphIndex(&f->info, ' '), advance, bearing;
            stbtt_GetGlyphHMetrics(&f->info, space, &advance, &bearing);
            if (sx > 0)
                x += advance * f->scale * sx * word_space + track;
            prev = 0;
            if (chars < STATUS_GLYPHS)
                s->text[chars++] = ' ';
            continue;
        }
        if (!identify(s->tpage, s->glyph[i].clut, u, v, u + w - 1, v + 9, &g) || g.style != PC_UI_TEXT_INFO
            || !ink(view, page_x, g.box_u, g.box_v, g.box_w, g.box_h, g.threshold, box))
            return 0;
        if (!n) { /* the original's cap height and baseline (its H), the scale */
            int ref[4];
            if (!ink(view, page_x, g.ref_u, g.ref_v, g.ref_w, g.ref_h, g.threshold, ref) || ref[3] <= ref[1])
                return 0;
            base = (float)ref[3], height = (float)(ref[3] - ref[1]);
            s0 = height / cap->top;
            sc = s0 * (st->size > 0.1f ? st->size : 0.1f);
            sx = sc * st->stretch;
            track = st->tracking * SDF_EM * sx;
        }
        unsigned cp = st->small_caps ? upper(g.codepoint) : g.codepoint;
        if (!(fl[i] = field(style, cp)))
            return 0;
        cell_cx[i] = rel + (box[0] + box[2]) * 0.5f;
        drawn[i] = cp;
        int index = stbtt_FindGlyphIndex(&f->info, (int)cp), advance, bearing;
        if (prev)
            x += stbtt_GetGlyphKernAdvance(&f->info, prev, index) * f->scale * sx + track;
        pen[i] = x;
        l0 = fminf(l0, x + fl[i]->x0 * sx), l1 = fmaxf(l1, x + fl[i]->x1 * sx);
        top = fmaxf(top, fl[i]->top), depth = fmaxf(depth, -fl[i]->bottom);
        o0 = fminf(o0, rel + box[0]), o1 = fmaxf(o1, rel + box[2]);
        oy0 = fminf(oy0, (float)box[1]), oy1 = fmaxf(oy1, (float)box[3]);
        stbtt_GetGlyphHMetrics(&f->info, index, &advance, &bearing);
        x += advance * f->scale * sx;
        prev = index;
        hi[i] = body_index(view, page_x, g.ref_u, g.ref_v, g.ref_w, g.ref_h);
        if (chars < STATUS_GLYPHS)
            s->text[chars++] = cp >= 0x20 && cp < 0x7f && cp != '"' && cp != '\\' ? (char)cp : '?';
        ++n;
    }
    if (!n || l1 <= l0)
        return 0;
    for (int i = 0; i < s->count; i++)
        if (fl[i])
            s->font_x[i][0] = pen[i] + fl[i]->x0 * sx, s->font_x[i][1] = pen[i] + fl[i]->x1 * sx;
    s->tracking = 0, s->condensed = 1;
    if (word) {
        /* A small-capital word keeps the game's width: condensed where the
         * font runs more than ui_text_info_slack past it, widened by up to
         * ui_text_info_tracking a gap where it is narrower (the font's own
         * spacing, evenly opened; the rest centred). */
        float natural = l1 - l0, game = o1 - o0;
        if (natural > game + PC_UI_DRAW_SETTING(info_slack, pc_ui_text_info_slack)) {
            float c = (game + PC_UI_DRAW_SETTING(info_slack, pc_ui_text_info_slack)) / natural;
            for (int i = 0; i < s->count; i++)
                pen[i] *= c, s->font_x[i][0] *= c, s->font_x[i][1] *= c;
            l0 *= c, l1 *= c, sx *= c;
            s->condensed = c;
        } else if (natural < game && n > 1) {
            float t = fminf((game - natural) / (float)(n - 1), PC_UI_DRAW_SETTING(info_tracking, pc_ui_text_info_tracking));
            for (int i = 0, j = 0; i < s->count; i++)
                if (fl[i])
                    pen[i] += t * (float)j++;
            l1 += t * (float)(n - 1);
            s->tracking = t;
        }
        /* The font's letters (as condensed), each centred in the
         * original's own box as glyph by glyph draws them (for the report:
         * what the word replaces). */
        for (int i = 0; i < s->count; i++)
            if (fl[i]) {
                float half = (fl[i]->x1 - fl[i]->x0) * sx * 0.5f;
                s->cell_x[i][0] = cell_cx[i] - half, s->cell_x[i][1] = cell_cx[i] + half;
            }
    }
    /* Centred on the original's ink across, grown about its cap height's
     * middle; each image the glyph with its stroke and edge around it. */
    float shift = (o0 + o1 - l0 - l1) * 0.5f, mid = base - height * 0.5f;
    float new_base = mid + height * (sc / s0) * 0.5f;
    float stroke = st->outline ? st->stroke : 0.0f, pad = ceilf(stroke + 1.5f), bold = st->embolden * SDF_EM;
    /* Wider than the game's word (the font, its size), centred on it, a
     * word near the screen's edge (WELL TIMED! from x 5) would leave it:
     * kept on the PS1's 320-pixel screen, its outline and that outline's
     * edge (ui_text_edge_margin) included (16:9 anchors the HUD at the
     * window's edges, so the same holds there). */
    float room = (st->outline ? stroke : 0.0f) + margin + fmaxf(bold, 0.0f) * sc;
    float at = (float)s->glyph[0].x, lo_x = room - at, hi_x = screen_w - room - at;
    if (keep_on_screen && shift + l1 > hi_x)
        shift = hi_x - l1;
    if (keep_on_screen && shift + l0 < lo_x)
        shift = lo_x - l0;
    float t = floorf(new_base - top * sc - pad), b = ceilf(new_base + depth * sc + pad);
    int lo = st->outline ? 2 : 1;
    for (int i = 0; i < s->count; i++) {
        if (s->glyph[i].space)
            continue;
        text_image* im = &s->image[i];
        memset(im, 0, sizeof *im);
        im->style = style;
        im->drawn = drawn[i];
        im->s = sc, im->sx = sx, im->base = new_base - t, im->pivot = mid - t;
        im->slant = st->slant, im->bold = bold + stroke_match(style, fl[i]), im->stroke = stroke;
        float lean_lo = fminf(0.0f, st->slant * (im->pivot - (b - t))), lean_hi = fmaxf(0.0f, st->slant * im->pivot);
        im->left = (int)ceilf(-(fl[i]->x0 * sx + lean_lo) + pad);
        im->w = im->left + (int)ceilf(fl[i]->x1 * sx + lean_hi + pad);
        im->h = (int)(b - t);
        im->lo = lo, im->hi = hi[i] > lo ? hi[i] : lo;
        if (im->w <= 0 || im->w > 255 || im->h <= 0 || im->h > 255)
            return 0;
        s->dx[i] = shift + pen[i] - (float)(s->glyph[i].x - s->glyph[0].x) - (float)im->left;
        s->ink_x[i][0] = shift + pen[i] + fl[i]->x0 * sx, s->ink_x[i][1] = shift + pen[i] + fl[i]->x1 * sx;
        s->font_x[i][0] += shift, s->font_x[i][1] += shift;
    }
    s->dy = t;
    s->extent[0] = shift + l0, s->extent[2] = shift + l1;
    s->extent[1] = new_base - top * sc, s->extent[3] = new_base + depth * sc;
    s->original[0] = o0, s->original[1] = oy0, s->original[2] = o1, s->original[3] = oy1;
    return 1;
}

int pc_ui_text_status_quad(pc_tex_view view, const void* command, int u, int v, int w, int h, unsigned tpage,
    unsigned clut, pc_ui_text_quad* quad)
{
    if (PC_UI_DRAW_SETTING(text, pc_ui_text) != PC_UI_TEXT_FONT || !pc_tex_view_valid(view) || !command || h != 10)
        return 0;
    unsigned now = call_now();
    const int item = pc_frame_key_item(command) >= 0;
    for (int k = 1; k <= STATUS_STRINGS; k++) {
        status_string* s = &statuses[(status_next - k + STATUS_STRINGS) % STATUS_STRINGS];
        if (!s->count || now - s->stamp > CALL_AGE)
            continue;
        /* (a string's glyphs are items' keys or a packet's words, never both: a key is ordered only against its own kind's) */
        if ((pc_frame_key_item(s->glyph[0].command) >= 0) != item || (item && s->frame != pc_frame_serial()))
            continue;
        const char *lo = s->glyph[0].command, *hi = s->glyph[s->count - 1].command; /* (items: later glyphs come first) */
        if (lo > hi)
            lo = s->glyph[s->count - 1].command, hi = s->glyph[0].command;
        if ((const char*)command < lo || (const char*)command > hi)
            continue;
        for (int i = 0; i < s->count; i++) {
            if (s->glyph[i].command != command)
                continue;
            if (s->glyph[i].u != u || s->glyph[i].v != v || s->glyph[i].w != w || s->glyph[i].clut != clut
                || (s->tpage & 0x19f) != (tpage & 0x19f))
                return 0; /* another packet there since */
            if (s->generation != PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation)) {
                s->ok = status_layout(view, s);
                s->generation = PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation);
            }
            if (!s->ok || s->glyph[i].space)
                return 0;
            const text_image* im = &s->image[i];
            quad->image = STATUS_IMAGE_BASE + (int)(s - statuses) * STATUS_GLYPHS + i;
            quad->x = s->dx[i], quad->y = s->dy, quad->k = 1.0f;
            quad->w = im->w, quad->h = im->h, quad->row0 = 0, quad->row1 = im->h;
            ++status_glyphs_drawn;
            return 1;
        }
    }
    return 0;
}

/* A small-capital word from one of its sprites (`command`: the sprite's key, draw_items.h pc_frame_item_key): vs_battle_renderTextRawColor makes a call's sprites
 * as the items of one group (10 rows of the info style's page, one CLUT, one row), drawn from the highest index down. Anything else
 * (another printer's glyphs) finds no word: drawn glyph by glyph, as before. */
/* The same for draw items: a call's sprites are the items of one group, drawn from the highest index down. */
static int small_caps_item(const pc_item* it, unsigned clut, int y)
{
    return it && it->kind == PC_ITEM_SPRITE && it->clut == clut && it->h == 10 && it->w >= 1 && it->w <= 15 && it->y[0] == y;
}
static long item_words_found; /* words found among draw items (RPC) */
static int find_word_items(int index, unsigned clut, status_string* s)
{
    const pc_item* it = pc_frame_item(index);
    int y, start = index, back = 0, i;
    if (!it || !small_caps_item(it, clut, y = it->y[0]) || !it->group)
        return 0;
    while (back++ < STATUS_GLYPHS && pc_frame_item(start + 1) && pc_frame_item(start + 1)->group == it->group
        && small_caps_item(pc_frame_item(start + 1), clut, y))
        start++;
    memset(s, 0, sizeof *s);
    s->style = PC_UI_TEXT_INFO;
    s->tpage = pc_frame_item(start)->mode & 0x7ff;
    for (i = start; i >= 0; i--) {
        const pc_item* g = pc_frame_item(i);
        if (!small_caps_item(g, clut, y) || g->group != it->group)
            break;
        if (s->count == STATUS_GLYPHS)
            return 0; /* (longer than any word: glyph by glyph) */
        s->glyph[s->count].command = pc_frame_item_key(i);
        s->glyph[s->count].x = g->x[0], s->glyph[s->count].y = y;
        s->glyph[s->count].u = g->u[0], s->glyph[s->count].v = g->v[0];
        s->glyph[s->count].clut = clut, s->glyph[s->count].w = g->w;
        ++s->count;
    }
    ++item_words_found;
    return 1;
}
static int find_word(const void* command, unsigned clut, status_string* s)
{
    int item = pc_frame_key_item(command);
    return item >= 0 && find_word_items(item, clut, s);
}

static int same_word(const status_string* a, const status_string* b)
{
    if (a->count != b->count || a->style != b->style || memcmp(&a->typeset, &b->typeset, sizeof a->typeset)
        || (a->tpage & 0x19f) != (b->tpage & 0x19f))
        return 0;
    for (int i = 0; i < a->count; i++)
        if (a->glyph[i].command != b->glyph[i].command || a->glyph[i].x != b->glyph[i].x
            || a->glyph[i].y != b->glyph[i].y || a->glyph[i].u != b->glyph[i].u || a->glyph[i].v != b->glyph[i].v
            || a->glyph[i].w != b->glyph[i].w || a->glyph[i].clut != b->glyph[i].clut)
            return 0;
    return 1;
}

int pc_ui_text_word_quad(pc_tex_view view, const void* command, int u, int v, int w, int h, unsigned tpage,
    unsigned clut, pc_ui_text_quad* quad)
{
    glyph_info g;
    if (PC_UI_DRAW_SETTING(text, pc_ui_text) != PC_UI_TEXT_FONT || PC_UI_DRAW_SETTING(info_words, pc_ui_text_info_words) < 0.5f || !pc_tex_view_valid(view) || !command || h != 10
        || !identify(tpage, clut, u, v, u + w - 1, v + h - 1, &g) || g.style != PC_UI_TEXT_INFO || g.symbol)
        return 0;
    static status_string found;
    if (!find_word(command, clut, &found))
        return 0;
    found.tpage = (found.tpage & ~0x19fu) | (tpage & 0x19f);
    int i = 0;
    while (i < found.count && found.glyph[i].command != command)
        ++i;
    if (i == found.count || found.glyph[i].u != u || found.glyph[i].v != v || found.glyph[i].w != w)
        return 0;
    /* The same word laid out before (this frame's or an earlier one's
     * packets), else a new one. */
    status_string* s = NULL;
    for (int k = 0; k < WORDS && !s; k++)
        if (words[k].count && same_word(&words[k], &found))
            s = &words[k];
    if (!s) {
        s = &words[word_next];
        word_next = (word_next + 1) % WORDS;
        *s = found;
    }
    s->stamp = call_now();
    if (s->generation != PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation)) {
        s->ok = status_layout(view, s);
        s->generation = PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation);
    }
    if (!s->ok || s->glyph[i].space)
        return 0;
    const text_image* im = &s->image[i];
    quad->image = WORD_IMAGE_BASE + (int)(s - words) * STATUS_GLYPHS + i;
    quad->x = s->dx[i], quad->y = s->dy, quad->k = 1.0f;
    quad->w = im->w, quad->h = im->h, quad->row0 = 0, quad->row1 = im->h;
    ++word_glyphs_drawn;
    return 1;
}

int pc_ui_text_word_cells(pc_tex_view view, const pc_ui_text_word_glyph* glyphs, int count, unsigned tpage, pc_ui_text_quad* quads)
{
    return pc_ui_text_word_cells_style(view, PC_UI_TEXT_INFO, NULL, glyphs, count, tpage, quads);
}
int pc_ui_text_word_cells_style(pc_tex_view view, int style, const pc_text_typeset* typeset, const pc_ui_text_word_glyph* glyphs,
    int count, unsigned tpage, pc_ui_text_quad* quads)
{
    glyph_info g;
    if (PC_UI_DRAW_SETTING(text, pc_ui_text) != PC_UI_TEXT_FONT
        || (style == PC_UI_TEXT_INFO && PC_UI_DRAW_SETTING(info_words, pc_ui_text_info_words) < 0.5f) || !pc_tex_view_valid(view)
        || count <= 0 || count > STATUS_GLYPHS || (style != PC_UI_TEXT_INFO && style != PC_UI_TEXT_STATUS))
        return 0;
    static status_string found;
    memset(&found, 0, sizeof found);
    found.style = style;
    if (typeset)
        found.typeset = *typeset;
    found.tpage = tpage & 0x7ff;
    found.count = count;
    int space_u, space_v, space_w;
    const int have_space = small_find(' ', &space_u, &space_v, &space_w);
    for (int i = 0; i < count; i++) {
        const pc_ui_text_word_glyph* c = &glyphs[i];
        /* (the printer's narrow blank is a piece of the word, as in the tick's (status_layout): RISK ZERO's two between its words) */
        const int space = have_space && c->u == space_u && c->v == space_v && c->w == space_w;
        if (c->clut != glyphs[0].clut || c->y != glyphs[0].y || c->w < 1 || c->w > 15
            || (!space && (!identify(tpage, c->clut, c->u, c->v, c->u + c->w - 1, c->v + 9, &g) || g.style != PC_UI_TEXT_INFO || g.symbol)))
            return 0;
        found.glyph[i].x = c->x, found.glyph[i].y = c->y, found.glyph[i].u = c->u, found.glyph[i].v = c->v;
        found.glyph[i].w = c->w, found.glyph[i].clut = c->clut; /* (no command: the word is its glyphs and places) */
    }
    status_string* s = NULL;
    for (int k = 0; k < WORDS && !s; k++)
        if (words[k].count && same_word(&words[k], &found))
            s = &words[k];
    if (!s) {
        s = &words[word_next];
        word_next = (word_next + 1) % WORDS;
        *s = found;
    }
    s->stamp = call_now();
    if (s->generation != PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation)) {
        s->ok = status_layout(view, s);
        s->generation = PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation);
    }
    if (!s->ok)
        return 0;
    for (int i = 0; i < count; i++) {
        const text_image* im = &s->image[i];
        quads[i] = s->glyph[i].space ? (pc_ui_text_quad){ .image = -1 }
            : (pc_ui_text_quad){ .image = WORD_IMAGE_BASE + (int)(s - words) * STATUS_GLYPHS + i, .x = s->dx[i], .y = s->dy, .k = 1.0f,
                .w = im->w, .h = im->h, .row0 = 0, .row1 = im->h };
        *(style == PC_UI_TEXT_STATUS ? &status_glyphs_drawn : &word_glyphs_drawn) += !s->glyph[i].space;
    }
    return 1;
}

/* The small-capital words drawn lately (RPC ui_text {lines}: tests): each
 * letter's laid-out ink across, the font's own (its advances and kerning
 * alone, as condensed) and glyph by glyph's, from the first sprite's place. */
static int words_json(char* out, int size)
{
    int used = snprintf(out, (size_t)size, "\"word_glyphs\":%ld,\"words\":[", word_glyphs_drawn), first = 1;
    unsigned now = call_now();
    for (int k = 0; k < WORDS && used < size - 4096; k++) {
        const status_string* s = &words[k];
        if (!s->count || !s->ok || now - s->stamp > CALL_AGE)
            continue;
        used += snprintf(out + used, (size_t)(size - used),
            "%s{\"text\":\"%s\",\"x\":%d,\"y\":%d,\"vsync\":%u,\"extent\":[%.3f,%.3f,%.3f,%.3f],"
            "\"original\":[%.3f,%.3f,%.3f,%.3f],\"tracking\":%.4f,\"condensed\":%.4f,\"letters\":[",
            first ? "" : ",", s->text, s->glyph[0].x, s->glyph[0].y, s->stamp, s->extent[0], s->extent[1],
            s->extent[2], s->extent[3], s->original[0], s->original[1], s->original[2], s->original[3],
            s->tracking, s->condensed);
        int any = 0;
        for (int i = 0; i < s->count; i++) {
            if (s->glyph[i].space)
                continue;
            used += snprintf(out + used, (size_t)(size - used),
                "%s{\"ink\":[%.3f,%.3f],\"font\":[%.3f,%.3f],\"cell\":[%.3f,%.3f]}", any ? "," : "", s->ink_x[i][0],
                s->ink_x[i][1], s->font_x[i][0], s->font_x[i][1], s->cell_x[i][0], s->cell_x[i][1]);
            any = 1;
        }
        used += snprintf(out + used, (size_t)(size - used), "]}");
        first = 0;
    }
    if (used < size)
        used += snprintf(out + used, (size_t)(size - used), "]");
    return used < size ? used : size - 1;
}

/* ---- a combat label's words as one line (pc_ui_text_label_line) ----
 *
 * The words over an actor (BATTLE.PRG vs_battle_drawActorStatusLabel: Poison, ATTACK 50%, STR-down, +Air, ...) are pictures of
 * words, one or two pieces of a 4-bit page side by side. With ui_text font the present pass (gpu_hw.c) draws the label's text (the
 * look's words for its pieces) as one line of the labels style: the font's own advances, kerning and spacing, at the original
 * lettering's cap height and baseline (measured from the pieces' texels: its CLUT indices from 4 up are the lettering, 1-3 the
 * outline), centred on the original's ink, in the original's outline and lettering colours through the CLUT the game draws with. */
#define LABEL_LINES 16
#define LABEL_LINE_GLYPHS 24
#define LABEL_LINE_IMAGE_BASE (PICTURE_IMAGE_BASE + PICTURE_JOBS)
typedef struct {
    char text[LABEL_LINE_GLYPHS + 8];
    unsigned tpage, clut;
    int count, h, piece[4][4];
    float span[2];       /* the line's width to centre on (x0 < x1, from its left), else its lettering's ink */
    unsigned generation; /* 0: not laid out */
    unsigned stamp;      /* vsync it was last drawn at */
    int ok, glyphs;
    int index[LABEL_LINE_GLYPHS]; /* each glyph's image (the text's characters that are not spaces) */
    float dx[LABEL_LINE_GLYPHS], dy;
    text_image image[LABEL_LINE_GLYPHS];
    float extent[4], original[4]; /* laid-out and original ink (x0, y0, x1, y1) from the label's left and its pieces' top */
    float placed[4];              /* where the present pass drew it last (game pixels before the view's compression; pc_ui_text_label_line_placed) */
} label_line;
static label_line label_lines[LABEL_LINES];
static int label_line_next;
static long label_line_glyphs; /* glyph quads handed to gpu_hw (RPC) */

static const text_image* label_line_image(int image)
{
    int i = image - LABEL_LINE_IMAGE_BASE;
    if (i < 0 || i >= LABEL_LINES * LABEL_LINE_GLYPHS)
        return NULL;
    const label_line* l = &label_lines[i / LABEL_LINE_GLYPHS];
    return l->ok && i % LABEL_LINE_GLYPHS < l->glyphs ? &l->image[i % LABEL_LINE_GLYPHS] : NULL;
}

static int label_line_layout(pc_tex_view view, label_line* l)
{
    const pc_ui_text_style* st = &PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[PC_UI_TEXT_LABELS];
    font_file* f = font_for(st->font);
    if (!f || l->h <= 0 || l->h > 32 || (l->tpage >> 7 & 3) != 0)
        return 0;
    const int page_x = (int)(l->tpage & 15) * 64, page_y = (int)(l->tpage >> 4 & 1) * 256;
    /* The original: its lettering's ink across, its top, its baseline (the commonest bottom of the lettering's columns: descenders
     * are the exception), its outline's index and its lettering's colour (the brightest it uses at least a third as often as its
     * commonest, as the fixed labels take theirs). */
    int bottoms[32] = { 0 }, outline_count[4] = { 0 }, counts[16] = { 0 }, top = 32;
    float o0 = 1e9f, o1 = -1e9f;
    for (int p = 0; p < l->count; p++)
        for (int u = 0; u < l->piece[p][3]; u++) {
            int bottom = -1;
            for (int v = 0; v < l->h; v++) {
                int i = texel4(view, page_x, page_y, l->piece[p][1] + u, l->piece[p][2] + v);
                if (i >= LABEL_BODY) {
                    ++counts[i];
                    top = v < top ? v : top, bottom = v;
                    o0 = fminf(o0, (float)(l->piece[p][0] + u)), o1 = fmaxf(o1, (float)(l->piece[p][0] + u + 1));
                } else if (i)
                    ++outline_count[i];
            }
            if (bottom >= 0)
                ++bottoms[bottom];
        }
    if (o1 <= o0)
        return 0;
    int best = 0, mode = 0;
    for (int k = 1; k < 32; k++)
        best = bottoms[k] > bottoms[best] ? k : best;
    const float base = (float)(best + 1), cap = base - (float)top;
    int dark = outline_count[1] >= outline_count[2] ? 1 : 2;
    dark = outline_count[3] > outline_count[dark] ? 3 : dark;
    uint16_t lut[16];
    pc_tex_clut(view, l->clut, 0, lut);
    for (int i = LABEL_BODY; i < 16; i++)
        mode = counts[i] > counts[mode] ? i : mode;
    int pick = mode;
    for (int i = LABEL_BODY; i < 16 && mode; i++)
        if (counts[i] * 3 >= counts[mode] && luma555(lut[i]) > luma555(lut[pick]))
            pick = i;
    if (!pick || cap <= 0)
        return 0;
    /* The text in the font: pens (field pixels) with its advances, kerning, the style's tracking and the line layout's word space. */
    float pen[LABEL_LINE_GLYPHS], x = 0, x0 = 1e9f, x1 = -1e9f, height = 0, depth = 0;
    const glyph_field* g[LABEL_LINE_GLYPHS];
    unsigned drawn[LABEL_LINE_GLYPHS];
    int n = 0, previous = 0;
    const float word_space = PC_UI_DRAW_SETTING(word_space, pc_ui_text_word_space);
    for (const char* c = l->text; *c; c++) {
        unsigned cp = st->small_caps ? upper((unsigned char)*c) : (unsigned char)*c;
        int index = stbtt_FindGlyphIndex(&f->info, (int)cp), advance, bearing;
        if (previous && index)
            x += stbtt_GetGlyphKernAdvance(&f->info, previous, index) * f->scale + st->tracking * SDF_EM;
        stbtt_GetGlyphHMetrics(&f->info, index, &advance, &bearing);
        if (*c == ' ') {
            x += advance * f->scale * word_space;
            previous = 0;
            continue;
        }
        if (n == LABEL_LINE_GLYPHS || !(g[n] = field(PC_UI_TEXT_LABELS, cp)))
            return 0;
        drawn[n] = cp;
        pen[n] = x;
        x0 = fminf(x0, x + g[n]->x0), x1 = fmaxf(x1, x + g[n]->x1);
        height = fmaxf(height, g[n]->top), depth = fmaxf(depth, -g[n]->bottom);
        x += advance * f->scale;
        previous = index;
        ++n;
    }
    if (!n || height <= 0 || x1 <= x0)
        return 0;
    /* Its height the original's (its tallest letter's top to the baseline) times the style's size, grown about its middle and kept
     * inside the pieces' rows with its outline and that outline's edge (as a fixed label is kept inside its picture's box); its width
     * the font's own; centred on the original's ink. */
    const float s0 = cap / height, margin = PC_UI_DRAW_SETTING(edge_margin, pc_ui_text_edge_margin);
    float size = st->size > 0.1f ? st->size : 0.1f;
    {
        const float edge = outline_room(st, s0 * fmaxf(size, 1.0f)) - margin, mid_row = base - cap * 0.5f;
        const float half_room = fminf(mid_row - (edge + margin), (float)l->h - edge - margin - mid_row);
        if (cap * size * 0.5f > half_room)
            size = fmaxf(half_room * 2.0f / cap, 0.1f);
        /* (and inside its width: the pieces', or the span's) */
        float room = l->span[1] - l->span[0];
        if (!(room > 0)) {
            room = 0;
            for (int p = 0; p < l->count; p++)
                room += (float)l->piece[p][3];
        }
        room -= 2.0f * (edge + margin);
        const float wide = (x1 - x0) * s0 * size * st->stretch;
        if (room > 0 && wide > room)
            size = fmaxf(size * room / wide, 0.1f);
    }
    const float sc = s0 * size, sx = sc * st->stretch;
    const float mid = base - cap * 0.5f, new_base = mid + height * sc * 0.5f;
    const float stroke = st->outline ? st->stroke : 0.0f, pad = ceilf(stroke + 1.5f), bold = st->embolden * SDF_EM;
    const float centre = l->span[1] > l->span[0] ? (l->span[0] + l->span[1]) * 0.5f : (o0 + o1) * 0.5f;
    const float shift = centre - (x0 + x1) * 0.5f * sx;
    const float t = floorf(new_base - height * sc - pad), b = ceilf(new_base + depth * sc + pad);
    for (int i = 0; i < n; i++) {
        text_image* im = &l->image[i];
        memset(im, 0, sizeof *im);
        im->style = PC_UI_TEXT_LABELS;
        im->drawn = drawn[i];
        im->s = sc, im->sx = sx, im->base = new_base - t, im->pivot = mid - t;
        im->slant = st->slant, im->bold = bold + stroke_match(PC_UI_TEXT_LABELS, g[i]), im->stroke = stroke;
        const float lean_lo = fminf(0.0f, st->slant * (im->pivot - (b - t))), lean_hi = fmaxf(0.0f, st->slant * im->pivot);
        im->left = (int)ceilf(-(g[i]->x0 * sx + lean_lo) + pad);
        im->w = im->left + (int)ceilf(g[i]->x1 * sx + lean_hi + pad);
        im->h = (int)(b - t);
        im->lo = dark, im->hi = pick;
        im->label = outline_count[dark] ? 1 : -1;
        if (im->w <= 0 || im->w > 255 || im->h <= 0 || im->h > 255)
            return 0;
        l->dx[i] = shift + pen[i] * sx - (float)im->left;
    }
    l->glyphs = n;
    l->dy = t;
    l->extent[0] = shift + x0 * sx, l->extent[2] = shift + x1 * sx;
    l->extent[1] = new_base - height * sc, l->extent[3] = new_base + depth * sc;
    l->original[0] = o0, l->original[1] = (float)top, l->original[2] = o1, l->original[3] = base;
    return 1;
}

int pc_ui_text_label_line(pc_tex_view view, const char* text, unsigned tpage, unsigned clut, int count, const int (*piece)[4], int h,
    const float span[2], pc_ui_text_quad* quads, int max, int* line)
{
    const float none[2] = { 0, 0 };
    if (!span)
        span = none;
    if (!pc_ui_text_layout_on(1) || !pc_tex_view_valid(view) || !text || !*text || count <= 0 || count > 4
        || strlen(text) >= sizeof label_lines[0].text)
        return 0;
    label_line* l = NULL;
    for (int k = 0; k < LABEL_LINES && !l; k++) {
        label_line* c = &label_lines[k];
        if (c->count == count && c->h == h && c->tpage == (tpage & 0x7ff) && c->clut == clut && !strcmp(c->text, text)
            && !memcmp(c->piece, piece, sizeof c->piece[0] * (size_t)count) && c->span[0] == span[0] && c->span[1] == span[1])
            l = c;
    }
    if (!l) {
        l = &label_lines[label_line_next];
        label_line_next = (label_line_next + 1) % LABEL_LINES;
        memset(l, 0, sizeof *l);
        strcpy(l->text, text);
        l->tpage = tpage & 0x7ff, l->clut = clut, l->count = count, l->h = h;
        l->span[0] = span[0], l->span[1] = span[1];
        memcpy(l->piece, piece, sizeof l->piece[0] * (size_t)count);
    }
    if (l->generation != PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation)) {
        l->ok = label_line_layout(view, l);
        l->generation = PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation);
    }
    if (!l->ok || l->glyphs > max)
        return 0;
    l->stamp = call_now();
    for (int i = 0; i < l->glyphs; i++)
        quads[i] = (pc_ui_text_quad){ .image = LABEL_LINE_IMAGE_BASE + (int)(l - label_lines) * LABEL_LINE_GLYPHS + i, .x = l->dx[i],
            .y = l->dy, .k = 1.0f, .w = l->image[i].w, .h = l->image[i].h, .row0 = 0, .row1 = l->image[i].h };
    label_line_glyphs += l->glyphs;
    if (line)
        *line = (int)(l - label_lines);
    return l->glyphs;
}

void pc_ui_text_label_line_placed(int line, float x0, float y0, float x1, float y1)
{
    if (line < 0 || line >= LABEL_LINES)
        return;
    label_line* l = &label_lines[line];
    l->placed[0] = x0, l->placed[1] = y0, l->placed[2] = x1, l->placed[3] = y1;
}

/* The combat labels' lines drawn lately (RPC ui_text: tests): text, ink as laid out and the original's, where last drawn. */
static int label_lines_json(char* out, int size)
{
    int used = snprintf(out, (size_t)size, "\"label_line_glyphs\":%ld,\"label_lines\":[", label_line_glyphs), first = 1;
    unsigned now = call_now();
    for (int k = 0; k < LABEL_LINES && used < size - 512; k++) {
        const label_line* l = &label_lines[k];
        if (!l->ok || !l->stamp || now - l->stamp > CALL_AGE)
            continue;
        used += snprintf(out + used, (size_t)(size - used),
            "%s{\"text\":\"%s\",\"glyphs\":%d,\"vsync\":%u,\"extent\":[%.3f,%.3f,%.3f,%.3f],\"original\":[%.3f,%.3f,%.3f,%.3f],"
            "\"placed\":[%.3f,%.3f,%.3f,%.3f],\"scale\":%.4f}",
            first ? "" : ",", l->text, l->glyphs, l->stamp, l->extent[0], l->extent[1], l->extent[2], l->extent[3], l->original[0],
            l->original[1], l->original[2], l->original[3], l->placed[0], l->placed[1], l->placed[2], l->placed[3], l->image[0].s);
        first = 0;
    }
    if (used < size)
        used += snprintf(out + used, (size_t)(size - used), "]");
    return used < size ? used : size - 1;
}

/* The status words laid out lately (RPC ui_text status: tests). */
static int status_json(char* out, int size)
{
    int used = snprintf(out, (size_t)size, "\"status_glyphs\":%ld,\"status\":[", status_glyphs_drawn), first = 1;
    unsigned now = call_now();
    /* (the words drawn from their HUD records first, newest first: pc_ui_text_word_cells_style; then the game's packets') */
    for (int k = 1; k <= WORDS + STATUS_STRINGS && used < size - 256; k++) {
        const status_string* s = k <= WORDS ? &words[(word_next - k + WORDS) % WORDS]
                                            : &statuses[(status_next - (k - WORDS) + STATUS_STRINGS) % STATUS_STRINGS];
        if (!s->count || !s->ok || now - s->stamp > CALL_AGE || s->style != PC_UI_TEXT_STATUS)
            continue;
        used += snprintf(out + used, (size_t)(size - used),
            "%s{\"text\":\"%s\",\"x\":%d,\"y\":%d,\"vsync\":%u,\"extent\":[%.3f,%.3f,%.3f,%.3f],"
            "\"original\":[%.3f,%.3f,%.3f,%.3f],\"scale\":%.4f,\"typeset\":%u}",
            first ? "" : ",", s->text, s->glyph[0].x, s->glyph[0].y, s->stamp, s->extent[0], s->extent[1],
            s->extent[2], s->extent[3], s->original[0], s->original[1], s->original[2], s->original[3],
            s->image[0].s, s->typeset.set);
        first = 0;
    }
    if (used < size)
        used += snprintf(out + used, (size_t)(size - used), "]");
    return used < size ? used : size - 1;
}

int pc_ui_text_lines_json(char* out, int size)
{
    int used = snprintf(out, (size_t)size,
        "{\"layout\":\"%s\",\"bubble_align\":\"%s\",\"unexplained\":%d,\"lines\":[",
        pc_ui_text_layout_names[PC_UI_DRAW_SETTING(layout, pc_ui_text_layout) ? 1 : 0],
        pc_ui_text_bubble_align_names[PC_UI_DRAW_SETTING(bubble_align, pc_ui_text_bubble_align) ? 1 : 0], report_unexplained);
    int line = -1;
    for (int i = 0; i < report_count && used < size - 256; i++) {
        const report_glyph* e = &report[i];
        float k = e->k;
        if (e->line != line) {
            used += snprintf(out + used, (size_t)(size - used),
                "%s{\"style\":\"%s\",\"composed\":%d,\"top\":%.3f,\"k\":%.4f,\"base\":%.3f,\"glyphs\":[", line >= 0 ? "]}," : "",
                PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[e->image.style].name, e->composed, e->top, k, e->top + e->image.base * k);
            line = e->line;
        } else
            out[used++] = ',';
        /* The laid-out ink, per half image row (sampled at 8 per texel across; a picture: its original's ink box). */
        const glyph_field* f = e->picture ? NULL : drawn_field(e->image.style, e->image.drawn);
        used += snprintf(out + used, (size_t)(size - used),
            "{\"c\":%u,\"seg\":%d,\"str\":%u,\"x\":%.3f,\"advance\":%g,\"ink\":[%.3f,%.3f,%.3f,%.3f],\"pen\":%.3f,"
            "\"align\":\"%s\",\"told\":%d,\"list\":%d,\"box\":[%.3f,%.3f,%.3f,%.3f],\"room\":[%.3f,%.3f],\"left\":%.3f,\"picture\":%d,\"icon\":%d,\"rows\":[",
            e->codepoint, e->segment, e->string, e->x, (double)e->advance, e->ink[0], e->ink[1], e->ink[2], e->ink[3], e->pen,
            align_names[e->align], e->told, e->list, e->boxed ? e->box[0] : 0.0f, e->boxed ? e->box[1] : 0.0f, e->boxed ? e->box[2] : 0.0f,
            e->boxed ? e->box[3] : 0.0f, e->room[0], e->room[1], e->quad_x, e->picture, e->icon);
        int first = 1;
        if (e->picture) /* (drawn: its original ink, moved from x to quad_x) */
            used += snprintf(out + used, (size_t)(size - used), "[%.3f,%.3f,%.3f]", (e->ink[1] + e->ink[3]) * 0.5f,
                e->ink[0] - e->x + e->quad_x, e->ink[2] - e->x + e->quad_x);
        for (int row = 0; f && row < e->image.h * 2 && used < size - 128; row++) {
            float lo = 1e9f, hi = -1e9f;
            for (int x = 0; x < e->image.w * 8; x++)
                if (image_distance(&e->image, f, (x + 0.5f) / 8, (row + 0.5f) / 2) > 0) {
                    lo = fminf(lo, (float)x), hi = fmaxf(hi, (float)x + 1);
                }
            if (hi > lo) {
                used += snprintf(out + used, (size_t)(size - used), "%s[%.3f,%.3f,%.3f]", first ? "" : ",",
                    e->top + (row + 0.5f) / 2 * k, e->quad_x + lo / 8 * k, e->quad_x + hi / 8 * k);
                first = 0;
            }
        }
        used += snprintf(out + used, (size_t)(size - used), "]}");
    }
    if (used < size - 8)
        used += snprintf(out + used, (size_t)(size - used), "%s],", line >= 0 ? "]}" : "");
    if (used < size - 8)
        used += words_json(out + used, size - used);
    if (used < size - 2)
        used += snprintf(out + used, (size_t)(size - used), "}");
    return used < size ? used : size - 1;
}

/* The glyph worker's make and drop (glyph_worker.h): field_make from the item alone. */
static void* warm_make(const pc_glyph_item* item, double* ms)
{
    glyph_field* g = calloc(1, sizeof *g);
    if (g)
        field_make(item->font, item->codepoint, item->msdf, g, ms);
    return g;
}
static void warm_drop(void* made)
{
    glyph_field* g = made;
    if (g->sdf)
        stbtt_FreeSDF(g->sdf, NULL);
    free(g->msdf);
    free(g->profile);
    free(g);
}

static int verify_asked;
static long verify_compared = -1, verify_from_worker = -1, verify_differ = -1;
void pc_ui_text_verify(void) { __atomic_store_n(&verify_asked, 1, __ATOMIC_RELEASE); }
void pc_ui_text_verified(long* compared, long* from_worker, long* differ)
{
    *compared = __atomic_load_n(&verify_compared, __ATOMIC_ACQUIRE);
    *from_worker = __atomic_load_n(&verify_from_worker, __ATOMIC_ACQUIRE);
    *differ = __atomic_load_n(&verify_differ, __ATOMIC_ACQUIRE);
}
/* Every style's field in the table made again here and compared, bytes and box (the line fonts' slots are left out). */
static void verify_fields(void)
{
    long compared = 0, from_worker = 0, differ = 0;
    const int msdf = PC_UI_DRAW_SETTING(text_field, pc_ui_text_field) == PC_UI_TEXT_FIELD_MSDF;
    for (int i = 0; i < GLYPH_SLOTS; i++) {
        const glyph_field* g = &glyphs[i];
        int style = (int)(g->key >> 24) - 1;
        if (!g->key || !g->sdf || style < 0 || style >= PC_UI_TEXT_STYLES)
            continue;
        const font_file* f = font_for(PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[style].font);
        glyph_field m = { 0 };
        double ms;
        if (f)
            field_make(f, g->key & 0xffffff, msdf, &m, &ms);
        int same = m.sdf && m.w == g->w && m.h == g->h && m.xoff == g->xoff && m.yoff == g->yoff && m.x0 == g->x0 && m.x1 == g->x1
                && m.top == g->top && m.bottom == g->bottom && !memcmp(m.sdf, g->sdf, (size_t)g->w * (size_t)g->h)
                && !m.msdf == !g->msdf && (!g->msdf || !memcmp(m.msdf, g->msdf, (size_t)g->w * (size_t)g->h * 3));
        ++compared, from_worker += g->from_worker, differ += !same;
        if (m.sdf)
            stbtt_FreeSDF(m.sdf, NULL);
        free(m.msdf);
    }
    __atomic_store_n(&verify_from_worker, from_worker, __ATOMIC_RELEASE);
    __atomic_store_n(&verify_differ, differ, __ATOMIC_RELEASE);
    __atomic_store_n(&verify_compared, compared, __ATOMIC_RELEASE);
}

void pc_ui_text_warm(void)
{
    static unsigned posted; /* the generation whose list the worker has */
    glyphs_follow_settings();
    glyphs_take_made();
    if (__atomic_exchange_n(&verify_asked, 0, __ATOMIC_ACQ_REL))
        verify_fields();
    if (posted == glyph_generation)
        return;
    posted = glyph_generation;
    /* What the styles can show (each style's character set, in the order a first use would likely ask), less what is
     * made already; the fonts opened here (font_for: this thread's), kept until exit, so the worker's handles hold. */
    static pc_glyph_item list[PC_UI_TEXT_STYLES * 189];
    int count = 0;
    const int msdf = PC_UI_DRAW_SETTING(text_field, pc_ui_text_field) == PC_UI_TEXT_FIELD_MSDF;
    for (int style = 0; style < PC_UI_TEXT_STYLES; style++) {
        const pc_ui_text_style* st = &PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[style];
        const font_file* f = font_for(st->font);
        if (!f)
            continue;
        int capitals = style == PC_UI_TEXT_INFO || style == PC_UI_TEXT_STATUS;
        int n = capitals ? 0x5b - 0x21 : style == PC_UI_TEXT_DIGITS ? 10 : 189;
        for (int next = 0; next < n; next++) {
            unsigned cp = capitals ? 0x21u + (unsigned)next : style == PC_UI_TEXT_DIGITS ? '0' + (unsigned)next : charset[next];
            if (!cp)
                continue;
            cp = st->small_caps ? upper(cp) : cp;
            uint32_t key = (uint32_t)(style + 1) << 24 | (cp & 0xffffff);
            const glyph_field* g = glyph_slot(key);
            int listed = 0;
            for (int k = count - 1; k >= 0 && !listed && list[k].key >> 24 == (unsigned)style + 1; k--)
                listed = list[k].key == key;
            if (!g || g->key || listed)
                continue;
            list[count++] = (pc_glyph_item) { f, key, cp, msdf };
        }
    }
    pc_glyph_worker_post(list, count, glyph_generation, warm_make, warm_drop);
}

/* ---- settings ----
 *
 * Each style's fields (ui_text_<style>_<field>) and the tunables over them
 * (ui_text_<name>) are settings: the settings file (re-read when it changes
 * on disk), RPC ui_text and the panel set them; saved where they differ
 * from the built-in values (STYLE_DEFAULTS, the tunables' defaults). */
enum {
    FIELD_FONT,
    FIELD_STRETCH,
    FIELD_SLANT,
    FIELD_EMBOLDEN,
    FIELD_ASPECT,
    FIELD_SMALL_CAPS,
    FIELD_OUTLINE,
    FIELD_SIZE,
    FIELD_STROKE,
    FIELD_TRACKING,
    FIELD_MATCH_STROKES,
    FIELDS
};
static const struct {
    const char* name;
    size_t offset;
    int integer; /* a flag (else a float clamped to lo..hi) */
    float lo, hi;
} fields[FIELDS] = {
    { "font", 0, 0, 0, 0 },
    { "stretch", offsetof(pc_ui_text_style, stretch), 0, 0.25f, 4.0f },
    { "slant", offsetof(pc_ui_text_style, slant), 0, -1.0f, 1.0f },
    { "embolden", offsetof(pc_ui_text_style, embolden), 0, -0.25f, 0.25f },
    { "aspect", offsetof(pc_ui_text_style, aspect), 0, 0.0f, 1.0f },
    { "small_caps", offsetof(pc_ui_text_style, small_caps), 1, 0, 1 },
    { "outline", offsetof(pc_ui_text_style, outline), 1, 0, 1 },
    { "size", offsetof(pc_ui_text_style, size), 0, 0.25f, 4.0f },
    { "stroke", offsetof(pc_ui_text_style, stroke), 0, 0.0f, 4.0f },
    { "tracking", offsetof(pc_ui_text_style, tracking), 0, -0.5f, 1.0f },
    { "match_strokes", offsetof(pc_ui_text_style, match_strokes), 1, 0, 1 },
};
#define TUNABLES 22
static const struct {
    const char* name;
    float* value;
    float builtin, lo, hi;
} tunables[TUNABLES] = {
    { "word_space", &pc_ui_text_word_space, WORD_SPACE_DEFAULT, 0.5f, 4.0f },
    { "edge_margin", &pc_ui_text_edge_margin, EDGE_MARGIN_DEFAULT, 0.0f, 2.0f },
    { "popup_scale", &text_scale, 1.0f, 0.25f, 4.0f },
    { "descender_lift", &pc_ui_text_descender_lift, DESCENDER_LIFT_DEFAULT, 0.0f, 1.0f },
    { "info_words", &pc_ui_text_info_words, INFO_WORDS_DEFAULT, 0.0f, 1.0f },
    { "info_slack", &pc_ui_text_info_slack, INFO_SLACK_DEFAULT, 0.0f, 4.0f },
    { "info_tracking", &pc_ui_text_info_tracking, INFO_TRACKING_DEFAULT, 0.0f, 3.0f },
    { "word_gap", &pc_ui_text_word_gap, WORD_GAP_DEFAULT, 0.0f, 6.0f },
    { "line_slack", &pc_ui_text_line_slack, LINE_SLACK_DEFAULT, -1.0f, 8.0f },
    { "min_gap", &pc_ui_text_min_gap, MIN_GAP_DEFAULT, 0.0f, 2.0f },
    { "box_margin", &pc_ui_text_box_margin, BOX_MARGIN_DEFAULT, 0.0f, 6.0f },
    { "unboxed_room", &pc_ui_text_unboxed_room, UNBOXED_ROOM_DEFAULT, 0.0f, 16.0f },
    { "align_tolerance", &pc_ui_text_align_tolerance, ALIGN_TOLERANCE_DEFAULT, 0.0f, 6.0f },
    { "align_edge", &pc_ui_text_align_edge, ALIGN_EDGE_DEFAULT, 0.0f, 24.0f },
    { "stem_darkening", &pc_ui_text_stem_darkening, STEM_DARKENING_DEFAULT, 0.0f, 1.5f },
    { "darken_full", &pc_ui_text_darken_full, DARKEN_FULL_DEFAULT, 1.0f, 256.0f },
    { "darken_none", &pc_ui_text_darken_none, DARKEN_NONE_DEFAULT, 1.0f, 256.0f },
    { "icon_height", &pc_ui_text_icon_height, ICON_HEIGHT_DEFAULT, 0.5f, 2.0f },
    { "icon_weight", &pc_ui_text_icon_weight, ICON_WEIGHT_DEFAULT, 0.0f, 0.1f },
    { "stroke_match", &pc_ui_text_stroke_match, STROKE_MATCH_DEFAULT, 0.0f, 1.0f },
    { "stroke_match_cap", &pc_ui_text_stroke_match_cap, STROKE_MATCH_CAP_DEFAULT, 0.0f, 0.1f },
    { "stroke_match_angle", &pc_ui_text_stroke_match_angle, STROKE_MATCH_ANGLE_DEFAULT, 1.0f, 90.0f },
};

/* "ui_text_<style>_<field>": its style and field. */
static int style_key(const char* key, int* style, int* which)
{
    if (strncmp(key, "ui_text_", 8))
        return 0;
    for (int i = 0; i < PC_UI_TEXT_STYLES; i++) {
        size_t n = strlen(pc_ui_text_styles[i].name);
        if (strncmp(key + 8, pc_ui_text_styles[i].name, n) || key[8 + n] != '_')
            continue;
        for (int k = 0; k < FIELDS; k++)
            if (!strcmp(key + 9 + n, fields[k].name))
                return *style = i, *which = k, 1;
    }
    return 0;
}
static int tunable_key(const char* key)
{
    for (int t = 0; t < TUNABLES && !strncmp(key, "ui_text_", 8); t++)
        if (!strcmp(key + 8, tunables[t].name))
            return t;
    return -1;
}
static float tunable_parse(int t, const char* value)
{
    float v = strtof(value, NULL);
    return isfinite(v) ? fminf(fmaxf(v, tunables[t].lo), tunables[t].hi) : tunables[t].builtin;
}
/* One field from a settings value (a path; 1 / 0, true / false, on / off; a
 * number, clamped): 1 when it was understood. */
static int field_set(pc_ui_text_style* st, int k, const char* value)
{
    if (k == FIELD_FONT) {
        char path[256] = "";
        if (sscanf(value, " %255[^\r\n]", path) != 1)
            return 0;
        snprintf(st->font, sizeof st->font, "%s", path);
        return 1;
    }
    void* at = (char*)st + fields[k].offset;
    if (fields[k].integer) {
        char word[16] = "";
        sscanf(value, "%15s", word);
        *(int*)at = !strcmp(word, "1") || !strcmp(word, "true") || !strcmp(word, "on");
        return 1;
    }
    char* end;
    float v = strtof(value, &end);
    if (end == value || !isfinite(v))
        return 0;
    *(float*)at = fminf(fmaxf(v, fields[k].lo), fields[k].hi);
    return 1;
}
static int field_equal(const pc_ui_text_style* a, const pc_ui_text_style* b, int k)
{
    if (k == FIELD_FONT)
        return !strcmp(a->font, b->font);
    return !memcmp((const char*)a + fields[k].offset, (const char*)b + fields[k].offset, fields[k].integer ? sizeof(int)
                                                                                                         : sizeof(float));
}

/* Plugins' typography (rood.hud.typography, lua_api_hud.cpp): a runtime layer over the
 * settings, never saved. A field overridden keeps its setting in override_base (the
 * settings file, RPC ui_text and the saved lines see that one); a clear puts it back. */
static unsigned overridden[PC_UI_TEXT_STYLES];
static pc_ui_text_style override_base[PC_UI_TEXT_STYLES];

int pc_ui_text_style_index(const char* name)
{
    for (int i = 0; name && i < PC_UI_TEXT_STYLES; i++)
        if (!strcmp(name, pc_ui_text_styles[i].name))
            return i;
    return -1;
}

/* The tunables (word_space, edge_margin, popup_scale, descender_lift) a plugin's typography overrides
 * too, through a style (the digits' descender lift is rood.classic's): the style that holds each (-1:
 * none) and the settings' value under it. */
static int tunable_holder[TUNABLES] = { [0 ... TUNABLES - 1] = -1 };
static float tunable_base[TUNABLES];
#define TUNABLE_OVERRIDDEN (1u << 31) /* pc_ui_text_overridden's bit for them */

int pc_ui_text_override(int style, const char* field, const char* value)
{
    if (style < 0 || style >= PC_UI_TEXT_STYLES || !field || !value)
        return 0;
    for (int t = 0; t < TUNABLES; t++) {
        if (strcmp(field, tunables[t].name))
            continue;
        if (tunable_holder[t] < 0)
            tunable_base[t] = *tunables[t].value;
        tunable_holder[t] = style;
        float v = tunable_parse(t, value);
        if (v != *tunables[t].value)
            *tunables[t].value = v, ++pc_ui_text_generation;
        return 1;
    }
    for (int k = 0; k < FIELDS; k++) {
        if (strcmp(field, fields[k].name))
            continue;
        pc_ui_text_style probe = pc_ui_text_styles[style];
        if (!field_set(&probe, k, value))
            return 0;
        if (!overridden[style])
            override_base[style] = pc_ui_text_styles[style];
        else if (!(overridden[style] & 1u << k)) /* (the base follows what the settings set meanwhile) */
            memcpy((char*)&override_base[style] + (k == FIELD_FONT ? offsetof(pc_ui_text_style, font) : fields[k].offset),
                (const char*)&pc_ui_text_styles[style]
                    + (k == FIELD_FONT ? offsetof(pc_ui_text_style, font) : fields[k].offset),
                k == FIELD_FONT ? sizeof probe.font : fields[k].integer ? sizeof(int) : sizeof(float));
        overridden[style] |= 1u << k;
        if (!field_equal(&probe, &pc_ui_text_styles[style], k)) {
            pc_ui_text_styles[style] = probe;
            ++pc_ui_text_generation;
        }
        return 1;
    }
    return 0;
}

void pc_ui_text_override_clear(int style)
{
    for (int t = 0; t < TUNABLES && style >= 0; t++)
        if (tunable_holder[t] == style) {
            tunable_holder[t] = -1;
            if (*tunables[t].value != tunable_base[t])
                *tunables[t].value = tunable_base[t], ++pc_ui_text_generation;
        }
    if (style < 0 || style >= PC_UI_TEXT_STYLES || !overridden[style])
        return;
    pc_ui_text_style* st = &pc_ui_text_styles[style];
    for (int k = 0; k < FIELDS; k++) {
        if (!(overridden[style] & 1u << k))
            continue;
        size_t at = k == FIELD_FONT ? offsetof(pc_ui_text_style, font) : fields[k].offset;
        memcpy((char*)st + at, (const char*)&override_base[style] + at,
            k == FIELD_FONT ? sizeof st->font : fields[k].integer ? sizeof(int) : sizeof(float));
    }
    overridden[style] = 0;
    ++pc_ui_text_generation;
}

unsigned pc_ui_text_overridden(int style)
{
    unsigned mask = style >= 0 && style < PC_UI_TEXT_STYLES ? overridden[style] : 0;
    for (int t = 0; t < TUNABLES; t++)
        if (tunable_holder[t] == style && style >= 0)
            mask |= TUNABLE_OVERRIDDEN;
    return mask;
}

/* A field's style as the settings have it (under any override). */
static const pc_ui_text_style* settings_style(int style, int k)
{
    return overridden[style] & 1u << k ? &override_base[style] : &pc_ui_text_styles[style];
}

int pc_ui_text_setting_value(const char* key, char* out, int size)
{
    int style, which, t;
    if (!strcmp(key, "ui_text_field")) {
        snprintf(out, (size_t)size, "%s", pc_ui_text_field_names[pc_ui_text_field ? 1 : 0]);
        return 1;
    }
    if (!strcmp(key, "ui_text_snap")) {
        snprintf(out, (size_t)size, "%d", pc_ui_text_snap ? 1 : 0);
        return 1;
    }
    if (style_key(key, &style, &which)) {
        const pc_ui_text_style* st = settings_style(style, which);
        if (which == FIELD_FONT)
            snprintf(out, (size_t)size, "%s", st->font);
        else if (fields[which].integer)
            snprintf(out, (size_t)size, "%d", *(const int*)((const char*)st + fields[which].offset));
        else
            snprintf(out, (size_t)size, "%.9g", (double)*(const float*)((const char*)st + fields[which].offset));
        return 1;
    }
    if ((t = tunable_key(key)) >= 0) {
        snprintf(out, (size_t)size, "%.9g", (double)(tunable_holder[t] >= 0 ? tunable_base[t] : *tunables[t].value));
        return 1;
    }
    return 0;
}

int pc_ui_text_setting(const char* key, const char* value)
{
    if (!strcmp(key, "ui_text")) { /* original | font (or 0 / 1) */
        char name[32] = "";
        sscanf(value, "%31s", name);
        for (int k = 0; k < 2; k++)
            if (!strcmp(name, pc_ui_text_names[k]) || (name[0] == '0' + k && !name[1]))
                pc_ui_text = k;
        return 1;
    }
    if (!strcmp(key, "ui_text_bubble_align")) { /* left | centre (or center, 0 / 1) */
        char name[32] = "";
        sscanf(value, "%31s", name);
        if (!strcmp(name, "center"))
            strcpy(name, "centre");
        for (int k = 0; k < 2; k++)
            if (!strcmp(name, pc_ui_text_bubble_align_names[k]) || (name[0] == '0' + k && !name[1]))
                pc_ui_text_bubble_align = k;
        return 1;
    }
    if (!strcmp(key, "ui_text_overlay")) { /* auto | off (or 1 / 0) */
        char name[32] = "";
        sscanf(value, "%31s", name);
        for (int k = 0; k < 2; k++)
            if (!strcmp(name, pc_ui_text_overlay_names[k]) || (name[0] == '0' + k && !name[1]))
                pc_ui_text_overlay = k;
        return 1;
    }
    if (!strcmp(key, "ui_text_snap")) { /* 1 | 0 (or on / off) */
        char name[32] = "";
        sscanf(value, "%31s", name);
        if (!strcmp(name, "1") || !strcmp(name, "on"))
            pc_ui_text_snap = 1;
        else if (!strcmp(name, "0") || !strcmp(name, "off"))
            pc_ui_text_snap = 0;
        return 1;
    }
    if (!strcmp(key, "ui_text_field")) { /* msdf | sdf (or 1 / 0) */
        char name[32] = "";
        sscanf(value, "%31s", name);
        for (int k = 0; k < 2; k++)
            if ((!strcmp(name, pc_ui_text_field_names[k]) || (name[0] == '0' + k && !name[1])) && k != pc_ui_text_field)
                pc_ui_text_field = k, ++pc_ui_text_generation; /* (the fields are made again) */
        return 1;
    }
    if (!strcmp(key, "ui_text_layout")) { /* line | glyph (or 1 / 0) */
        char name[32] = "";
        sscanf(value, "%31s", name);
        for (int k = 0; k < 2; k++)
            if (!strcmp(name, pc_ui_text_layout_names[k]) || (name[0] == '0' + k && !name[1]))
                pc_ui_text_layout = k;
        return 1;
    }
    int style, which, t;
    if (style_key(key, &style, &which)) {
        if (overridden[style] & 1u << which) { /* the setting under a plugin's override (shown when it goes) */
            field_set(&override_base[style], which, value);
            return 1;
        }
        pc_ui_text_style probe = pc_ui_text_styles[style];
        if (field_set(&probe, which, value) && !field_equal(&probe, &pc_ui_text_styles[style], which)) {
            pc_ui_text_styles[style] = probe;
            ++pc_ui_text_generation; /* (only on a change: the settings file is re-read whole) */
        }
        return 1;
    }
    if ((t = tunable_key(key)) >= 0) {
        float v = tunable_parse(t, value);
        if (tunable_holder[t] >= 0) /* the setting under a plugin's override (back when it goes) */
            tunable_base[t] = v;
        else if (v != *tunables[t].value)
            *tunables[t].value = v, ++pc_ui_text_generation;
        return 1;
    }
    return 0;
}

static void field_print(FILE* f, const pc_ui_text_style* st, int k)
{
    if (k == FIELD_FONT)
        fputs(st->font, f);
    else if (fields[k].integer)
        fputs(*(const int*)((const char*)st + fields[k].offset) ? "1" : "0", f);
    else
        fprintf(f, "%g", (double)*(const float*)((const char*)st + fields[k].offset));
}

void pc_ui_text_settings_write(FILE* f)
{
    fprintf(f, "ui_text %s\n", pc_ui_text_names[pc_ui_text ? 1 : 0]);
    fprintf(f, "ui_text_layout %s\n", pc_ui_text_layout_names[pc_ui_text_layout ? 1 : 0]);
    fprintf(f, "ui_text_bubble_align %s\n", pc_ui_text_bubble_align_names[pc_ui_text_bubble_align ? 1 : 0]);
    fprintf(f, "ui_text_overlay %s\n", pc_ui_text_overlay_names[pc_ui_text_overlay ? 1 : 0]);
    fprintf(f, "ui_text_field %s\n", pc_ui_text_field_names[pc_ui_text_field ? 1 : 0]);
    fprintf(f, "ui_text_snap %d\n", pc_ui_text_snap ? 1 : 0);
    /* Only what differs from the built-in values. */
    for (int i = 0; i < PC_UI_TEXT_STYLES; i++)
        for (int k = 0; k < FIELDS; k++)
            if (!field_equal(settings_style(i, k), &defaults[i], k)) { /* (never a plugin's override) */
                fprintf(f, "ui_text_%s_%s ", pc_ui_text_styles[i].name, fields[k].name);
                field_print(f, settings_style(i, k), k);
                fputc('\n', f);
            }
    for (int t = 0; t < TUNABLES; t++) {
        float v = tunable_holder[t] >= 0 ? tunable_base[t] : *tunables[t].value; /* (never a plugin's override) */
        if (v != tunables[t].builtin)
            fprintf(f, "ui_text_%s %g\n", tunables[t].name, (double)v);
    }
}

void pc_ui_text_get_stats(pc_ui_text_stats* s) { *s = stats; }

int pc_ui_text_json(char* out, int size)
{
    int used = snprintf(out, (size_t)size, "{\"ui_text\":\"%s\",\"layout\":\"%s\",\"bubble_align\":\"%s\",\"field\":\"%s\",\"snap\":%d,"
                                           "\"regions\":%ld,\"labels\":%ld,\"failed\":%ld,\"fonts\":%d,\"glyphs\":%d,"
                                           "\"field_ms\":%.1f,\"fields_render\":%ld,\"fields_worker\":%ld,\"fields_dropped\":%ld,\"worker_busy\":%d,"
                                           "\"verify\":{\"compared\":%ld,\"from_worker\":%ld,\"differ\":%ld},\"styles\":[",
        pc_ui_text_names[pc_ui_text ? 1 : 0], pc_ui_text_layout_names[pc_ui_text_layout ? 1 : 0],
        pc_ui_text_bubble_align_names[pc_ui_text_bubble_align ? 1 : 0], pc_ui_text_field_names[pc_ui_text_field ? 1 : 0],
        pc_ui_text_snap ? 1 : 0, stats.regions, stats.labels, stats.failed,
        stats.fonts, stats.glyphs,
        stats.field_ms, stats.fields_render, stats.fields_worker, stats.fields_dropped, pc_glyph_worker_busy(),
        __atomic_load_n(&verify_compared, __ATOMIC_ACQUIRE), __atomic_load_n(&verify_from_worker, __ATOMIC_ACQUIRE),
        __atomic_load_n(&verify_differ, __ATOMIC_ACQUIRE));
    for (int i = 0; i < PC_UI_TEXT_STYLES && used < size; i++) {
        const pc_ui_text_style* st = &pc_ui_text_styles[i];
        const font_file* loaded = NULL;
        for (int k = 0; k < font_count; k++)
            if (!strcmp(fonts[k].path, st->font))
                loaded = &fonts[k];
        used += snprintf(out + used, (size_t)(size - used),
            "%s{\"name\":\"%s\",\"font\":\"%s\",\"loaded\":%s,\"stretch\":%g,\"slant\":%g,\"embolden\":%g,"
            "\"aspect\":%g,\"small_caps\":%d,\"outline\":%d,\"size\":%g,\"stroke\":%g,\"tracking\":%g,\"match_strokes\":%d}",
            i ? "," : "", st->name, st->font, !loaded ? "null" : loaded->ok ? "true" : "false", st->stretch, st->slant,
            st->embolden, st->aspect, st->small_caps, st->outline, st->size, st->stroke, st->tracking, st->match_strokes);
    }
    if (used < size) {
        used += snprintf(out + used, (size_t)(size - used), "],\"tunables\":{");
        for (int t = 0; t < TUNABLES && used < size; t++)
            used += snprintf(out + used, (size_t)(size - used), "%s\"%s\":%g", t ? "," : "", tunables[t].name,
                (double)*tunables[t].value);
    }
    if (used < size)
        used += snprintf(out + used, (size_t)(size - used), "},");
    if (used < size)
        used += status_json(out + used, size - used);
    if (used < size)
        used += snprintf(out + used, (size_t)(size - used), ",\"word_glyphs\":%ld,\"item_words\":%ld", word_glyphs_drawn, item_words_found);
    if (used < size - 1) {
        out[used++] = ',';
        used += label_lines_json(out + used, size - used);
    }
    if (used < size)
        used += snprintf(out + used, (size_t)(size - used), ",\"labels_drawn\":[");
    for (int i = 0, first = 1; i < LABEL_COUNT && used < size; i++)
        if (labels_drawn[i >> 6] >> (i & 63) & 1) {
            used += snprintf(out + used, (size_t)(size - used), "%s\"%s\"", first ? "" : ",", labels[i].text);
            first = 0;
        }
    if (used < size) /* (signs: ASCII, none a quote or backslash) */
        used += snprintf(out + used, (size_t)(size - used),
            "],\"signs_drawn\":\"%s\",\"popups_drawn\":\"%s\",\"popup_glyphs\":%ld,\"scale\":%g,\"effective\":%g,\"popups\":[",
            signs_drawn, popups_drawn, popup_glyphs, (double)pc_ui_text_scale_stored(), (double)pc_ui_text_scale());
    for (int i = 0; i < popup_digit_count && used < size; i++)
        used += snprintf(out + used, (size_t)(size - used), "%s[\"%c\",%d,%d]", i ? "," : "", popup_digits[i].digit,
            popup_digits[i].x, popup_digits[i].y);
    if (used < size)
        used += snprintf(out + used, (size_t)(size - used), "],\"popup_anchors\":[");
    for (int i = 0; i < popup_digit_count && used < size; i++)
        used += popup_digits[i].placed ? snprintf(out + used, (size_t)(size - used), "%s[%g,%g]", i ? "," : "",
                                             (double)popup_digits[i].anchor[0], (double)popup_digits[i].anchor[1])
                                       : snprintf(out + used, (size_t)(size - used), "%snull", i ? "," : "");
    if (used < size)
        used += snprintf(out + used, (size_t)(size - used), "]}");
    return used;
}

/* ---- the GIM pictures' lines as real text (gim_text.cpp) ----
 *
 * A carrier sprite the picture's drawer made (ui_text.h) registers with the line it stands for; gpu_hw.c asks for its quad as it draws it.
 * The line is one image: the words set in the pictures style (Alegreya by default; ui_text_pictures_*) across the line's box, each texel
 * a distance with a direct colour (the fill at that texel), so it is drawn anti-aliased at the window's or the internal resolution like
 * the game's own text, in the ordering table's place. */
#define PICTURE_CARRIERS 4096
#define PICTURE_GLYPHS 160
typedef struct {
    pc_ui_picture_line line;
    unsigned stamp;
    unsigned generation; /* pc_ui_text_generation the layout was made at; 0: not made */
    int ok;
    int count;
    const glyph_field* glyph[PICTURE_GLYPHS];
    float pen[PICTURE_GLYPHS]; /* field-unit pens, in PS1 pixels from the origin */
    float gs[PICTURE_GLYPHS];  /* a glyph's own scale against the line's (small capitals) */
    float s, bold;             /* PS1 pixels per field pixel; the field offset of the weight */
    float stretch;             /* the horizontal stretch (the line's own, else the style's) */
    float base;                /* baseline y, PS1 pixels */
    float x, y;                /* the image's origin */
    int w, h;
} picture_job;
typedef struct {
    const void* command; /* its sprite's item's key (pc_frame_item_key) */
    int job, col0, col1, row0, row1;
    unsigned stamp, frame; /* the vsync and the frame (pc_frame_serial) its item was made in */
} picture_carrier;
static picture_job picture_jobs[PICTURE_JOBS];
static picture_carrier picture_carriers[PICTURE_CARRIERS];
static int picture_next_job, picture_next_carrier;
static pthread_mutex_t picture_lock = PTHREAD_MUTEX_INITIALIZER;

static unsigned picture_utf8(const char** c)
{
    const unsigned char* p = (const unsigned char*)*c;
    unsigned cp = *p++;
    int more = cp >= 0xf0 ? 3 : cp >= 0xe0 ? 2 : cp >= 0xc0 ? 1 : 0;
    cp = more == 3 ? cp & 7 : more == 2 ? cp & 15 : more == 1 ? cp & 31 : cp;
    while (more-- > 0 && (*p & 0xc0) == 0x80)
        cp = cp << 6 | (*p++ & 63);
    *c = (const char*)p;
    return cp;
}

/* The line set in the font: glyphs, pens, the scale that makes the words as wide as the box (times the size), the baseline, the image's box. */
static int picture_layout(picture_job* j)
{
    if (j->generation == PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation))
        return j->ok;
    j->generation = PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation), j->ok = 0, j->count = 0;
    const pc_ui_text_style* st = &PC_UI_DRAW_SETTING(styles, pc_ui_text_styles)[PC_UI_TEXT_PICTURES];
    const pc_ui_picture_line* l = &j->line;
    const char* path = l->font[0] ? l->font : st->font;
    font_file* f = font_for(path);
    int slot = !f || !l->font[0] ? PC_UI_TEXT_PICTURES : PC_UI_TEXT_STYLES + (int)(f - fonts);
    const glyph_field* cap = field_of(slot, path, 'H');
    if (!f || !cap)
        return 0;
    j->stretch = l->stretch > 0.0f ? l->stretch : st->stretch;
    float pen = 0, x0 = 1e9f, x1 = -1e9f, top = 0, depth = 0;
    int previous = 0;
    for (const char* c = l->text; *c && j->count < PICTURE_GLYPHS;) {
        unsigned cp = picture_utf8(&c), drawn = cp;
        float gs = 1.0f;
        if (!l->plain && l->caps > 0.0f && ((cp >= 'a' && cp <= 'z') || (cp >= 0xe0 && cp <= 0xfe && cp != 0xf7)))
            drawn = cp >= 0xe0 ? cp - 0x20 : upper(cp), gs = l->caps;
        int index = stbtt_FindGlyphIndex(&f->info, (int)drawn), advance, bearing;
        if (previous && index)
            pen += stbtt_GetGlyphKernAdvance(&f->info, previous, index) * f->scale * gs;
        if (cp != ' ') {
            const glyph_field* g = field_of(slot, path, drawn);
            if (g) {
                j->glyph[j->count] = g, j->pen[j->count] = pen, j->gs[j->count++] = gs;
                x0 = fminf(x0, pen + g->x0 * gs), x1 = fmaxf(x1, pen + g->x1 * gs);
                top = fmaxf(top, g->top * gs), depth = fmaxf(depth, -g->bottom * gs);
            }
        }
        stbtt_GetGlyphHMetrics(&f->info, index, &advance, &bearing);
        pen += advance * f->scale * gs;
        previous = index;
    }
    if (!j->count || x1 <= x0)
        return 0;
    float want = (l->box[2] - l->box[0]) * fmaxf(l->size, 0.1f);
    j->s = want / ((x1 - x0) * j->stretch);
    j->bold = (l->embolden_set ? l->embolden : st->embolden) * SDF_EM;
    float sx = j->s * j->stretch, mid = (l->box[1] + l->box[3]) * 0.5f, centre = (l->box[0] + l->box[2]) * 0.5f;
    j->base = mid + cap->top * j->s * 0.5f;
    float ink0 = centre - (x1 - x0) * sx * 0.5f - x0 * sx; /* the origin of pen 0 */
    for (int i = 0; i < j->count; i++)
        j->pen[i] = ink0 + j->pen[i] * sx;
    float pad = 3.0f + fmaxf(j->bold, 0.0f) * j->s + (l->glow_pass ? ceilf(fmaxf(l->glow_radius, 0.0f)) : 0.0f); /* (a halo's image holds its reach) */
    j->x = floorf(centre - (x1 - x0) * sx * 0.5f - pad);
    j->y = floorf(j->base - top * j->s - pad);
    j->w = (int)ceilf(centre + (x1 - x0) * sx * 0.5f + pad - j->x);
    j->h = (int)ceilf(j->base + depth * j->s + pad - j->y);
    j->s = j->s, (void)sx;
    if (l->clip[1] > l->clip[0]) { /* (one piece of a wide line) */
        float cx0 = fmaxf(j->x, floorf(l->clip[0])), cx1 = fminf(j->x + (float)j->w, ceilf(l->clip[1]));
        if (cx1 <= cx0)
            return 0;
        j->x = cx0, j->w = (int)(cx1 - cx0);
    }
    if (j->w <= 0 || j->h <= 0 || j->w > 1023 || j->h > 255)
        return 0;
    return j->ok = 1;
}

static uint16_t picture_555(unsigned rgb)
{
    return (uint16_t)(((rgb >> 16 & 255) >> 3) | ((rgb >> 8 & 255) >> 3) << 5 | ((rgb & 255) >> 3) << 10);
}

static unsigned picture_fill(const pc_ui_picture_line* l, float x, float y)
{
    if (l->nstops <= 0)
        return 0xffffff;
    if (!l->linear || l->nstops == 1)
        return l->colour[0];
    const float* r = l->per_line ? l->box : l->block;
    float a = l->angle * 3.14159265f / 180.0f, ca = cosf(a), sa = sinf(a);
    float extent = fmaxf(fabsf((r[2] - r[0]) * ca) + fabsf((r[3] - r[1]) * sa), 1.0f);
    float t = ((x - (r[0] + r[2]) * 0.5f) * ca + (y - (r[1] + r[3]) * 0.5f) * sa) / extent + 0.5f;
    t = fminf(fmaxf(t, 0.0f), 1.0f);
    int n = 1;
    while (n + 1 < l->nstops && l->pos[n] < t)
        n++;
    float u = l->pos[n] > l->pos[n - 1] ? fminf(fmaxf((t - l->pos[n - 1]) / (l->pos[n] - l->pos[n - 1]), 0.0f), 1.0f) : (t >= l->pos[n] ? 1.0f : 0.0f);
    unsigned out = 0;
    for (int sh = 0; sh < 24; sh += 8)
        out |= ((unsigned)((float)(l->colour[n - 1] >> sh & 255) * (1.0f - u) + (float)(l->colour[n] >> sh & 255) * u + 0.5f) & 255) << sh;
    return out;
}

static unsigned picture_average(const pc_ui_picture_line* l)
{
    unsigned long sum[3] = { 0, 0, 0 };
    pc_ui_picture_line flat = *l;
    for (int i = 0; i < 32; i++) {
        flat.angle = l->angle;
        const float* r = l->per_line ? l->box : l->block;
        float a = l->angle * 3.14159265f / 180.0f, ca = cosf(a), sa = sinf(a);
        float extent = fmaxf(fabsf((r[2] - r[0]) * ca) + fabsf((r[3] - r[1]) * sa), 1.0f), t = (i + 0.5f) / 32.0f;
        unsigned c = picture_fill(l, (r[0] + r[2]) * 0.5f + (t - 0.5f) * extent * ca, (r[1] + r[3]) * 0.5f + (t - 0.5f) * extent * sa);
        for (int k = 0; k < 3; k++)
            sum[k] += c >> (16 - 8 * k) & 255;
    }
    return (unsigned)(sum[0] / 32) << 16 | (unsigned)(sum[1] / 32) << 8 | (unsigned)(sum[2] / 32);
}

static unsigned picture_hash(const picture_job* j)
{
    const unsigned char* b = (const unsigned char*)&j->line;
    unsigned long long h = 1469598103934665603ull ^ PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation);
    for (size_t i = 0; i < sizeof j->line; i++)
        h = (h ^ b[i]) * 1099511628211ull;
    return (unsigned)(h ^ h >> 32);
}

/* The single-channel distance (picture words: the median of the three channels spikes out of an acute serif corner at a size this large). */
static float distance_plain(const glyph_field* g, float x, float y)
{
    unsigned char* m = g->msdf;
    ((glyph_field*)g)->msdf = NULL;
    float d = distance_at(g, x, y);
    ((glyph_field*)g)->msdf = m;
    return d;
}

static int picture_image_key(int image, uint64_t* key, int* w, int* h)
{
    if (image < PICTURE_IMAGE_BASE || image >= PICTURE_IMAGE_BASE + PICTURE_JOBS)
        return 0;
    pthread_mutex_lock(&picture_lock);
    picture_job* j = &picture_jobs[image - PICTURE_IMAGE_BASE];
    int ok = j->line.text[0] && picture_layout(j) && j->w <= 255; /* (a wide line is drawn as pieces: gim_text.cpp) */
    if (ok)
        *key = ((uint64_t)picture_hash(j) << 32 | (uint32_t)(j->w << 12 | j->h)) | 1, *w = j->w, *h = j->h;
    pthread_mutex_unlock(&picture_lock);
    return ok;
}

/* The words' coverage at a point (PS1 pixels) of the line's layout: 0..1 across an edge `step` wide. */
static float picture_cover(const picture_job* job, float xo, float yo, float step)
{
    float sx = job->s * job->stretch, best = -1e9f;
    for (int i = 0; i < job->count; i++) {
        const glyph_field* g = job->glyph[i];
        float gs = job->gs[i], fx = (xo - job->pen[i]) / (sx * gs), fy = (job->base - yo) / (job->s * gs);
        if (fx < g->x0 - SDF_PAD || fx > g->x1 + SDF_PAD)
            continue;
        best = fmaxf(best, (distance_plain(g, fx, fy) + job->bold) * fminf(job->s * gs, sx * gs));
    }
    return fminf(fmaxf(0.5f + best / step, 0.0f), 1.0f);
}

/* The line's glow: its words' coverage blurred (a Gaussian whose reach, 3 sigma, is glow_radius) and taken through 1 - exp(-4 strength x blur) (a thin stroke still
 * lights up and a thick one saturates), as a soft texel in the glow colour. Computed on a grid of half PS1 pixels (a halo is smooth) over the image and the reach
 * around it, then sampled bilinearly at the image's texels. */
static int picture_glow_render(const picture_job* job, int factor, uint32_t* out)
{
    const pc_ui_picture_line* l = &job->line;
    const float cs = 0.5f, sigma = fmaxf(l->glow_radius / 3.0f, 0.05f) / cs;
    int reach = (int)ceilf(l->glow_radius / cs), gw = (int)ceilf((float)job->w / cs) + 2 * reach + 2, gh = (int)ceilf((float)job->h / cs) + 2 * reach + 2;
    float* grid = malloc(sizeof(float) * (size_t)gw * (size_t)gh * 2);
    int taps = (int)ceilf(sigma * 3.0f);
    float* kernel = malloc(sizeof(float) * (size_t)(2 * taps + 1));
    if (!grid || !kernel) {
        free(grid), free(kernel);
        return 0;
    }
    float* tmp = grid + (size_t)gw * (size_t)gh, total = 0.0f;
    for (int k = -taps; k <= taps; k++)
        total += kernel[k + taps] = expf(-0.5f * (float)(k * k) / (sigma * sigma));
    for (int k = 0; k <= 2 * taps; k++)
        kernel[k] /= total;
    float ox = job->x - (float)reach * cs - cs, oy = job->y - (float)reach * cs - cs; /* the grid's origin: sample (gx, gy) at ox + (gx + 0.5) cs */
    for (int gy = 0; gy < gh; gy++)
        for (int gx = 0; gx < gw; gx++)
            grid[gy * gw + gx] = picture_cover(job, ox + ((float)gx + 0.5f) * cs, oy + ((float)gy + 0.5f) * cs, cs);
    for (int gy = 0; gy < gh; gy++)
        for (int gx = 0; gx < gw; gx++) {
            float a = 0.0f;
            for (int k = -taps; k <= taps; k++)
                if (gx + k >= 0 && gx + k < gw)
                    a += kernel[k + taps] * grid[gy * gw + gx + k];
            tmp[gy * gw + gx] = a;
        }
    for (int gy = 0; gy < gh; gy++)
        for (int gx = 0; gx < gw; gx++) {
            float a = 0.0f;
            for (int k = -taps; k <= taps; k++)
                if (gy + k >= 0 && gy + k < gh)
                    a += kernel[k + taps] * tmp[(gy + k) * gw + gx];
            grid[gy * gw + gx] = 1.0f - expf(-4.0f * fmaxf(l->glow_strength, 0.0f) * a);
        }
    uint16_t colour = picture_555(l->glow_colour);
    float inv = 1.0f / (float)factor;
    int w = job->w * factor, rows = job->h * factor;
    for (int y = 0; y < rows; y++) {
        float gy = (job->y + ((float)y + 0.5f) * inv - oy) / cs - 0.5f;
        int y0 = (int)floorf(gy);
        float fy = gy - (float)y0;
        for (int x = 0; x < w; x++) {
            float gx = (job->x + ((float)x + 0.5f) * inv - ox) / cs - 0.5f;
            int x0 = (int)floorf(gx);
            float fx = gx - (float)x0, v = 0.0f;
            for (int k = 0; k < 4; k++) {
                int px = x0 + (k & 1), py = y0 + (k >> 1);
                if (px >= 0 && px < gw && py >= 0 && py < gh)
                    v += grid[py * gw + px] * ((k & 1) ? fx : 1.0f - fx) * ((k >> 1) ? fy : 1.0f - fy);
            }
            out[y * w + x] = pc_ui_dist_soft(v, colour);
        }
    }
    free(grid), free(kernel);
    return 1;
}

static int picture_image_render(int image, int factor, uint32_t* out)
{
    pthread_mutex_lock(&picture_lock);
    picture_job* j = &picture_jobs[image - PICTURE_IMAGE_BASE];
    if (!j->line.text[0] || !picture_layout(j)) {
        pthread_mutex_unlock(&picture_lock);
        return 0;
    }
    picture_job job = *j;
    pthread_mutex_unlock(&picture_lock);
    const pc_ui_picture_line* l = &job.line;
    if (l->glow_pass)
        return picture_glow_render(&job, factor, out);
    float inv = 1.0f / (float)factor, sx = job.s * job.stretch;
    unsigned average = picture_average(l);
    float mix = fminf(fmaxf(l->strength, 0.0f), 1.0f);
    int w = job.w * factor, rows = job.h * factor;
    for (int y = 0; y < rows; y++) {
        float yo = job.y + ((float)y + 0.5f) * inv;
        for (int x = 0; x < w; x++) {
            float xo = job.x + ((float)x + 0.5f) * inv, best = -1e9f;
            for (int i = 0; i < job.count; i++) {
                const glyph_field* g = job.glyph[i];
                float gs = job.gs[i], fx = (xo - job.pen[i]) / (sx * gs), fy = (job.base - yo) / (job.s * gs);
                if (fx < g->x0 - SDF_PAD || fx > g->x1 + SDF_PAD)
                    continue;
                float d = (distance_plain(g, fx, fy) + job.bold) * fminf(job.s * gs, sx * gs);
                best = fmaxf(best, d);
            }
            unsigned fill = picture_fill(l, xo, yo), a = average, c = 0;
            for (int sh = 0; sh < 24; sh += 8)
                c |= ((unsigned)((float)(a >> sh & 255) + ((float)(fill >> sh & 255) - (float)(a >> sh & 255)) * mix + 0.5f) & 255) << sh;
            out[y * w + x] = pc_ui_dist_direct(best, picture_555(c));
        }
    }
    return 1;
}

int pc_ui_text_picture_extent(const pc_ui_picture_line* line, float* x, float* y, int* w, int* h)
{
    picture_job job;
    memset(&job, 0, sizeof job);
    job.line = *line;
    pthread_mutex_lock(&picture_lock);
    int ok = picture_layout(&job);
    pthread_mutex_unlock(&picture_lock);
    if (ok)
        *x = job.x, *y = job.y, *w = job.w, *h = job.h;
    return ok;
}

void pc_ui_text_picture_add(const void* command, const pc_ui_picture_line* line, int col0, int col1, int row0, int row1)
{
    pthread_mutex_lock(&picture_lock);
    unsigned now = pc_vsync_count ? pc_vsync_count() : 0;
    int job = -1;
    for (int i = 0; i < PICTURE_JOBS && job < 0; i++) /* (the same line this frame: its image is shared) */
        if (picture_jobs[i].stamp == now && picture_jobs[i].line.text[0] && !memcmp(&picture_jobs[i].line, line, sizeof *line))
            job = i;
    if (job < 0) {
        job = picture_next_job;
        picture_next_job = (picture_next_job + 1) % PICTURE_JOBS;
        picture_jobs[job].line = *line;
        picture_jobs[job].generation = 0;
        picture_jobs[job].ok = 0;
    }
    picture_jobs[job].stamp = now;
    picture_carrier* c = &picture_carriers[picture_next_carrier];
    picture_next_carrier = (picture_next_carrier + 1) % PICTURE_CARRIERS;
    c->command = command, c->job = job, c->col0 = col0, c->col1 = col1, c->row0 = row0, c->row1 = row1, c->stamp = now;
    c->frame = pc_frame_serial();
    pthread_mutex_unlock(&picture_lock);
}

int pc_ui_text_picture_image(const pc_ui_picture_line* line, pc_ui_picture_quad* q)
{
    unsigned now = pc_vsync_count ? pc_vsync_count() : 0;
    int job = -1, ok;
    pthread_mutex_lock(&picture_lock);
    for (int i = 0; i < PICTURE_JOBS && job < 0; i++)
        if (picture_jobs[i].line.text[0] && !memcmp(&picture_jobs[i].line, line, sizeof *line))
            job = i;
    if (job < 0) {
        job = picture_next_job;
        picture_next_job = (picture_next_job + 1) % PICTURE_JOBS;
        picture_jobs[job].line = *line;
        picture_jobs[job].generation = 0;
        picture_jobs[job].ok = 0;
    }
    picture_job* j = &picture_jobs[job];
    j->stamp = now;
    ok = picture_layout(j) && j->w <= 255;
    if (ok) {
        q->image = PICTURE_IMAGE_BASE + job;
        q->x = j->x, q->y = j->y, q->w = j->w, q->h = j->h;
        q->col0 = 0, q->col1 = j->w, q->row0 = 0, q->row1 = j->h;
    }
    pthread_mutex_unlock(&picture_lock);
    return ok;
}

int pc_ui_text_picture_quad(const void* command, int u, int v, int w, int h, unsigned clut, pc_ui_picture_quad* q)
{
    if (PC_UI_DRAW_SETTING(text, pc_ui_text) != PC_UI_TEXT_FONT || !command || u != PC_PICTURE_U || v != PC_PICTURE_V || w != 1 || h != 1 || clut != PC_PICTURE_CLUT)
        return 0;
    unsigned now = pc_vsync_count ? pc_vsync_count() : 0;
    int found = 0;
    pthread_mutex_lock(&picture_lock);
    for (int k = 1; k <= PICTURE_CARRIERS && !found; k++) {
        const picture_carrier* c = &picture_carriers[(picture_next_carrier - k + PICTURE_CARRIERS) % PICTURE_CARRIERS];
        if (!c->command)
            break;
        if (now - c->stamp > CALL_AGE)
            break;
        if (c->command != command || (pc_frame_key_item(command) >= 0 && c->frame != pc_frame_serial()))
            continue;
        picture_job* j = &picture_jobs[c->job];
        if (!picture_layout(j))
            break;
        q->image = PICTURE_IMAGE_BASE + c->job;
        q->x = j->x, q->y = j->y, q->w = j->w, q->h = j->h;
        q->col0 = c->col1 > c->col0 ? c->col0 : 0, q->col1 = c->col1 > c->col0 ? c->col1 : j->w;
        q->row0 = c->row1 > c->row0 ? c->row0 : 0, q->row1 = c->row1 > c->row0 ? c->row1 : j->h;
        found = 1;
    }
    pthread_mutex_unlock(&picture_lock);
    return found;
}
int pc_ui_text_images_now(int* out, int max)
{
    const int ranges[][2] = { { 0, image_count }, { STATUS_IMAGE_BASE, STATUS_IMAGE_BASE + (STATUS_STRINGS + WORDS) * STATUS_GLYPHS },
        { PICTURE_IMAGE_BASE, PICTURE_IMAGE_BASE + PICTURE_JOBS }, { LABEL_LINE_IMAGE_BASE, LABEL_LINE_IMAGE_BASE + LABEL_LINES * LABEL_LINE_GLYPHS } };
    int n = 0;
    for (size_t r = 0; r < sizeof ranges / sizeof ranges[0]; r++)
        for (int id = ranges[r][0]; id < ranges[r][1] && n < max; id++) {
            uint64_t key;
            int w, h;
            if (pc_ui_text_image_key(id, &key, &w, &h))
                out[n++] = id;
        }
    return n;
}
_Static_assert(sizeof(text_image) <= PC_UI_TEXT_IMAGE_SAVED, "a text image fits its saved description");
int pc_ui_text_image_save(int image, unsigned char saved[PC_UI_TEXT_IMAGE_SAVED])
{
    const text_image* im = status_image(image);
    if (!im && image >= 0 && image < image_count)
        im = &images[image];
    if (!im)
        return 0;
    memset(saved, 0, PC_UI_TEXT_IMAGE_SAVED);
    memcpy(saved, im, sizeof *im);
    return 1;
}
int pc_ui_text_image_render_saved(const unsigned char saved[PC_UI_TEXT_IMAGE_SAVED], int factor, uint32_t* out)
{
    text_image im;
    memcpy(&im, saved, sizeof im);
    if (!draw_image(&im, factor, out)) {
        ++stats.failed;
        return 0;
    }
    ++stats.regions;
    return 1;
}
