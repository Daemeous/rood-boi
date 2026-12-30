/* The parity gate's walker and comparison (pc/src/classic/classic_parity.c)
 * on synthetic draw items: a string printed as the game's raw printer does (a
 * sprite per glyph, one draw mode) placed at an ordering-table slot by a
 * marker; walked in drawing order as records (classic_records.h); the
 * emit-only suppression; the JSON dump; the whole gate from a capture to its
 * counters: every kind of difference (a sprite moved a pixel, a colour, a
 * palette, a page, a blend, a missing, an extra and a swapped draw, an
 * upload's pixels) found and named by its field, an item placed after its site
 * compared by its placement where the frame ends, records kept though their
 * items were given back; a claim's hold (classic_parity.h
 * pc_classic_immediate_open): its held draws at once and uploads let go once,
 * in the order made, or left out, and a range still open where the game frame
 * closes a fault that names its site. */
#include "classic/classic_parity.h"
#include "classic/classic_records.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

void pc_classic_parity_frame_end(void); /* (draw_items.c calls it, where the frame ends) */

static int failures;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                                         \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

/* A window that is not a box (tex_window.h; tex_provider.c's in the game): none of these items has one. */
void pc_tex_window_alarm(const char* what, unsigned value)
{
    printf("FAIL a window that is not a box: %s %#x\n", what, value);
    ++failures;
}

/* What a claim's release does (draw_items.c and boot_runtime.c's in the game): each call logged in order, 'r' a run let go, 'd' a run left
 * out, 'u' an upload done. */
static char done[64][16];
static int done_count;
static void log_done(char what, int a, int b)
{
    if (done_count < 64)
        snprintf(done[done_count++], sizeof done[0], "%c%d,%d", what, a, b);
}
void pc_frame_kept_run(int first, int end) { log_done('r', first, end); }
void pc_frame_kept_drop(int first, int end) { log_done('d', first, end); }
void pc_vram_transfer(int x, int y, int w, int h, const void* p)
{
    (void)w, (void)h, (void)p;
    log_done('u', x, y);
}
static int done_are(const char* const* want, int n)
{
    if (done_count != n)
        return 0;
    for (int i = 0; i < n; i++)
        if (strcmp(done[i], want[i]))
            return 0;
    return 1;
}

/* A claim's range left open where the game frame closes, in a test run (ROOD_TEST=1): a child process that must abort, its line naming
 * the site and how much it held; nothing of the held run done. */
static void hold_open_at_frame_close_faults(void)
{
    int err[2];
    if (pipe(err) != 0) {
        CHECK(!"pipe");
        return;
    }
    const pid_t child = fork();
    if (child == 0) {
        dup2(err[1], 2), close(err[0]), close(err[1]);
        setenv("ROOD_TEST", "1", 1);
        done_count = 0;
        pc_classic_immediate_open(PC_CLASSIC_FILE_ELEMENT, 1);
        pc_classic_immediate_items(10, 14);
        pc_classic_immediate_frame_close(); /* (aborts) */
        _exit(done_count ? 3 : 0);
    }
    close(err[1]);
    char line[512] = "";
    size_t got = 0;
    ssize_t r;
    while (got < sizeof line - 1 && (r = read(err[0], line + got, sizeof line - 1 - got)) > 0)
        got += (size_t)r;
    line[got] = 0;
    close(err[0]);
    int status = 0;
    waitpid(child, &status, 0);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    CHECK(strstr(line, "a claim's range open where the game frame closed: site file_element (43), 1 held") != NULL);
}

static void claim_hold(void)
{
    unsigned short pixels[16] = { 0 };
    hold_open_at_frame_close_faults(); /* (first: the unit reads ROOD_TEST once, at its first fault) */
    unsetenv("ROOD_TEST");
    /* held and let go in the same frame (no claim drew it): each run and upload done once, in the order made; the frame closes clean */
    done_count = 0;
    pc_classic_immediate_open(PC_CLASSIC_FILE_MENU, 1);
    CHECK(pc_classic_immediate_items(10, 14) == 1);
    CHECK(pc_classic_immediate_load(64, 32, 4, 4, pixels) == 1);
    CHECK(pc_classic_immediate_items(14, 20) == 1);
    CHECK(done_count == 0); /* (held: nothing done yet) */
    pc_classic_immediate_close();
    pc_classic_immediate_release(1);
    {
        static const char* const want[] = { "r10,14", "u64,32", "r14,20" };
        CHECK(done_are(want, 3));
    }
    pc_classic_immediate_release(1); /* (released: a second release does nothing) */
    pc_classic_immediate_frame_close();
    CHECK(done_count == 3);
    /* the claim drew instead: the game's runs left out, its upload not done */
    done_count = 0;
    pc_classic_immediate_open(PC_CLASSIC_FILE_MENU, 1);
    pc_classic_immediate_items(10, 14);
    pc_classic_immediate_load(64, 32, 4, 4, pixels);
    pc_classic_immediate_close();
    pc_classic_immediate_release(0);
    {
        static const char* const want[] = { "d10,14" };
        CHECK(done_are(want, 1));
    }
    /* not holding (the claim off): the game's draws done at once, nothing held */
    done_count = 0;
    pc_classic_immediate_open(PC_CLASSIC_FILE_MENU, 0);
    CHECK(pc_classic_immediate_items(10, 14) == 0 && pc_classic_immediate_load(64, 32, 4, 4, pixels) == 0);
    pc_classic_immediate_close();
    pc_classic_immediate_release(1);
    pc_classic_immediate_frame_close();
    CHECK(done_count == 0);
    /* a range left open where the frame closes (outside a test run): logged, the range ended, its held run never done (not late) */
    done_count = 0;
    pc_classic_immediate_open(PC_CLASSIC_FILE_ELEMENT, 1);
    pc_classic_immediate_items(10, 14);
    pc_classic_immediate_frame_close();
    pc_classic_immediate_release(1);
    CHECK(done_count == 0);
}

/* The frame's items and their markers, as draw_items.c keeps them. An item's placement is its anchor[0] - 1 (0: not placed yet). */
#define ITEMS 32
static pc_item item[ITEMS];
static int item_count;
static struct {
    const unsigned *packet, *entry;
    int first, count;
} marker[8];
static int marker_count;
static unsigned ram[64], *ram_at = ram, slot[4], frame_serial = 1;
static int suppressed_first = -1, suppressed_end = -1;

const pc_item* pc_frame_view_item(int index) { return index >= 0 && index < item_count ? &item[index] : NULL; }
const void* pc_frame_item_key(int index) { return &item[index]; }
unsigned pc_frame_serial(void) { return frame_serial; }
pc_view_placement pc_frame_item_placement(const pc_item* it)
{
    return (pc_view_placement) { it->anchor[0] ? (pc_view_geometry)(it->anchor[0] - 1) : PC_VIEW_UNPLACED, 0 };
}
int pc_frame_marker(const unsigned* packet, int* first, int* count)
{
    for (int i = 0; i < marker_count; i++)
        if (marker[i].packet == packet) {
            *first = marker[i].first, *count = marker[i].count;
            return 1;
        }
    return 0;
}
int pc_frame_markers_at(const void* entry, const void* lo, const void* hi, const void** out, int max)
{
    int n = 0;
    for (int i = marker_count - 1; i >= 0 && n < max; i--) /* (the last placed is drawn first) */
        if (marker[i].entry == entry && (const void*)marker[i].packet >= lo && (const void*)marker[i].packet < hi)
            out[n++] = marker[i].packet;
    return n;
}
/* larger depth first, then the later one first */
int pc_frame_order(int first, int count, int unplaced, int* out, int max)
{
    int n = 0;
    for (int i = first; i < first + count && i < item_count && n < max; i++) {
        if (unplaced && (item[i].flags & PC_ITEM_PLACED))
            continue;
        int at = n++;
        for (; at > 0 && item[out[at - 1]].depth <= item[i].depth; at--)
            out[at] = out[at - 1];
        out[at] = i;
    }
    return n;
}
int pc_frame_suppress(int first, int end)
{
    suppressed_first = first, suppressed_end = end;
    return end - first;
}

static void frame_begin(void) { memset(item, 0, sizeof item), item_count = marker_count = 0, ram_at = ram, ++frame_serial; }
static void place(int first, int count, unsigned* entry)
{
    for (int i = first; i < first + count; i++)
        item[i].flags |= PC_ITEM_PLACED;
    marker[marker_count].packet = ram_at, marker[marker_count].entry = entry;
    marker[marker_count].first = first, marker[marker_count++].count = count;
    ram_at[0] = 3u << 24;
    ram_at += 4;
}
/* "SLOW!" as vs_battle_renderTextRawColor makes it: a sprite per glyph, drawn first to last; its first item's index. */
static int print(int x, int y)
{
    static const int u[5] = { 172, 140, 168, 200, 4 }, w[5] = { 7, 7, 8, 9, 3 };
    const int first = item_count;
    for (int i = 0; i < 5; i++) {
        pc_item* it = &item[item_count++];
        it->kind = PC_ITEM_SPRITE, it->mode = 0xC, it->clut = 0x37F6, it->depth = 10 - i;
        it->x[0] = (short)x, it->y[0] = (short)y, it->w = (short)w[i], it->h = 10, it->u[0] = (unsigned char)u[i], it->v[0] = 76;
        it->rgb[0][0] = 0x40, it->rgb[0][1] = 0x80, it->rgb[0][2] = 0x40;
        x += w[i];
    }
    return first;
}
/* A textured quad after it (its page its own). */
static int quad(void)
{
    pc_item* it = &item[item_count];
    it->kind = PC_ITEM_POLY, it->verts = 4, it->flags = PC_ITEM_TEXTURED | PC_ITEM_SEMI, it->mode = 0x2F, it->clut = 0x37BC;
    for (int i = 0; i < 4; i++)
        it->x[i] = (short)(16 + (i & 1) * 8), it->y[i] = (short)(16 + (i >> 1) * 12), it->u[i] = (unsigned char)((i & 1) * 8),
        it->v[i] = (unsigned char)((i >> 1) * 12);
    return item_count++;
}

static const char* counters(void)
{
    static char json[65536];
    pc_classic_parity_json(json, sizeof json);
    const char* chain = strstr(json, "\"chain\":{");
    return chain ? chain : "";
}
static int says(const char* what)
{
    const char *at = counters(), *end = strstr(at, "\"buff\":{"), *found = strstr(at, what);
    return found && end && found < end;
}

/* The gate, whole: the game's word and quad captured as a site's, a claim's copy of them changed by `change` compared with it, the frame
 * ended. The counters are the chain's, reset first. */
enum { SAME, MOVED, COLOUR, PALETTE, TEXELS, MODE_PAGE, POLY_PAGE, BLEND, RAW, SIZE, MISSING, EXTRA, SWAPPED, ANCHOR, LATE_PLACED, REUSED, PUT_BACK, OVERFLOW };
static void gate(int change)
{
    static pc_classic_record a[32], b[32];
    pc_classic_list game = pc_classic_list_of(a, 32), lua = pc_classic_list_of(b, change == OVERFLOW ? 6 : 32);
    const pc_classic_walker walker = pc_classic_guest();
    frame_begin();
    pc_classic_parity_reset();
    print(44, 48), quad();
    if (change == OVERFLOW)
        game.max = 6; /* (both lose the quad: what is left is the same) */
    pc_classic_walk_items(&walker, 0, item_count, 0, &game);
    pc_classic_capture_game(PC_CLASSIC_CHAIN, &game, 1, "SLOW!");
    int first = print(44, 48), q = quad();
    pc_item* it = &item[first + 2];
    switch (change) {
    case MOVED: it->x[0] += 1; break;
    case COLOUR: it->rgb[0][2] ^= 1; break;
    case PALETTE: it->clut ^= 1; break;
    case TEXELS: it->v[0] += 1; break;
    case MODE_PAGE: it->mode ^= 1; break;
    case POLY_PAGE: item[q].mode ^= 1; break;
    case BLEND: it->flags |= PC_ITEM_SEMI; break;
    case RAW: item[q].flags |= PC_ITEM_RAW; break;
    case SIZE: it->w += 1; break;
    case MISSING: it->kind = PC_ITEM_NONE; break;
    case EXTRA: item[item_count++] = *it; break;
    case SWAPPED: it->depth -= 1, item[first + 3].depth += 1; break;
    case ANCHOR: it->anchor[0] = 1 + PC_VIEW_RIGHT; break;
    case LATE_PLACED:
    case REUSED:
        for (int i = first; i < item_count; i++)
            item[i].anchor[0] = 1 + PC_VIEW_RIGHT;
        break;
    }
    pc_classic_walk_items(&walker, first, item_count, 0, &lua);
    pc_classic_parity_compare(PC_CLASSIC_CHAIN, &lua, 1);
    memset(&item[first], 0, sizeof item[0] * (size_t)(item_count - first)); /* (the claim's shadow items given back) */
    item_count = first;
    if (change == LATE_PLACED) /* (the game's items placed after their site) */
        for (int i = 0; i < first; i++)
            item[i].anchor[0] = 1 + PC_VIEW_RIGHT;
    if (change == PUT_BACK)
        ++frame_serial;
    pc_classic_parity_frame_end();
}

static void whole_gate(void)
{
    static const struct {
        int change;
        const char* fields;
    } found[] = { { MOVED, "{\"xy\":1}" }, { COLOUR, "{\"colour\":1}" }, { PALETTE, "{\"clut\":1}" }, { TEXELS, "{\"uv\":1}" },
        { POLY_PAGE, "{\"page\":1}" }, { BLEND, "{\"flags\":1}" }, { SIZE, "{\"wh\":1}" }, { ANCHOR, "{\"anchor\":1}" },
        { REUSED, "{\"anchor\":1}" }, { OVERFLOW, "{\"count\":1}" } };
    gate(SAME);
    CHECK(says("\"frames\":1,\"matched\":1,\"mismatched\":0"));
    for (unsigned i = 0; i < sizeof found / sizeof found[0]; i++) {
        gate(found[i].change);
        CHECK(says("\"matched\":0,\"mismatched\":1") && says(found[i].fields));
        if (failures)
            printf("  change %d: %.300s\n", found[i].change, counters());
    }
    gate(MODE_PAGE); /* (a sprite's page is the draw mode set for it: a mode more on each side of it) */
    CHECK(says("\"mismatched\":1") && says("\"count\":1"));
    gate(RAW); /* (its colour is then not read) */
    CHECK(says("\"mismatched\":1") && says("\"flags\":1"));
    gate(MISSING);
    CHECK(says("\"mismatched\":1") && says("\"count\":1"));
    gate(EXTRA);
    CHECK(says("\"mismatched\":1") && says("\"count\":1"));
    gate(SWAPPED);
    CHECK(says("\"mismatched\":1") && says("\"xy\":1") && !says("\"count\":1"));
    gate(LATE_PLACED); /* (the claim's on their layer already, the game's placed after its site: the same where the frame ends) */
    CHECK(says("\"matched\":1,\"mismatched\":0"));
    gate(PUT_BACK); /* (a state put back before the frame ended: dropped, not compared) */
    CHECK(says("\"matched\":0,\"mismatched\":0") && says("\"dropped\":1"));
}

/* A game's draw at once is captured in the order it was made, its records copied: its items are given back with its run and their room
 * used again before the frame's comparisons. An upload is its rectangle and its pixels. */
static void draws_at_once(void)
{
    static pc_classic_record b[32];
    unsigned short pixels[64], other[64];
    for (int i = 0; i < 64; i++)
        pixels[i] = other[i] = (unsigned short)(i * 37);
    other[63] ^= 1; /* (one pixel) */
    for (int change = 0; change < 4; change++) {
        pc_classic_list lua = pc_classic_list_of(b, 32);
        frame_begin();
        pc_classic_parity_reset();
        pc_classic_immediate_open(PC_CLASSIC_CHAIN, 0);
        const int first = print(44, 48);
        item[first].depth = 0; /* (its depth says last; it was made first) */
        pc_classic_immediate_items(first, item_count);
        pc_classic_immediate_load(16, 32, 8, 8, pixels);
        pc_classic_immediate_store(0, 256, 4, 4);
        pc_classic_capture_game(PC_CLASSIC_CHAIN, pc_classic_immediate_close(), 1, "");
        pc_classic_immediate_release(1);
        frame_begin(), --frame_serial; /* (the items given back, the frame the same) */
        print(44, 48);
        const pc_classic_walker walker = pc_classic_guest();
        if (change == 1)
            item[4].x[0] += 1;
        pc_classic_walk_items(&walker, 0, item_count, 0, &lua);
        pc_classic_upload_record(&lua, 16, 32, 8, 8, change == 2 ? other : pixels);
        pc_classic_read_record(&lua, change == 3 ? 1 : 0, 256, 4, 4);
        pc_classic_parity_compare(PC_CLASSIC_CHAIN, &lua, 1);
        memset(item, 0x5A, sizeof item); /* (their room used again) */
        pc_classic_parity_frame_end();
        CHECK(change ? says("\"mismatched\":1") && says(change == 2 ? "{\"value\":1}" : "{\"xy\":1}") : says("\"matched\":1,\"mismatched\":0"));
    }
}

static int left(const unsigned* key, void* user)
{
    (void)key, (void)user;
    return PC_VIEW_LEFT;
}

int main(void)
{
    pc_classic_record r[32], again[32];
    const pc_classic_walker walker = { left, NULL };

    /* the word's marker at slot 1, an older one's at slot 2, one outside the range at slot 1 */
    frame_begin();
    print(0, 0), place(0, 5, &slot[1]);
    unsigned* lo = ram_at;
    int first = print(44, 48);
    place(first, 5, &slot[1]);
    print(100, 100), place(first + 5, 5, &slot[2]);
    pc_classic_list list = pc_classic_list_of(r, 32);
    pc_classic_walk(&walker, &slot[1], lo, ram_at, &list);
    CHECK(list.n == 6 && !list.lost); /* the draw mode, once, and five glyphs */
    CHECK(r[0].prim == PC_CLASSIC_REC_MODE && r[0].value == 0xC);
    CHECK(r[1].prim == PC_CLASSIC_REC_RECT && r[1].flags == PC_CLASSIC_REC_TEXTURED && r[1].x[0] == 44 && r[1].y[0] == 48 && r[1].w == 7
        && r[1].h == 10 && r[1].u[0] == 172 && r[1].v[0] == 76 && r[1].clut == 0x37F6 && r[1].rgb[0] == 0x408040u);
    CHECK(r[5].x[0] == 44 + 7 + 7 + 8 + 9 && r[2].anchor == PC_VIEW_LEFT && r[2].item1 == first + 2);
    pc_classic_walk(&walker, &slot[2], lo, ram_at, &list); /* (the next slot's: the mode is set already) */
    CHECK(list.n == 11 && r[6].x[0] == 100 && r[6].at == 4);
    /* an item placed in a table is the marker's, not the unplaced items'; every one is asked for by name */
    pc_classic_list none = pc_classic_list_of(again, 32);
    pc_classic_walk_items(&walker, 0, item_count, 0, &none);
    CHECK(none.n == 0);
    pc_classic_walk_items(&walker, first, first + 5, 1, &none);
    CHECK(none.n == 6 && !pc_classic_record_compare(r, 6, again, 6, NULL));
    /* a list with no room says how many it lost */
    pc_classic_list small = pc_classic_list_of(again, 4);
    pc_classic_walk_items(&walker, first, first + 5, 1, &small);
    CHECK(small.n == 4 && small.lost == 2);

    /* emit-only suppression: the marker a no-op, its items not drawn */
    CHECK(pc_classic_suppress(lo, lo + 4) == 1 && (lo[0] >> 24) == 0 && suppressed_first == first && suppressed_end == first + 5);

    /* what the GPU never reads is no record's: a raw quad's colour (vs_battle_drawValueLabelCaption's stat icon leaves the buffer's); a
     * modulated quad's colour is */
    pc_item raw, other;
    memset(&raw, 0, sizeof raw);
    raw.kind = PC_ITEM_POLY, raw.verts = 4, raw.flags = PC_ITEM_TEXTURED | PC_ITEM_RAW, raw.mode = 0x1C, raw.clut = 0x37BC;
    other = raw;
    other.rgb[0][0] = 0x56;
    for (int modulated = 0; modulated < 2; modulated++) {
        pc_classic_record_diff d;
        pc_classic_list a = pc_classic_list_of(r, 2), b = pc_classic_list_of(again, 2);
        pc_classic_item_records(&raw, &a), pc_classic_item_records(&other, &b);
        CHECK(a.n == 1 && r[0].prim == PC_CLASSIC_REC_POLY && r[0].verts == 4);
        CHECK(pc_classic_record_compare(r, a.n, again, b.n, &d) == modulated && (!modulated || d.field == PC_CLASSIC_REC_FIELD_COLOUR));
        raw.flags &= (unsigned short)~PC_ITEM_RAW, other.flags &= (unsigned short)~PC_ITEM_RAW;
    }

    /* the dump */
    char json[4096];
    list = pc_classic_list_of(r, 32);
    pc_classic_walk_items(&walker, first, first + 5, 1, &list);
    int len = pc_classic_records_json(r, list.n, json, sizeof json);
    CHECK(len > 0 && (size_t)len == strlen(json));
    CHECK(strstr(json, "\"prim\":\"mode\"") && strstr(json, "\"value\":\"0x0000000c\"") && strstr(json, "\"prim\":\"rect\"")
        && strstr(json, "\"xy\":[[44,48]]") && strstr(json, "\"wh\":[7,10]") && strstr(json, "\"colour\":[\"#408040\"]") && strstr(json, "\"clut\":14326"));
    CHECK(pc_classic_records_json(r, list.n, json, 64) <= 63 && strlen(json) <= 63); /* truncated, terminated */

    /* names */
    CHECK(!strcmp(pc_classic_record_field_name(PC_CLASSIC_REC_FIELD_PAGE), "page"));
    CHECK(pc_classic_kind_of("status_panel") == PC_CLASSIC_STATUS_PANEL && !pc_classic_kind_of("nope")
        && !strcmp(pc_classic_kind_name(PC_CLASSIC_CHAIN), "chain"));

    whole_gate();
    draws_at_once();
    frame_begin();
    claim_hold();

    if (failures)
        return 1;
    printf("classic_parity_probe: ok\n");
    return 0;
}
