/* Vector talk bubbles (ui_bubbles vector; README "2D / UI").
 *
 * The game draws a talk bubble's frame each frame in BATTLE.PRG
 * vs_menu_drawTextBoxFrame from a shape table (vs_event_textBoxFrameStyles[shape]): outline vertices
 * placed in the box's rectangle (mirrored by the flip bits), a tail part
 * spliced into the outline, then
 *
 * - a drop shadow (OT slot 1): each fill polygon at +2, +2 in black, each
 *   with a black one-pixel polyline around it;
 * - the bubble (OT slot 2): the fill polygons, textured with a 64 x 64
 *   paper texture anchored to the screen (U, V = X, Y modulo 64 through a
 *   texture window) at the box's brightness, and one dark line (GP0 0x40)
 *   per outline edge on top;
 * - the text (slot 3), drawn by the font routines.
 *
 * Upscaled, its one-pixel lines are where the internal resolution shows: a
 * thin line with steps beside smooth polygon edges. With ui_bubbles vector
 * the dialogue presenter (gpu_hw.c dialogue_frame, from the box's record)
 * draws
 *
 * - the shadow: the fill polygons offset as the game offsets them, black,
 *   and an anti-aliased black outline along the offset outline;
 * - the fill: the game's own polygons, textured exactly as its packets are
 *   (page, CLUT, window, brightness; nearest), so the paper look stays;
 * - the outline: one closed anti-aliased stroke along the outline through
 *   the game's vertices (the fill's edges run along its centre, so no fill
 *   shows outside it), ui_bubble_outline native pixels thick (plus
 *   ui_outline_boost output pixels), round where the outline turns.
 *
 * This file checks the shape against the game's frame for tests and the RPC (ui_bubbles): vs_menu_drawTextBoxFrame reports
 * the box, the shape and the packets it built (pc_bubble_frame), and the shape's vertices are placed exactly as the routine
 * places them. With ui_subpixel the box's unrounded 16.16 rectangle (vs_menu_updateTextBoxes, pc_bubble_rect) places them
 * between pixels; otherwise the whole-pixel points are the packets' own. Each bubble is checked against its packets (the
 * whole-pixel placement must reproduce every line and polygon: `verified`, else `mismatched`). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui_bubbles.h"
#include "draw_items.h"
#include "ui_draw_settings.h"

extern int pc_hw_scale, pc_hw_active, pc_ui_subpixel;
extern void pc_hw_set_2d(int is_2d);
#include "hw_cmd.h"

int pc_ui_bubbles = PC_UI_BUBBLES_ORIGINAL;
float pc_ui_bubble_outline = 1.0f;
const char* const pc_ui_bubbles_names[2] = { "original", "vector" };

#define MAX_POINTS 96
#define MAX_PATH 128
#define MAX_TRIANGLES 128
#define MAX_BUBBLES PC_DIALOGUE_BOXES

typedef struct {
    uintptr_t start, end; /* the frame's packets */
    int id, shape, flip, tail, valid;
    int fresh; /* its box's unrounded rectangle was set (pc_bubble_rect) */
    unsigned flags; /* what it was built from: the box's flags word, place and size, unrounded rectangle (16.16, when fresh) and shape */
    short rect[4];
    int exact[4];
    const void* shape_data;
    int point_count, path_count;
    float points[MAX_POINTS][2]; /* screen pixels (before the drawing offset) */
    int game_points[MAX_POINTS][2];
    int path[MAX_PATH]; /* closed outline: point indices */
    unsigned line_rgb;
    unsigned frame; /* the game frame it was built in (draw_items.c pc_frame_serial) */
} bubble;

static bubble pending[MAX_BUBBLES];
static int pending_count;
static struct {
    int set;
    int x, y, w, h; /* 16.16 */
} rects[MAX_BUBBLES];
static pc_ui_bubbles_stats stats;
/* ROOD_UI_DEBUG: 1 reports bubbles drawn as the original, 5 also each
 * bubble's points, outline and polygons and the packet that did not match. */
static int debug_level(void)
{
    static int level = -1;
    if (level < 0)
        level = getenv("ROOD_UI_DEBUG") ? atoi(getenv("ROOD_UI_DEBUG")) : 0;
    return level;
}
/* The newest valid frame of each box the dialogue presenter draws in the vector look (noted as the game builds it; a box the frame before
 * did not build is dropped at the next frame's start), and what the presenter drew in the latest presented image (gpu_hw.c
 * pc_hw_vector_bubble_drawn): the RPC's bubbles are the boxes of both, with the bounds the presenter drew them at. */
static bubble last_drawn[MAX_BUBBLES];
static int last_drawn_count;
extern long pc_hw_vector_bubbles_drawn __attribute__((weak));
extern int pc_hw_vector_bubble_drawn(int box, float bounds[4], unsigned* frame) __attribute__((weak));
extern int pc_dialogue_present_on(void) __attribute__((weak));
extern unsigned pc_frame_serial(void) __attribute__((weak)); /* draw_items.c: the game frame being built */
/* Each box's game points' bounds in its last PC_UI_BUBBLE_FRAMES frames, by frame: the presenter draws a frame the game built earlier than
 * its newest, and the RPC pairs what it drew with the game's points of that frame. */
enum { PC_UI_BUBBLE_FRAMES = 4 };
static struct {
    unsigned frame[PC_UI_BUBBLE_FRAMES];
    int bounds[PC_UI_BUBBLE_FRAMES][4];
    int count, next;
} kept_frames[MAX_BUBBLES];
static void keep_frame(const bubble* B)
{
    int g[4] = { 1 << 30, 1 << 30, -(1 << 30), -(1 << 30) };
    for (int k = 0; k < B->path_count; k++) {
        const int* r = B->game_points[B->path[k]];
        g[0] = r[0] < g[0] ? r[0] : g[0], g[1] = r[1] < g[1] ? r[1] : g[1];
        g[2] = r[0] > g[2] ? r[0] : g[2], g[3] = r[1] > g[3] ? r[1] : g[3];
    }
    if (B->id < 0 || B->id >= MAX_BUBBLES)
        return;
    __typeof__(kept_frames[0])* K = &kept_frames[B->id];
    for (int i = 0; i < K->count; i++)
        if (K->frame[i] == B->frame) { /* (a claim's copy of the frame: the same frame's points again) */
            memcpy(K->bounds[i], g, sizeof g);
            return;
        }
    K->frame[K->next] = B->frame;
    memcpy(K->bounds[K->next], g, sizeof g);
    K->next = (K->next + 1) % PC_UI_BUBBLE_FRAMES;
    if (K->count < PC_UI_BUBBLE_FRAMES)
        ++K->count;
}
static int kept_bounds(int id, unsigned frame, int out[4])
{
    if (id < 0 || id >= MAX_BUBBLES)
        return 0;
    for (int i = 0; i < kept_frames[id].count; i++)
        if (kept_frames[id].frame[i] == frame) {
            memcpy(out, kept_frames[id].bounds[i], 4 * sizeof *out);
            return 1;
        }
    return 0;
}
/* The `index`th bubble the presenter drew in the latest image: its frame (and its bounds as drawn), -1 none. */
static void note_drawn(const bubble* B)
{
    if (pc_ui_bubbles != PC_UI_BUBBLES_VECTOR || !pc_dialogue_present_on || !pc_dialogue_present_on())
        return;
    for (int i = 0; i < last_drawn_count; i++)
        if (last_drawn[i].id == B->id) {
            last_drawn[i] = *B;
            return;
        }
    if (last_drawn_count < MAX_BUBBLES)
        last_drawn[last_drawn_count++] = *B;
}
static int presented(int index, float bounds[4], unsigned* frame)
{
    float b[4];
    unsigned f = 0;
    for (int i = 0; i < last_drawn_count; i++)
        if (pc_hw_vector_bubble_drawn && pc_hw_vector_bubble_drawn(last_drawn[i].id, b, &f) && index-- == 0) {
            if (bounds)
                memcpy(bounds, b, sizeof b);
            if (frame)
                *frame = f;
            return i;
        }
    return -1;
}

/* A vector bubble's outline: its thickness (native pixels: ui_bubble_outline, plus ui_outline_boost output pixels) and its anti-aliased
 * edge's width (one output pixel, at least one internal pixel); the dialogue presenter draws it (gpu_hw.c dialogue_frame). */
float pc_ui_bubble_outline_width(void)
{
    const float outline = PC_UI_DRAW_SETTING(bubble_outline, pc_ui_bubble_outline); /* (the presenter's: as published with its frame) */
    const int boost = PC_UI_DRAW_SETTING(outline_boost, pc_ui_outline_boost);
    float w = outline < 0.25f ? 0.25f : outline > 8.0f ? 8.0f : outline;
    if (boost > 0)
        w += (float)boost * pc_hw_native_per_output();
    return w;
}
float pc_ui_bubble_feather(void)
{
    float f = pc_hw_native_per_output(), internal = 1.0f / (float)(pc_hw_scale > 0 ? pc_hw_scale : 1);
    return f > internal ? f : internal;
}


void pc_bubble_rect(int id, int x, int y, int w, int h)
{
    if (id < 0 || id >= MAX_BUBBLES)
        return;
    rects[id].set = 1;
    rects[id].x = x, rects[id].y = y, rects[id].w = w, rects[id].h = h;
}

/* vs_menu_flipTextBoxShapePoint: a shape vertex (x | y << 8, 0-255 of the box) mirrored. */
static int flip_vertex(int v, int flip)
{
    if (flip & 1)
        v = (v & 0xFF) | ((0xFF - (v >> 8)) << 8);
    if (flip & 2)
        v = (~v & 0xFF) | (v & 0xFF00);
    return v;
}
static unsigned u32_at(const unsigned char* p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24; }
static int s16_at(const unsigned char* p) { return (int16_t)(p[0] | p[1] << 8); }

/* The routine's geometry: points (whole pixels as the game computes them,
 * and as placed: unrounded when sub-pixel), the outline's segments in the
 * order it draws them and its fill polygons. Returns 0 on a shape this
 * cannot follow. */
typedef struct {
    int count;
    int a[MAX_PATH], b[MAX_PATH];
} segments;
typedef struct {
    int count;
    int v[MAX_TRIANGLES][4]; /* [3] = -1: triangle */
} polygons;
static int build(bubble* B, const unsigned char* shape, int x, int y, int w, int h, const float* exact,
    segments* seg, polygons* poly)
{
    unsigned header = u32_at(shape);
    int tail = B->tail, flip = B->flip;
    int parts = (header >> 8) & 0xFF, count = shape[2], total = header & 0xFF;
    if (total > MAX_POINTS || count > total)
        return 0;
    unsigned part = u32_at(shape + tail * 4);
    const unsigned char* verts = shape + (shape[1] + 1) * 4;
#define VERT(i) (verts[(i) * 2] | verts[(i) * 2 + 1] << 8)
    float X = exact ? exact[0] : (float)x, Y = exact ? exact[1] : (float)y;
    float W = exact ? exact[2] : (float)w, H = exact ? exact[3] : (float)h;
    int i = 0;
    for (; i < count; ++i) {
        int v = flip_vertex(VERT(i), flip);
        B->game_points[i][0] = x + (((v & 0xFF) * w) >> 8);
        B->game_points[i][1] = y + (((v >> 8) * h) >> 8);
        B->points[i][0] = X + (float)(v & 0xFF) * W / 256.0f;
        B->points[i][1] = Y + (float)(v >> 8) * H / 256.0f;
    }
    if ((unsigned)(tail - 1) < (unsigned)parts) {
        int v = flip_vertex(VERT(part & 0xFF), flip);
        for (; i < total; ++i) {
            int n = flip_vertex(VERT(i), flip);
            int k = n >> 8;
            n &= 0xFF;
            if (n >= 0x80)
                n -= 0x100;
            if (k >= 0x80)
                k -= 0x100;
            B->game_points[i][0] = x + (((n + (v & 0xFF)) * w) >> 8);
            B->game_points[i][1] = y + (((k + (v >> 8)) * h) >> 8);
            B->points[i][0] = X + (float)(n + (v & 0xFF)) * W / 256.0f;
            B->points[i][1] = Y + (float)(k + (v >> 8)) * H / 256.0f;
        }
    } else
        part = 0xFFFF;
    B->point_count = i;
    if (!exact) /* whole pixels: the game's own points */
        for (int k = 0; k < i; k++)
            B->points[k][0] = (float)B->game_points[k][0], B->points[k][1] = (float)B->game_points[k][1];
    verts += total * 2;
    /* The outline, as the routine walks it. */
    int outline = (header >> 16) & 0xFF;
    seg->count = 0;
#define SEGMENT(p, q)                                                                                                \
    do {                                                                                                             \
        if (seg->count >= MAX_PATH || (p) >= B->point_count || (q) >= B->point_count)                                \
            return 0;                                                                                                \
        seg->a[seg->count] = (p), seg->b[seg->count] = (q), ++seg->count;                                            \
    } while (0)
    for (int n = 0; n < outline;) {
        if (n == (int)(part & 0xFF)) {
            int v = 0;
            for (int k = 0; k < tail; ++k)
                v += shape[k * 4 + 2];
            for (int k = 0; k < shape[tail * 4 + 2]; ++k) {
                SEGMENT(n, v + k);
                n = v + k;
            }
            v = n;
            n = (part >> 8) & 0xFF;
            SEGMENT(n, v);
        }
        int v = (n + 1) % outline;
        SEGMENT(n, v);
        n = n + 1;
    }
#undef SEGMENT
    /* The fill polygons of the main part and the tail. */
    poly->count = 0;
    for (int n = 0; n <= shape[1]; ++n)
        for (int k = 0; k < shape[n * 4 + 3]; ++k, verts += 4) {
            if (n != 0 && n != tail)
                continue;
            if (poly->count >= MAX_TRIANGLES)
                return 0;
            int* p = poly->v[poly->count++];
            for (int j = 0; j < 4; j++)
                p[j] = verts[j];
            if (p[3] == 0xFF)
                p[3] = -1;
            for (int j = 0; j < 4; j++)
                if (p[j] >= B->point_count)
                    return 0;
        }
#undef VERT
    return 1;
}

/* The routine's primitives (the order it allocates them): its outline lines (GP0 0x40), fill polygons (0x24 / 0x2C) and shadows (polygon
 * 0x20 / 0x28 and black polyline 0x48) must be the geometry's. A primitive as the check reads it: the command byte the GPU would see, how
 * many words it takes, its first colour, its corners. Draw items (the markers' runs, a box's cells) give theirs from their fields; a packet
 * of the game's own in the frame's range, from its words. */
typedef struct {
    unsigned code, len, rgb;
    int corners;
    short x[4], y[4];
} prim;
#define FLAT_PRIMS 4096
static int flatten(const bubble* B, prim* out, int max);
static int check_packets(bubble* B, const segments* seg, const polygons* poly)
{
    static prim flat[FLAT_PRIMS];
    const int flat_n = flatten(B, flat, FLAT_PRIMS);
    if (flat_n < 0)
        return 0;
    int lines = 0, fills = 0, shadows = 0, shadow_lines = 0;
    int debug = debug_level() == 5;
    const prim* p = flat;
#define MISMATCH(what)                                                                                               \
    do {                                                                                                             \
        if (debug)                                                                                                   \
            fprintf(stderr, "[ui]   primitive %d of %d: %s (%02x %06x)\n", (int)(p - flat), flat_n, what, p->code, p->rgb); \
        return 0;                                                                                                    \
    } while (0)
    for (; p < flat + flat_n; p++) {
        const unsigned len = p->len, code = p->code;
        if (len == 3 && code == 0x40 && !p->rgb) { /* (a shadow's outline: black; the bubble's own is not) */
            ++shadow_lines;
        } else if ((len == 4 || len == 5) && (code == 0x20 || code == 0x28) && !p->rgb) { /* (its polygon) */
            ++shadows;
        } else if (len == 3 && code == 0x40) {
            if (lines >= seg->count)
                MISMATCH("extra line");
            const int* a = B->game_points[seg->a[lines]];
            const int* b = B->game_points[seg->b[lines]];
            if (p->x[0] != a[0] || p->y[0] != a[1] || p->x[1] != b[0] || p->y[1] != b[1])
                MISMATCH("line");
            B->line_rgb = p->rgb;
            ++lines;
        } else if ((len == 7 || len == 9) && (code == 0x24 || code == 0x2C)) {
            if (fills >= poly->count || (code == 0x2C) != (poly->v[fills][3] >= 0))
                MISMATCH("polygon kind");
            for (int j = 0; j < (code == 0x2C ? 4 : 3); j++) {
                const int* q = B->game_points[poly->v[fills][j]];
                if (p->x[j] != q[0] || p->y[j] != q[1])
                    MISMATCH("polygon");
            }
            ++fills;
        }
    }
#undef MISMATCH
    if (debug)
        fprintf(stderr, "[ui]   primitives: %d lines (%d), %d fills (%d), %d shadows (%d lines)\n", lines, seg->count, fills,
            poly->count, shadows, shadow_lines);
    return lines == seg->count && fills == poly->count && shadows == poly->count && shadow_lines == 4 * shadows && lines > 2;
}

/* A line or polygon item as a primitive (0: another kind: a box's mode or window, a tile). */
static int item_prim(const pc_item* it, prim* out)
{
    const unsigned semi = it->flags & PC_ITEM_SEMI ? 2u : 0u, shaded = (it->flags & PC_ITEM_SHADED) != 0;
    if (it->kind == PC_ITEM_LINE) {
        out->code = (0x40u | semi) | (shaded ? 0x10u : 0u), out->len = shaded ? 4 : 3, out->corners = 2;
    } else if (it->kind == PC_ITEM_POLY || it->kind == PC_ITEM_SCREEN) {
        const unsigned quad = it->verts == 4, textured = (it->flags & PC_ITEM_TEXTURED) != 0, v = quad ? 4 : 3;
        out->code = 0x20u | (it->flags & PC_ITEM_RAW ? 1u : 0u) | semi | (textured ? 4u : 0u) | (quad ? 8u : 0u) | (shaded ? 0x10u : 0u);
        out->len = 1 + v * (1 + textured) + (shaded ? v - 1 : 0), out->corners = (int)v;
    } else
        return 0;
    out->rgb = (unsigned)it->rgb[0][0] | (unsigned)it->rgb[0][1] << 8 | (unsigned)it->rgb[0][2] << 16;
    for (int i = 0; i < 4; i++)
        out->x[i] = it->x[i], out->y[i] = it->y[i];
    return 1;
}
/* A packet of the game's own (its tag word at p) as a primitive (0: not a line or polygon). */
static int packet_prim(const uint32_t* p, prim* out)
{
    const unsigned len = p[0] >> 24, code = len ? p[1] >> 24 : 0;
    if (code < 0x20 || code > 0x5f)
        return 0;
    const int line = code >= 0x40, textured = !line && (code & 4), shaded = (code & 0x10) != 0;
    const int corners = line ? 2 : code & 8 ? 4 : 3;
    out->code = code, out->len = len, out->rgb = p[1] & 0xffffff, out->corners = corners;
    memset(out->x, 0, sizeof out->x), memset(out->y, 0, sizeof out->y);
    for (int j = 0, at = 2; j < corners && at <= (int)len; j++) {
        out->x[j] = (short)p[at], out->y[j] = (short)(p[at] >> 16);
        at += 1 + textured + (shaded && j + 1 < corners);
    }
    return 1;
}
/* The frame's primitives as one list, in the order they were allocated: each marker's items (a box's cells), the rest as the packets they
 * are. -1 when it does not fit. */
static int flatten(const bubble* B, prim* out, int max)
{
    static pc_item cells[PC_FRAME_BUBBLE_CELLS];
    const uint32_t* p = (const uint32_t*)B->start;
    const uint32_t* end = (const uint32_t*)B->end;
    int n = 0;
    while (p < end) {
        unsigned len = p[0] >> 24;
        int first, count;
        if (p + 1 + len > end)
            return -1;
        int step = len && (p[1] >> 24) == 0xE2 && p[1] == 0xE2000000 ? 2 : 1 + (int)len; /* (vs_battle_insertTpage's two words: its
            * tag says sizeof(sizeof(int)) / 4 words, 2 in the 64-bit build) */
        if (pc_frame_marker(p, &first, &count)) {
            for (int k = first; k < first + count; k++) { /* (in the order they were added: as the packets were allocated) */
                const pc_item* it = pc_frame_view_item(k);
                if (!it || it->kind == PC_ITEM_PRIM)
                    continue;
                const int many = it->kind == PC_ITEM_BUBBLE;
                const int cell_count = many ? pc_frame_bubble_cells(k, cells, PC_FRAME_BUBBLE_CELLS) : 1;
                for (int c = 0; c < cell_count; c++) {
                    if (n >= max)
                        return -1;
                    n += item_prim(many ? &cells[c] : it, &out[n]);
                }
            }
        } else {
            if (n >= max)
                return -1;
            n += packet_prim(p, &out[n]);
        }
        p += step;
    }
    return n;
}

/* The outline's segments as one closed path of point indices. */
static int chain(bubble* B, const segments* seg)
{
    if (seg->count < 3 || seg->count > MAX_PATH)
        return 0;
    int used[MAX_PATH] = { 0 };
    int at = seg->a[0];
    B->path_count = 0;
    B->path[B->path_count++] = at;
    used[0] = 1;
    at = seg->b[0];
    for (int step = 1; step < seg->count; step++) {
        B->path[B->path_count++] = at;
        int next = -1;
        for (int k = 0; k < seg->count && next < 0; k++)
            if (!used[k] && (seg->a[k] == at || seg->b[k] == at))
                next = k;
        if (next < 0)
            return 0;
        used[next] = 1;
        at = seg->a[next] == at ? seg->b[next] : seg->a[next];
    }
    return at == B->path[0];
}

/* Set while the classic layer's parity gate draws a frame into its shadow (pc/src/hud/hud_bridge.c): nothing of
 * those packets is drawn, so nothing is recorded. */
int pc_bubble_frame_muted;

void pc_bubble_frame(int id, const unsigned* flags_word, const short* rect, const void* shape, const void* start, const void* end)
{
    if (pc_bubble_frame_muted)
        return;
    unsigned flags = flags_word ? *flags_word : 0;
    if (id < 0 || id >= MAX_BUBBLES || !rect || !shape)
        return;
    int fresh = rects[id].set, slot = pending_count, exact_q[4] = { rects[id].x, rects[id].y, rects[id].w, rects[id].h };
    rects[id].set = 0;
    for (int i = 0; i < pending_count; i++)
        if (pending[i].id == id) { /* a classic claim's copy of the frame replaces the game's (its packets no-ops) */
            slot = i;
            fresh |= pending[i].fresh;
            break;
        }
    if (slot >= MAX_BUBBLES)
        return;
    if (slot < pending_count && pending[slot].fresh == fresh && pending[slot].flags == flags && pending[slot].shape_data == shape
        && !memcmp(pending[slot].rect, rect, sizeof pending[slot].rect) && (!fresh || !memcmp(pending[slot].exact, exact_q, sizeof exact_q))) {
        /* (the claim's copy, from the same box by the same routine: the same geometry and packets, built once a frame; its packets are
         * the ones drawn) */
        pending[slot].start = (uintptr_t)start, pending[slot].end = (uintptr_t)end;
        return;
    }
    ++stats.frames;
    bubble* B = &pending[slot];
    memset(B, 0, sizeof *B);
    B->fresh = fresh;
    B->flags = flags, B->shape_data = shape;
    memcpy(B->rect, rect, sizeof B->rect);
    if (fresh)
        memcpy(B->exact, exact_q, sizeof B->exact);
    B->start = (uintptr_t)start, B->end = (uintptr_t)end;
    B->id = id;
    B->frame = pc_frame_serial ? pc_frame_serial() : 0;
    B->shape = (flags >> 8) & 15, B->flip = (flags >> 6) & 3, B->tail = (flags >> 12) & 15;
    int x = rect[0], y = rect[1], w = rect[2], h = rect[3];
    float exact[4];
    int subpixel = fresh && pc_ui_subpixel;
    if (fresh) {
        exact[0] = (float)rects[id].x / 65536.0f, exact[1] = (float)rects[id].y / 65536.0f;
        exact[2] = (float)rects[id].w / 65536.0f, exact[3] = (float)rects[id].h / 65536.0f;
    }
    segments seg;
    polygons poly;
    B->valid = build(B, shape, x, y, w, h, subpixel ? exact : NULL, &seg, &poly) && check_packets(B, &seg, &poly)
        && chain(B, &seg);
    if (debug_level() == 5) {
        /* The geometry: points, outline segments, fill polygons. */
        fprintf(stderr, "[ui] bubble %d shape %d flip %d tail %d valid %d: %d points", id, B->shape, B->flip, B->tail,
            B->valid, B->point_count);
        for (int i = 0; i < B->point_count; i++)
            fprintf(stderr, " %d:(%d,%d)", i, B->game_points[i][0], B->game_points[i][1]);
        fprintf(stderr, "\n[ui]   outline");
        for (int i = 0; i < seg.count; i++)
            fprintf(stderr, " %d-%d", seg.a[i], seg.b[i]);
        fprintf(stderr, "\n[ui]   polygons");
        for (int i = 0; i < poly.count; i++)
            fprintf(stderr, " [%d %d %d %d]", poly.v[i][0], poly.v[i][1], poly.v[i][2], poly.v[i][3]);
        fprintf(stderr, "\n");
    }
    if (B->valid) {
        ++stats.verified;
        note_drawn(B);
        keep_frame(B);
    } else {
        ++stats.mismatched;
        static int reported;
        if (debug_level() && reported++ < 8)
            fprintf(stderr, "[ui] bubble %d (shape %d, flip %d, tail %d) does not match its packets: original\n", id,
                B->shape, B->flip, B->tail);
    }
    if (slot == pending_count)
        ++pending_count;
}

/* A timeline restore: the frame's bubbles forgotten. */
void pc_ui_bubbles_forget_pending(void) { pending_count = 0; }

/* A game frame's start (draw_items.c): the RPC keeps the boxes the frame before built valid in the vector look, and the frame's list starts
 * empty (a classic claim's copy of a frame replaces the game's only within its frame). */
void pc_ui_bubbles_frame_begin(void)
{
    const int vector = pc_ui_bubbles == PC_UI_BUBBLES_VECTOR && pc_dialogue_present_on && pc_dialogue_present_on();
    int kept = 0;
    for (int i = 0; vector && i < last_drawn_count; i++) {
        int built = 0;
        for (int k = 0; k < pending_count && !built; k++)
            built = pending[k].id == last_drawn[i].id && pending[k].valid;
        if (built)
            last_drawn[kept++] = last_drawn[i];
    }
    last_drawn_count = kept;
    pending_count = 0;
}

void pc_ui_bubbles_get_stats(pc_ui_bubbles_stats* s)
{
    *s = stats;
    s->drawn = &pc_hw_vector_bubbles_drawn ? __atomic_load_n(&pc_hw_vector_bubbles_drawn, __ATOMIC_RELAXED) : 0;
    s->count = 0;
    float drawn[4];
    unsigned frame = 0;
    for (int at; (at = presented(s->count, drawn, &frame)) >= 0;) {
        const int i = s->count++;
        const bubble* B = &last_drawn[at];
        s->bubble[i].id = B->id, s->bubble[i].shape = B->shape, s->bubble[i].flip = B->flip;
        s->bubble[i].tail = B->tail, s->bubble[i].valid = B->valid, s->bubble[i].drawn = 1;
        s->bubble[i].points = B->path_count;
        memcpy(s->bubble[i].bounds, drawn, sizeof s->bubble[i].bounds); /* (as the presenter drew it) */
        s->bubble[i].frame = frame, s->bubble[i].newest_frame = B->frame;
        s->bubble[i].game_bounds_found = kept_bounds(B->id, frame, s->bubble[i].game_bounds); /* (the game's points of the frame drawn) */
        s->bubble[i].thickness = pc_ui_bubble_outline_width();
        s->bubble[i].line_rgb = B->line_rgb;
    }
}

int pc_ui_bubble_path(int index, float (*points)[2], int max)
{
    const int at = index < 0 ? -1 : presented(index, NULL, NULL);
    if (at < 0)
        return 0;
    const bubble* B = &last_drawn[at];
    int n = B->path_count < max ? B->path_count : max;
    for (int i = 0; i < n; i++) {
        points[i][0] = B->points[B->path[i]][0];
        points[i][1] = B->points[B->path[i]][1];
    }
    return n;
}
