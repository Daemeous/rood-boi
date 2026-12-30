/* The classic captures and the parity gate (classic_parity.h; plan
 * pc/docs/plans/2026-10-20-classic-ui-in-lua.md §3). */
#include "classic_parity.h"
#include "classic_records.h"
#include "../draw_items.h" /* (an item's own anchor) */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* draw_items.c: typed draw items placed in a table by marker packets (pc_frame_place); the walker takes them where the marker is.
 * Weak: classic_parity_probe has its own. */
extern int pc_frame_marker(const unsigned* packet, int* first, int* count) __attribute__((weak));
extern int pc_frame_order(int first, int count, int unplaced, int* out, int max) __attribute__((weak));
extern const pc_item* pc_frame_view_item(int index) __attribute__((weak));
extern int pc_frame_suppress(int first, int end) __attribute__((weak));
extern int pc_frame_markers_at(const void* entry, const void* lo, const void* hi, const void** out, int max) __attribute__((weak));
extern const void* pc_frame_item_key(int index) __attribute__((weak));
extern pc_view_placement pc_frame_item_placement(const pc_item* item) __attribute__((weak));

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

/* Items' records in drawing order, placed by the marker `tag` (where it lies in the range from `lo`), or by none (the unplaced items of a
 * site's range). `made`: a draw at once's run, drawn in the order its items were made (draw_items.c kept runs), not by depth as a run's
 * (pc_frame_order). The records are made while the items live. A site's own items may be placed after it (a minimap's on its layer, a
 * text box's by its table), so their records name the item, for the anchor alone (resolve); a draw at once's items are given back with its
 * run, before the frame's comparisons are made, so theirs name none. */
#define ITEM_RUN 8192
static void item_run(const pc_classic_walker* walker, const unsigned* tag, const void* lo, int first, int count, int unplaced, int made,
    pc_classic_list* out)
{
    static int order[ITEM_RUN] __attribute__((section(".data.rood_host")));
    int n = 0;
    if (!pc_frame_view_item)
        return;
    if (made) {
        for (int k = 0; k < count && n < ITEM_RUN; k++) {
            const pc_item* it = pc_frame_view_item(first + k);
            if (it && (!unplaced || !(it->flags & PC_ITEM_PLACED)))
                order[n++] = first + k;
        }
    } else if (pc_frame_order)
        n = pc_frame_order(first, count, unplaced, order, ITEM_RUN);
    for (int k = 0; k < n; k++) {
        const pc_item* it = pc_frame_view_item(order[k]);
        if (!it)
            continue;
        /* An item supplies its placement. The walker's fallback handles unplaced shadow items. */
        const pc_view_geometry geometry = pc_frame_item_placement ? pc_frame_item_placement(it).geometry : PC_VIEW_UNPLACED;
        out->anchor = (signed char)(geometry != PC_VIEW_UNPLACED ? geometry
                : walker->anchor && pc_frame_item_key ? walker->anchor(pc_frame_item_key(order[k]), walker->user) : 0);
        out->at = (unsigned short)(tag ? ((const char*)tag - (const char*)lo) / 4 : 0);
        out->item1 = made ? 0 : order[k] + 1;
        pc_classic_item_records(it, out);
    }
    out->anchor = 0, out->at = 0, out->item1 = 0;
}
void pc_classic_walk_items(const pc_classic_walker* walker, int first, int end, int placed, pc_classic_list* out)
{
    if (end > first)
        item_run(walker, NULL, NULL, first, end - first, !placed, 0, out);
}
void pc_classic_walk_made(const pc_classic_walker* walker, int first, int end, pc_classic_list* out)
{
    if (end > first)
        item_run(walker, NULL, NULL, first, end - first, 1, 1, out);
}

/* The runs placed at an entry (the frame's tables hold no links: a screen is items placed at a slot, in the order the slot draws them). */
#define PLACED 256
void pc_classic_walk(const pc_classic_walker* walker, const unsigned* head, const void* lo, const void* hi, pc_classic_list* out)
{
    const void* placed[PLACED];
    int first, count;
    if (!walker || !head)
        return;
    int made = pc_frame_markers_at ? pc_frame_markers_at(head, lo, hi, placed, PLACED) : 0;
    for (int i = 0; i < made; i++)
        if (pc_frame_marker && pc_frame_marker(placed[i], &first, &count))
            item_run(walker, placed[i], lo, first, count, 0, 0, out);
}

/* The markers suppressed this frame: a site's range can enclose another's (the status panel's holds the gauges'), and a walk over the
 * outer range meets the inner one's markers with their length gone. */
#define MARKER_WORDS 3
extern unsigned pc_vsync_count(void) __attribute__((weak));
static const unsigned* suppressed[1024];
static int suppressed_count __attribute__((section(".data.rood_host")));
static unsigned suppressed_frame __attribute__((section(".data.rood_host")));

static int is_suppressed(const unsigned* tag)
{
    for (int i = suppressed_count - 1; i >= 0; i--)
        if (suppressed[i] == tag)
            return 1;
    return 0;
}
/* The marker at `tag` made a no-op, its items no longer drawn; 0 when it is no marker (or one no more). */
static int suppress(unsigned* tag)
{
    int first, count;
    if (!pc_frame_marker || !pc_frame_marker(tag, &first, &count))
        return 0;
    if (suppressed_count < (int)(sizeof suppressed / sizeof suppressed[0]))
        suppressed[suppressed_count++] = tag;
    if (pc_frame_suppress)
        pc_frame_suppress(first, first + count);
    tag[0] &= 0x00FFFFFFu;
    return 1;
}
static void suppress_frame(void)
{
    unsigned frame = pc_vsync_count ? pc_vsync_count() : 0;
    if (frame != suppressed_frame)
        suppressed_frame = frame, suppressed_count = 0;
}

int pc_classic_suppress(void* lo, void* hi)
{
    int count = 0;
    suppress_frame();
    for (unsigned* tag = lo; (void*)(tag + 1 + MARKER_WORDS) <= hi;) {
        const int made = suppress(tag);
        count += made;
        tag += made || is_suppressed(tag) ? 1 + MARKER_WORDS : 1; /* (a printer's tail: one word) */
    }
    return count;
}

/* The runs placed at `head` whose markers lie in [lo, hi), turned into no-ops as pc_classic_suppress does. */
int pc_classic_suppress_linked(const unsigned* head, void* lo, void* hi)
{
    const void* placed[PLACED];
    int count = 0;
    if (!head)
        return 0;
    suppress_frame();
    int made = pc_frame_markers_at ? pc_frame_markers_at(head, lo, hi, placed, PLACED) : 0;
    for (int i = 0; i < made; i++)
        count += suppress((unsigned*)placed[i]);
    return count;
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

/* ---- capture and parity ---- */

typedef struct {
    pc_classic_record game[PC_CLASSIC_CAPTURE], lua[PC_CLASSIC_CAPTURE]; /* the last capture of each side */
    int game_count, lua_count, game_lost;
    unsigned game_vsync, lua_vsync;
    char text[32];
    /* Compared as records (classic_records.h): matched, mismatched by field, the first difference with both records. */
    unsigned long long frames, matched, mismatched, skipped;
    unsigned long long field_counts[PC_CLASSIC_REC_FIELDS];
    int has_first, first_game_ok, first_lua_ok;
    pc_classic_record_diff first;
    unsigned first_vsync;
    char first_text[32];
    pc_classic_record first_game, first_lua; /* the differing records */
    char skip_why[64];
} kind_state;
static kind_state kinds[PC_CLASSIC_KINDS] __attribute__((section(".bss.rood_host")));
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

void pc_classic_capture_game(int kind, const pc_classic_list* made, unsigned vsync, const char* text)
{
    if (kind <= 0 || kind >= PC_CLASSIC_KINDS)
        return;
    kind_state* k = &kinds[kind];
    memcpy(k->game, made->out, sizeof k->game[0] * (size_t)made->n);
    k->game_count = made->n;
    k->game_lost = made->lost;
    k->game_vsync = vsync;
    copy_text(k->text, sizeof k->text, text);
}

/* A frame's comparisons wait for the frame's end (pc_classic_parity_frame_end, at the next pc_frame_begin): the game's items are placed by
 * their routine after its site (a minimap's on its layer, a text box's by its table), so their anchor is read where they are drawn. All
 * else is copied as it was captured: the claim's shadow items are given back after its draw, their anchor already the layer the settings
 * would give. A comparison whose frame was put back first (a state restored: pc_frame_serial moved) is dropped, not compared. */
#define PENDING 256
#define PENDING_RECORDS (PC_CLASSIC_CAPTURE * 32) /* (both sides') */
extern unsigned pc_frame_serial(void) __attribute__((weak));
static struct {
    int kind, game_at, game_n, lua_at, lua_n, lost;
    unsigned vsync, serial;
    char text[32];
} pending[PENDING] __attribute__((section(".bss.rood_host")));
static int pending_n, pending_records;
static pc_classic_record pending_record[PENDING_RECORDS] __attribute__((section(".bss.rood_host")));
static unsigned long long dropped[PC_CLASSIC_KINDS] __attribute__((section(".bss.rood_host")));

static void resolve(int i)
{
    kind_state* k = &kinds[pending[i].kind];
    pc_classic_record* game = pending_record + pending[i].game_at;
    const pc_classic_record* mine = pending_record + pending[i].lua_at;
    const int game_n = pending[i].game_n, lua_n = pending[i].lua_n;
    if (pc_frame_serial && pc_frame_serial() != pending[i].serial) {
        ++dropped[pending[i].kind];
        return;
    }
    for (int r = 0; r < game_n; r++) { /* (an item's anchor is its placement as it is now, when it has one) */
        const pc_item* it = game[r].item1 && pc_frame_view_item ? pc_frame_view_item(game[r].item1 - 1) : NULL;
        const pc_view_geometry placed = it && pc_frame_item_placement ? pc_frame_item_placement(it).geometry : PC_VIEW_UNPLACED;
        if (placed != PC_VIEW_UNPLACED)
            game[r].anchor = (signed char)placed;
    }
    pc_classic_record_diff d;
    int differ = pc_classic_record_compare(game, game_n, mine, lua_n, &d);
    if (pending[i].lost) { /* (a side with more records than a capture holds is not known to be the same) */
        if (!differ)
            d.index = game_n < lua_n ? game_n : lua_n, d.field = PC_CLASSIC_REC_FIELD_COUNT;
        d.fields |= 1u << PC_CLASSIC_REC_FIELD_COUNT, differ = 1;
    }
    if (!differ) {
        ++k->matched;
        return;
    }
    ++k->mismatched;
    for (int f = 0; f < PC_CLASSIC_REC_FIELDS; f++)
        if (d.fields >> f & 1)
            ++k->field_counts[f];
    if (!k->has_first) {
        k->has_first = 1, k->first = d, k->first_vsync = pending[i].vsync;
        copy_text(k->first_text, sizeof k->first_text, pending[i].text);
        k->first_game_ok = d.index < game_n, k->first_lua_ok = d.index < lua_n;
        if (k->first_game_ok)
            k->first_game = game[d.index];
        if (k->first_lua_ok)
            k->first_lua = mine[d.index];
    }
}
/* draw_items.c pc_frame_begin, before the frame's items are given up: the frame's comparisons made. */
void pc_classic_parity_frame_end(void)
{
    for (int i = 0; i < pending_n; i++)
        resolve(i);
    pending_n = pending_records = 0;
}

void pc_classic_parity_compare(int kind, const pc_classic_list* lua, unsigned vsync)
{
    if (kind <= 0 || kind >= PC_CLASSIC_KINDS)
        return;
    kind_state* k = &kinds[kind];
    memcpy(k->lua, lua->out, sizeof k->lua[0] * (size_t)lua->n);
    k->lua_count = lua->n;
    k->lua_vsync = vsync;
    ++k->frames; /* (counted as the frame is captured: matched or mismatched where it is compared, or dropped) */
    if (pending_n == PENDING || pending_records + k->game_count + lua->n > PENDING_RECORDS)
        pc_classic_parity_frame_end(); /* (a frame of more comparisons than they hold: those so far made now) */
    const int i = pending_n++;
    pending[i].kind = kind, pending[i].vsync = vsync, pending[i].serial = pc_frame_serial ? pc_frame_serial() : 0;
    pending[i].lost = k->game_lost || lua->lost;
    copy_text(pending[i].text, sizeof pending[i].text, k->text);
    pending[i].game_at = pending_records, pending[i].game_n = k->game_count;
    memcpy(pending_record + pending_records, k->game, sizeof k->game[0] * (size_t)k->game_count);
    pending_records += k->game_count;
    pending[i].lua_at = pending_records, pending[i].lua_n = lua->n;
    memcpy(pending_record + pending_records, lua->out, sizeof lua->out[0] * (size_t)lua->n);
    pending_records += lua->n;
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
    pending_n = pending_records = 0;
    memset(dropped, 0, sizeof dropped);
}

int pc_classic_parity_json(char* out, int size)
{
    sink s = { out, size, 0 };
    put(&s, "{\"parity\":%s,\"kinds\":{", pc_classic_parity_on() ? "true" : "false");
    for (int i = 1, first = 1; i < PC_CLASSIC_KINDS; i++) {
        const kind_state* k = &kinds[i];
        if (!*KIND_NAMES[i])
            continue;
        put(&s, "%s\"%s\":{\"frames\":%llu,\"matched\":%llu,\"mismatched\":%llu,\"skipped\":%llu,\"dropped\":%llu,\"fields\":{",
            first ? "" : ",", KIND_NAMES[i], k->frames, k->matched, k->mismatched, k->skipped, dropped[i]);
        first = 0;
        for (int f = 0, any = 0; f < PC_CLASSIC_REC_FIELDS; f++)
            if (k->field_counts[f]) {
                put(&s, "%s\"%s\":%llu", any ? "," : "", pc_classic_record_field_name(f), k->field_counts[f]);
                any = 1;
            }
        put(&s, "},\"skip\":\"%s\",\"captured\":%d,\"vsync\":%u,\"text\":\"%s\"", k->skip_why, k->game_count,
            k->game_vsync, k->text);
        if (k->has_first) {
            char json[2048];
            pc_classic_record pair[2];
            int n = 0;
            if (k->first_game_ok)
                pair[n++] = k->first_game;
            if (k->first_lua_ok)
                pair[n++] = k->first_lua;
            pc_classic_records_json(pair, n, json, sizeof json);
            put(&s, ",\"first\":{\"vsync\":%u,\"index\":%d,\"field\":\"%s\",\"text\":\"%s\",\"records\":%s,\"sides\":\"%s\"}",
                k->first_vsync, k->first.index, pc_classic_record_field_name(k->first.field), k->first_text, json,
                k->first_game_ok && k->first_lua_ok ? "game,lua" : k->first_game_ok ? "game" : "lua");
        }
        put(&s, "}");
    }
    put(&s, "}}");
    return s.used;
}

int pc_classic_items_rpc(const char* name, char* out, int size)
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
    put(&s, "{\"kind\":\"%s\",\"vsync\":%u,\"text\":\"%s\",\"count\":%d,\"records\":", KIND_NAMES[kind], k->game_vsync, k->text, k->game_count);
    if (s.used < size - 1)
        s.used += pc_classic_records_json(k->game, k->game_count, out + s.used, size - s.used);
    put(&s, ",\"lua_vsync\":%u,\"lua_count\":%d,\"lua\":", k->lua_vsync, k->lua_count);
    if (s.used < size - 1)
        s.used += pc_classic_records_json(k->lua, k->lua_count, out + s.used, size - s.used);
    put(&s, "}");
    if (s.used >= size - 1) {
        snprintf(out, (size_t)size, "reply too long");
        return -1;
    }
    return s.used;
}

/* ---- immediate draws (classic_hook.h PC_CLASSIC_IMMEDIATE) ---- */

extern void pc_frame_kept_run(int first, int end) __attribute__((weak));  /* draw_items.c: a held draw at once let go */
extern void pc_frame_kept_drop(int first, int end) __attribute__((weak));
extern void pc_vram_transfer(int x, int y, int w, int h, const void* p) __attribute__((weak)); /* boot_runtime.c: an upload */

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

#define HELD 512 /* draws and uploads held a range */
#define HELD_POOL (160 * 1024) /* bytes of held or kept uploads (a CLUT row is 512; MENUF's three TIMs 32,640 each) */
static struct {
    int open, site, hold, held_ok, keep, pool_used; /* site: the claim's kind (classic_parity.h pc_classic_kind_name) */
    pc_classic_list made;                /* the range's records, in record */
    pc_classic_record record[PC_CLASSIC_CAPTURE];
    int pixels_at[PC_CLASSIC_CAPTURE]; /* an upload's pixels in the pool (kept or held), -1 none */
    struct {
        int upload, x, y, w, h, at; /* upload: pixels at pool + at; else the draw at once's items [x, w) (draw_items.c) */
    } held[HELD];
    int held_count;
    unsigned char pool[HELD_POOL];
} rec;

static void held_do(int i)
{
    if (rec.held[i].upload) {
        if (pc_vram_transfer)
            pc_vram_transfer(rec.held[i].x, rec.held[i].y, rec.held[i].w, rec.held[i].h, rec.pool + rec.held[i].at);
    } else if (pc_frame_kept_run)
        pc_frame_kept_run(rec.held[i].x, rec.held[i].w);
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

void pc_classic_immediate_open(int site, int hold)
{
    rec.open = 1;
    rec.site = site;
    rec.hold = hold;
    rec.held_ok = 1;
    rec.keep = 0;
    rec.made = pc_classic_list_of(rec.record, PC_CLASSIC_CAPTURE);
    rec.held_count = rec.pool_used = 0;
}
void pc_classic_immediate_keep(void) { rec.keep = 1; }
int pc_classic_immediate_uploads(void)
{
    int n = 0;
    for (int k = 0; k < rec.made.n; ++k)
        n += rec.record[k].prim == PC_CLASSIC_REC_UPLOAD;
    return n;
}
const void* pc_classic_immediate_upload(int i, int* x, int* y, int* w, int* h)
{
    for (int k = 0, n = 0; k < rec.made.n; ++k) {
        const pc_classic_record* r = &rec.record[k];
        if (r->prim != PC_CLASSIC_REC_UPLOAD || n++ != i)
            continue;
        *x = r->x[0], *y = r->y[0], *w = r->w, *h = r->h;
        return rec.pixels_at[k] >= 0 ? rec.pool + rec.pixels_at[k] : NULL;
    }
    return NULL;
}

/* A game's draw at once, as its items [first, end) (draw_items.c immediate_kept, before they are placed): its records
 * captured, and held back when the claim holds the game's drawing (1: draw_items.c leaves them to the release). */
int pc_classic_immediate_items(int first, int end)
{
    if (!rec.open)
        return 0;
    const pc_classic_walker guest = pc_classic_guest();
    pc_classic_walk_made(&guest, first, end, &rec.made);
    if (!rec.hold)
        return 0;
    if (rec.held_count == HELD) {
        hold_give_up();
        return 0;
    }
    rec.held[rec.held_count].upload = 0;
    rec.held[rec.held_count].x = first, rec.held[rec.held_count].w = end;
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
    if (rec.made.n < rec.made.max)
        rec.pixels_at[rec.made.n] = at;
    pc_classic_upload_record(&rec.made, x, y, w, h, pixels);
    if (!rec.hold)
        return 0;
    if (rec.held_count == HELD || at < 0) {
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
    if (rec.open)
        pc_classic_read_record(&rec.made, x, y, w, h);
}

const pc_classic_list* pc_classic_immediate_close(void)
{
    rec.open = 0;
    return &rec.made;
}

int pc_classic_immediate_held(void) { return rec.hold && rec.held_ok; }

/* draw_items.c, where the game frame closes: a range open there is a fault in our code (every site closes in the call that opened it,
 * on every way out; the items it holds are given back with the frame, so nothing of them can be drawn later). It is named, and fatal in
 * a test run (ROOD_TEST=1); else logged once and the range ended, its held draws not done. */
void pc_classic_immediate_frame_close(void)
{
    static int said __attribute__((section(".data.rood_host")));
    static int test = -1;
    if (!rec.open && !rec.held_count)
        return;
    if (test < 0) {
        const char* env = getenv("ROOD_TEST");
        test = env && *env == '1';
    }
    if (!said++ || test)
        fprintf(stderr, "[classic] a claim's range open where the game frame closed: site %s (%d), %d held\n",
            pc_classic_kind_name(rec.site), rec.site, rec.held_count);
    if (test)
        abort();
    rec.open = rec.hold = rec.held_count = 0;
}
void pc_classic_immediate_release(int replay)
{
    for (int i = 0; i < rec.held_count; i++)
        if (replay)
            held_do(i);
        else if (!rec.held[i].upload && pc_frame_kept_drop) /* (the claim drew instead: the game's items left out) */
            pc_frame_kept_drop(rec.held[i].x, rec.held[i].w);
    rec.held_count = 0;
    rec.hold = 0;
}
