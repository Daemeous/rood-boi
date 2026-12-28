/* The end screen's words set in a font (ui_traced.h): Rood Inscription (pc/tools/rood_inscription_font.py), our
 * inscription face, drawn over each of the screen's named pictures in place of its PS1 lettering.
 *
 * A named picture's texels come from the texture provider (pc_tex_describe, pc_tex_box_indices,
 * pc_tex_palette_colours). The picture is taken as lettering in one fill colour, anti-aliased, inside an outline of
 * another colour:
 *   - the outline's palette entry is the commonest of those lying mostly on the ink's edge, the fill's the commonest
 *     of those lying inside (small, thin lettering, with none mostly inside: the least edge-bound); every other entry
 *     is a blend of the two, and its share of the fill is the lettering's coverage of the texel;
 *   - the letters' body (cap height, the columns they span) is the name's (pc_ui_traced_text), else the coverage's;
 *     the coverage and the ink (every texel not the colour key) give the outline's width: the median distance between
 *     the lettering's edge and the ink's;
 *   - the fill's colour is averaged row by row from the texels it covers (a gradient down the letters kept,
 *     interpolated between rows, dithered to the 5-bit colours a direct texel holds);
 *   - the letters are the font's, laid out on that body (font_letters), their exact distances (ui_traced_curves.h)
 *     drawn in each atlas texel: the outline's colour outside the lettering, the fill's inside (blended over one atlas
 *     texel), each with its entry's semi-transparency bit, over the box the picture is drawn in (its margin: room for
 *     flares and outlines past the original's box; pc_ui_traced_place grows the quads drawn).
 * A picture whose letters a line is laid out by has them placed by the font and its name alone (letters_ink), so the
 * layout is the same on every frame, whatever has been drawn.
 * The game's vertex colours (the word's gradient across) still multiply it, as they did the texels. Set with the
 * ui_text font setting (original: the PS1 pictures). ROOD_UI_TRACED_DEBUG logs each picture. */
#include "ui_traced.h"
#include "ui_text.h"
#include "ui_traced_curves.h"
#include "rpc_json.h"
#include "ui_draw_settings.h"
#include "platform.h" /* pc_replace_file */
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "imstb_truetype.h"
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { NAMES = 128 };
typedef struct {
    int on;
    unsigned page, palette;
    int u, v, w, h; /* the picture's box */
    int du, dv, dw, dh; /* the box it is drawn in: the picture's with the margin, inside its sheet */
    char text[32]; /* its words, with their leading marks (lower case: small capitals) */
    int has_body;
    short body[4]; /* the lettering's rows and columns in its box (top, bottom, left, right), as named */
    int has_ink;
    float ink[2]; /* the font's letters' columns in the box (PS1 pixels), from the font and the body: its layout's */
    uint64_t look; /* the look it was measured with (a new look: measured again) */
} named;
/* Written by the game's thread (pc_ui_traced_text: only when what it names changes), read there by pc_ui_traced_present without the
 * lock, and by ui_upscale's (find: a copy taken under it). */
static named names[NAMES];
static pthread_mutex_t names_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned plain[4]; /* palettes whose draws stay the original's (pc_ui_traced_plain_palette) */
static int plain_count;
static int active; /* the names are the pictures on screen (pc_ui_traced_active) */

static int font_on(void);
static int enabled(void) { return PC_UI_DRAW_SETTING(text, pc_ui_text) == PC_UI_TEXT_FONT && font_on(); }
static int margin_px(void);
static uint64_t look_key(void);
static void look_hold(void);
static void look_release(void);
static int letters_ink(const named* n, float ink[2]);

void pc_ui_traced_text(int id, unsigned page_word, unsigned palette_word, int u, int v, int w, int h, const char* text,
    const short body[4])
{
    if (id < 0 || id >= NAMES || !text || !*text || w <= 0 || h <= 0)
        return;
    named n = { 0 };
    n.page = page_word, n.palette = palette_word, n.u = u, n.v = v, n.w = w, n.h = h;
    snprintf(n.text, sizeof n.text, "%s", text);
    if (body)
        n.has_body = 1, memcpy(n.body, body, sizeof n.body);
    look_hold(); /* (the name laid out in one look, and marked with it) */
    const named* o = &names[id]; /* (this thread's own writes: read without the lock) */
    if (o->on && o->page == n.page && o->palette == n.palette && o->u == u && o->v == v && o->w == w && o->h == h
        && !strcmp(o->text, n.text) && o->has_body == n.has_body && !memcmp(o->body, n.body, sizeof n.body) && o->look == look_key()) {
        look_release();
        return;
    }
    const int m = margin_px(); /* (the page's edges hold it: 256 columns, the sheets' 255 rows) */
    const int u0 = u - m < 0 ? 0 : u - m, v0 = v - m < 0 ? 0 : v - m;
    const int u1 = u + w + m > 256 ? 256 : u + w + m, v1 = v + h + m > 255 ? 255 : v + h + m;
    n.du = u0, n.dv = v0, n.dw = u1 - u0, n.dh = v1 - v0;
    n.has_ink = letters_ink(&n, n.ink);
    n.look = look_key();
    n.on = 1;
    look_release();
    pthread_mutex_lock(&names_lock);
    names[id] = n;
    pthread_mutex_unlock(&names_lock);
}

void pc_ui_traced_plain_palette(unsigned palette_word)
{
    for (int i = 0; i < plain_count; i++)
        if (plain[i] == (palette_word & 0xffff))
            return;
    if (plain_count < 4)
        __atomic_store_n(&plain[plain_count], palette_word & 0xffff, __ATOMIC_RELAXED),
            __atomic_store_n(&plain_count, plain_count + 1, __ATOMIC_RELEASE);
}

static void places_clear(void);
void pc_ui_traced_active(int on)
{
    __atomic_store_n(&active, on != 0, __ATOMIC_RELEASE);
    if (!on)
        places_clear();
}

static int is_plain(unsigned palette_word)
{
    const int count = __atomic_load_n(&plain_count, __ATOMIC_ACQUIRE);
    for (int i = 0; i < count; i++)
        if (__atomic_load_n(&plain[i], __ATOMIC_RELAXED) == (palette_word & 0xffff))
            return 1;
    return 0;
}

/* The picture being drawn (pc_ui_traced_picture: 1 + its id, 0 none), on the thread that classifies and draws regions. */
static __thread int drawing_picture;
void pc_ui_traced_picture(int picture) { drawing_picture = picture; }

/* The named picture a region is drawn for: the one the draw names (draw_items.c, as it placed the quad: pc_ui_traced_place), never
 * guessed from where the region lies (the pictures' boxes with their margins overlap: a wipe's narrow strip lies in its neighbours' too).
 * It must be on the page the region samples (the provider's page, not the words' bits), through a palette of its row (its own, the
 * next one a fade draws through, the bonus line's), and the region inside its drawn box. Its id, a copy of its name in *out (one read
 * of what the game's thread may rewrite). */
static void sheet_past_box(const pc_tex_versions* versions, const pc_tex_sampling* s, int u0, int v0, int u1, int v1);
static int find(pc_tex_view view, unsigned page_word, unsigned palette_word, int u0, int v0, int u1, int v1, named* out)
{
    if (!enabled() || !__atomic_load_n(&active, __ATOMIC_ACQUIRE) || !pc_tex_view_valid(view))
        return -1;
    static const pc_tex_versions none;
    const pc_tex_versions* versions = view.versions ? view.versions : &none;
    int box[4] = { u0, v0, u1, v1 };
    pc_tex_sampling s = pc_tex_describe(versions, page_word, palette_word, box);
    if (is_plain(palette_word)) {
        sheet_past_box(versions, &s, u0, v0, u1, v1);
        return -1;
    }
    if (s.mode == PC_TEX_DIRECT16)
        return -1; /* (palette pictures only) */
    const int id = drawing_picture - 1;
    if (id < 0 || id >= NAMES)
        return -1;
    pthread_mutex_lock(&names_lock);
    named n = names[id];
    pthread_mutex_unlock(&names_lock);
    if (!n.on || u0 < n.du || v0 < n.dv || u1 > n.du + n.dw || v1 > n.dv + n.dh /* (a quad's far edge may be its last texel's) */
        || (n.palette & 0xffff) >> 6 != (palette_word & 0xffff) >> 6)
        return -1;
    int nbox[4] = { n.u, n.v, n.u + n.w - 1, n.v + n.h - 1 };
    if (pc_tex_describe(versions, n.page, n.palette, nbox).page.id != s.page.id)
        return -1;
    *out = n;
    return id;
}

/* ROOD_UI_TRACED_DEBUG: a draw the font doesn't set reaching past a named picture's box into its margin (the sheet's neighbouring
 * pictures: the padding is the font's alone), logged (the first 50). */
static void sheet_past_box(const pc_tex_versions* versions, const pc_tex_sampling* s, int u0, int v0, int u1, int v1)
{
    static int logged;
    if (!getenv("ROOD_UI_TRACED_DEBUG") || __atomic_load_n(&logged, __ATOMIC_RELAXED) >= 50)
        return;
    pthread_mutex_lock(&names_lock);
    for (int i = 0; i < NAMES; i++) { /* (inside a picture's own box: that picture's draw) */
        const named* n = &names[i];
        if (n->on && u0 >= n->u && v0 >= n->v && u1 <= n->u + n->w && v1 <= n->v + n->h) {
            pthread_mutex_unlock(&names_lock);
            return;
        }
    }
    for (int i = 0; i < NAMES; i++) {
        const named* n = &names[i];
        if (n->on && u0 >= n->du && v0 >= n->dv && u1 <= n->du + n->dw && v1 <= n->dv + n->dh
            && (u0 < n->u || v0 < n->v || u1 > n->u + n->w || v1 > n->v + n->h)) {
            int nbox[4] = { n->u, n->v, n->u + n->w - 1, n->v + n->h - 1 };
            if (pc_tex_describe(versions, n->page, n->palette, nbox).page.id != s->page.id)
                continue; /* (another sheet's) */
            __atomic_add_fetch(&logged, 1, __ATOMIC_RELAXED);
            fprintf(stderr, "[ui_traced] sheet past box: %d,%d..%d,%d past picture %d's %d,%d %dx%d, not set in the font\n", u0, v0,
                u1, v1, i, n->u, n->v, n->w, n->h);
            break;
        }
    }
    pthread_mutex_unlock(&names_lock);
}

static uint64_t font_key(const named* n);

/* (keyed by the look the name was laid out in: render draws a picture only in that look) */
static uint64_t picture_key(int id, const named* n) { return (uint64_t)0x7ace5 << 36 ^ (uint64_t)(id + 1) << 28 ^ font_key(n); }
int pc_ui_traced_classify(pc_tex_view view, unsigned page_word, unsigned palette_word, int u0, int v0, int u1, int v1,
    uint64_t* key)
{
    named n;
    int i = find(view, page_word, palette_word, u0, v0, u1, v1, &n);
    if (i < 0)
        return 0;
    *key = picture_key(i, &n);
    return 1;
}

static void edt_line(const float* f, float* d, int n, int* v, float* z)
{
    int k = 0;
    v[0] = 0, z[0] = -1e30f, z[1] = 1e30f;
    for (int q = 1; q < n; q++) {
        float s = ((f[q] + (float)q * q) - (f[v[k]] + (float)v[k] * v[k])) / (2.0f * (q - v[k]));
        while (s <= z[k]) {
            k--;
            s = ((f[q] + (float)q * q) - (f[v[k]] + (float)v[k] * v[k])) / (2.0f * (q - v[k]));
        }
        k++;
        v[k] = q, z[k] = s, z[k + 1] = 1e30f;
    }
    k = 0;
    for (int q = 0; q < n; q++) {
        while (z[k + 1] < q)
            k++;
        d[q] = ((float)q - v[k]) * ((float)q - v[k]) + f[v[k]];
    }
}
/* Squared distance from each cell to the nearest cell with target set (cells: w x h). */
static void edt(const unsigned char* target, int w, int h, float* out)
{
    int n = w > h ? w : h;
    float* f = malloc(sizeof *f * (size_t)n);
    float* d = malloc(sizeof *d * (size_t)n);
    int* v = malloc(sizeof *v * (size_t)n);
    float* z = malloc(sizeof *z * (size_t)(n + 1));
    for (int i = 0; i < w * h; i++)
        out[i] = target[i] ? 0.0f : 1e20f;
    for (int x = 0; x < w; x++) {
        for (int y = 0; y < h; y++)
            f[y] = out[y * w + x];
        edt_line(f, d, h, v, z);
        for (int y = 0; y < h; y++)
            out[y * w + x] = d[y];
    }
    for (int y = 0; y < h; y++) {
        memcpy(f, out + (size_t)y * w, sizeof *f * (size_t)w);
        edt_line(f, d, w, v, z);
        memcpy(out + (size_t)y * w, d, sizeof *d * (size_t)w);
    }
    free(f), free(d), free(v), free(z);
}

/* The share of a texel spanning [0, 1] that a Gaussian (sigma s) about t covers: box times Gaussian. */
static float box_gauss(float t, float s)
{
    if (s <= 0)
        return t >= 0 && t < 1 ? 1.0f : 0.0f;
    const float k = 1.0f / (s * 1.41421356f);
    return 0.5f * (erff(t * k) - erff((t - 1.0f) * k));
}

typedef struct {
    float r, g, b, n;
} sum3;
static float channel(uint16_t c, int shift) { return (float)(c >> shift & 31); }
static int cmp_float(const void* a, const void* b)
{
    float x = *(const float*)a, y = *(const float*)b;
    return x < y ? -1 : x > y;
}
static void rows_fill(sum3* rows, int h, sum3 whole)
{
    /* rows with none take the nearest rows' (linear between, the nearest at the ends; the whole average if none) */
    for (int v = 0; v < h; v++) {
        if (rows[v].n > 0)
            continue;
        int a = v - 1, b = v + 1;
        while (a >= 0 && rows[a].n <= 0)
            a--;
        while (b < h && rows[b].n <= 0)
            b++;
        sum3 x = a >= 0 ? rows[a] : (b < h ? rows[b] : whole), y = b < h ? rows[b] : x;
        float t = a >= 0 && b < h ? (float)(v - a) / (float)(b - a) : 0.0f;
        rows[v] = (sum3){ x.r + (y.r - x.r) * t, x.g + (y.g - x.g) * t, x.b + (y.b - x.b) * t, -1 };
    }
}
static void row_colour(const sum3* rows, int h, float py, float out[3])
{
    float f = py - 0.5f;
    int r0 = (int)floorf(f);
    float t = f - (float)r0;
    if (r0 < 0)
        r0 = 0, t = 0;
    if (r0 >= h - 1)
        r0 = h - 1, t = 0;
    const sum3* a = &rows[r0];
    const sum3* b = &rows[r0 + 1 < h ? r0 + 1 : r0];
    out[0] = a->r + (b->r - a->r) * t, out[1] = a->g + (b->g - a->g) * t, out[2] = a->b + (b->b - a->b) * t;
}

/* The signed distance (PS1 pixels, positive inside) at each texel of a w * F x h * F grid to the edge of a picture whose
 * texels cover `cov` (0..1) of themselves: the texel squares at their coverage blurred by a Gaussian (sigma, texels),
 * the edge where that reaches `level`; an exact Euclidean transform of the thresholded grid, the blurred field's own
 * slope for the last texel and a half. */
static void signed_field(const float* cov, int w, int h, int F, float sigma, float level, float* d_out)
{
    const int W = w * F, H = h * F, reach = (int)ceilf(3.0f * sigma) + 1;
    float* across = calloc((size_t)W * h, sizeof *across);
    for (int v = 0; v < h; v++)
        for (int X = 0; X < W; X++) {
            float px = ((float)X + 0.5f) / F, acc = 0;
            int ua = (int)floorf(px) - reach, ub = (int)floorf(px) + reach;
            for (int u = ua < 0 ? 0 : ua; u <= ub && u < w; u++)
                if (cov[v * w + u] > 0)
                    acc += cov[v * w + u] * box_gauss(px - (float)u, sigma);
            across[(size_t)v * W + X] = acc;
        }
    float* field = malloc(sizeof *field * (size_t)W * H);
    for (int Y = 0; Y < H; Y++) {
        float py = ((float)Y + 0.5f) / F, wv[64];
        int va = (int)floorf(py) - reach, vb = (int)floorf(py) + reach, n = 0;
        for (int v = va; v <= vb && n < 64; v++, n++)
            wv[n] = v >= 0 && v < h ? box_gauss(py - (float)v, sigma) : 0.0f;
        for (int X = 0; X < W; X++) {
            float acc = 0;
            n = 0;
            for (int v = va; v <= vb && n < 64; v++, n++)
                if (v >= 0 && v < h)
                    acc += wv[n] * across[(size_t)v * W + X];
            field[(size_t)Y * W + X] = acc;
        }
    }
    unsigned char* in = malloc((size_t)W * H);
    unsigned char* out = malloc((size_t)W * H);
    for (size_t i = 0; i < (size_t)W * H; i++)
        in[i] = field[i] >= level, out[i] = !in[i];
    float* to_out = malloc(sizeof *to_out * (size_t)W * H);
    float* to_in = malloc(sizeof *to_in * (size_t)W * H);
    edt(out, W, H, to_out);
    edt(in, W, H, to_in);
    for (int Y = 0; Y < H; Y++)
        for (int X = 0; X < W; X++) {
            size_t i = (size_t)Y * W + X;
            float d = in[i] ? sqrtf(to_out[i]) - 0.5f : -(sqrtf(to_in[i]) - 0.5f);
            if (X > 0 && X < W - 1 && Y > 0 && Y < H - 1) {
                float gx = (field[i + 1] - field[i - 1]) * 0.5f, gy = (field[i + W] - field[i - W]) * 0.5f;
                float g = sqrtf(gx * gx + gy * gy);
                if (g > 1e-4f) {
                    float dg = (field[i] - level) / g;
                    if (fabsf(dg) < 1.5f)
                        d = dg;
                }
            }
            d /= (float)F;
            d_out[i] = d > 31.0f ? 31.0f : d < -31.0f ? -31.0f : d;
        }
    free(across), free(field), free(in), free(out), free(to_out), free(to_in);
}

static void rgb_of(uint16_t c, float out[3]) { out[0] = channel(c, 0), out[1] = channel(c, 5), out[2] = channel(c, 10); }

/* ---- the words set in a font (a named picture with its text) ----
 * The picture's own texels still give the colours (outline, the fill's gradient by row), the outline's width and the
 * lettering's body (cap height, the columns it spans); the letters are the font's outlines (stb_truetype's contours,
 * quadratics raised to cubics), drawn through exact distances (ui_traced_curves.h), in the font's own
 * spacing. The look is data: pc/assets/ui/end_screen_font.json (ROOD_UI_FONT_CONFIG another file), tuned live
 * (pc_ui_traced_look_*: the dev tools' Graphics > 2D / UI > End screen font, RPC end_screen_font; reloaded or saved there):
 *   font (path), small_caps (a small capital's height, of a capital's), tracking (cap heights added between letters),
 *   weight (texels added to the letters' edge), drop ([x, y] texels: the outline's drop edge), gradient ([[r, g, b],
 *   ...] 0..255, top to bottom, in place of the picture's rows; empty: the picture's), body_min (coverage a row needs
 *   to be the letters' body), on (false: the PS1 pictures); the figures (text marked '#' or '^'): figure_cap (a
 *   capital's height, PS1 pixels), figure_base (the row '#' figures stand on); the lines' spacing (pc_ui_traced_present), PS1 pixels
 *   between letters: line_gap (a word and its colon), value_gap (the colon and the value), figure_gap (figures, beyond
 *   the widest's width: their tabular advance), comma_gap (either side of a comma), unit_gap (the value and its unit),
 *   sign_gap (the bonus's stat, its sign and its figures), bonus_gap (the bonus's colon and its value), one_cell (a 1's
 *   tabular cell, times the others': the 1 is narrow), comma_base (the row a comma marked '_' stands on: its foot on the
 *   figures' baseline, figure_base), comma_cap (the capitals' height a comma is set for); margin (PS1 pixels each picture
 *   set in the font is drawn round, room for the letters' flares and outlines); the drawing: smooth_radius (texels the
 *   picture's coverage is blurred by before its edge is found), edge_level (the coverage at the lettering's edge), blend
 *   (atlas texels the outline blends into the fill over), outline (its width, texels; 0: measured from the picture),
 *   outline_max (the measured width at most). (The defaults below: the file's.) */
typedef struct {
    int on;
    char font[256];
    float small_caps, tracking, weight, drop[2], body_min, line_gap;
    float figure_cap, figure_base, value_gap, figure_gap, comma_gap, unit_gap, sign_gap, bonus_gap, one_cell, comma_base, comma_cap, margin;
    float smooth_radius, edge_level, blend, outline, outline_max;
    float gradient[16][3];
    int stops;
    uint64_t key;
} font_config;
static float json_number(const char* obj, const char* key, float fallback)
{
    const char* v = member(obj, key);
    const float f = v && (*v == '-' || (*v >= '0' && *v <= '9') || *v == '.') ? strtof(v, NULL) : fallback;
    return isfinite(f) ? f : fallback; /* (strtof reads "-nan", "-inf", 1e99: never the look's) */
}
/* The numbers of a JSON array value (nested arrays flattened), up to max. */
static int json_numbers(const char* v, float* out, int max)
{
    if (!v || *v != '[')
        return 0;
    const char* end = value_end(v);
    int n = 0;
    for (const char* p = v; p && p < end && n < max; p++)
        if (*p == '-' || (*p >= '0' && *p <= '9') || *p == '.') {
            char* q;
            const float f = strtof(p, &q);
            if (q == p)
                continue;
            if (isfinite(f))
                out[n++] = f; /* (a non-finite number: left out) */
            p = q - 1;
        }
    return n;
}
/* The look's numbers: the file's keys (drop's two: its array), the panel's and RPC end_screen_font's (pc_ui_traced_look_*). */
static const struct look_field {
    const char *key, *label, *help;
    size_t at;
    float lo, hi;
} look_fields[] = {
#define F(k, label, lo, hi, help) { #k, label, help, offsetof(font_config, k), lo, hi }
    F(small_caps, "Small capitals", 0.3f, 1.2f, "a small capital's height, of a capital's"),
    F(tracking, "Tracking", -0.3f, 0.5f, "cap heights added between letters"),
    F(weight, "Weight", -1.0f, 1.0f, "texels added to the letters' edge"),
    { "drop_x", "Drop x", "the outline's drop edge, texels (the file's drop[0])", offsetof(font_config, drop), -3.0f, 3.0f },
    { "drop_y", "Drop y", "the outline's drop edge, texels (the file's drop[1])", offsetof(font_config, drop) + sizeof(float), -3.0f, 3.0f },
    F(body_min, "Body coverage", 0.5f, 8.0f, "coverage a row needs to be the letters' body"),
    F(figure_cap, "Figure capitals", 6.0f, 24.0f, "a figure's capital height, PS1 pixels"),
    F(figure_base, "Figure baseline", 6.0f, 24.0f, "the row '#' figures stand on"),
    F(line_gap, "Word gap", 0.0f, 12.0f, "a word and its colon, PS1 pixels"),
    F(value_gap, "Value gap", 0.0f, 12.0f, "the colon and the value"),
    F(figure_gap, "Figure gap", 0.0f, 8.0f, "between figures, beyond the widest's width"),
    F(comma_gap, "Comma gap", 0.0f, 8.0f, "either side of a comma"),
    F(unit_gap, "Unit gap", 0.0f, 8.0f, "the value and its unit"),
    F(sign_gap, "Sign gap", 0.0f, 8.0f, "the bonus's stat, its sign and its figures"),
    F(bonus_gap, "Bonus gap", 0.0f, 16.0f, "the bonus's colon and its value"),
    F(one_cell, "Cell of a 1", 0.3f, 1.0f, "a 1's tabular cell, times the others'"),
    F(comma_base, "Comma baseline", 0.0f, 12.0f, "the row a comma stands on"),
    F(comma_cap, "Comma capitals", 4.0f, 20.0f, "the capitals' height a comma is set for"),
    F(margin, "Margin", 0.0f, 12.0f, "PS1 pixels each picture set in the font is drawn round"),
    F(smooth_radius, "Edge blur", 0.05f, 2.0f, "the picture's coverage blurred by, texels, before its edge is found"),
    F(edge_level, "Edge level", 0.1f, 0.9f, "the coverage the lettering's edge is at"),
    F(blend, "Outline blend", 0.25f, 4.0f, "atlas texels the outline blends into the fill over"),
    F(outline, "Outline width", 0.0f, 4.0f, "texels; 0: as measured from the picture"),
    F(outline_max, "Outline limit", 0.5f, 8.0f, "the measured outline's width at most, texels"),
#undef F
};
#define LOOK_FIELDS ((int)(sizeof look_fields / sizeof look_fields[0]))
static float* look_value(font_config* c, int i) { return (float*)((char*)c + look_fields[i].at); }
/* The look: one copy (cfg_lock), each change a whole new one with its key and a version. A reader works on its own thread's copy
 * of it, taken again only when not held: render, classify, a name's registration and the presenter hold theirs for the whole call
 * (look_hold), so a picture is classified, keyed and drawn in one look however the look changes meanwhile, and nothing a reader
 * holds is ever written by another thread. */
static font_config cfg_cur;
static unsigned cfg_version;
static pthread_mutex_t cfg_lock = PTHREAD_MUTEX_INITIALIZER;
static _Thread_local font_config cfg_own;
static _Thread_local unsigned cfg_own_version;
static _Thread_local int cfg_held;
static void font_cfg_load(void);
static const font_config* font_cfg(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, font_cfg_load);
    if (!cfg_held && __atomic_load_n(&cfg_version, __ATOMIC_ACQUIRE) != cfg_own_version) {
        pthread_mutex_lock(&cfg_lock);
        cfg_own = cfg_cur, cfg_own_version = cfg_version;
        pthread_mutex_unlock(&cfg_lock);
    }
    return &cfg_own;
}
static void look_hold(void) { font_cfg(), ++cfg_held; }
static void look_release(void) { --cfg_held; }
static uint64_t cfg_hash(const font_config* c)
{
    uint64_t h = 1469598103934665603ull;
    const unsigned char* b = (const unsigned char*)c;
    for (size_t i = 0; i < offsetof(font_config, key); i++)
        h = (h ^ b[i]) * 1099511628211ull;
    return h;
}
static void cfg_publish(font_config* c) /* (cfg_lock held) */
{
    for (int i = 0; i < LOOK_FIELDS; i++) {
        float* v = look_value(c, i);
        *v = !isfinite(*v) ? look_fields[i].lo : *v < look_fields[i].lo ? look_fields[i].lo : *v > look_fields[i].hi ? look_fields[i].hi : *v;
    }
    c->key = cfg_hash(c);
    cfg_cur = *c;
    __atomic_store_n(&cfg_version, cfg_version + 1, __ATOMIC_RELEASE);
}
static const char* cfg_path(void)
{
    const char* path = getenv("ROOD_UI_FONT_CONFIG");
    return path && *path ? path : "pc/assets/ui/end_screen_font.json";
}
/* The file's look over the defaults (0: the file missing). */
static int cfg_read(font_config* out)
{
    font_config c;
    memset(&c, 0, sizeof c);
    c = (font_config){ .on = 1, .font = "pc/third_party/fonts/RoodInscription/RoodInscription-Regular.ttf",
        .small_caps = 0.8f, .body_min = 2.5f, .line_gap = 2.5f, .figure_cap = 15.0f, .figure_base = 17.0f,
        .value_gap = 4.5f, .figure_gap = 1.5f, .comma_gap = 2.0f, .unit_gap = 2.5f, .sign_gap = 2.0f,
        .bonus_gap = 8.5f, .one_cell = 0.7f, .comma_base = 3.0f, .comma_cap = 11.0f, .margin = 6.0f,
        .smooth_radius = 0.45f, .edge_level = 0.5f, .blend = 1.0f, .outline = 0.0f, .outline_max = 4.0f };
    FILE* f = fopen(cfg_path(), "rb");
    char text[8192];
    size_t n = f ? fread(text, 1, sizeof text - 1, f) : 0;
    if (f)
        fclose(f);
    text[n] = 0;
    if (n) {
        const char* v = member(text, "on");
        if (v && !strncmp(v, "false", 5))
            c.on = 0;
        string_value(member(text, "font"), c.font, sizeof c.font);
        for (int i = 0; i < LOOK_FIELDS; i++)
            if (strncmp(look_fields[i].key, "drop_", 5))
                *look_value(&c, i) = json_number(text, look_fields[i].key, *look_value(&c, i));
        float drop[2];
        if (json_numbers(member(text, "drop"), drop, 2) == 2)
            c.drop[0] = drop[0], c.drop[1] = drop[1];
        c.stops = json_numbers(member(text, "gradient"), &c.gradient[0][0], 48) / 3;
    }
    *out = c;
    return n > 0;
}
static void font_cfg_load(void)
{
    font_config c;
    if (!cfg_read(&c))
        fprintf(stderr, "[ui_traced] %s missing: the font's defaults\n", cfg_path());
    pthread_mutex_lock(&cfg_lock);
    cfg_publish(&c);
    pthread_mutex_unlock(&cfg_lock);
}

static uint64_t look_key(void) { return font_cfg()->key; }

int pc_ui_traced_look_count(void) { return LOOK_FIELDS; }
const char* pc_ui_traced_look_field(int i, float* value, float* lo, float* hi, const char** label, const char** help)
{
    if (i < 0 || i >= LOOK_FIELDS)
        return NULL;
    const font_config* c = font_cfg();
    if (value)
        *value = *(const float*)((const char*)c + look_fields[i].at);
    if (lo)
        *lo = look_fields[i].lo;
    if (hi)
        *hi = look_fields[i].hi;
    if (label)
        *label = look_fields[i].label;
    if (help)
        *help = look_fields[i].help;
    return look_fields[i].key;
}
int pc_ui_traced_look_set_many(int n, const char* const* keys, const float* values)
{
    int at[LOOK_FIELDS];
    if (n < 0 || n > LOOK_FIELDS)
        return -1;
    for (int k = 0; k < n; k++) {
        at[k] = -1;
        for (int i = 0; i < LOOK_FIELDS && at[k] < 0; i++)
            if (!strcmp(keys[k], look_fields[i].key))
                at[k] = i;
        if (at[k] < 0 || !isfinite(values[k]))
            return -1; /* (none set) */
    }
    font_cfg();
    pthread_mutex_lock(&cfg_lock);
    font_config c = cfg_cur;
    for (int k = 0; k < n; k++)
        *look_value(&c, at[k]) = values[k];
    if (n)
        cfg_publish(&c);
    pthread_mutex_unlock(&cfg_lock);
    return n;
}
int pc_ui_traced_look_set(const char* key, float value) { return pc_ui_traced_look_set_many(1, &key, &value) == 1; }
int pc_ui_traced_look_on(int on)
{
    font_cfg();
    if (on >= 0) {
        pthread_mutex_lock(&cfg_lock);
        font_config c = cfg_cur;
        c.on = !!on;
        cfg_publish(&c);
        pthread_mutex_unlock(&cfg_lock);
    }
    return font_cfg()->on;
}
static char font_loaded[256]; /* the font file read (font_load: once, at the first picture; font_read 1 once it's set) */
static int font_read;
int pc_ui_traced_look_font(char* out, int size)
{
    const font_config* c = font_cfg();
    snprintf(out, (size_t)size, "%s", c->font);
    return !__atomic_load_n(&font_read, __ATOMIC_ACQUIRE) || !strcmp(font_loaded, c->font);
}
int pc_ui_traced_look_reload(void)
{
    font_cfg();
    font_config c;
    const int read = cfg_read(&c); /* (its font too: the file's own, read at the next start if another is in use) */
    pthread_mutex_lock(&cfg_lock);
    cfg_publish(&c);
    pthread_mutex_unlock(&cfg_lock);
    return read;
}
int pc_ui_traced_look_save(char* error, int size)
{
    look_hold();
    const font_config* c = font_cfg();
    char path[1024], font[256 * 6 + 8];
    snprintf(path, sizeof path, "%s.tmp", cfg_path());
    json_escape(font, sizeof font, c->font);
    errno = 0;
    FILE* f = fopen(path, "wb");
    int ok = f != NULL, why = ok ? 0 : errno;
    ok = ok && fprintf(f, "{\n  \"on\": %s,\n  \"font\": \"%s\",\n  \"drop\": [%.4g, %.4g],\n  \"gradient\": [", c->on ? "true" : "false",
                   font, (double)c->drop[0], (double)c->drop[1]) > 0;
    for (int k = 0; ok && k < c->stops; k++)
        ok = fprintf(f, "%s[%.4g, %.4g, %.4g]", k ? ", " : "", (double)c->gradient[k][0], (double)c->gradient[k][1],
                 (double)c->gradient[k][2]) > 0;
    ok = ok && fputs("]", f) >= 0;
    for (int i = 0; ok && i < LOOK_FIELDS; i++)
        if (strncmp(look_fields[i].key, "drop_", 5))
            ok = fprintf(f, ",\n  \"%s\": %.4g", look_fields[i].key, (double)*(const float*)((const char*)c + look_fields[i].at)) > 0;
    ok = ok && fputs("\n}\n", f) >= 0;
    look_release();
    if (f && !ok && !why)
        why = errno ? errno : EIO;
    if (f && fclose(f) != 0 && ok)
        ok = 0, why = errno ? errno : EIO;
    /* (written whole, then put in the file's place in one step: a failed save leaves the file as it was) */
    if (ok && pc_replace_file(path, cfg_path()) != 0)
        ok = 0, why = errno ? errno : EIO;
    if (ok)
        return 1;
    snprintf(error, (size_t)size, "%s: %s", f ? cfg_path() : path, strerror(why));
    if (f)
        remove(path);
    return 0;
}
static stbtt_fontinfo* font_info(void);
static int font_on(void) { return font_cfg()->on && font_info(); }
static int margin_px(void) { return (int)(font_cfg()->margin + 0.5f); }
/* A figure's letter width as '#' sets it (PS1 pixels, centred in its box); -1 without the font. */
static float figure_width(int digit)
{
    stbtt_fontinfo* info = font_info();
    int x0, y0, x1, y1, hx0, h0, hx1, h1;
    if (!info || digit < 0 || digit > 9 || !stbtt_GetCodepointBox(info, '0' + digit, &x0, &y0, &x1, &y1)
        || !stbtt_GetCodepointBox(info, 'H', &hx0, &h0, &hx1, &h1) || h1 <= 0)
        return -1.0f;
    return (float)(x1 - x0) * font_cfg()->figure_cap / (float)h1;
}
static void font_drop(float* dx, float* dy) { *dx = font_cfg()->drop[0], *dy = font_cfg()->drop[1]; }
/* The config's gradient: its stops (0..255) spread evenly over the picture's rows (5-bit colours, as the rows). */
static void gradient_override(sum3* rows, int h)
{
    const font_config* c = font_cfg();
    const int n = c->stops;
    if (!n || !c->on)
        return;
    for (int v = 0; v < h; v++) {
        float t = h > 1 ? (float)v / (float)(h - 1) * (float)(n - 1) : 0;
        int a = (int)floorf(t), b = a + 1 < n ? a + 1 : a;
        float f = t - (float)a;
        rows[v].r = (c->gradient[a][0] + (c->gradient[b][0] - c->gradient[a][0]) * f) * 31.0f / 255.0f;
        rows[v].g = (c->gradient[a][1] + (c->gradient[b][1] - c->gradient[a][1]) * f) * 31.0f / 255.0f;
        rows[v].b = (c->gradient[a][2] + (c->gradient[b][2] - c->gradient[a][2]) * f) * 31.0f / 255.0f;
    }
}

static stbtt_fontinfo font;
static int font_state; /* 1 loaded, -1 missing */
static void font_load(void)
{
    const char* path = font_cfg()->font;
    snprintf(font_loaded, sizeof font_loaded, "%s", path);
    __atomic_store_n(&font_read, 1, __ATOMIC_RELEASE);
    FILE* f = fopen(path, "rb");
    unsigned char* data = NULL;
    long size = 0;
    if (f && !fseek(f, 0, SEEK_END) && (size = ftell(f)) > 0 && !fseek(f, 0, SEEK_SET) && (data = malloc((size_t)size))
        && fread(data, 1, (size_t)size, f) == (size_t)size && stbtt_InitFont(&font, data, stbtt_GetFontOffsetForIndex(data, 0)))
        font_state = 1;
    else
        font_state = -1, free(data), fprintf(stderr, "[ui_traced] font %s missing\n", path);
    if (f)
        fclose(f);
}
/* (the game's thread places the letters by the font, ui_upscale's renders by it: loaded once by whichever asks first) */
static stbtt_fontinfo* font_info(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, font_load);
    return font_state > 0 ? &font : NULL;
}

static uint64_t font_key(const named* n)
{
    uint64_t h = n->look;
    for (const char* c = n->text; *c; c++)
        h = (h ^ (unsigned char)*c) * 1099511628211ull;
    for (int i = 0; i < 4; i++)
        h = (h ^ (unsigned char)(n->has_body ? n->body[i] : 0xff)) * 1099511628211ull;
    return h << 4;
}

static void push_line(tc_shape* s, tc_pt a, tc_pt b)
{
    tc_pt t = tc_mul(tc_sub(b, a), 1.0f / 3.0f);
    tc_push_cubic(s, a, tc_add(a, t), tc_sub(b, t), b);
}

/* A picture's words as the font sets them, in font units (y up): the glyphs, their pens and the run's box. The text's leading marks:
 * '<' set against the lettering's left, '>' its right (else centred on it); '#' a figure, '^' a sign set with the figures: capitals
 * figure_cap tall whatever the picture's size, centred on the box ('#' standing on row figure_base, '^' centred on the box's rows
 * too, '_' a comma standing on row comma_base, comma_cap tall), so every figure is the same size and in the same place in its box
 * (pc_ui_traced_present lays them out by that). */
typedef struct {
    int glyph[32], count, has_cap, letters, figure, align;
    float gscale[32], pen[32], bx0, bx1, by0, by1, cap_units;
} glyph_run;
static int run_of(const char* text, glyph_run* r)
{
    const font_config* cfg = font_cfg();
    stbtt_fontinfo* info = font_info();
    if (!info)
        return 0;
    memset(r, 0, sizeof *r);
    for (; *text == '<' || *text == '>' || *text == '#' || *text == '^' || *text == '_'; text++)
        if (*text == '#' || *text == '^' || *text == '_')
            r->figure = *text == '#' ? 1 : *text == '^' ? 2 : 3;
        else
            r->align = *text == '<' ? -1 : 1;
    int ax0, ay0, ax1, ay1;
    r->cap_units = stbtt_GetCodepointBox(info, 'H', &ax0, &ay0, &ax1, &ay1) ? (float)ay1 : 1434.0f;
    r->bx0 = r->by0 = 1e9f, r->bx1 = r->by1 = -1e9f;
    float x = 0;
    for (const char* c = text; *c && r->count < 32; c++) {
        int lower = *c >= 'a' && *c <= 'z';
        r->has_cap |= (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9');
        r->letters |= lower || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9');
        int g = stbtt_FindGlyphIndex(info, lower ? *c - 32 : *c);
        float k = lower ? cfg->small_caps : 1.0f;
        if (r->count)
            x += (float)stbtt_GetGlyphKernAdvance(info, r->glyph[r->count - 1], g) * k + cfg->tracking * r->cap_units;
        int adv, lsb, a0, b0, a1, b1;
        stbtt_GetGlyphHMetrics(info, g, &adv, &lsb);
        r->glyph[r->count] = g, r->gscale[r->count] = k, r->pen[r->count] = x;
        if (stbtt_GetGlyphBox(info, g, &a0, &b0, &a1, &b1) && a1 > a0) {
            r->bx0 = fminf(r->bx0, x + (float)a0 * k), r->bx1 = fmaxf(r->bx1, x + (float)a1 * k);
            r->by0 = fminf(r->by0, (float)b0 * k), r->by1 = fmaxf(r->by1, (float)b1 * k);
        }
        x += (float)adv * k;
        r->count++;
    }
    return r->bx1 > r->bx0 && r->by1 > r->by0;
}

/* Where the run stands in a w x h box whose lettering spans rows top..bottom and columns left..right: the capitals (or the small
 * capitals, a word of them alone) as tall as those rows, standing on the last; punctuation alone fills them; the word centred on the
 * columns (or set against one, by its mark). Figures, signs and commas by the font's JSON alone. */
typedef struct {
    float scale, base_y, ox;
} run_place;
static run_place place_run(const glyph_run* r, int w, int h, int top, int bottom, int left, int right)
{
    const font_config* cfg = font_cfg();
    run_place p;
    int align = r->align;
    const float ref = r->letters ? (r->has_cap ? r->cap_units : r->cap_units * cfg->small_caps) : (r->by1 - r->by0);
    p.scale = (float)(bottom - top + 1) / ref;
    p.base_y = r->letters ? (float)(bottom + 1) : (float)top + r->by1 * p.scale;
    if (r->figure) {
        p.scale = (r->figure == 3 ? cfg->comma_cap : cfg->figure_cap) / r->cap_units;
        p.base_y = r->figure == 1 ? cfg->figure_base
            : r->figure == 3      ? cfg->comma_base
                                  : 0.5f * (float)h + 0.5f * (r->by0 + r->by1) * p.scale;
        left = 0, right = w - 1, align = 0;
    }
    p.ox = align < 0 ? (float)left
        : align > 0  ? (float)(right + 1) - (r->bx1 - r->bx0) * p.scale
                     : 0.5f * (float)(left + right + 1) - 0.5f * (r->bx1 - r->bx0) * p.scale;
    return p;
}

/* The letters' columns of a picture whose place the font and its name fix (a figure, a sign, a comma, or words named with their
 * body): what the lines are laid out by, the same on every frame and before the picture is ever drawn. */
static int letters_ink(const named* n, float ink[2])
{
    glyph_run r;
    if (!run_of(n->text, &r) || (!r.figure && !n->has_body))
        return 0;
    const run_place p = place_run(&r, n->w, n->h, n->body[0], n->body[1], n->body[2], n->body[3]);
    ink[0] = p.ox, ink[1] = p.ox + (r.bx1 - r.bx0) * p.scale;
    return 1;
}

/* The named picture's words in the font, fitted to its body (named, else the lettering's coverage), over the box it's drawn in: the
 * signed distances into d_letter (dw x dh texels at F a texel), the outlines into *shape (the debug log counts them). */
static void font_letters(const named* n, const float* cov, int F, float band, float* d_letter, tc_shape* shape)
{
    const font_config* cfg = font_cfg();
    stbtt_fontinfo* info = font_info();
    const int w = n->w, h = n->h, mx = n->u - n->du, my = n->v - n->dv;
    glyph_run r;
    memset(shape, 0, sizeof *shape);
    if (!info || !run_of(n->text, &r))
        return;
    int top = n->body[0], bottom = n->body[1], left = n->body[2], right = n->body[3];
    if (!n->has_body && !r.figure) {
        /* the body: the rows whose coverage is a letter's (punctuation: all its ink); its columns */
        float row_max = 0, rows[64] = { 0 };
        for (int v = 0; v < h && v < 64; v++) {
            for (int u = 0; u < w; u++)
                rows[v] += cov[v * w + u];
            row_max = fmaxf(row_max, rows[v]);
        }
        const float body_min = r.letters ? fminf(cfg->body_min, 0.25f * row_max) : 0.25f;
        top = bottom = -1, left = w, right = -1;
        for (int v = 0; v < h && v < 64; v++)
            if (rows[v] >= body_min && rows[v] > 0) {
                if (top < 0)
                    top = v;
                bottom = v;
            }
        if (top < 0)
            top = 0, bottom = h - 1;
        for (int v = top; v <= bottom; v++)
            for (int u = 0; u < w; u++)
                if (cov[v * w + u] >= 0.5f)
                    left = u < left ? u : left, right = u > right ? u : right;
        if (right < left)
            left = 0, right = w - 1;
    }
    const run_place p = place_run(&r, w, h, top, bottom, left, right);
    for (int i = 0; i < r.count; i++) {
        stbtt_vertex* v;
        int nv = stbtt_GetGlyphShape(info, r.glyph[i], &v);
        const float k = r.gscale[i] * p.scale, gx = p.ox + (r.pen[i] - r.bx0) * p.scale;
#define FP(px, py) ((tc_pt){ (float)mx + gx + (float)(px) * k, (float)my + p.base_y - (float)(py) * k })
        tc_pt start = { 0, 0 }, at = { 0, 0 };
        int open = 0;
        for (int j = 0; j < nv; j++) {
            tc_pt q = FP(v[j].x, v[j].y);
            if (v[j].type == STBTT_vmove) {
                if (open && (at.x != start.x || at.y != start.y))
                    push_line(shape, at, start);
                if (open) {
                    TC_GROW(shape->ends, shape->loops, shape->loop_cap);
                    shape->ends[shape->loops++] = shape->n;
                }
                start = at = q, open = 1;
            } else if (v[j].type == STBTT_vline) {
                push_line(shape, at, q), at = q;
            } else if (v[j].type == STBTT_vcurve) {
                tc_pt c = FP(v[j].cx, v[j].cy);
                tc_push_cubic(shape, at, tc_add(at, tc_mul(tc_sub(c, at), 2.0f / 3.0f)),
                    tc_add(q, tc_mul(tc_sub(c, q), 2.0f / 3.0f)), q);
                at = q;
            } else {
                tc_push_cubic(shape, at, FP(v[j].cx, v[j].cy), FP(v[j].cx1, v[j].cy1), q), at = q;
            }
        }
        if (open) {
            if (at.x != start.x || at.y != start.y)
                push_line(shape, at, start);
            TC_GROW(shape->ends, shape->loops, shape->loop_cap);
            shape->ends[shape->loops++] = shape->n;
        }
#undef FP
        stbtt_FreeShape(info, v);
    }
    const int W = n->dw * F, H = n->dh * F;
    tc_distance(shape, W, H, F, band, d_letter);
    if (cfg->weight != 0)
        for (int i = 0; i < W * H; i++)
            d_letter[i] += cfg->weight;
}


static int render_box(pc_tex_view view, unsigned page_word, unsigned palette_word, int id, const named* nm, int factor,
    uint32_t* out);
static int original_box(pc_tex_view view, unsigned page_word, unsigned palette_word, const named* nm, int factor, uint32_t* out);
static int render_held(pc_tex_view view, unsigned page_word, unsigned palette_word, int u0, int v0, int u1, int v1, int factor,
    uint64_t key, int id, const named* found, uint32_t* out);

int pc_ui_traced_render(pc_tex_view view, unsigned page_word, unsigned palette_word, int u0, int v0, int u1, int v1,
    int factor, uint64_t key, uint32_t* out)
{
    named n; /* (the name as found: the region was matched to this box, the texels are written for it) */
    int id = find(view, page_word, palette_word, u0, v0, u1, v1, &n);
    if (id < 0 || factor < 1)
        return 0;
    look_hold();
    const int r = render_held(view, page_word, palette_word, u0, v0, u1, v1, factor, key, id, &n, out);
    look_release();
    return r;
}
/* (the look held: the one the key names, or the picture not drawn - the look changed since the name was laid out, and the next
 * frame's key is the new look's) */
static int render_held(pc_tex_view view, unsigned page_word, unsigned palette_word, int u0, int v0, int u1, int v1, int factor,
    uint64_t key, int id, const named* found, uint32_t* out)
{
    const named n = *found;
    if (n.look != font_cfg()->key || picture_key(id, &n) != key)
        return 0;
    const int nu1 = n.du + n.dw - 1, nv1 = n.dv + n.dh - 1;
    /* a picture the font cannot set: the sheet's own texels of its box, nothing in its margin (no strips of its neighbours) */
    if (u0 == n.du && v0 == n.dv && u1 == nu1 && v1 == nv1)
        return render_box(view, page_word, palette_word, id, &n, factor, out)
            || original_box(view, page_word, palette_word, &n, factor, out);
    /* a piece of the box it's drawn in (a wipe's strips, the wheel's lines): the whole laid out, the piece cut from it */
    const int F = factor, W = n.dw * F, H = n.dh * F;
    uint32_t* full = malloc(sizeof *full * (size_t)W * H);
    if (!full || !(render_box(view, page_word, palette_word, id, &n, factor, full)
                     || original_box(view, page_word, palette_word, &n, factor, full))) {
        free(full);
        return 0;
    }
    const int pw = (u1 - u0 + 1) * F, ph = (v1 - v0 + 1) * F, ox = (u0 - n.du) * F, oy = (v0 - n.dv) * F;
    const uint32_t none = pc_ui_dist_direct(-31.0f, 1); /* (past the picture: nothing) */
    for (int y = 0; y < ph; y++)
        for (int x = 0; x < pw; x++)
            out[(size_t)y * pw + x] = ox + x < W && oy + y < H ? full[(size_t)(oy + y) * W + ox + x] : none;
    free(full);
    return 1;
}

/* The sheet's texels of the picture's own box over the box it's drawn in, its margin empty. */
static int original_box(pc_tex_view view, unsigned page_word, unsigned palette_word, const named* nm, int factor, uint32_t* out)
{
    static const pc_tex_versions none;
    const int w = nm->w, h = nm->h, F = factor, DW = nm->dw * F, DH = nm->dh * F, mx = nm->u - nm->du, my = nm->v - nm->dv;
    int box[4] = { nm->u, nm->v, nm->u + w - 1, nm->v + h - 1 };
    pc_tex_sampling s = pc_tex_describe(view.versions ? view.versions : &none, page_word, palette_word, box);
    uint16_t* idx = malloc(sizeof *idx * (size_t)w * h);
    uint16_t lut[256];
    size_t entries = pc_tex_palette_colours(view, &s, lut, 256);
    if (!idx || !entries || pc_tex_box_indices(view, &s, idx, (size_t)w * h) != (size_t)w * h) {
        free(idx);
        return 0;
    }
    for (int Y = 0; Y < DH; Y++)
        for (int X = 0; X < DW; X++) {
            const int u = X / F - mx, v = Y / F - my;
            const uint16_t c = u >= 0 && v >= 0 && u < w && v < h && idx[v * w + u] < entries ? lut[idx[v * w + u]] : 0;
            out[(size_t)Y * DW + X] = c ? pc_ui_dist_direct(31.0f, c) : pc_ui_dist_direct(-31.0f, 1);
        }
    free(idx);
    if (getenv("ROOD_UI_TRACED_DEBUG"))
        fprintf(stderr, "[ui_traced] word at %d,%d: drawn as the original, its margin empty\n", nm->u, nm->v);
    return 1;
}

/* The palette entries of lettering's outline and fill in a picture's texels (`idx`, w x h, through `lut`): 0 when it has none. */
static int entry_roles(const uint16_t* idx, const uint16_t* lut, size_t entries, int w, int h, int id, int* stroke_out, int* fill_out)
{
#define COLOUR(i) (idx[i] < entries ? lut[idx[i]] : 0)
#define INK(u, v) ((u) >= 0 && (v) >= 0 && (u) < w && (v) < h && COLOUR((v) * w + (u)) != 0)
    /* The picture is lettering drawn anti-aliased in one fill colour inside an outline of another: the outline's entry is the
     * commonest of those lying mostly on the ink's edge, the fill's the commonest of those lying inside; every other entry
     * is a blend of the two (the anti-aliasing), whose share of the fill is the lettering's coverage of the texel. */
    int count[256] = { 0 }, edge[256] = { 0 };
    for (int v = 0; v < h; v++)
        for (int u = 0; u < w; u++) {
            if (!INK(u, v))
                continue;
            int k = idx[v * w + u] & 255, on_edge = 0;
            for (int dv = -1; dv <= 1; dv++)
                for (int du = -1; du <= 1; du++)
                    on_edge |= !INK(u + du, v + dv);
            count[k]++, edge[k] += on_edge;
        }
    int stroke_k = -1, fill_k = -1;
    for (int k = 0; k < 256; k++) {
        if (!count[k])
            continue;
        if (edge[k] * 2 >= count[k] && (stroke_k < 0 || count[k] > count[stroke_k]))
            stroke_k = k;
        if (edge[k] * 10 <= count[k] && (fill_k < 0 || count[k] > count[fill_k]))
            fill_k = k;
    }
    /* Small, thin lettering (PTS., the colon) has no entry that lies mostly inside: the least edge-bound entry other than
     * the outline's is its fill (and the most edge-bound the outline, if none lies mostly on the edge). */
    if (stroke_k < 0 || fill_k < 0) {
        if (stroke_k < 0)
            for (int k = 0; k < 256; k++)
                if (count[k] && k != fill_k && (stroke_k < 0 || edge[k] * count[stroke_k] > edge[stroke_k] * count[k]))
                    stroke_k = k;
        if (fill_k < 0)
            for (int k = 0; k < 256; k++)
                if (count[k] && k != stroke_k
                    && (fill_k < 0 || edge[k] * count[fill_k] < edge[fill_k] * count[k]
                        || (edge[k] * count[fill_k] == edge[fill_k] * count[k] && count[k] > count[fill_k])))
                    fill_k = k;
        if (id >= 0 && getenv("ROOD_UI_TRACED_DEBUG"))
            fprintf(stderr, "[traced] %d: no clear fill/outline entry; took fill %d outline %d\n", id, fill_k, stroke_k);
    }
    if (stroke_k < 0 || fill_k < 0) {
        if (id >= 0 && getenv("ROOD_UI_TRACED_DEBUG"))
            fprintf(stderr, "[traced] %d: no fill or outline: drawn as the original\n", id);
        return 0;
    }
    *stroke_out = stroke_k, *fill_out = fill_k;
    return 1;
#undef COLOUR
#undef INK
}
static int mark_of(const named* n);
/* The outline's and the fill's entries the words (the pictures with no leading mark) on `nm`'s page have through `palette_word`, the
 * most of them: the sheet draws some pictures' outlines in another entry (its figures, a stat), which a palette may give another
 * colour, and a small picture's commonest inner entry can be one of its anti-aliasing (a comma, %, +, 2). -1 none. */
static void palette_roles(pc_tex_view view, unsigned page_word, unsigned palette_word, const named* nm, int* stroke, int* fill)
{
    *stroke = *fill = -1;
    named* words = malloc(sizeof *words * NAMES);
    int n = 0;
    if (!words)
        return;
    pthread_mutex_lock(&names_lock);
    for (int i = 0; i < NAMES; i++)
        if (names[i].on && !mark_of(&names[i]) && names[i].page == nm->page)
            words[n++] = names[i];
    pthread_mutex_unlock(&names_lock);
    int strokes[256] = { 0 }, fills[256] = { 0 };
    static const pc_tex_versions none;
    for (int i = 0; i < n; i++) {
        const named* l = &words[i];
        int box[4] = { l->u, l->v, l->u + l->w - 1, l->v + l->h - 1 };
        pc_tex_sampling s = pc_tex_describe(view.versions ? view.versions : &none, page_word, palette_word, box);
        uint16_t* idx = malloc(sizeof *idx * (size_t)l->w * l->h);
        uint16_t lut[256];
        const size_t entries = pc_tex_palette_colours(view, &s, lut, 256);
        int stroke_k, fill_k;
        if (idx && entries && pc_tex_box_indices(view, &s, idx, (size_t)l->w * l->h) == (size_t)l->w * l->h
            && entry_roles(idx, lut, entries, l->w, l->h, -1, &stroke_k, &fill_k)) {
            if (++strokes[stroke_k] > (*stroke < 0 ? 0 : strokes[*stroke]))
                *stroke = stroke_k;
            if (++fills[fill_k] > (*fill < 0 ? 0 : fills[*fill]))
                *fill = fill_k;
        }
        free(idx);
    }
    free(words);
}
/* The picture laid out, read from its own box, drawn over the box it is drawn in (its margin: room for the letters'
 * flares and outlines past the original's box). */
static int render_box(pc_tex_view view, unsigned page_word, unsigned palette_word, int id, const named* nm, int factor,
    uint32_t* out)
{
    const font_config* cfg = font_cfg(); /* (held by pc_ui_traced_render: one look for the whole picture) */
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    static const pc_tex_versions none;
    const int u0 = nm->u, v0 = nm->v, u1 = nm->u + nm->w - 1, v1 = nm->v + nm->h - 1;
    const int w = u1 - u0 + 1, h = v1 - v0 + 1, F = factor, W = w * F, H = h * F;
    const int mx = nm->u - nm->du, my = nm->v - nm->dv, DW = nm->dw * F, DH = nm->dh * F; /* (the margin) */
    int box[4] = { u0, v0, u1, v1 };
    pc_tex_sampling s = pc_tex_describe(view.versions ? view.versions : &none, page_word, palette_word, box);
    if (s.mode == PC_TEX_DIRECT16)
        return 0; /* (palette pictures only) */
    uint16_t* idx = malloc(sizeof *idx * (size_t)w * h);
    uint16_t lut[256];
    size_t entries = pc_tex_palette_colours(view, &s, lut, 256);
    if (!idx || pc_tex_box_indices(view, &s, idx, (size_t)w * h) != (size_t)w * h || !entries) {
        free(idx);
        return 0;
    }
#define COLOUR(i) (idx[i] < entries ? lut[idx[i]] : 0)
#define INK(u, v) ((u) >= 0 && (v) >= 0 && (u) < w && (v) < h && COLOUR((v) * w + (u)) != 0)
    int stroke_k, fill_k;
    if (!entry_roles(idx, lut, entries, w, h, id, &stroke_k, &fill_k)) {
        free(idx);
        return 0;
    }
    /* its outline in the entry the words have theirs in, through this palette: one outline colour on a line (the bonus palette gives
     * the entry the sheet's figures and a stat have their outlines in an opaque olive, the words' a dark translucent one) */
    int words_stroke, words_fill;
    palette_roles(view, page_word, palette_word, nm, &words_stroke, &words_fill);
    const int colour_k = words_stroke >= 0 && (size_t)words_stroke < entries && words_stroke != fill_k ? words_stroke : stroke_k;
    /* ... and its fill in the entry the words have theirs in, when its own commonest is another (its coverage is still its own's) */
    const int paint_k = words_fill >= 0 && (size_t)words_fill < entries && words_fill != colour_k ? words_fill : fill_k;
    float S[3], Fc[3];
    rgb_of(lut[stroke_k], S), rgb_of(lut[fill_k], Fc);
    const float span = (Fc[0] - S[0]) * (Fc[0] - S[0]) + (Fc[1] - S[1]) * (Fc[1] - S[1]) + (Fc[2] - S[2]) * (Fc[2] - S[2]);
    float* cov = malloc(sizeof *cov * (size_t)w * h);
    float* alpha = malloc(sizeof *alpha * (size_t)w * h);
    sum3* fill_rows = calloc((size_t)h, sizeof *fill_rows);
    for (int v = 0; v < h; v++)
        for (int u = 0; u < w; u++) {
            int i = v * w + u;
            alpha[i] = INK(u, v) ? 1.0f : 0.0f;
            cov[i] = 0;
            if (!alpha[i] || span <= 0)
                continue;
            float c[3];
            rgb_of(COLOUR(i), c);
            float t = ((c[0] - S[0]) * (Fc[0] - S[0]) + (c[1] - S[1]) * (Fc[1] - S[1]) + (c[2] - S[2]) * (Fc[2] - S[2])) / span;
            cov[i] = t < 0 ? 0 : t > 1 ? 1 : t;
            if (cov[i] > 0.85f) /* (the fill's colour by row, from the texels it covers) */
                fill_rows[v].r += c[0], fill_rows[v].g += c[1], fill_rows[v].b += c[2], fill_rows[v].n += 1;
        }
    for (int v = 0; v < h; v++)
        if (fill_rows[v].n > 0)
            fill_rows[v].r /= fill_rows[v].n, fill_rows[v].g /= fill_rows[v].n, fill_rows[v].b /= fill_rows[v].n;
    if (paint_k != fill_k) {
        rgb_of(lut[paint_k], Fc);
        memset(fill_rows, 0, sizeof *fill_rows * (size_t)h); /* (one colour: its rows held the blends) */
    }
    rows_fill(fill_rows, h, (sum3){ Fc[0], Fc[1], Fc[2], 1 });
    /* the lettering's edge and the ink's (the outline's outer edge), at the atlas's resolution */
    const float sigma = cfg->smooth_radius, level = cfg->edge_level;
    float* d_letter = malloc(sizeof *d_letter * (size_t)W * H);
    float* d_ink = malloc(sizeof *d_ink * (size_t)W * H);
    signed_field(cov, w, h, F, sigma, level, d_letter);
    signed_field(alpha, w, h, F, sigma, 0.5f, d_ink);
    /* the outline's width: how far the ink's edge lies outside the lettering's, the median along the lettering's edge */
    float* depths = malloc(sizeof *depths * (size_t)W * H);
    int nd = 0;
    for (size_t i = 0; i < (size_t)W * H; i++)
        if (fabsf(d_letter[i]) < 0.5f / F && d_ink[i] > 0)
            depths[nd++] = d_ink[i];
    float stroke_w = 1.0f;
    if (nd) {
        qsort(depths, (size_t)nd, sizeof *depths, cmp_float);
        stroke_w = depths[nd / 2];
    }
    stroke_w = stroke_w < 0 ? 0 : stroke_w > cfg->outline_max ? cfg->outline_max : stroke_w;
    if (cfg->outline > 0)
        stroke_w = cfg->outline;
    /* the font's letters: their distances exact, out to past the outline, over the box it's drawn in */
    tc_shape shape = { 0 };
    float* d_drawn = malloc(sizeof *d_drawn * (size_t)DW * DH);
    font_letters(nm, cov, F, stroke_w + 2.0f, d_drawn, &shape);
    float drop_x = 0, drop_y = 0;
    font_drop(&drop_x, &drop_y);
    gradient_override(fill_rows, h);
    rgb_of(lut[colour_k], S); /* (the picture's own outline entry measured it; drawn in the words') */
    const int fill_stp = !!(lut[paint_k] & 0x8000), stroke_stp = !!(lut[colour_k] & 0x8000);
    static const unsigned char bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    for (int Y = 0; Y < DH; Y++)
        for (int X = 0; X < DW; X++) {
            size_t i = (size_t)Y * DW + X;
            const float dl = d_drawn[i];
            float dout = dl; /* (the outline round the lettering and its drop: the lettering moved by drop_x, drop_y) */
            if (drop_x != 0 || drop_y != 0) {
                int sx = X - (int)lroundf(drop_x * F), sy = Y - (int)lroundf(drop_y * F);
                if (sx >= 0 && sy >= 0 && sx < DW && sy < DH)
                    dout = fmaxf(dout, d_drawn[(size_t)sy * DW + sx]);
            }
            const float d = fminf(dout + stroke_w, 31.0f);
            float fc[3];
            row_colour(fill_rows, h, ((float)Y + 0.5f) / F - (float)my, fc);
            float a = dl * (float)F / cfg->blend + 0.5f; /* (the outline into the fill over `blend` atlas texels) */
            a = a < 0 ? 0 : a > 1 ? 1 : a;
            float threshold = ((float)bayer[Y & 3][X & 3] + 0.5f) / 16.0f;
            unsigned c = 0;
            for (int k = 0; k < 3; k++) {
                int q = (int)floorf(S[k] + (fc[k] - S[k]) * a + threshold);
                q = q < 0 ? 0 : q > 31 ? 31 : q;
                c |= (unsigned)q << (5 * k);
            }
            int stp = a >= 0.5f ? fill_stp : stroke_stp;
            if (!c && !stp)
                c = 1; /* (black without the bit is the colour key) */
            out[i] = pc_ui_dist_direct(d, (uint16_t)(c | (unsigned)stp << 15));
        }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double ms = (double)(t1.tv_sec - t0.tv_sec) * 1e3 + (double)(t1.tv_nsec - t0.tv_nsec) / 1e6;
    if (getenv("ROOD_UI_TRACED_DEBUG"))
        fprintf(stderr, "[ui_traced] word %d: %dx%d texels at %dx (%dx%d), palette %04x, outline entry %d %04x drawn %04x, fill entry"
            " %d %04x drawn %04x, outline %.2f px, %d curves (%d lines, %d loops), %.2f ms\n", id, w, h, F, DW, DH, palette_word & 0xffff,
            stroke_k, lut[stroke_k], lut[colour_k], fill_k, lut[fill_k], lut[paint_k], stroke_w, shape.n, shape.lines, shape.loops, ms);
    tc_shape_free(&shape);
    free(idx), free(cov), free(alpha), free(fill_rows), free(d_letter), free(d_drawn), free(d_ink), free(depths);
#undef COLOUR
#undef INK
    return 1;
}

/* ---- the rank screen's lines laid out by their letters (pc_ui_traced_present) ---- */

/* The picture of a call, as named and set in the font through `palette` (else NULL). */
static const named* set_name(int tex, unsigned palette)
{
    if (tex < 0 || tex >= NAMES || !names[tex].on || (palette && is_plain(palette)))
        return NULL;
    return &names[tex];
}
static int mark_of(const named* n) /* '#' a figure, '_' a comma, '^' a sign, else 0 */
{
    for (const char* c = n->text; *c == '<' || *c == '>' || *c == '#' || *c == '^' || *c == '_'; c++)
        if (*c != '<' && *c != '>')
            return *c;
    return 0;
}
static int call_mark(const pc_classic_menuf_call* c)
{
    return c->tex < NAMES && names[c->tex].on ? mark_of(&names[c->tex]) : 0;
}
static int draws_picture(const pc_classic_menuf_call* c)
{
    return c->op >= PC_CLASSIC_MENUF_FADE && c->op <= PC_CLASSIC_MENUF_WHEEL && c->tex < NAMES;
}
/* the call's letters' columns in its box (its box's, a picture whose letters the font doesn't place by its name) */
static void call_ink(const pc_classic_menuf_call* c, float* l, float* r)
{
    const named* n = c->tex < NAMES && names[c->tex].on ? &names[c->tex] : NULL;
    if (n && n->has_ink)
        *l = n->ink[0], *r = n->ink[1];
    else
        *l = 0, *r = (float)c->w;
}
/* the call's x with its letters `gap` past *pen; *pen to their end */
static float put(float* pen, const pc_classic_menuf_call* c, float gap)
{
    float l, r;
    call_ink(c, &l, &r);
    const float x = *pen + gap - l;
    *pen = x + r;
    return x;
}
static short nearest(float f) { return (short)lroundf(f); }

/* Figures in tabular cells from *pen + gap, as wide as the widest figure's letters (a 1's one_cell of that), figure_gap apart, a
 * comma's gap either side of a comma: calls `first`..`end` (figures and commas), set for the figures `digits` (a counting value's
 * columns are its final value's: they hold still); xs their x; *pen to the last letter. */
static int lay_figures(pc_classic_menuf* r, int first, int end, const char* digits, float gap, float* pen, float* xs)
{
    const font_config* cfg = font_cfg();
    float adv = 0, w[10];
    for (int d = 0; d < 10; ++d) {
        if ((w[d] = figure_width(d)) < 0)
            return 0;
        adv = w[d] > adv ? w[d] : adv;
    }
    float cell = *pen + gap;
    int k = 0;
    for (int i = first; i < end; ++i) {
        const pc_classic_menuf_call* c = &r->call[i];
        if (call_mark(c) == '_') {
            xs[i - first] = put(pen, c, cfg->comma_gap);
            cell = *pen + cfg->comma_gap;
            continue;
        }
        const int d = digits && digits[k] >= '0' && digits[k] <= '9' ? digits[k] - '0' : names[c->tex].text[1] - '0';
        ++k;
        const float a = d == 1 ? adv * cfg->one_cell : adv, centre = cell + 0.5f * a;
        xs[i - first] = centre - 0.5f * (float)c->w; /* ('#' figures are centred in their boxes) */
        *pen = centre + 0.5f * w[d];
        cell += a + cfg->figure_gap;
    }
    return 1;
}

/* A score or map line from its LINE call `at`: the word, the colon, the figures (commas among them), the unit. The next call's index. */
static int lay_value_line(pc_classic_menuf* r, int at)
{
    const font_config* cfg = font_cfg();
    const pc_classic_menuf_call* line = &r->call[at];
    int word = at + 1, colon = at + 2, first = at + 3, end = first;
    while (end < r->count && draws_picture(&r->call[end]) && (call_mark(&r->call[end]) == '#' || call_mark(&r->call[end]) == '_'))
        ++end;
    const int unit = end;
    if (unit >= r->count || !draws_picture(&r->call[word]) || r->call[word].tex != line->tex || !draws_picture(&r->call[colon])
        || !draws_picture(&r->call[unit]) || end - first > 16)
        return first;
    int figures = 0, figure_y = r->call[first].y;
    for (int i = first; i < end; ++i)
        if (call_mark(&r->call[i]) == '#')
            ++figures, figure_y = r->call[i].y;
    char digits[24];
    if (snprintf(digits, sizeof digits, "%0*d", figures, line->a) != figures)
        digits[0] = 0; /* (a value the line doesn't hold: its own figures) */
    float pen = 0, xs[16];
    const float x_word = put(&pen, &r->call[word], 0), x_colon = put(&pen, &r->call[colon], cfg->line_gap);
    if (!lay_figures(r, first, end, digits[0] ? digits : NULL, cfg->value_gap, &pen, xs))
        return unit + 1;
    const float x_unit = put(&pen, &r->call[unit], cfg->unit_gap), shift = (float)line->x - 0.5f * pen;
    r->call[word].x = nearest(x_word + shift), r->call[colon].x = nearest(x_colon + shift);
    r->call[unit].x = nearest(x_unit + shift);
    for (int i = first; i < end; ++i) {
        r->call[i].x = nearest(xs[i - first] + shift);
        if (call_mark(&r->call[i]) == '_') /* (its foot on the figures' baseline) */
            r->call[i].y = (short)(figure_y + (int)lroundf(cfg->figure_base - cfg->comma_base));
    }
    return unit + 1;
}

/* The bonus line from its LINE call `at`: BONUS, the colon, the draw area, the wheel's rows (each a stat, its sign, its figures)
 * from where the value starts (BONUS: AGL+1 centred, as the game centres it); a wheel at rest shows the row in its window whole and
 * not its neighbours (the font's letters reach past the 16 lines of the original's rows). The next call's index. */
static signed char wheel_rest[PC_CLASSIC_MENUF_CALLS]; /* by call: a wheel at rest's row in its window (1), beside it (-1) */
static short wheel_top[PC_CLASSIC_MENUF_CALLS]; /* by call: a wheel row's window's top line (its lit lines: 16 from it) */
static int rest_window[2] = { -1, -1 }; /* the wheel's window's top and bottom lines while it is at rest (lay_bonus_line), -1 none */
static int rest_calls[2]; /* its AREA call (first, past the last) */
static int lay_bonus_line(pc_classic_menuf* r, int at)
{
    const font_config* cfg = font_cfg();
    const pc_classic_menuf_call* line = &r->call[at];
    const int word = at + 1, colon = at + 2;
    if (colon >= r->count || !draws_picture(&r->call[word]) || r->call[word].tex != line->tex || !draws_picture(&r->call[colon]))
        return at + 1;
    int i = colon + 1;
    while (i < r->count && r->call[i].op == PC_CLASSIC_MENUF_AREA) /* (the whole buffer's area: the rows drawn in it) */
        ++i;
    /* the value's start: BONUS: AGL+1 centred on the line's x (the reference stat: line->b; the sign: the first row's) */
    float pen = 0;
    const float x_word = put(&pen, &r->call[word], 0), x_colon = put(&pen, &r->call[colon], cfg->line_gap);
    const float start = pen + cfg->bonus_gap;
    float l, rr;
    pen = start;
    if (line->b >= 0 && line->b < NAMES && names[line->b].on && names[line->b].has_ink)
        pen += names[line->b].ink[1] - names[line->b].ink[0];
    if (i + 1 < r->count && call_mark(&r->call[i + 1]) == '^') {
        call_ink(&r->call[i + 1], &l, &rr);
        pen += cfg->sign_gap + (rr - l);
    }
    float adv = 0; /* (a 1 in its cell, as lay_figures sets it) */
    for (int d = 0; d < 10; ++d)
        adv = figure_width(d) > adv ? figure_width(d) : adv;
    if (adv > 0)
        pen += cfg->sign_gap + 0.5f * adv * cfg->one_cell + 0.5f * figure_width(1);
    const float shift = (float)line->x - 0.5f * pen;
    r->call[word].x = nearest(x_word + shift), r->call[colon].x = nearest(x_colon + shift);
    /* the rows */
    int rows = 0, turned = 0; /* (turned: a row of the turning wheel's, not the stopped one's) */
    while (i + 2 < r->count && draws_picture(&r->call[i]) && call_mark(&r->call[i + 1]) == '^') {
        const int stat = i, sign = i + 1;
        int end = i + 2;
        ++rows, turned |= r->call[stat].op == PC_CLASSIC_MENUF_WHEEL;
        while (end < r->count && draws_picture(&r->call[end]) && call_mark(&r->call[end]) == '#')
            ++end;
        float row = start + shift, xs[16];
        const float x_stat = put(&row, &r->call[stat], 0), x_sign = put(&row, &r->call[sign], cfg->sign_gap);
        if (end - (sign + 1) > 16 || !lay_figures(r, sign + 1, end, NULL, cfg->sign_gap, &row, xs))
            return end;
        r->call[stat].x = nearest(x_stat), r->call[sign].x = nearest(x_sign);
        for (int k = sign + 1; k < end; ++k)
            r->call[k].x = nearest(xs[k - sign - 1]);
        /* at rest (line->a: the wheel's speed): its rows' tops on the window's 16-line steps (the row in it: on line->y - 1) */
        const int top = r->call[stat].y - (line->y - 1);
        for (int k = stat; k < end; ++k) {
            wheel_top[k] = (short)line->y; /* (the game's: lines from the line's y lit, 16 of them) */
            if (line->a == 0 && r->call[stat].op == PC_CLASSIC_MENUF_WHEEL && top % 16 == 0)
                wheel_rest[k] = top == 0 ? 1 : -1;
        }
        i = end;
    }
    /* the wheel's window, after its rows (_renderStatWheel's AREA: from line->a lines above the line's y, 16 lines and line->a
     * either side): at rest (before it spins, line->a 0; stopped, its one row drawn faded in, not turned) grown by the margin as
     * it's drawn (pc_ui_traced_area), so the row's flares and outlines aren't cut at its edges */
    const int rest = line->a == 0 || (rows && !turned);
    if (rest && i < r->count && r->call[i].op == PC_CLASSIC_MENUF_AREA && r->call[i].y == line->y - line->a
        && r->call[i].b == 16 + 2 * line->a)
        rest_window[0] = r->call[i].y, rest_window[1] = r->call[i].y + r->call[i].b - 1, rest_calls[0] = i, rest_calls[1] = i + 1;
    return i;
}

/* ROOD_UI_TRACED_DEBUG: each line's places as laid out (its calls' pictures and x, y) when they differ from the last logged for
 * the same pictures: a line's layout is logged once whatever the frame (end_screen_font_smoke). The wheel's rows each as a line. */
static void log_group(int line, const char* key, const char* text)
{
    static char last[48][200];
    static int used;
    char entry[200];
    snprintf(entry, sizeof entry, "%s|%s", key, text);
    const size_t k = strlen(key);
    for (int j = 0; j < used; ++j)
        if (!strncmp(last[j], entry, k + 1)) {
            if (strcmp(last[j], entry))
                fprintf(stderr, "[ui_traced] line %d [%s]: %s\n", line, key, text), snprintf(last[j], sizeof last[j], "%s", entry);
            return;
        }
    fprintf(stderr, "[ui_traced] line %d [%s]: %s\n", line, key, text);
    if (used < 48)
        snprintf(last[used++], sizeof last[0], "%s", entry);
}
static void log_layout(const pc_classic_menuf* r, int at, int end)
{
    if (!getenv("ROOD_UI_TRACED_DEBUG"))
        return;
    char key[96] = "", text[96] = "";
    int k = 0, t = 0;
    for (int i = at + 1; i <= end; ++i) {
        const pc_classic_menuf_call* c = i < end ? &r->call[i] : NULL;
        if (c && !draws_picture(c))
            continue;
        /* a group ends at the next row's stat (or the line's end) */
        const int row = c && (c->op == PC_CLASSIC_MENUF_WHEEL || c->op == PC_CLASSIC_MENUF_FADE_CLUT) && call_mark(c) != '#'
            && call_mark(c) != '^';
        if ((!c || row) && k) {
            log_group(r->call[at].tex, key, text);
            k = t = 0, key[0] = text[0] = 0;
        }
        if (!c || k > 80 || t > 80)
            continue;
        /* (a wheel row's y is its scroll: its x and its pictures only) */
        const int wheel_row = c->op == PC_CLASSIC_MENUF_WHEEL || c->op == PC_CLASSIC_MENUF_FADE_CLUT;
        if (call_mark(c) == '#' && !wheel_row) /* (a value line's figures: its places hold whatever it counts) */
            k += snprintf(key + k, sizeof key - (size_t)k, "%s#", k ? " " : "");
        else
            k += snprintf(key + k, sizeof key - (size_t)k, "%s%d", k ? " " : "", c->tex);
        if (wheel_row)
            t += snprintf(text + t, sizeof text - (size_t)t, "%s%d", t ? " " : "", c->x);
        else
            t += snprintf(text + t, sizeof text - (size_t)t, "%s%d,%d", t ? " " : "", c->x, c->y);
    }
}

/* ---- the places drawn (pc_ui_traced_place) ---- */

typedef struct {
    short x, y, u, v, w, h; /* the call as the game made it */
    short nx, ny; /* where the font's layout has its box */
    short du, dv, dw, dh; /* the box its font-set draws are drawn in: the picture's with the margin */
    signed char font, wheel, rest; /* set in the font; a stat wheel's row; its rest (lay_bonus_line) */
    short top; /* a wheel row's window's top line */
    short call; /* the call it is (draw_items.c names it: the item's call) */
    unsigned char tex; /* its picture */
    unsigned page; /* the picture's page word (its texels: a quad of the call draws from that page) */
} place;
static place places[PC_CLASSIC_MENUF_CALLS];
static int place_count; /* (the game's thread writes them and draws: the lock for any other reader) */
static pthread_mutex_t places_lock = PTHREAD_MUTEX_INITIALIZER;
static int area_window[2] = { -1, -1 }; /* the wheel's window at rest, top and bottom lines, as pc_ui_traced_area grows it (-1 none) */
static int area_calls[2]; /* the calls that set its drawing area (first, past the last): the font's draws of them, grown */
static pc_classic_menuf work; /* the presenter's copy, laid out */
static void places_clear(void)
{
    pthread_mutex_lock(&places_lock);
    place_count = 0;
    area_window[0] = area_window[1] = -1;
    pthread_mutex_unlock(&places_lock);
}

void pc_ui_traced_present(const pc_classic_menuf* calls)
{
    int count = 0;
    place next[PC_CLASSIC_MENUF_CALLS];
    if (enabled() && __atomic_load_n(&active, __ATOMIC_ACQUIRE) && calls->screen == 0 && calls->count > 0
        && calls->count <= PC_CLASSIC_MENUF_CALLS) {
        look_hold(); /* (the frame's lines laid out in one look) */
        pc_classic_menuf* r = &work;
        memcpy(r, calls, sizeof *r);
        memset(wheel_rest, 0, sizeof wheel_rest);
        memset(wheel_top, 0, sizeof wheel_top);
        rest_window[0] = rest_window[1] = -1, rest_calls[0] = rest_calls[1] = 0;
        for (int i = 0; i < r->count;) /* the lines, by their letters */
            if (r->call[i].op != PC_CLASSIC_MENUF_LINE)
                ++i;
            else {
                const int at = i;
                if (i + 3 < r->count && r->call[i + 3].op == PC_CLASSIC_MENUF_AREA)
                    i = lay_bonus_line(r, i);
                else
                    i = lay_value_line(r, i);
                log_layout(r, at, i);
            }
        /* each picture moved, or set in the font (drawn in its box with the margin), or a wheel row at rest */
        for (int i = 0; i < r->count; ++i) {
            const pc_classic_menuf_call *c = &r->call[i], *g = &calls->call[i];
            if (!draws_picture(c))
                continue;
            /* (through the picture's own palette words, but FADE_CLUT's, b) */
            const named* n = set_name(c->tex, c->op == PC_CLASSIC_MENUF_FADE_CLUT ? (unsigned)c->b : 0);
            const int font = n && n->u == c->u && n->v == c->v && n->w == c->w && n->h == c->h;
            const int wheel = c->op == PC_CLASSIC_MENUF_WHEEL;
            if (!font && c->x == g->x && c->y == g->y && !wheel_rest[i])
                continue;
            place* p = &next[count++];
            *p = (place) { g->x, g->y, g->u, g->v, g->w, g->h, c->x, c->y, c->u, c->v, c->w, c->h, (signed char)font,
                (signed char)wheel, wheel_rest[i], wheel_top[i] };
            p->call = (short)i, p->tex = c->tex, p->page = names[c->tex].page; /* (this thread's own names: read without the lock) */
            if (font)
                p->du = (short)n->du, p->dv = (short)n->dv, p->dw = (short)n->dw, p->dh = (short)n->dh;
        }
        look_release();
    }
    pthread_mutex_lock(&places_lock);
    memcpy(places, next, sizeof next[0] * (size_t)count);
    place_count = count;
    area_window[0] = count ? rest_window[0] : -1, area_window[1] = count ? rest_window[1] : -1;
    area_calls[0] = rest_calls[0], area_calls[1] = rest_calls[1];
    pthread_mutex_unlock(&places_lock);
}

void pc_ui_traced_area(int call, int* top, int* bottom)
{
    pthread_mutex_lock(&places_lock);
    if (area_window[0] >= 0 && call - 1 >= area_calls[0] && call - 1 < area_calls[1] && *top == area_window[0]
        && *bottom == area_window[1]) { /* (the window at rest, as the game set it) */
        static int logged[2] = { -1, -1 };
        const int m = margin_px();
        if (getenv("ROOD_UI_TRACED_DEBUG") && (logged[0] != *top || logged[1] != *bottom))
            fprintf(stderr, "[ui_traced] wheel window at rest: lines %d..%d drawn as %d..%d\n", *top, *bottom, *top - m, *bottom + m);
        logged[0] = *top, logged[1] = *bottom;
        *top -= m, *bottom += m;
    }
    pthread_mutex_unlock(&places_lock);
}

void pc_ui_traced_restored(void)
{
    int had_places, had_names = 0;
    __atomic_store_n(&active, 0, __ATOMIC_RELEASE);
    pthread_mutex_lock(&places_lock);
    had_places = place_count;
    place_count = 0;
    area_window[0] = area_window[1] = -1;
    pthread_mutex_unlock(&places_lock);
    pthread_mutex_lock(&names_lock);
    for (int i = 0; i < NAMES; i++)
        had_names += names[i].on, names[i].on = 0;
    pthread_mutex_unlock(&names_lock);
    __atomic_store_n(&plain_count, 0, __ATOMIC_RELEASE);
    if (getenv("ROOD_UI_TRACED_DEBUG") && (had_places || had_names))
        fprintf(stderr, "[ui_traced] state put back: %d places and %d names let go\n", had_places, had_names);
}

/* ROOD_UI_TRACED_DEBUG_HIDE=<picture>[,<picture>...][,faded]: those pictures, or the stat wheel's faded lines, not drawn
 * (end_screen_font_smoke: what a picture's margin covers, compared; the faded lines' check shown to fail without them). */
static int hidden(int tex, int faded)
{
    static int parsed, faded_hidden;
    static unsigned char pictures[256];
    if (!__atomic_load_n(&parsed, __ATOMIC_ACQUIRE)) {
        const char* e = getenv("ROOD_UI_TRACED_DEBUG_HIDE");
        for (const char* at = e; at && *at; at += strcspn(at, ","), at += *at == ',')
            if (!strncmp(at, "faded", 5))
                faded_hidden = 1;
            else if (atoi(at) >= 0 && atoi(at) < 256)
                pictures[atoi(at)] = 1;
        __atomic_store_n(&parsed, 1, __ATOMIC_RELEASE);
    }
    return faded ? faded_hidden : pictures[tex & 255];
}

/* A quad's place (draw_items.c lower): a quad of a placed call (the item's `call`: 1 + its index, 0 none), from its picture's page and
 * inside its picture's texels, moves with it, wherever the presenter put the call's draws (a look's offset from the game's place: the
 * quad's offset from the call's place is kept); set in the font, the edges it shares with the picture's box reach the drawn box's (a
 * wheel's: only its lit lines, those in its window, and the margin's lines in the window too; its faded lines are the sheet's); at
 * rest, the row in the window is drawn whole (its lit lines grown to the picture's drawn box, its faded ones not drawn) and a row
 * beside it not at all. *picture: 1 + the picture a quad set in the font draws (the atlas's region is drawn for it), else 0. */
int pc_ui_traced_place(int call, unsigned page_word, int x, int y, int w, int h, int u, int v, int box[6], int* picture)
{
    int done = 0;
    *picture = 0;
    if (call <= 0)
        return 0;
    pthread_mutex_lock(&places_lock);
    for (int i = 0; i < place_count && !done; ++i) {
        const place* p = &places[i];
        if (p->call != call - 1)
            continue;
        if ((page_word & 0x19f) != (p->page & 0x19f) || u < p->u || v < p->v || u + w > p->u + p->w || v + h > p->v + p->h)
            break; /* (another page's, or past its picture: not the call's picture) */
        const int dx = x - (u - p->u) - p->x, dy = y - (v - p->v) - p->y; /* (the presenter's offset from the game's place) */
        int bx = p->nx + dx + (u - p->u), by = p->ny + dy + (v - p->v), bw = w, bh = h, bu = u, bv = v;
        const int window = by - dy >= p->top && by - dy + bh <= p->top + 16; /* (a wheel's lit lines) */
        if (p->rest < 0 || hidden(p->tex, 0) || (p->wheel && !window && (p->rest == 1 || hidden(0, 1)))) {
            /* (a row beside the window at rest; at rest a row's faded lines: its lit lines are drawn as the whole picture) */
            box[0] = x, box[1] = y, box[2] = box[3] = 0, box[4] = u, box[5] = v;
            done = 1;
            break;
        }
        if (p->font && (!p->wheel || window)) {
            *picture = p->tex + 1;
            /* (its columns spread over the drawn box's: a wipe's strips sweep over the margins too) */
            const int fa = p->du + (int)lroundf((float)((u - p->u) * p->dw) / (float)p->w);
            const int fb = p->du + (int)lroundf((float)((u + w - p->u) * p->dw) / (float)p->w);
            bx = p->nx + dx + fa - p->u, bu = fa, bw = fb - fa;
            const int rest = p->wheel && p->rest == 1;
            int up = v == p->v || (rest && by - dy == p->top) ? v - p->dv : 0;
            int down = v + h == p->v + p->h || (rest && by - dy + bh == p->top + 16) ? p->dv + p->dh - (v + h) : 0;
            if (p->wheel && !rest) { /* (the margin's lines in the window only) */
                const int at = by - dy; /* (the window: the game's lines) */
                up = at - up < p->top ? (at - p->top > 0 ? at - p->top : 0) : up;
                down = at + bh + down > p->top + 16 ? (p->top + 16 - at - bh > 0 ? p->top + 16 - at - bh : 0) : down;
            }
            by -= up, bv -= up, bh += up + down;
        }
        box[0] = bx, box[1] = by, box[2] = bw, box[3] = bh, box[4] = bu, box[5] = bv;
        done = bx != x || by != y || bw != w || bh != h;
        break;
    }
    pthread_mutex_unlock(&places_lock);
    return done;
}
