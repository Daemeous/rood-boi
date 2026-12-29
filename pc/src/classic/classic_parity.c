/* Packet capture and the parity gate (classic_parity.h; plan
 * pc/docs/plans/2026-10-20-classic-ui-in-lua.md §3). */
#include "classic_parity.h"
#include "../draw_items.h" /* (an item's own anchor) */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ui_text.c: a glyph's code from its sprite (diagnostics only; absent in the probe) */
extern unsigned pc_ui_text_glyph_at(unsigned tpage, unsigned clut, int u0, int v0, int u1, int v1)
    __attribute__((weak));
/* gpu_hw.c: the widescreen anchor of a packet in the ordering table being built */

/* draw_items.c: typed draw items placed in a table by marker packets (pc_frame_place); the walker draws them
 * where the marker is, so a capture reads them there (as the packets they lower to). Absent in the probe. */
extern int pc_frame_marker(const unsigned* packet, int* first, int* count) __attribute__((weak));
extern int pc_frame_order(int first, int count, int unplaced, int* out, int max) __attribute__((weak));
extern const pc_item* pc_frame_view_item(int index) __attribute__((weak)); /* (absent in classic_parity_probe) */
extern int pc_frame_suppress(int first, int end) __attribute__((weak));
extern int pc_frame_markers_at(const void* entry, const void* lo, const void* hi, const void** out, int max) __attribute__((weak));
extern const void* pc_frame_item_key(int index) __attribute__((weak));
extern pc_item* pc_frame_item(int index) __attribute__((weak)); /* (absent in classic_parity_probe, as the others) */

extern pc_view_placement pc_frame_item_placement(const pc_item* item) __attribute__((weak));

/* ---- the items as words: the one encoder (B9 S7) ----
 * Two readers still take packets until B12, rood.classic's claim (draw_items.c immediate_build) and the classic capture (hud_bridge.c's
 * draw-run entries, item_packets here): for them an item is turned into the GP0 words the game used to write. Nothing draws from these
 * words; ps1_address_lint counts this function's callers, and a new one fails. */
static uint32_t word_rgb(const pc_item* it, int i)
{
    return (uint32_t)it->rgb[i][0] | (uint32_t)it->rgb[i][1] << 8 | (uint32_t)it->rgb[i][2] << 16;
}
static uint32_t word_xy(const pc_item* it, int i)
{
    return (uint16_t)it->x[i] | (uint32_t)(uint16_t)it->y[i] << 16;
}
/* The words of `it` at `p`, as the game placed it, state words included; returns how many. */
static unsigned item_words(const pc_item* it, uint32_t* p)
{
    unsigned n = 0;
    uint32_t semi = it->flags & PC_ITEM_SEMI ? 2u : 0u, raw = it->flags & PC_ITEM_RAW ? 1u : 0u;
    if ((it->flags & PC_ITEM_BRACKET)) /* (dither off: a textured polygon's page is in its own words) */
        p[n++] = 0xe1000000u | (it->kind == PC_ITEM_LINE ? it->mode & 0x1ffu : 0u);
    switch (it->kind) {
    case PC_ITEM_MODE_SET:
        if (it->mode != PC_ITEM_INHERIT) /* (INHERIT: a texture window alone) */
            p[n++] = 0xe1000000u | it->mode;
        break;
    case PC_ITEM_NATIVE:
        p[n++] = it->verts ? PC_NATIVE_TRANSLUCENT_MARKER : PC_NATIVE_MARKER;
        p[n++] = it->native_list & 0xffffffu;
        if (it->verts) {
            p[n++] = (uint32_t)it->native_first & 0xffffffu;
            p[n++] = (uint32_t)it->native_count & 0xffffffu;
        }
        break;
    case PC_ITEM_COPY: /* (the words SetDrawMove wrote) */
        p[n++] = 0x01000000u;
        p[n++] = 0x80000000u;
        p[n++] = word_xy(it, 0);
        p[n++] = word_xy(it, 1);
        p[n++] = (uint16_t)it->w | (uint32_t)(uint16_t)it->h << 16;
        break;
    case PC_ITEM_MASK:
        p[n++] = 0xe6000000u | (it->x[0] ? 1u : 0u);
        break;
    case PC_ITEM_AREA: {
        int top = it->y[0], bottom = it->y[0] + it->h - 1;
        p[n++] = 0xe3000000u | ((uint32_t)top & 0x3ffu) << 10 | ((uint32_t)it->x[0] & 0x3ffu);
        p[n++] = 0xe4000000u | ((uint32_t)bottom & 0x3ffu) << 10 | ((uint32_t)(it->x[0] + it->w - 1) & 0x3ffu);
        if (it->flags & PC_ITEM_OFFSET)
            p[n++] = 0xe5000000u | ((uint32_t)it->y[1] & 0x7ffu) << 11 | ((uint32_t)it->x[1] & 0x7ffu);
        break;
    }
    case PC_ITEM_LINE:
        if (it->flags & PC_ITEM_SHADED) {
            p[n++] = word_rgb(it, 0) | (0x50u | semi) << 24;
            p[n++] = word_xy(it, 0);
            p[n++] = word_rgb(it, 1);
            p[n++] = word_xy(it, 1);
            break;
        }
        p[n++] = word_rgb(it, 0) | (0x40u | semi) << 24;
        p[n++] = word_xy(it, 0);
        p[n++] = word_xy(it, 1);
        break;
    case PC_ITEM_TILE:
        p[n++] = word_rgb(it, 0) | (0x60u | semi) << 24;
        p[n++] = word_xy(it, 0);
        p[n++] = (uint16_t)it->w | (uint32_t)(uint16_t)it->h << 16;
        break;
    case PC_ITEM_SPRITE:
        p[n++] = word_rgb(it, 0) | (0x64u | semi | raw) << 24;
        p[n++] = word_xy(it, 0);
        p[n++] = it->u[0] | (uint32_t)it->v[0] << 8 | (uint32_t)it->clut << 16;
        p[n++] = (uint16_t)it->w | (uint32_t)(uint16_t)it->h << 16;
        break;
    case PC_ITEM_SCREEN: /* (a screen quad lowers as the flat polygon it is: what the renderer does with it is its attribute) */
    case PC_ITEM_POLY: {
        int quad = it->verts == 4, textured = (it->flags & PC_ITEM_TEXTURED) != 0, shaded = (it->flags & PC_ITEM_SHADED) != 0;
        uint32_t code = 0x20u | raw | semi | (textured ? 4u : 0u) | (quad ? 8u : 0u) | (shaded ? 0x10u : 0u);
        for (int i = 0; i < (quad ? 4 : 3); i++) {
            if (i == 0)
                p[n++] = word_rgb(it, 0) | code << 24;
            else if (shaded)
                p[n++] = word_rgb(it, i);
            p[n++] = word_xy(it, i);
            if (textured)
                p[n++] = it->u[i] | (uint32_t)it->v[i] << 8 | (i == 0 ? (uint32_t)it->clut << 16 : i == 1 ? (uint32_t)it->mode << 16 : 0u);
        }
        break;
    }
    }
    if ((it->flags & PC_ITEM_BRACKET))
        p[n++] = 0xe1000200u;
    if ((it->flags & PC_ITEM_AFTER))
        p[n++] = 0xe1000000u | it->after;
    return n;
}

int classic_items_as_words(int index, unsigned words[3][16], int lengths[3])
{
    const pc_item* it = pc_frame_view_item ? pc_frame_view_item(index) : NULL;
    uint32_t tmp[16];
    unsigned n, packets = 0;
    /* (a bubble's part, or a batch of cells, is many: their readers take their items) */
    if (!it || it->kind == PC_ITEM_NONE || it->kind == PC_ITEM_BUBBLE || it->kind == PC_ITEM_PRIM)
        return 0;
    n = item_words(it, tmp);
    if (pc_item_window(it)) {
        words[packets][0] = 0xe2000000u | pc_tex_window_e2(*pc_item_window(it)); /* (the box as the PS1's E2 word: tex_window.h) */
        lengths[packets++] = 1;
    }
    if (it->kind == PC_ITEM_POLY && (it->flags & PC_ITEM_TEXTURED) && (it->flags & PC_ITEM_BEFORE)) {
        words[packets][0] = 0xe1000000u | it->before;
        lengths[packets++] = 1;
    } else if (it->kind != PC_ITEM_AREA && it->kind != PC_ITEM_MODE_SET && it->kind != PC_ITEM_MASK && it->kind != PC_ITEM_COPY
        && it->kind != PC_ITEM_NATIVE && it->mode != PC_ITEM_INHERIT && !(it->flags & PC_ITEM_BRACKET)
        && !(it->kind == PC_ITEM_POLY && (it->flags & PC_ITEM_TEXTURED))) {
        words[packets][0] = 0xe1000000u | it->mode;
        lengths[packets++] = 1;
    }
    memcpy(words[packets], tmp, n * sizeof tmp[0]);
    lengths[packets++] = (int)n;
    return (int)packets;
}

static const char* const KIND_NAMES[PC_CLASSIC_KINDS] = { "", "status", "chain", "buff", "damage", "", "", "",
    "gauges", "figure", "status_icons", "battle_mode", "ability_icons", "actor_word", "timer", "emote", "text_frame", "text_band", "box_text", "image", "target_row", "target_line", "target_marker", "menu_background", "menu_command", "menu_row", "menu_cursor", "menu_tabs", "option_value", "items_category", "items_status_button", "equip_stats", "dp_pp_bars", "gem_slots", "stat_page", "ok_mark", "storage_buttons", "storage_counts", "loot_capacities", "discard_count", "rename_grid", "rename_box", "file_menu", "file_element", "menuf", "menuf_load", "map_rooms", "minimap", "status_panel" }; /* (hud.h's travel, notice, name_window: not the classic layer's) */
const char* pc_classic_kind_name(int kind)
{
    return kind > 0 && kind < PC_CLASSIC_KINDS ? KIND_NAMES[kind] : "";
}
int pc_classic_kind_of(const char* name)
{
    for (int k = 1; name && *name && k < PC_CLASSIC_KINDS; k++)
        if (!strcmp(name, KIND_NAMES[k]))
            return k;
    return 0;
}

static int guest_anchor(const unsigned* tag, void* user)
{
    (void)tag;
    (void)user;
    return PC_VIEW_CENTER;
}
pc_classic_walker pc_classic_guest(void)
{
    pc_classic_walker w = { guest_anchor, NULL };
    return w;
}

/* What the GPU never reads is not compared: a raw-textured primitive's colour (setShadeTex 1: the texture
 * unmodulated), the upper halves of a textured polygon's third and fourth texel words and the top byte of a shaded
 * polygon's second to fourth colours (their pads). The
 * game's hand-built quads (vs_battle_drawActorValueLabel's stat icon, vs_battle_drawValueLabelCaption) leave them as the buffer held them. */
static void normalise(pc_classic_packet* p)
{
    int i = 0;
    while (i < p->words && i < PC_CLASSIC_PACKET_WORDS) {
        unsigned c = p->w[i] >> 24;
        int start = i;
        if (c >= 0x20 && c < 0x40) {
            int verts = c & 8 ? 4 : 3, tex = c & 4, shade = c & 0x10;
            if (tex && (c & 1) && !shade)
                p->w[i] &= 0xFF000000u;
            ++i;
            for (int v = 0; v < verts && i < p->words; v++) {
                if (shade && v) { /* (its colour: the byte above it is a pad, MENUF's setRGB1..3 leave it) */
                    p->w[i] &= 0x00FFFFFFu;
                    ++i;
                }
                ++i;                     /* (its place) */
                if (tex && i < p->words) {
                    if (v >= 2)
                        p->w[i] &= 0xFFFFu;
                    ++i;
                }
            }
        } else if (c >= 0x60 && c < 0x80) {
            if ((c & 4) && (c & 1))
                p->w[i] &= 0xFF000000u;
            i += 2 + (c & 4 ? 1 : 0) + (((c >> 3) & 3) == 0 ? 1 : 0);
        } else {
            ++i; /* (draw modes; anything else is compared word for word) */
        }
        if (i <= start)
            break;
    }
}

static void keep(const pc_classic_walker* walker, const unsigned* tag, const void* lo, pc_classic_packet* p)
{
    unsigned n = tag[0] >> 24;
    memset(p, 0, sizeof *p);
    p->words = (unsigned char)n;
    for (unsigned i = 0; i < n && i < PC_CLASSIC_PACKET_WORDS; i++)
        p->w[i] = tag[1 + i];
    normalise(p);
    p->anchor = (signed char)(walker->anchor ? walker->anchor(tag, walker->user) : 0);
    p->at = (unsigned short)(((const char*)tag - (const char*)lo) / 4);
}

int pc_classic_force_items(void)
{
    static int forced __attribute__((section(".data.rood_host"))) = -1;
    if (forced < 0) {
        const char* v = getenv("ROOD_CLASSIC_ITEMS");
        forced = v && *v == '1';
    }
    return forced;
}

/* A claim's command taken as items (converted) or left as the packets it is, counted; in the forced test mode they are
 * told in the log at each power of ten. */
void pc_classic_items_note(int converted, int type)
{
    static int counts[2] __attribute__((section(".data.rood_host"))), next[2] __attribute__((section(".data.rood_host"))) = { 1, 1 };
    static unsigned long long seen[2] __attribute__((section(".data.rood_host")));
    if (pc_classic_force_items() && type >= 0 && type < 64 && !(seen[converted != 0] >> type & 1)) {
        seen[converted != 0] |= 1ull << type;
        fprintf(stderr, "[classic] command type %d: %s\n", type, converted ? "items" : "packets");
    }
    int n = ++counts[converted != 0];
    if (pc_classic_force_items() && n == next[converted != 0]) {
        fprintf(stderr, "[classic] claim commands as items: %d %s\n", n, converted ? "converted" : "left as packets");
        next[converted != 0] *= 10;
    }
}

/* Items in drawing order as the packets they lower to (the draw mode before a flat one, the primitive), after
 * `tag` (the marker that places them: their place and anchor), or at no tag (unplaced items of a site's range). */
#define ITEM_RUN 8192
static int item_packets(const pc_classic_walker* walker, const unsigned* tag, const void* lo, int first, int count,
    int unplaced, pc_classic_packet* out, int max)
{
    static int order[ITEM_RUN] __attribute__((section(".data.rood_host")));
    int n, k, m = 0;
    if (!pc_frame_order)
        return 0;
    n = pc_frame_order(first, count, unplaced, order, ITEM_RUN);
    for (k = 0; k < n; k++) {
        unsigned words[3][16];
        int lengths[3], packets = classic_items_as_words(order[k], words, lengths);
        for (int j = 0; j < packets && m < max; j++) {
            pc_classic_packet* p = &out[m++];
            memset(p, 0, sizeof *p);
            p->words = (unsigned char)lengths[j];
            memcpy(p->w, words[j], (size_t)lengths[j] * sizeof words[j][0]);
            normalise(p);
            {   /* An item supplies its placement. The walker's fallback handles unplaced shadow items. */
                const pc_item* held = pc_frame_item ? pc_frame_item(order[k]) : NULL;
                pc_view_geometry geometry = held && pc_frame_item_placement
                    ? pc_frame_item_placement(held).geometry : PC_VIEW_UNPLACED;
                p->anchor = (signed char)(geometry != PC_VIEW_UNPLACED ? geometry
                        : walker->anchor && pc_frame_item_key ? walker->anchor(pc_frame_item_key(order[k]), walker->user) : 0);
            }
            p->at = (unsigned short)(tag ? ((const char*)tag - (const char*)lo) / 4 : 0);
        }
    }
    return m;
}
/* A marker's run, or one packet. */
static int keep_or_expand(const pc_classic_walker* walker, const unsigned* tag, const void* lo, pc_classic_packet* out,
    int max)
{
    int first, count;
    if (pc_frame_marker && pc_frame_marker(tag, &first, &count))
        return item_packets(walker, tag, lo, first, count, 0, out, max);
    keep(walker, tag, lo, out);
    return 1;
}
int pc_classic_walk_items(const pc_classic_walker* walker, int first, int end, pc_classic_packet* out, int max)
{
    return end > first ? item_packets(walker, NULL, NULL, first, end - first, 1, out, max) : 0;
}

/* The runs placed at an entry (the frame's tables hold no links: a screen is items placed at a slot, in the order the slot draws them). */
#define PLACED 256
int pc_classic_walk(const pc_classic_walker* walker, const unsigned* head, const void* lo, const void* hi,
    pc_classic_packet* out, int max)
{
    const void* placed[PLACED];
    int count = 0;
    if (!walker || !head)
        return 0;
    int made = pc_frame_markers_at ? pc_frame_markers_at(head, lo, hi, placed, PLACED) : 0;
    for (int i = 0; i < made && count < max; i++)
        count += keep_or_expand(walker, placed[i], lo, &out[count], max - count);
    return count;
}

int pc_classic_scan(const pc_classic_walker* walker, const void* lo, const void* hi, pc_classic_packet* out, int max)
{
    const unsigned* tag = lo;
    int count = 0;
    while ((const void*)(tag + 1) <= hi && count < max) {
        unsigned n = tag[0] >> 24;
        if (n >= PC_CLASSIC_PACKET_WORDS || (const void*)(tag + 1 + n) > hi)
            break;
        if (n)
            count += keep_or_expand(walker, tag, lo, &out[count], max - count);
        tag += 1 + n;
    }
    return count;
}

/* Whether a packet only sets draw modes (every word a GP0 E1-E6 command): the game's sprites are
 * one packet of a draw mode and the sprite, which draws. */
static int mode_only(const unsigned* tag)
{
    unsigned n = tag[0] >> 24;
    for (unsigned i = 1; i <= n; i++)
        if (!((tag[i] >> 24) >= 0xE1 && (tag[i] >> 24) <= 0xE6))
            return 0;
    return n != 0;
}

/* The packets suppressed this frame and their lengths: a site's range can enclose another's (the status panel's
 * holds the gauges'), and a walk over the outer range meets the inner one's tags with their length gone. */
extern unsigned pc_vsync_count(void) __attribute__((weak));
static struct {
    const unsigned* tag;
    unsigned char n;
} suppressed[1024];
static int suppressed_count __attribute__((section(".data.rood_host")));
static unsigned suppressed_frame __attribute__((section(".data.rood_host")));

static unsigned suppressed_length(const unsigned* tag)
{
    for (int i = suppressed_count - 1; i >= 0; i--)
        if (suppressed[i].tag == tag)
            return suppressed[i].n;
    return 0;
}

int pc_classic_suppress(void* lo, void* hi)
{
    unsigned* tag = lo;
    int count = 0;
    unsigned frame = pc_vsync_count ? pc_vsync_count() : 0;
    if (frame != suppressed_frame)
        suppressed_frame = frame, suppressed_count = 0;
    while ((void*)(tag + 1) <= hi) {
        unsigned n = tag[0] >> 24;
        if (!n)
            n = suppressed_length(tag); /* (one suppressed already: its payload is still there) */
        if (n >= PC_CLASSIC_PACKET_WORDS || (void*)(tag + 1 + n) > hi)
            break;
        if (tag[0] >> 24 && !mode_only(tag)) {
            if (suppressed_count < (int)(sizeof suppressed / sizeof suppressed[0]))
                suppressed[suppressed_count].tag = tag, suppressed[suppressed_count++].n = (unsigned char)n;
            int first, items;
            if (pc_frame_marker && pc_frame_suppress && pc_frame_marker(tag, &first, &items))
                pc_frame_suppress(first, first + items); /* (its items are no longer drawn) */
            tag[0] &= 0x00FFFFFFu;
            ++count;
        }
        tag += 1 + n;
    }
    return count;
}

/* The runs placed at `head` whose markers lie in [lo, hi), turned into no-ops as pc_classic_suppress does. */
int pc_classic_suppress_linked(const unsigned* head, void* lo, void* hi)
{
    const void* placed[PLACED];
    int count = 0;
    unsigned frame = pc_vsync_count ? pc_vsync_count() : 0;
    if (!head)
        return 0;
    if (frame != suppressed_frame)
        suppressed_frame = frame, suppressed_count = 0;
    int made = pc_frame_markers_at ? pc_frame_markers_at(head, lo, hi, placed, PLACED) : 0;
    for (int i = 0; i < made; i++) {
        unsigned* tag = (unsigned*)placed[i];
        unsigned n = tag[0] >> 24;
        int first, items;
        if (n && !mode_only(tag)) {
            if (suppressed_count < (int)(sizeof suppressed / sizeof suppressed[0]))
                suppressed[suppressed_count].tag = tag, suppressed[suppressed_count++].n = (unsigned char)n;
            if (pc_frame_marker && pc_frame_suppress && pc_frame_marker(tag, &first, &items))
                pc_frame_suppress(first, first + items);
            tag[0] &= 0x00FFFFFFu;
            ++count;
        }
    }
    return count;
}

/* ---- fields ---- */

static const char* const FIELD_NAMES[PC_CLASSIC_FIELDS] = { "count", "length", "code", "colour", "xy", "uv", "clut",
    "tpage", "wh", "mode", "anchor", "word" };
const char* pc_classic_field_name(int field)
{
    return field >= 0 && field < PC_CLASSIC_FIELDS ? FIELD_NAMES[field] : "";
}

/* What each word of a packet is: its field, and for words that carry two
 * (a texel pair with the CLUT or the page) the field of the upper half. */
typedef struct {
    signed char lo, hi; /* hi -1: the whole word is lo */
} word_kind;

/* A packet may hold several GP0 commands (the game's sprites: a draw mode,
 * then the sprite); each word's field follows its command. The main command
 * (the first that draws) goes to *main (its word index), -1: none. */
static int layout_main(const pc_classic_packet* p, word_kind* k, int max, int* main)
{
    int n = 0, i = 0;
    if (main)
        *main = -1;
#define PUT(a, b)                                                                                                      \
    do {                                                                                                               \
        if (n < max)                                                                                                   \
            k[n].lo = (signed char)(a), k[n].hi = (signed char)(b);                                                    \
        ++n;                                                                                                           \
    } while (0)
    while (i < p->words && i < PC_CLASSIC_PACKET_WORDS) {
        unsigned c = p->w[i] >> 24;
        int start = n;
        if (main && *main < 0 && ((c >= 0x20 && c < 0x80) || c == 0x02))
            *main = i;
        if (c >= 0x20 && c < 0x40) { /* polygons */
            int verts = c & 8 ? 4 : 3, tex = c & 4, shade = c & 0x10;
            PUT(PC_CLASSIC_FIELD_COLOUR, PC_CLASSIC_FIELD_CODE);
            for (int v = 0; v < verts; v++) {
                if (shade && v)
                    PUT(PC_CLASSIC_FIELD_COLOUR, -1);
                PUT(PC_CLASSIC_FIELD_XY, -1);
                if (tex)
                    PUT(PC_CLASSIC_FIELD_UV, v == 0 ? PC_CLASSIC_FIELD_CLUT : v == 1 ? PC_CLASSIC_FIELD_TPAGE : -1);
            }
        } else if (c >= 0x40 && c < 0x60) { /* lines; a polyline runs to its terminator */
            int shade = c & 0x10, poly = c & 8, points = 0, colour = 0;
            PUT(PC_CLASSIC_FIELD_COLOUR, PC_CLASSIC_FIELD_CODE);
            for (int j = i + 1; j < p->words; j++) {
                if (poly && points >= 2 && (p->w[j] & 0xF000F000u) == 0x50005000u) {
                    PUT(PC_CLASSIC_FIELD_WORD, -1);
                    break;
                }
                PUT(colour ? PC_CLASSIC_FIELD_COLOUR : PC_CLASSIC_FIELD_XY, -1);
                if (!colour)
                    ++points;
                colour = !colour && shade; /* (Gouraud: a colour before each point after the first) */
                if (!poly && points == 2)
                    break;
            }
        } else if (c >= 0x60 && c < 0x80) { /* rectangles: tiles and sprites */
            PUT(PC_CLASSIC_FIELD_COLOUR, PC_CLASSIC_FIELD_CODE);
            PUT(PC_CLASSIC_FIELD_XY, -1);
            if (c & 4)
                PUT(PC_CLASSIC_FIELD_UV, PC_CLASSIC_FIELD_CLUT);
            if (((c >> 3) & 3) == 0)
                PUT(PC_CLASSIC_FIELD_WH, -1);
        } else if (c >= 0xE1 && c <= 0xE6) {
            PUT(PC_CLASSIC_FIELD_MODE, -1);
        } else if (c == 0x02) {
            PUT(PC_CLASSIC_FIELD_COLOUR, PC_CLASSIC_FIELD_CODE);
            PUT(PC_CLASSIC_FIELD_XY, -1);
            PUT(PC_CLASSIC_FIELD_WH, -1);
        } else {
            while (i + (n - start) < p->words)
                PUT(PC_CLASSIC_FIELD_WORD, -1);
        }
        i += n - start;
    }
#undef PUT
    return n;
}
static int layout(const pc_classic_packet* p, word_kind* k, int max) { return layout_main(p, k, max, NULL); }

static int field_of(const pc_classic_packet* p, int word, unsigned a, unsigned b)
{
    word_kind k[PC_CLASSIC_PACKET_WORDS];
    int n = layout(p, k, PC_CLASSIC_PACKET_WORDS);
    if (word < 0 || word >= n)
        return PC_CLASSIC_FIELD_WORD;
    if (k[word].hi >= 0 && ((a ^ b) & 0xFFFF0000u) && !((a ^ b) & 0xFFFFu))
        return k[word].hi;
    if (k[word].hi == PC_CLASSIC_FIELD_CODE && !((a ^ b) & 0xFFFFFFu))
        return PC_CLASSIC_FIELD_CODE;
    return k[word].lo;
}
int pc_classic_field(const pc_classic_packet* p, int word) { return field_of(p, word, 0, 0); }

int pc_classic_compare(const pc_classic_packet* game, int game_count, const pc_classic_packet* lua, int lua_count,
    pc_classic_diff* diff)
{
    pc_classic_diff d = { -1, 0, -1, 0, 0, 0 };
    int n = game_count < lua_count ? game_count : lua_count;
    for (int i = 0; i < n; i++) {
        const pc_classic_packet *a = &game[i], *b = &lua[i];
        int field = -1, word = -1;
        unsigned x = 0, y = 0;
        if (a->words != b->words) {
            field = PC_CLASSIC_FIELD_LENGTH, x = a->words, y = b->words;
        } else {
            for (int w = 0; w < a->words && w < PC_CLASSIC_PACKET_WORDS; w++)
                if (a->w[w] != b->w[w]) {
                    int f = field_of(a, w, a->w[w], b->w[w]);
                    d.fields |= 1u << f;
                    if (field < 0)
                        field = f, word = w, x = a->w[w], y = b->w[w];
                }
            if (field < 0 && a->anchor != b->anchor)
                field = PC_CLASSIC_FIELD_ANCHOR, x = (unsigned)a->anchor, y = (unsigned)b->anchor;
            else if (a->anchor != b->anchor)
                d.fields |= 1u << PC_CLASSIC_FIELD_ANCHOR;
        }
        if (field < 0)
            continue;
        d.fields |= 1u << field;
        if (d.index < 0)
            d.index = i, d.field = field, d.word = word, d.game = x, d.lua = y;
    }
    if (game_count != lua_count) {
        d.fields |= 1u << PC_CLASSIC_FIELD_COUNT;
        if (d.index < 0)
            d.index = n, d.field = PC_CLASSIC_FIELD_COUNT, d.word = -1, d.game = (unsigned)game_count,
            d.lua = (unsigned)lua_count;
    }
    if (diff)
        *diff = d;
    return d.index >= 0;
}

/* ---- JSON ---- */

typedef struct {
    char* out;
    int size, used;
} sink;
static void put(sink* s, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(sink* s, const char* fmt, ...)
{
    va_list ap;
    if (s->used >= s->size - 1)
        return;
    va_start(ap, fmt);
    int n = vsnprintf(s->out + s->used, (size_t)(s->size - s->used), fmt, ap);
    va_end(ap);
    s->used = n < 0 ? s->size - 1 : s->used + n >= s->size ? s->size - 1 : s->used + n;
}

static const char* kind_word(unsigned c, int words)
{
    static const char* const polys[8] = { "poly_f3", "poly_ft3", "poly_f4", "poly_ft4", "poly_g3", "poly_gt3",
        "poly_g4", "poly_gt4" };
    if (!words)
        return "nop";
    if (c >= 0x20 && c < 0x40)
        return polys[((c & 0x10) >> 2) | ((c & 8) >> 2) | ((c & 4) >> 2)];
    if (c >= 0x40 && c < 0x60)
        return c & 8 ? "polyline" : "line";
    if (c >= 0x60 && c < 0x80)
        return c & 4 ? "sprite" : "tile";
    switch (c) {
    case 0xE1: return "mode";
    case 0xE2: return "texture_window";
    case 0xE3: case 0xE4: return "area";
    case 0xE5: return "offset";
    case 0xE6: return "mask";
    case 0x02: return "fill";
    }
    return "other";
}

int pc_classic_packets_json(const pc_classic_packet* p, int count, char* out, int size)
{
    sink s = { out, size, 0 };
    unsigned page = 0;
    if (size > 0)
        out[0] = 0;
    put(&s, "[");
    for (int i = 0; i < count; i++) {
        const pc_classic_packet* k = &p[i];
        word_kind f[PC_CLASSIC_PACKET_WORDS];
        int m, n = layout_main(k, f, PC_CLASSIC_PACKET_WORDS, &m);
        unsigned c = !k->words ? 0 : m >= 0 ? k->w[m] >> 24 : k->w[0] >> 24;
        int uv0[2] = { -1, -1 }, uv1[2] = { -1, -1 }, has_uv = 0;
        unsigned clut = 0;
        put(&s, "%s{\"i\":%d,\"at\":%u,\"code\":\"0x%02x\",\"kind\":\"%s\",\"anchor\":%d,\"words\":[", i ? "," : "", i,
            k->at, c, kind_word(c, k->words), k->anchor);
        for (int w = 0; w < k->words; w++)
            put(&s, "%s\"0x%08x\"", w ? "," : "", k->w[w]);
        put(&s, "]");
        for (int w = 0; w < n && w < k->words; w++)
            if (f[w].lo == PC_CLASSIC_FIELD_MODE && (k->w[w] >> 24) == 0xE1 && (m < 0 || w < m))
                page = k->w[w] & 0x1FF;
        put(&s, ",\"xy\":[");
        for (int w = 0, first = 1; w < n && w < k->words; w++)
            if (f[w].lo == PC_CLASSIC_FIELD_XY) {
                int x = (int16_t)(k->w[w] & 0xFFFF), y = (int16_t)(k->w[w] >> 16);
                put(&s, "%s[%d,%d]", first ? "" : ",", x, y);
                first = 0;
            }
        put(&s, "]");
        for (int w = 0; w < n && w < k->words; w++) {
            if (f[w].lo == PC_CLASSIC_FIELD_UV) {
                int u = (int)(k->w[w] & 0xFF), v = (int)(k->w[w] >> 8 & 0xFF);
                if (!has_uv)
                    uv0[0] = uv1[0] = u, uv0[1] = uv1[1] = v;
                uv0[0] = u < uv0[0] ? u : uv0[0], uv0[1] = v < uv0[1] ? v : uv0[1];
                uv1[0] = u > uv1[0] ? u : uv1[0], uv1[1] = v > uv1[1] ? v : uv1[1];
                has_uv = 1;
                if (f[w].hi == PC_CLASSIC_FIELD_CLUT)
                    clut = k->w[w] >> 16;
                else if (f[w].hi == PC_CLASSIC_FIELD_TPAGE)
                    page = k->w[w] >> 16 & 0x1FF;
            } else if (f[w].lo == PC_CLASSIC_FIELD_WH) {
                put(&s, ",\"wh\":[%u,%u]", k->w[w] & 0xFFFF, k->w[w] >> 16);
                if (has_uv)
                    uv1[0] = uv0[0] + (int)(k->w[w] & 0xFFFF) - 1, uv1[1] = uv0[1] + (int)(k->w[w] >> 16) - 1;
            }
        }
        if (c >= 0x60 && c < 0x80 && ((c >> 3) & 3)) { /* fixed-size rectangles */
            int side = ((c >> 3) & 3) == 1 ? 1 : ((c >> 3) & 3) == 2 ? 8 : 16;
            if (has_uv)
                uv1[0] = uv0[0] + side - 1, uv1[1] = uv0[1] + side - 1;
        }
        if (m >= 0) {
            unsigned rgb = k->w[m] & 0xFFFFFF;
            put(&s, ",\"colour\":\"#%02x%02x%02x\",\"semi\":%s", rgb & 0xFF, rgb >> 8 & 0xFF, rgb >> 16 & 0xFF,
                c & 2 ? "true" : "false");
        }
        if (has_uv) {
            put(&s, ",\"uv\":[%d,%d,%d,%d],\"clut\":[%u,%u],\"tpage\":[%u,%u,%u]", uv0[0], uv0[1], uv1[0], uv1[1],
                (clut & 63) * 16, clut >> 6 & 511, (page & 15) * 64, (page >> 4 & 1) * 256, page >> 7 & 3);
            unsigned cp = pc_ui_text_glyph_at ? pc_ui_text_glyph_at(page, clut, uv0[0], uv0[1], uv1[0], uv1[1]) : 0;
            if (cp >= 0x20 && cp < 0x7F && cp != '"' && cp != '\\')
                put(&s, ",\"glyph\":\"%c\"", (char)cp);
            else if (cp)
                put(&s, ",\"glyph\":\"U+%04X\"", cp);
        }
        put(&s, "}");
    }
    put(&s, "]");
    return s.used;
}

/* ---- capture and parity ---- */

typedef struct {
    pc_classic_packet game[PC_CLASSIC_CAPTURE], lua[PC_CLASSIC_CAPTURE];
    int game_count, lua_count, allocated;
    unsigned game_vsync, lua_vsync;
    char text[32];
    unsigned long long frames, matched, mismatched, skipped;
    unsigned long long field_counts[PC_CLASSIC_FIELDS];
    int has_first;
    pc_classic_diff first;
    unsigned first_vsync;
    char first_text[32];
    pc_classic_packet first_game, first_lua; /* the differing packets */
    int first_game_ok, first_lua_ok;
    char skip_why[64];
} kind_state;
static kind_state kinds[PC_CLASSIC_KINDS] __attribute__((section(".data.rood_host")));
static int parity __attribute__((section(".data.rood_host"))) = -1, capturing __attribute__((section(".data.rood_host")));

static int dev_mode(void)
{
    const char* rpc = getenv("ROOD_RPC");
    const char* dev = getenv("ROOD_DEV");
    return (rpc && *rpc) || (dev && !strcmp(dev, "1"));
}
int pc_classic_parity_on(void)
{
    if (parity < 0) {
        const char* v = getenv("ROOD_CLASSIC_PARITY");
        parity = v && !strcmp(v, "1") && dev_mode();
    }
    return parity;
}
void pc_classic_parity_set(int on) { parity = on && dev_mode(); }
int pc_classic_capturing(void) { return capturing || pc_classic_parity_on(); }
void pc_classic_capture_on(void) { capturing = 1; }

static void copy_text(char* out, size_t size, const char* text)
{
    snprintf(out, size, "%s", text ? text : "");
    for (char* c = out; *c; c++)
        if (*c == '"' || *c == '\\' || (unsigned char)*c < 0x20)
            *c = '?';
}

void pc_classic_capture_game(int kind, const pc_classic_packet* p, int count, unsigned vsync, const char* text)
{
    if (kind <= 0 || kind >= PC_CLASSIC_KINDS)
        return;
    kind_state* k = &kinds[kind];
    if (count > PC_CLASSIC_CAPTURE)
        count = PC_CLASSIC_CAPTURE;
    memcpy(k->game, p, sizeof *p * (size_t)count);
    k->game_count = count;
    k->game_vsync = vsync;
    copy_text(k->text, sizeof k->text, text);
}

void pc_classic_capture_allocated(int kind, int count)
{
    if (kind > 0 && kind < PC_CLASSIC_KINDS)
        kinds[kind].allocated = count;
}

/* A packet list as the GPU takes it: one packet to a command, a draw mode or texture window set again to what it
 * already is left out, and the words that do nothing (GP0 00 and 03) too. How the game packs its packets (a draw
 * mode and a sprite in one, one draw mode for several sprites) and how draw items lower to them (a draw mode before
 * each flat item) are then the same list. A packet keeps the anchor of the packet its words came from. */
#define CANON_MAX (PC_CLASSIC_CAPTURE * 4)
static int canonicalise(const pc_classic_packet* in, int n, pc_classic_packet* out, int max)
{
    int m = 0;
    long mode = -1, window = -1;
    for (int k = 0; k < n; k++) {
        const pc_classic_packet* p = &in[k];
        int i = 0, words = p->words < PC_CLASSIC_PACKET_WORDS ? p->words : PC_CLASSIC_PACKET_WORDS;
        while (i < words) {
            unsigned c = p->w[i] >> 24;
            int len = words - i;
            if (c == 0xE1 || c == 0xE2 || (c >= 0xE3 && c <= 0xE6) || c == 0 || c == 3 || c == 1 || c == 2 || c == 0x80)
                len = c == 2 ? 3 : c == 0x80 ? 4 : 1;
            else if (c >= 0x20 && c < 0x40)
                len = ((c & 0x10) ? (c & 8 ? 4 : 3) : 1) + (c & 8 ? 4 : 3) + ((c & 4) ? (c & 8 ? 4 : 3) : 0);
            else if (c == 0x40 || c == 0x42)
                len = 3;
            else if (c == 0x50 || c == 0x52)
                len = 4;
            else if (c >= 0x60 && c < 0x80)
                len = 2 + ((c & 4) ? 1 : 0) + (((c >> 3) & 3) == 0 ? 1 : 0);
            if (len > words - i)
                len = words - i;
            if (c == 0 || c == 3) {
                i += len;
                continue;
            }
            if ((c == 0xE1 && mode == (long)p->w[i]) || (c == 0xE2 && window == (long)p->w[i])) {
                i += len;
                continue;
            }
            if (c == 0xE1)
                mode = (long)p->w[i];
            else if (c == 0xE2)
                window = (long)p->w[i];
            else if ((c & 0xE4) == 0x24 && mode >= 0 && len > ((c & 0x10) ? 5 : 4)) /* (a textured polygon's page is the mode's low bits after it) */
                mode = (long)((mode & ~0x1FFL) | (p->w[i + ((c & 0x10) ? 5 : 4)] >> 16 & 0x1FF));
            if (m < max) {
                pc_classic_packet* q = &out[m++];
                memset(q, 0, sizeof *q);
                q->words = (unsigned char)len;
                q->anchor = p->anchor;
                q->at = p->at;
                memcpy(q->w, p->w + i, (size_t)len * sizeof q->w[0]);
                normalise(q); /* (a claim's and the game's pads alike: the GPU reads neither) */
            }
            i += len;
        }
    }
    return m;
}

void pc_classic_parity_compare(int kind, const pc_classic_packet* lua, int count, unsigned vsync)
{
    if (kind <= 0 || kind >= PC_CLASSIC_KINDS)
        return;
    kind_state* k = &kinds[kind];
    pc_classic_diff d;
    if (count > PC_CLASSIC_CAPTURE)
        count = PC_CLASSIC_CAPTURE;
    memcpy(k->lua, lua, sizeof *lua * (size_t)count);
    k->lua_count = count;
    k->lua_vsync = vsync;
    ++k->frames;
    static pc_classic_packet canon_game[CANON_MAX] __attribute__((section(".data.rood_host"))), canon_lua[CANON_MAX] __attribute__((section(".data.rood_host")));
    int game_n = canonicalise(k->game, k->game_count, canon_game, CANON_MAX), lua_n = canonicalise(lua, count, canon_lua, CANON_MAX);
    if (!pc_classic_compare(canon_game, game_n, canon_lua, lua_n, &d)) {
        ++k->matched;
        return;
    }
    ++k->mismatched;
    for (int f = 0; f < PC_CLASSIC_FIELDS; f++)
        if (d.fields >> f & 1)
            ++k->field_counts[f];
    if (!k->has_first) {
        k->has_first = 1;
        k->first = d;
        k->first_vsync = vsync;
        copy_text(k->first_text, sizeof k->first_text, k->text);
        k->first_game_ok = d.index < game_n;
        k->first_lua_ok = d.index < lua_n;
        if (k->first_game_ok)
            k->first_game = canon_game[d.index];
        if (k->first_lua_ok)
            k->first_lua = canon_lua[d.index];
    }
}

void pc_classic_parity_skip(int kind, const char* why)
{
    if (kind <= 0 || kind >= PC_CLASSIC_KINDS)
        return;
    ++kinds[kind].skipped;
    copy_text(kinds[kind].skip_why, sizeof kinds[kind].skip_why, why);
}

void pc_classic_parity_reset(void)
{
    for (int i = 0; i < PC_CLASSIC_KINDS; i++) {
        kind_state* k = &kinds[i];
        k->frames = k->matched = k->mismatched = k->skipped = 0;
        memset(k->field_counts, 0, sizeof k->field_counts);
        k->has_first = 0;
        k->skip_why[0] = 0;
        k->lua_count = 0;
    }
}

int pc_classic_parity_json(char* out, int size)
{
    sink s = { out, size, 0 };
    put(&s, "{\"parity\":%s,\"kinds\":{", pc_classic_parity_on() ? "true" : "false");
    for (int i = 1, first = 1; i < PC_CLASSIC_KINDS; i++) {
        const kind_state* k = &kinds[i];
        if (!*KIND_NAMES[i])
            continue;
        put(&s, "%s\"%s\":{\"frames\":%llu,\"matched\":%llu,\"mismatched\":%llu,\"skipped\":%llu,\"fields\":{",
            first ? "" : ",", KIND_NAMES[i], k->frames, k->matched, k->mismatched, k->skipped);
        first = 0;
        for (int f = 0, any = 0; f < PC_CLASSIC_FIELDS; f++)
            if (k->field_counts[f]) {
                put(&s, "%s\"%s\":%llu", any ? "," : "", FIELD_NAMES[f], k->field_counts[f]);
                any = 1;
            }
        put(&s, "},\"skip\":\"%s\",\"captured\":%d,\"vsync\":%u,\"text\":\"%s\"", k->skip_why, k->game_count,
            k->game_vsync, k->text);
        if (k->has_first) {
            put(&s, ",\"first\":{\"vsync\":%u,\"index\":%d,\"field\":\"%s\",\"word\":%d,\"game\":\"0x%08x\","
                     "\"lua\":\"0x%08x\",\"text\":\"%s\",\"packets\":",
                k->first_vsync, k->first.index, FIELD_NAMES[k->first.field], k->first.word, k->first.game,
                k->first.lua, k->first_text);
            char json[2048];
            pc_classic_packet pair[2];
            int n = 0;
            if (k->first_game_ok)
                pair[n++] = k->first_game;
            if (k->first_lua_ok)
                pair[n++] = k->first_lua;
            pc_classic_packets_json(pair, n, json, sizeof json);
            put(&s, "%s,\"sides\":\"%s\"}", json,
                k->first_game_ok && k->first_lua_ok ? "game,lua" : k->first_game_ok ? "game" : "lua");
        }
        put(&s, "}");
    }
    put(&s, "}}");
    return s.used;
}

int pc_classic_packets_rpc(const char* name, char* out, int size)
{
    int kind = pc_classic_kind_of(name);
    if (!kind) {
        snprintf(out, (size_t)size, "unknown classic kind '%s' (status, chain, buff, damage, gauges, status_panel)",
            name ? name : "");
        return -1;
    }
    const kind_state* k = &kinds[kind];
    sink s = { out, size, 0 };
    capturing = 1; /* (from now on: the first call may find none yet) */
    put(&s, "{\"kind\":\"%s\",\"vsync\":%u,\"text\":\"%s\",\"count\":%d,\"allocated\":%d,\"packets\":",
        KIND_NAMES[kind], k->game_vsync, k->text, k->game_count, k->allocated);
    if (s.used < size - 1)
        s.used += pc_classic_packets_json(k->game, k->game_count, out + s.used, size - s.used);
    put(&s, ",\"lua_vsync\":%u,\"lua_count\":%d,\"lua\":", k->lua_vsync, k->lua_count);
    if (s.used < size - 1)
        s.used += pc_classic_packets_json(k->lua, k->lua_count, out + s.used, size - s.used);
    put(&s, "}");
    if (s.used >= size - 1) {
        snprintf(out, (size_t)size, "reply too long");
        return -1;
    }
    return s.used;
}

/* ---- immediate draws (classic_hook.h PC_CLASSIC_IMMEDIATE) ---- */

extern void pc_draw_packet(void* data, int chain) __attribute__((weak));                     /* boot_runtime.c */
extern void pc_vram_transfer(int x, int y, int w, int h, const void* p) __attribute__((weak)); /* boot_runtime.c: an upload */

static unsigned pixels_hash(const void* pixels, int w, int h)
{
    const unsigned char* b = pixels;
    unsigned hash = 2166136261u;
    for (long i = 0, n = pixels && w > 0 && h > 0 ? (long)w * h * 2 : 0; i < n; i++)
        hash = (hash ^ b[i]) * 16777619u;
    return hash;
}
void pc_classic_immediate_upload_entry(pc_classic_packet* out, int x, int y, int w, int h, const void* pixels)
{
    memset(out, 0, sizeof *out);
    out->words = 4;
    out->w[0] = 0xA0000000u;
    out->w[1] = (unsigned)(x & 0xFFFF) | (unsigned)(y & 0xFFFF) << 16;
    out->w[2] = (unsigned)(w & 0xFFFF) | (unsigned)(h & 0xFFFF) << 16;
    out->w[3] = pixels_hash(pixels, w, h);
}
void pc_classic_immediate_read_entry(pc_classic_packet* out, int x, int y, int w, int h)
{
    memset(out, 0, sizeof *out);
    out->words = 3;
    out->w[0] = 0xC0000000u;
    out->w[1] = (unsigned)(x & 0xFFFF) | (unsigned)(y & 0xFFFF) << 16;
    out->w[2] = (unsigned)(w & 0xFFFF) | (unsigned)(h & 0xFFFF) << 16;
}

static struct {
    int rect[4];
    unsigned short pixels[1024];
} image_buffer;
unsigned short* pc_classic_image_buffer(int** rect)
{
    *rect = image_buffer.rect;
    return image_buffer.pixels;
}

/* MENUF's calls this frame (classic_hook.h pc_classic_menuf; hud_bridge.c pc_hud_menuf copies them here, out of the
 * save state's sections: the Lua side reads them as the element's). */
static pc_classic_menuf menuf_calls __attribute__((section(".data.rood_host")));
pc_classic_menuf* pc_classic_menuf_calls(void) { return &menuf_calls; }

#define HELD_POOL (160 * 1024) /* bytes of held or kept uploads (a CLUT row is 512; MENUF's three TIMs 32,640 each) */
static struct {
    int open, hold, held_ok, keep, count, pool_used;
    pc_classic_packet list[PC_CLASSIC_CAPTURE];
    int pixels_at[PC_CLASSIC_CAPTURE]; /* an upload's pixels in the pool (kept or held), -1 none */
    struct {
        int upload, x, y, w, h, at; /* upload: pixels at pool + at; else a packet: raw (its tag, then words) */
        unsigned raw[PC_CLASSIC_PACKET_WORDS];
    } held[PC_CLASSIC_CAPTURE];
    int held_count;
    unsigned char pool[HELD_POOL];
} rec;

static void held_do(int i)
{
    if (rec.held[i].upload) {
        if (pc_vram_transfer)
            pc_vram_transfer(rec.held[i].x, rec.held[i].y, rec.held[i].w, rec.held[i].h, rec.pool + rec.held[i].at);
    } else if (pc_draw_packet)
        pc_draw_packet(rec.held[i].raw, 0);
}
/* Too much to hold: what is held done now, the rest of the range at once (the claim may not draw it). */
static void hold_give_up(void)
{
    for (int i = 0; i < rec.held_count; i++)
        held_do(i);
    rec.held_count = 0;
    rec.hold = 0;
    rec.held_ok = 0;
}

/* The arena a claim's immediate draw makes its packets in (hud_bridge.c immediate_packets: vs_scratch_menu()->primitiveCursor pointed here
 * while it draws, then given back): not the game's primitive buffer, which the title does not keep (its file menu
 * draws from a buffer of its own; vs_scratch_menu()->primitiveCursor is whatever the last screen left), and not game state (this unit's
 * statics are not saved). Below 4 GB (the executable is not PIE): a guest pointer may hold it. */
static unsigned immediate_arena[PC_CLASSIC_IMMEDIATE_ARENA_WORDS] __attribute__((aligned(16)));
void* pc_classic_immediate_arena(void) { return immediate_arena; }

void pc_classic_immediate_open(int hold)
{
    rec.open = 1;
    rec.hold = hold;
    rec.held_ok = 1;
    rec.keep = 0;
    rec.count = rec.held_count = rec.pool_used = 0;
}
void pc_classic_immediate_keep(void) { rec.keep = 1; }
int pc_classic_immediate_uploads(void)
{
    int k, n = 0;
    for (k = 0; k < rec.count; ++k)
        n += rec.list[k].words == 4 && rec.list[k].w[0] == 0xA0000000u;
    return n;
}
const void* pc_classic_immediate_upload(int i, int* x, int* y, int* w, int* h)
{
    int k, n = 0;
    for (k = 0; k < rec.count; ++k) {
        const pc_classic_packet* p = &rec.list[k];
        if (p->words != 4 || p->w[0] != 0xA0000000u)
            continue;
        if (n++ != i)
            continue;
        *x = (int)(p->w[1] & 0xFFFF), *y = (int)(p->w[1] >> 16);
        *w = (int)(p->w[2] & 0xFFFF), *h = (int)(p->w[2] >> 16);
        return rec.pixels_at[k] >= 0 ? rec.pool + rec.pixels_at[k] : NULL;
    }
    return NULL;
}

int pc_classic_immediate_draw(const void* packet)
{
    if (!rec.open)
        return 0;
    const unsigned* p = packet;
    int n = (int)(p[0] >> 24);
    if (n > PC_CLASSIC_PACKET_WORDS - 1)
        n = PC_CLASSIC_PACKET_WORDS - 1;
    if (n && rec.count < PC_CLASSIC_CAPTURE) {
        pc_classic_packet* k = &rec.list[rec.count];
        rec.pixels_at[rec.count] = -1;
        memset(k, 0, sizeof *k);
        k->words = (unsigned char)n;
        k->at = (unsigned short)rec.count;
        memcpy(k->w, p + 1, sizeof k->w[0] * (size_t)n);
        rec.count++;
    }
    if (!rec.hold)
        return 0;
    if (rec.held_count == PC_CLASSIC_CAPTURE) {
        hold_give_up();
        return 0;
    }
    rec.held[rec.held_count].upload = 0;
    memset(rec.held[rec.held_count].raw, 0, sizeof rec.held[0].raw);
    rec.held[rec.held_count].raw[0] = (unsigned)n << 24;
    memcpy(rec.held[rec.held_count].raw + 1, p + 1, sizeof p[0] * (size_t)n);
    rec.held_count++;
    return 1;
}

int pc_classic_immediate_load(int x, int y, int w, int h, const void* pixels)
{
    if (!rec.open)
        return 0;
    long bytes = w > 0 && h > 0 ? (long)w * h * 2 : 0;
    int at = -1;
    if ((rec.hold || rec.keep) && pixels && rec.pool_used + bytes <= HELD_POOL) { /* (kept: a claim's d.image_load) */
        at = rec.pool_used;
        memcpy(rec.pool + at, pixels, (size_t)bytes);
        rec.pool_used += (int)((bytes + 3) & ~3L);
    }
    if (rec.count < PC_CLASSIC_CAPTURE) {
        rec.pixels_at[rec.count] = at;
        pc_classic_immediate_upload_entry(&rec.list[rec.count++], x, y, w, h, pixels);
    }
    if (!rec.hold)
        return 0;
    if (rec.held_count == PC_CLASSIC_CAPTURE || at < 0) {
        hold_give_up();
        return 0;
    }
    rec.held[rec.held_count].upload = 1;
    rec.held[rec.held_count].x = x, rec.held[rec.held_count].y = y;
    rec.held[rec.held_count].w = w, rec.held[rec.held_count].h = h;
    rec.held[rec.held_count].at = at;
    rec.held_count++;
    return 1;
}

void pc_classic_immediate_store(int x, int y, int w, int h)
{
    if (rec.open && rec.count < PC_CLASSIC_CAPTURE) {
        rec.pixels_at[rec.count] = -1;
        pc_classic_immediate_read_entry(&rec.list[rec.count++], x, y, w, h);
    }
}

int pc_classic_immediate_close(const pc_classic_packet** out)
{
    rec.open = 0;
    *out = rec.list;
    return rec.count;
}

int pc_classic_immediate_held(void) { return rec.hold && rec.held_ok; }

void pc_classic_immediate_release(int replay)
{
    for (int i = 0; replay && i < rec.held_count; i++)
        held_do(i);
    rec.held_count = 0;
    rec.hold = 0;
}
