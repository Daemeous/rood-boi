/* The registrations of an ordering table (T1 R4e): the packet ranges the game's code records while it builds a table (the room, a native
 * room list, an object, an effects list, an anchor, an opacity, a scanline shape) and the table that becomes active at DrawOTag. They
 * are the producer's: the walk's code registers them and reads them back (pc_hw_resolve gives each packet its attributes by value), and the
 * renderer is told what it needs in the records, never by looking in these tables. */
#include "hw_registry.h"
#include "tex_provider.h"
#include "render.h"
#include "hw_meter.h"
#include "gpu_attr.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Widescreen placement kinds of packet ranges (widescreen.h PC_ANCHOR_*, low bits). */
enum { PC_ANCHOR_NONE, PC_ANCHOR_LEFT, PC_ANCHOR_RIGHT, PC_ANCHOR_FILL, PC_ANCHOR_SCENE, PC_ANCHOR_COVER, PC_ANCHOR_PROJECTED, PC_ANCHOR_SLIDE };
extern int pc_hw_active;
extern int pc_hw_suppress;
extern void pc_ui_bubbles_frame(void) __attribute__((weak));
int pc_hw_layout_enabled(void); /* gpu_hw.c: the widescreen layout fixes are on */
int pc_hw_scene_enabled(void);  /* gpu_hw.c: the widescreen scene anchors are on */
int pc_hw_slide_enabled(void);  /* gpu_hw.c: the menus' slide-in anchors are on (setting menu_slide) */

/* Drop shadow and effect packet ranges (effect_native.c): [start, end) of the markers and lowered items of effects list `list`
 * (0: no list took them, the items draw as they are). Recorded while an ordering table is built and made active at its DrawOTag.
 * They are covered once one of the list's translucent markers drew; the hardware path then skips them all (every polygon of an
 * effects list is native). Items in a range are world geometry, never screen furniture. */
#define MAX_EFFECT_RANGES 512
static effect_range pending_effects[MAX_EFFECT_RANGES], active_effects[MAX_EFFECT_RANGES];
static int pending_effect_count, active_effect_count, last_effect_range;
void pc_hw_effect_packets(const void* start, const void* end, uint32_t list)
{
    if (pending_effect_count < MAX_EFFECT_RANGES && end > start) {
        effect_range* r = &pending_effects[pending_effect_count++];
        r->start = (uintptr_t)start;
        r->end = (uintptr_t)end;
        r->list = list;
        r->covered = 0;
    }
}
/* The effect range holding packet `p`, or -1. */
static int effect_range_index(uintptr_t p)
{
    if (!active_effect_count)
        return -1;
    if (last_effect_range < active_effect_count) {
        effect_range* r = &active_effects[last_effect_range];
        if (p >= r->start && p < r->end)
            return last_effect_range;
    }
    for (int i = 0; i < active_effect_count; i++)
        if (p >= active_effects[i].start && p < active_effects[i].end) {
            last_effect_range = i;
            return i;
        }
    return -1;
}
void pc_hwr_cover_effects(uint32_t list)
{
    for (int i = 0; i < active_effect_count; i++)
        if (active_effects[i].list == list)
            active_effects[i].covered = 1;
}
const effect_range* pc_hwr_effect(int index) { return index >= 0 && index < active_effect_count ? &active_effects[index] : NULL; }

#define MAX_ANCHOR_RANGES 32
typedef struct {
    uintptr_t start, end;
    int anchor;
    int exact; /* PC_ANCHOR_EXACT: placed by data, no heuristics */
} anchor_range;
static anchor_range pending_anchors[MAX_ANCHOR_RANGES], active_anchors[MAX_ANCHOR_RANGES];
static int pending_anchor_count, active_anchor_count;

/* Set while the classic layer's parity gate draws into its shadow (pc/src/hud/hud_bridge.c): those packets are
 * given back and the space reused, so they are anchored nowhere. */
int pc_hw_anchor_muted, pc_hw_anchor_muted_as = -1; /* (muted: what the range would have recorded) */
int pc_hw_anchor_recorded(int anchor);
extern void pc_frame_anchor_markers(const void* start, const void* end, int anchor) __attribute__((weak));
void pc_hw_anchor_packets(const void* start, const void* end, int anchor)
{
    if (pc_hw_anchor_muted) {
        if (end > start)
            pc_hw_anchor_muted_as = pc_hw_anchor_recorded(anchor);
        return;
    }
    int exact = (anchor & 0x20) != 0; /* PC_ANCHOR_EXACT */
    anchor &= ~0x20;
    /* Ranges marked 0x10 belong to the widescreen layout fixes
     * (pc/src/widescreen.h): off with them (ROOD_WIDESCREEN_LAYOUT=0). */
    if (anchor & 0x10) {
        if (!pc_hw_layout_enabled())
            return;
        anchor &= 0x0f;
    }
    if (((anchor == PC_ANCHOR_SCENE || anchor == PC_ANCHOR_COVER) && !pc_hw_scene_enabled()) || (anchor == PC_ANCHOR_SLIDE && !pc_hw_slide_enabled()))
        return;
    if (end > start && pc_frame_anchor_markers) /* (the draw items a marker in the range places are anchored as the packets were) */
        pc_frame_anchor_markers(start, end, anchor | (exact ? 0x20 : 0));
    if (pending_anchor_count < MAX_ANCHOR_RANGES && end > start) {
        anchor_range* r = &pending_anchors[pending_anchor_count++];
        r->start = (uintptr_t)start;
        r->end = (uintptr_t)end;
        r->anchor = anchor;
        r->exact = exact;
    }
}
/* Game-facing anchor for a draw whose bounds are the submission cursors. */
void pc_view_anchor_range(const void* start, const void* end, int anchor)
{
    pc_hw_anchor_packets(start, end, anchor);
}

/* The anchor a draw item in a range anchored `anchor` carries (draw_items.c pc_frame_anchor): the same filters as a range of
 * packets has, then the value the draw uses (PC_ANCHOR_*, with 0x20 for exact); -1 when the range records nothing (muted, or
 * its kind is off). An item holds it as a field, so no range of the item arena's addresses is kept. */
int pc_hw_item_anchor(int anchor)
{
    if (pc_hw_anchor_muted) {
        pc_hw_anchor_muted_as = pc_hw_anchor_recorded(anchor);
        return -1;
    }
    int exact = (anchor & 0x20) != 0;
    anchor &= ~0x20;
    if (anchor & 0x10) {
        if (!pc_hw_layout_enabled())
            return -1;
        anchor &= 0x0f;
    }
    if (((anchor == PC_ANCHOR_SCENE || anchor == PC_ANCHOR_COVER) && !pc_hw_scene_enabled()) || (anchor == PC_ANCHOR_SLIDE && !pc_hw_slide_enabled()))
        return -1;
    return anchor | (exact ? 0x20 : 0);
}
/* What a range anchored `anchor` records (pc/src/classic: a classic draw's
 * anchor, compared with the game's): 0 (centred) when it records nothing. */
int pc_hw_anchor_recorded(int anchor)
{
    anchor &= ~0x20;
    if (anchor & 0x10) {
        if (!pc_hw_layout_enabled())
            return 0;
        anchor &= 0x0f;
    }
    if (((anchor == PC_ANCHOR_SCENE || anchor == PC_ANCHOR_COVER) && !pc_hw_scene_enabled()) || (anchor == PC_ANCHOR_SLIDE && !pc_hw_slide_enabled()))
        return 0;
    return anchor;
}
/* The anchor of a packet of the ordering table being built (the innermost
 * pending range holding it; 0: none, centred): the parity gate's. */
int pc_hw_anchor_of(const void* packet)
{
    uintptr_t best = UINTPTR_MAX;
    int anchor = PC_ANCHOR_NONE;
    for (int i = 0; i < pending_anchor_count; i++) {
        const anchor_range* r = &pending_anchors[i];
        if ((uintptr_t)packet >= r->start && (uintptr_t)packet < r->end && r->end - r->start < best) {
            best = r->end - r->start;
            anchor = r->anchor;
        }
    }
    return anchor;
}
/* Opacity: packet ranges of 2D drawn at an opacity the PS1 composites on the
 * CPU (BATTLE _renderTextImmediate: a text box's text fading out, read back
 * from the frame buffer, blended and uploaded again; the port draws it as
 * glyph sprites instead, 5BF94.c ROOD_PC), recorded while an OT is built and
 * made active at its DrawOTag like the anchor ranges. Their primitives are
 * drawn "over" at that opacity (FLAG_FADE). */
#define MAX_OPACITY_RANGES 16
typedef struct {
    uintptr_t start, end;
    int opacity; /* 0..256 */
} opacity_range;
static opacity_range pending_opacities[MAX_OPACITY_RANGES], active_opacities[MAX_OPACITY_RANGES];
static int pending_opacity_count, active_opacity_count;
/* Whether 2D at an opacity is drawn as primitives (the hardware renderer;
 * setting opacity_2d 0: the game's own read-back and upload, for comparisons;
 * ROOD_OPACITY_2D, when set, wins: 0 off, anything else on). */
extern int pc_opacity_2d; /* project_settings.cpp */
int pc_hw_opacity_on(void)
{
    const char* env = getenv("ROOD_OPACITY_2D");
    int on = env && *env ? *env != '0' : pc_opacity_2d != 0;
    return pc_hw_active && on;
}
/* Whether the presentation path can fade individual text glyphs. */
int pc_frame_glyph_fade_enabled(void)
{
    return pc_hw_opacity_on();
}

/* The packets [start, end) drawn at `opacity` (16.16: 0x10000 opaque). */
void pc_frame_glyph_fade_range(const void* start, const void* end, int opacity)
{
    if (pending_opacity_count < MAX_OPACITY_RANGES && end > start) {
        opacity_range* r = &pending_opacities[pending_opacity_count++];
        r->start = (uintptr_t)start;
        r->end = (uintptr_t)end;
        r->opacity = opacity <= 0 ? 0 : opacity >= 0x10000 ? 256 : opacity >> 8;
    }
}
/* Scanline fills drawn as one shape (ui_lines joined, upscaled): a fill the
 * game draws as a horizontal line per row (the area-targeting floor fill,
 * map_view.c) steps by a whole native row at its slanted edges, 4 pixels
 * and more at the internal resolution, where the projected shape it fills
 * is smooth. Its builder tells each row's packet how its ends join the
 * rows above and below (pc_hw_span_shape: the left and right ends at the
 * row's top and bottom edges, relative to the line's own ends, x0 and
 * x1 + 1, which hold at the row's middle); the row is then drawn as that
 * shape (two trapezoids) instead of a rectangle. Rows meet where their
 * neighbours' ends meet, so the fill has no gaps or overlaps (it is
 * semi-transparent) and its edges run straight between the rows' middles.
 * At 1x the lines are drawn as they are (the PS1's pixels). */
#define MAX_SPAN_SHAPES 2048
static span_shape pending_spans[MAX_SPAN_SHAPES], active_spans[MAX_SPAN_SHAPES];
static int pending_span_count, active_span_count;
void pc_hw_span_shape(const void* packet, int length, float top_left, float top_right, float bottom_left,
    float bottom_right)
{
    if (pending_span_count < MAX_SPAN_SHAPES) {
        span_shape* s = &pending_spans[pending_span_count++];
        s->packet = (uintptr_t)packet;
        s->length = length;
        s->top[0] = top_left, s->top[1] = top_right;
        s->bottom[0] = bottom_left, s->bottom[1] = bottom_right;
    }
}
static int compare_span_shapes(const void* a, const void* b)
{
    uintptr_t x = ((const span_shape*)a)->packet, y = ((const span_shape*)b)->packet;
    return x < y ? -1 : x > y;
}
const span_shape* pc_hwr_span_shape_of(uintptr_t packet)
{
    int lo = 0, hi = active_span_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (active_spans[mid].packet == packet)
            return &active_spans[mid];
        if (active_spans[mid].packet < packet)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return NULL;
}

/* The attributes of the packet whose tag word is at `p` (guest memory for a table's packets, the lowered arena for items):
 * the effect, anchor, opacity and span ranges it lies in. */
void pc_hw_resolve(const void* p, pc_hw_attr* a)
{
    uintptr_t best = UINTPTR_MAX, at = (uintptr_t)p;
    a->effect = (short)effect_range_index(at);
    a->anchor = PC_ANCHOR_NONE;
    a->exact = 0;
    for (int i = 0; i < active_anchor_count; i++) {
        const anchor_range* r = &active_anchors[i];
        if (at >= r->start && at < r->end && r->end - r->start < best) {
            best = r->end - r->start;
            a->anchor = r->anchor;
            a->exact = (unsigned char)r->exact;
        }
    }
    a->opacity = 256;
    for (int i = 0; i < active_opacity_count; i++)
        if (at >= active_opacities[i].start && at < active_opacities[i].end)
            a->opacity = (short)active_opacities[i].opacity;
    a->span = -1;
    for (int i = 0; i < active_span_count; i++)
        if (active_spans[i].packet == at) {
            a->span = (short)i;
            /* (by value: the renderer reads the shape from the attribute, not from this table) */
            a->has_span = 1;
            a->span_shape[0] = (float)active_spans[i].length, a->span_shape[1] = active_spans[i].top[0], a->span_shape[2] = active_spans[i].top[1];
            a->span_shape[3] = active_spans[i].bottom[0], a->span_shape[4] = active_spans[i].bottom[1];
            break;
        }
}

void pc_hwr_activate(void)
{
    memcpy(active_effects, pending_effects, (size_t)pending_effect_count * sizeof *active_effects);
    active_effect_count = pending_effect_count;
    pending_effect_count = 0;
    last_effect_range = 0;
    memcpy(active_anchors, pending_anchors, sizeof active_anchors);
    active_anchor_count = pending_anchor_count;
    pending_anchor_count = 0;
    memcpy(active_opacities, pending_opacities, sizeof active_opacities);
    active_opacity_count = pending_opacity_count;
    pending_opacity_count = 0;
    memcpy(active_spans, pending_spans, (size_t)pending_span_count * sizeof *active_spans);
    active_span_count = pending_span_count;
    pending_span_count = 0;
    qsort(active_spans, (size_t)active_span_count, sizeof *active_spans, compare_span_shapes);
}
void pc_hwr_forget_pending(void) { pending_effect_count = pending_anchor_count = pending_opacity_count = pending_span_count = 0; }

/* ---- what the producer knows of the renderer's coverage (T1 R4e) ----
 * A native list's marker covers the packet ranges of its list when the renderer draws it. The producer sets the flags itself, at the marker
 * it records, assuming the draw happens by the rules the renderer's draw_native and markers go by: the list's kind and the settings
 * that allow it, and whether the room surfaces exist (a room list that drew something, or the empty ones an object list makes). The
 * renderer counts a covered marker whose draw failed anyway (hw_meter: covered_render_failed). */
#define MAX_DRAWN 256
static uint32_t drawn_p[MAX_DRAWN];
static int drawn_p_count, surface_valid_p;
static int drawn_p_has(uint32_t list)
{
    for (int i = 0; i < drawn_p_count; i++)
        if (drawn_p[i] == list)
            return 1;
    return 0;
}
void pc_hwr_begin_ot(void)
{
    pc_hwr_activate();
    surface_valid_p = 0, drawn_p_count = 0;
    pc_hw_suppress = 0;
    if (pc_ui_bubbles_frame)
        pc_ui_bubbles_frame();
}
void pc_hwr_marker(uint32_t list, const int* clip)
{
    if (!pc_hw_active || drawn_p_has(list))
        return;
    int objects = render_list_objects(list);
    if (objects == 1 && !surface_valid_p)
        surface_valid_p = 1; /* (the empty surfaces the object list makes) */
    if (objects < 0 || (objects && !surface_valid_p))
        return;
    if (objects == 0 && render_list_instances(list) > 0)
        surface_valid_p = 1; /* (a room list that drew something: its depth is the surfaces') */
    if (drawn_p_count < MAX_DRAWN)
        drawn_p[drawn_p_count++] = list;
}
void pc_hwr_translucent(uint32_t list)
{
    if (!pc_hw_active || !surface_valid_p)
        return;
    if (!drawn_p_has(list) && render_list_objects(list) == 3) {
        pc_hwr_cover_effects(list);
        if (drawn_p_count < MAX_DRAWN)
            drawn_p[drawn_p_count++] = list;
    }
}

/* ---- the stale areas ---- */
static void cells_set(pc_stale_set* set, uint32_t* cells, int x0, int y0, int x1, int y1) /* pixels, exclusive, inside the VRAM */
{
    for (int c = x0 >> 6; c <= (x1 - 1) >> 6; c++)
        for (int b = y0 >> 4; b <= (y1 - 1) >> 4; b++)
            cells[c] |= 1u << b, set->rows[c][b] = 0;
}
static int clamp_clip(const int* clip, int* r)
{
    if (clip[2] <= 0 || clip[3] <= 0)
        return 0;
    r[0] = clip[0] < 0 ? 0 : clip[0], r[1] = clip[1] < 0 ? 0 : clip[1];
    r[2] = clip[0] + clip[2] > 1024 ? 1024 : clip[0] + clip[2];
    r[3] = clip[1] + clip[3] > 512 ? 512 : clip[1] + clip[3];
    return r[2] > r[0] && r[3] > r[1];
}
void pc_stale_mark(pc_stale_set* set, const int* clip, int kind)
{
    int r[4];
    if (!clamp_clip(clip, r))
        return;
    if (kind & (PC_STALE_MISSING | PC_STALE_DRAWN)) {
        cells_set(set, set->missing, r[0], r[1], r[2], r[3]);
    }
    if (kind & PC_STALE_PLACED) {
        cells_set(set, set->placed, r[0], r[1], r[2], r[3]);
    }
}
int pc_stale_any(const pc_stale_set* set)
{
    for (int c = 0; c < 16; c++)
        if (set->missing[c] | set->placed[c])
            return 1;
    return 0;
}
int pc_stale_cells(const uint32_t* cells)
{
    int n = 0;
    for (int c = 0; c < 16; c++)
        n += __builtin_popcount(cells[c]);
    return n;
}
int pc_stale_bbox(const uint32_t* cells, int x, int y, int w, int h, int* out)
{
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y, x1 = x + w > 1024 ? 1024 : x + w, y1 = y + h > 512 ? 512 : y + h;
    if (x1 <= x0 || y1 <= y0)
        return 0;
    int c0 = x0 >> 6, c1 = (x1 - 1) >> 6, b0 = y0 >> 4, b1 = (y1 - 1) >> 4;
    uint32_t bands = (b1 - b0 == 31 ? ~0u : ((1u << (b1 - b0 + 1)) - 1)) << b0;
    int minc = 99, maxc = -1, minb = 99, maxb = -1;
    for (int c = c0; c <= c1; c++) {
        uint32_t bits = cells[c] & bands;
        if (!bits)
            continue;
        minc = c < minc ? c : minc, maxc = c;
        int lo = __builtin_ctz(bits), hi = 31 - __builtin_clz(bits);
        minb = lo < minb ? lo : minb, maxb = hi > maxb ? hi : maxb;
    }
    if (maxc < 0)
        return 0;
    out[0] = minc * 64, out[1] = minb * 16, out[2] = (maxc + 1) * 64, out[3] = (maxb + 1) * 16;
    return 1;
}
int pc_stale_meets(const uint32_t* cells, int x, int y, int w, int h)
{
    int box[4];
    return pc_stale_bbox(cells, x, y, w, h, box);
}
void pc_stale_clear_covered(pc_stale_set* set, int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > 1024 || y + h > 512)
        return; /* (a wrapping rectangle keeps its marks) */
    for (int c = x >> 6; c <= (x + w - 1) >> 6; c++) {
        if (x > c * 64 || x + w < c * 64 + 64)
            continue; /* (not across the cell's whole width: no row of it is wholly written) */
        for (int b = y >> 4; b <= (y + h - 1) >> 4; b++) {
            int r0 = y > b * 16 ? y - b * 16 : 0, r1 = y + h < b * 16 + 16 ? y + h - b * 16 : 16;
            uint16_t bits = (uint16_t)(((1u << (r1 - r0)) - 1) << r0);
            set->rows[c][b] |= bits;
            if (set->rows[c][b] == 0xffffu)
                set->missing[c] &= ~(1u << b), set->placed[c] &= ~(1u << b), set->rows[c][b] = 0;
        }
    }
}
int pc_stale_bbox_rows(const pc_stale_set* set, int list, int x, int y, int w, int h, int* out)
{
    const uint32_t* cells = list ? set->placed : set->missing;
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y, x1 = x + w > 1024 ? 1024 : x + w, y1 = y + h > 512 ? 512 : y + h;
    if (x1 <= x0 || y1 <= y0)
        return 0;
    int minc = 99, maxc = -1, minb = 99, maxb = -1;
    for (int c = x0 >> 6; c <= (x1 - 1) >> 6; c++)
        for (int b = y0 >> 4; b <= (y1 - 1) >> 4; b++) {
            if (!(cells[c] >> b & 1))
                continue;
            int r0 = y0 > b * 16 ? y0 - b * 16 : 0, r1 = y1 < b * 16 + 16 ? y1 - b * 16 : 16;
            uint16_t bits = (uint16_t)(((1u << (r1 - r0)) - 1) << r0);
            if (!(bits & ~set->rows[c][b]))
                continue; /* (every row of the reach in this cell is equal again) */
            minc = c < minc ? c : minc, maxc = c > maxc ? c : maxc, minb = b < minb ? b : minb, maxb = b > maxb ? b : maxb;
        }
    if (maxc < 0)
        return 0;
    out[0] = minc * 64, out[1] = minb * 16, out[2] = (maxc + 1) * 64, out[3] = (maxb + 1) * 16;
    return 1;
}
void pc_stale_copy(pc_stale_set* set, int sx, int sy, int dx, int dy, int w, int h)
{
    int clip[4] = { dx, dy, w, h }, r[4];
    if (!clamp_clip(clip, r))
        return;
    int drawn = 0, box[4];
    if (pc_stale_bbox_rows(set, 0, sx, sy, w, h, box))
        cells_set(set, set->missing, r[0], r[1], r[2], r[3]), drawn = 1;
    if (pc_stale_bbox_rows(set, 1, sx, sy, w, h, box))
        cells_set(set, set->placed, r[0], r[1], r[2], r[3]), drawn = 1;
    if (!drawn)
        pc_stale_clear_covered(set, dx, dy, w, h);
}
