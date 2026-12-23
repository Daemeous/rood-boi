/* Typed draw items (draw_items.h). The frame's list is saved state: a save state
 * taken after a frame is built and before it is drawn (the game waits for the
 * vsync between them) keeps it. */
#include "hud/hud.h"
#include <stdint.h>
#include <math.h>
#include "draw_items.h"
#include "hw_cmd.h"
#include "menu_edges.h"
#include "photo_effects.h"
#include "view_state.h"
#include "widescreen.h"
#include <stddef.h>
#include "gte_value_core.h"
#include "frame_cost.h"
#include "snapshot.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Items one frame can hold. The credits' busiest frame has about 600; a battle frame's effects have more. */
#define ITEMS PC_FRAME_ITEMS
#define MARKER 0x00495449u /* "ITI": a GP0 no-op word, as render.c's markers are */

typedef struct {
    int count, full;
    pc_item item[ITEMS];
} frame_list;
static frame_list pc_item_frame PC_SAVED_STATE = { 0 };
static int marker_cell = -1, draw_cell = -1, marker_cells = 1, draw_cells = 1; /* (a merged run's cells: pc_frame_table_order) */ /* the cell of the marker the walk last read, and of the run being drawn (-1: the whole item) */

/* The last finished frame's items (kept at pc_frame_begin; host scratch, not state): the game waits for the vsync after
 * a frame's packets are written and before the next frame's items start, so a reader of the guest's packets then (the
 * dev RPC) finds their items here, the list at that moment being the new frame's. */
static frame_list* last_frame;
static int viewing_last;
static const frame_list* view(void) { return viewing_last && last_frame ? last_frame : &pc_item_frame; }
void pc_frame_view_last(int on) { viewing_last = on; }

/* The frame's drawing bookkeeping, one object (pc_frame_book): the markers placed this frame (their packet, the entry of an ordering table they
 * are placed at, the run), for the anchors that name packet memory and the order the walk of a table draws in; the ordering tables made
 * this frame (ClearOTag, ClearOTagR: a placed run's slot is its entry's place in the table it lies in, and the table's direction says
 * which slot the walk reaches first); a table drawn where an entry of another is (pc_frame_table_after: the text boxes' page of the table).
 * Saved state, as the items are: a save state resumed mid-frame has the frame's items back, and the order is read from this. It is the frame's
 * output, not the game's state: the state parity gates compare a game run and a run of the classic layer, which build the same
 * picture with other bookkeeping, so state_diff.c leaves this object out of what it compares. */
#define TABLES 8
static struct {
    struct {
        const void* packet;
        const uint32_t* entry; /* the table entry it is placed at */
        int first, count;
        int tail; /* appended at the end of the slot's chain (pc_frame_move), not at its head */
        int cells; /* 0: the run is placed at `entry`; else a batch item (`first`) whose cells each take a slot of their own (pc_frame_place_cells) */
    } markers[ITEMS];
    int marker_count;
    struct {
        const uint32_t* base;
        int n, reverse;
    } tables[TABLES];
    int table_next;
    int ui_count;
    struct {
        int kind;
        union {
            pc_ui_damage damage;
            pc_ui_actor_word word;
            pc_ui_gauges gauges;
            pc_ui_figure figure;
        };
        int actor;
        short world[3], spread[3];
        int has_world;
    } ui[PC_UI_RECORDS];
    int ui_ticks[PC_UI_RECORDS][2]; /* compatibility items that maintain this tick's drawing state */
    struct {
        const uint32_t *at, *head;
    } splice_of[4];
} book PC_SAVED_STATE;
extern int pc_present_ui_record_on(int kind) __attribute__((weak));
static uint64_t ui_order[PC_UI_RECORDS];
/* A record of shapes (pc_ui_shapes) is drawn where the walk drew its items, in the stretches of them it drew with nothing else in
 * between (`segment`): each stretch is a record of its own, at its first item's place, so what the game drew among them stays among them. */
enum { SHAPE_SEGMENTS = 16 };
static struct {
    pc_ui_record ui;
    int first, end;
    int segments;
    unsigned last_seq;
    struct {
        uint64_t order;
        unsigned rank; /* (walk_rank of its first item) */
    } segment[SHAPE_SEGMENTS];
} ordered_ui[PC_UI_RECORDS];
static int ordered_ui_count;
/* The shapes of the frame's records (pc_frame_ui_add_shapes): their items, and the walk's order once drawn. */
static pc_ui_shape shape_pool[PC_UI_SHAPES_MAX];
static int shape_item[PC_UI_SHAPES_MAX];
static int shape_count;
static unsigned char shape_taken[ITEMS]; /* (an item a shape record draws: the others in its range stay the walk's) */
static unsigned walk_seq; /* items the walk has drawn this frame */
static int text_swept;     /* the items sweep_text has looked at this frame */
static unsigned text_mode; /* the draw mode in effect at text_swept */
/* Items whose glyphs sweep_text leaves as the game drew them (pc_frame_text_leave): a HUD element the game drew itself where its classic
 * draw is a native presenter's record (the gauges' digits): the record holds them when the claim draws, so the game's own stays as the
 * claim's looks. */
enum { TEXT_LEFT = 16 };
static int text_left[TEXT_LEFT][2], text_left_count;
static int dialogue_first = -1;
int pc_dialogue_present_on(void);

int pc_frame_ui_add(const pc_ui_record* ui, int first, int end)
{
    if (book.ui_count + ordered_ui_count >= PC_UI_RECORDS)
        return 0;
    const int i = book.ui_count++;
    book.ui[i].kind = ui->kind;
    memcpy(&book.ui[i].damage, &ui->damage, sizeof book.ui[i].damage);
    book.ui[i].actor = ui->actor;
    memcpy(book.ui[i].world, ui->world, sizeof book.ui[i].world);
    memcpy(book.ui[i].spread, ui->spread, sizeof book.ui[i].spread);
    book.ui[i].has_world = ui->has_world;
    ui_order[i] = 0;
    book.ui_ticks[i][0] = first;
    book.ui_ticks[i][1] = end;
    return 1;
}

int pc_frame_ui_add_ordered(const pc_ui_record* ui, int first, int end)
{
    if (first >= end || ordered_ui_count + book.ui_count >= PC_UI_RECORDS)
        return 0;
    const int i = ordered_ui_count++;
    ordered_ui[i].ui = *ui;
    ordered_ui[i].ui.order = 0;
    ordered_ui[i].first = first;
    ordered_ui[i].end = end;
    ordered_ui[i].segments = 0;
    return 1;
}

/* A drawing of shapes (ui_shapes.c): `count` shapes, each made from item items[k] of first .. end; clip the drawing area they are drawn in
 * (game pixels; w 0: the screen). */
int pc_frame_ui_add_shapes(const pc_ui_shapes* record, const pc_ui_shape* shapes, const int* items, int count, int first, int end)
{
    if (count <= 0 || count > PC_UI_SHAPES_MAX - shape_count)
        return 0;
    pc_ui_record ui = { .kind = PC_UI_SHAPES };
    ui.shapes = *record;
    ui.shapes.first = shape_count, ui.shapes.count = count;
    if (!pc_frame_ui_add_ordered(&ui, first, end))
        return 0;
    memcpy(shape_pool + shape_count, shapes, (size_t)count * sizeof *shapes);
    memcpy(shape_item + shape_count, items, (size_t)count * sizeof *items);
    for (int k = 0; k < count; ++k)
        if (items[k] >= 0 && items[k] < ITEMS)
            shape_taken[items[k]] = 1;
    shape_count += count;
    return 1;
}

/* A record of a draw made at once, published now at its place among the draws (the records being built for the frame's table are left be). */
void pc_frame_ui_now(const pc_ui_record* ui)
{
    pc_ui_record now = *ui;
    now.order = pc_hwc_next_2d_order();
    pc_hwc_ui_position(now.order);
    pc_hwc_ui(&now, 1);
}

void pc_frame_ui_add_immediate(const pc_ui_record* ui)
{
    if (ordered_ui_count + book.ui_count >= PC_UI_RECORDS)
        return;
    const int i = ordered_ui_count++;
    ordered_ui[i].ui = *ui;
    ordered_ui[i].ui.order = pc_hwc_next_2d_order();
    ordered_ui[i].first = ordered_ui[i].end = 0;
}

/* The order the walk drew an ordered record's items in (by item: its rank; 0 not drawn): a HUD element's cells are drawn in it. */
static unsigned short walk_rank[ITEMS];
/* The semi-transparency each published item's packets were drawn with (pc_frame_published_blend: the GPU's state when the walk drew it, set by
 * whatever was drawn before it, items or not), + 1; 0: not known. */
static unsigned char walk_blend[ITEMS];
static int ui_published_item = -1;
/* boot_runtime.c's packets: the semi-transparency (0 to 3) a drawing packet is drawn with. */
void pc_frame_published_blend(int blend)
{
    if (ui_published_item >= 0 && ui_published_item < ITEMS)
        walk_blend[ui_published_item] = (unsigned char)((blend & 3) + 1);
}
static unsigned short walk_count;

static int ui_walk_item(int index)
{
    if (index < 0)
        return 0;
    ++walk_seq;
    if (!book.ui_count && !ordered_ui_count)
        return 0;
    for (int i = ordered_ui_count - 1; i >= 0; --i) {
        if (index < ordered_ui[i].first || index >= ordered_ui[i].end)
            continue;
        if (ordered_ui[i].ui.kind == PC_UI_SHAPES && (index >= ITEMS || !shape_taken[index]))
            return 0; /* (a textured item of the drawing: the game's) */
        if (index < ITEMS)
            walk_rank[index] = ++walk_count;
        pc_ui_record* ui = &ordered_ui[i].ui;
        if (!ui->order) {
            ui->order = pc_hwc_next_2d_order();
            if (pc_ui_record_placed(ui))
                pc_hwc_ui_position(ui->order);
            if (ui->kind == PC_UI_SHAPES)
                ordered_ui[i].segment[0].order = ui->order, ordered_ui[i].segment[0].rank = walk_count, ordered_ui[i].segments = 1;
        } else if (ui->kind == PC_UI_SHAPES && walk_seq != ordered_ui[i].last_seq + 1 && ordered_ui[i].segments < SHAPE_SEGMENTS) {
            const int k = ordered_ui[i].segments++; /* (something else was drawn since its last item: a stretch of its own from here) */
            ordered_ui[i].segment[k].order = pc_hwc_next_2d_order(), ordered_ui[i].segment[k].rank = walk_count;
            pc_hwc_ui_position(ordered_ui[i].segment[k].order);
        }
        ordered_ui[i].last_seq = walk_seq;
        return 1;
    }
    for (int i = book.ui_count - 1; i >= 0; --i) {
        if (index < book.ui_ticks[i][0] || index >= book.ui_ticks[i][1])
            continue;
        const int kind = book.ui[i].kind;
        const int takes_item = pc_present_ui_record_on && pc_present_ui_record_on(kind);
        if (!ui_order[i]) {
            ui_order[i] = pc_hwc_next_2d_order();
            if (takes_item)
                pc_hwc_ui_position(ui_order[i]);
        }
        return takes_item;
    }
    return 0;
}

/* A HUD element's cells in the order the walk drew their items. */
static void order_hud_cells(pc_ui_record* ui, int first)
{
    pc_ui_hud* h = &ui->hud;
    for (int i = 1; i < h->count; ++i) /* (insertion sort: a few dozen cells) */
        for (int j = i; j > 0; --j) {
            const int a = first + h->item[j - 1], b = first + h->item[j];
            const unsigned ra = a < ITEMS ? walk_rank[a] : 0, rb = b < ITEMS ? walk_rank[b] : 0;
            if (ra <= rb)
                break;
#define SWAP(field) do { char t_[sizeof h->field[0]]; memcpy(t_, &h->field[j], sizeof t_); memcpy(&h->field[j], &h->field[j - 1], sizeof t_); memcpy(&h->field[j - 1], t_, sizeof t_); } while (0)
            SWAP(cell); SWAP(item); SWAP(before); SWAP(whole); SWAP(clip); SWAP(lift); SWAP(word);
#undef SWAP
        }
}

static int census_on; /* (the item census: below) */
static void census_claims(void);
static void clear_frame_dialogue(void)
{
    for (int i = 0; i < ordered_ui_count; ++i)
        for (int k = ordered_ui[i].first; k < ordered_ui[i].end && k < ITEMS; ++k)
            walk_rank[k] = 0;
    walk_count = 0;
    walk_seq = 0;
    for (int k = 0; k < shape_count; ++k)
        if (shape_item[k] >= 0 && shape_item[k] < ITEMS)
            shape_taken[shape_item[k]] = 0;
    shape_count = 0;
    ordered_ui_count = 0;
    dialogue_first = -1;
    memset(ui_order, 0, sizeof ui_order);
}

static void clear_frame_ui(void)
{
    if (book.ui_count) {
        memset(book.ui, 0, (size_t)book.ui_count * sizeof book.ui[0]);
        memset(book.ui_ticks, 0, (size_t)book.ui_count * sizeof book.ui_ticks[0]);
    }
    book.ui_count = 0;
    clear_frame_dialogue();
}

static int compare_ui_order(const void* a, const void* b)
{
    const pc_ui_record* x = a;
    const pc_ui_record* y = b;
    if (x->order != y->order)
        return (x->order > y->order) - (x->order < y->order);
    /* (a window's records share its first place: in its order) */
    const int px = pc_ui_record_hud(x->kind) ? x->hud.part : 0, py = pc_ui_record_hud(y->kind) ? y->hud.part : 0;
    return (px > py) - (px < py);
}

/* A window published in several records (publish_window: cut by the items' order, which is not the order the game draws them in — its
 * backdrops come before all of its text): its cells taken together in the order the walk drew them and dealt out again, a printer's word
 * or a string kept in one record, all drawn at the window's first place. Its text runs keep apart (`line` by the record they came from). */
static struct window_cell { unsigned rank; short record, cell; } window_cells[PC_UI_RECORDS * PC_UI_HUD_CELLS];
static int compare_window_cell(const void* a, const void* b)
{
    const struct window_cell *x = a, *y = b;
    if (x->rank != y->rank)
        return (x->rank > y->rank) - (x->rank < y->rank);
    return x->record != y->record ? x->record - y->record : x->cell - y->cell;
}
static int window_run(const pc_ui_hud* h, int i, int record)
{
    return h->word[i] ? h->word[i] : h->cell[i].glyph ? 256 + record * 256 + h->cell[i].line : 0;
}
static void join_window(pc_ui_record* ui, const int* firsts, int n)
{
    static pc_ui_hud parts[PC_UI_RECORDS];
    static unsigned char to[PC_UI_RECORDS * PC_UI_HUD_CELLS];
    int count = 0;
    for (int r = 0; r < n; ++r) {
        parts[r] = ui[r].hud;
        for (int i = 0; i < parts[r].count; ++i) {
            const int item = firsts[r] + parts[r].item[i];
            window_cells[count++] = (struct window_cell){ item < ITEMS ? walk_rank[item] : 0, (short)r, (short)i };
        }
    }
    qsort(window_cells, (size_t)count, sizeof *window_cells, compare_window_cell);
    int record = 0, filled = 0;
    for (int k = 0; k < count; ++k) { /* (where each goes: a new record when a run would not fit whole) */
        const struct window_cell* c = &window_cells[k];
        const int run = window_run(&parts[c->record], c->cell, c->record);
        int length = 1;
        if (!run || k == 0 || run != window_run(&parts[window_cells[k - 1].record], window_cells[k - 1].cell, window_cells[k - 1].record))
            while (run && k + length < count
                   && window_run(&parts[window_cells[k + length].record], window_cells[k + length].cell, window_cells[k + length].record) == run)
                ++length;
        else
            length = 0;
        if (filled == PC_UI_HUD_CELLS || (length && filled + length > PC_UI_HUD_CELLS && filled && record + 1 < n))
            ++record, filled = 0;
        if (record >= n)
            return; /* (no room: left as published) */
        to[k] = (unsigned char)record, ++filled;
    }
    unsigned long long order = ui[0].order;
    for (int r = 1; r < n; ++r)
        order = ui[r].order < order ? ui[r].order : order;
    for (int r = 0; r < n; ++r)
        ui[r].order = order, ui[r].hud.count = 0, ui[r].hud.part = r;
    for (int k = 0; k < count; ++k) {
        const pc_ui_hud* from = &parts[window_cells[k].record];
        const int i = window_cells[k].cell;
        pc_ui_hud* h = &ui[to[k]].hud;
        const int j = h->count++;
        memcpy(h->lift[j], from->lift[i], sizeof h->lift[j]);
        memcpy(h->clip[j], from->clip[i], sizeof h->clip[j]);
        memcpy(h->whole[j], from->whole[i], sizeof h->whole[j]);
        memcpy(h->before[j], from->before[i], sizeof h->before[j]);
        h->item[j] = from->item[i], h->word[j] = from->word[i], h->cell[j] = from->cell[i];
        if (h->cell[j].glyph && h->cell[j].line < 0x40000000) /* (a string its printer named keeps its name: hud_bridge.c glyph_call) */
            h->cell[j].line += window_cells[k].record * 256;
    }
}

/* The shapes of the frame's shape records in the order the walk drew their items (unwalked ones left out), each record cut into its
 * stretches (ordered_ui segment), the shapes sent ahead of the records that index them. */
static int compare_shape_rank(const void* a, const void* b)
{
    const int x = *(const int*)a, y = *(const int*)b;
    const unsigned rx = shape_item[x] < ITEMS ? walk_rank[shape_item[x]] : 0, ry = shape_item[y] < ITEMS ? walk_rank[shape_item[y]] : 0;
    return rx != ry ? (rx > ry) - (rx < ry) : x - y;
}
static int submit_shapes(pc_ui_record* active, int count)
{
    static pc_ui_shape out[PC_UI_SHAPES_MAX];
    static int order[PC_UI_SHAPES_MAX];
    int sent = 0, records = count;
    for (int i = 0; i < count; ++i) {
        if (active[i].kind != PC_UI_SHAPES)
            continue;
        const pc_ui_shapes whole = active[i].shapes;
        int source = -1;
        for (int k = 0; k < ordered_ui_count && source < 0; ++k)
            if (ordered_ui[k].ui.kind == PC_UI_SHAPES && ordered_ui[k].ui.order == active[i].order)
                source = k;
        int n = 0;
        for (int k = 0; k < whole.count; ++k)
            if (shape_item[whole.first + k] < ITEMS && walk_rank[shape_item[whole.first + k]])
                order[n++] = whole.first + k;
        qsort(order, (size_t)n, sizeof *order, compare_shape_rank);
        const int segments = source >= 0 ? ordered_ui[source].segments : 1;
        for (int g = 0, at = 0; g < segments; ++g) {
            const unsigned next = g + 1 < segments ? ordered_ui[source].segment[g + 1].rank : ~0u;
            pc_ui_record* r = g == 0 ? &active[i] : records < PC_UI_RECORDS ? &active[records++] : NULL;
            if (!r)
                break;
            if (g > 0)
                *r = active[i], r->order = ordered_ui[source].segment[g].order;
            r->shapes.first = sent, r->shapes.count = 0;
            for (; at < n && walk_rank[shape_item[order[at]]] < next; ++at) {
                out[sent] = shape_pool[order[at]];
                if (walk_blend[shape_item[order[at]]])
                    out[sent].blend = (unsigned char)(walk_blend[shape_item[order[at]]] - 1);
                ++sent, ++r->shapes.count;
            }
        }
    }
    if (sent)
        pc_hwc_ui_shapes(out, sent);
    return records;
}

void pc_frame_ui_submit(void)
{
    static pc_ui_record active[PC_UI_RECORDS];
    int count = 0;
    for (int i = 0; i < book.ui_count; ++i) {
        if (!ui_order[i] || (pc_present_ui_record_on && !pc_present_ui_record_on(book.ui[i].kind)))
            continue;
        pc_ui_record* ui = &active[count++];
        *ui = (pc_ui_record){ .kind = book.ui[i].kind, .order = ui_order[i],
            .actor = book.ui[i].actor, .has_world = book.ui[i].has_world };
        memcpy(&ui->damage, &book.ui[i].damage, sizeof book.ui[i].damage);
        memcpy(ui->world, book.ui[i].world, sizeof ui->world);
        memcpy(ui->spread, book.ui[i].spread, sizeof ui->spread);
    }
    static int firsts[PC_UI_RECORDS];
    for (int i = 0; i < ordered_ui_count && count < PC_UI_RECORDS; ++i) {
        if (!ordered_ui[i].ui.order)
            continue;
        active[count] = ordered_ui[i].ui;
        firsts[count] = ordered_ui[i].first;
        if (pc_ui_record_hud(active[count].kind))
            order_hud_cells(&active[count], ordered_ui[i].first);
        ++count;
    }
    count = submit_shapes(active, count);
    for (int a = 0, b; a < count; a = b) {
        const int window = pc_ui_record_hud(active[a].kind) ? active[a].hud.window : 0;
        for (b = a + 1; window && b < count && active[b].kind == active[a].kind && active[b].hud.window == window; ++b)
            ;
        if (b - a > 1)
            join_window(active + a, firsts + a, b - a);
    }
    if (count) {
        qsort(active, (size_t)count, sizeof *active, compare_ui_order);
        pc_hwc_ui(active, count);
    }
    if (census_on)
        census_claims();
    clear_frame_ui();
}

/* Visit the links in a private image of the frame. A populated marker
 * with a null entry still names packet memory for range queries. Markers
 * past the count are zero: the frame's start, a rewind of the frame and
 * the end of a phase list clear those they drop (they would be an earlier
 * frame's places, or host packets). */
int pc_snapshot_draw_book_links(char* image, int (*link)(void*, char*), void* context)
{
    __typeof__(book)* frame = (__typeof__(book)*)image;
    if (frame->marker_count < 0 || frame->marker_count > ITEMS)
        return 0;
    for (int i = frame->marker_count; i < ITEMS; i++)
        if (frame->markers[i].packet || frame->markers[i].entry)
            return 0;
    for (int i = 0; i < frame->marker_count; i++) {
        if (!link(context, (char*)&frame->markers[i].packet) ||
            !link(context, (char*)&frame->markers[i].entry))
            return 0;
    }
    for (int i = 0; i < TABLES; i++)
        if (!link(context, (char*)&frame->tables[i].base))
            return 0;
    for (size_t i = 0; i < sizeof frame->splice_of / sizeof *frame->splice_of; i++) {
        if (!link(context, (char*)&frame->splice_of[i].at) ||
            !link(context, (char*)&frame->splice_of[i].head))
            return 0;
    }
    return 1;
}

#define markers book.markers
#define marker_count book.marker_count
#define tables book.tables
#define table_next book.table_next
#define splice_of book.splice_of
void pc_frame_book(void** start, size_t* size)
{
    *start = &book, *size = sizeof book;
}
void pc_frame_splice_table(const void* at, const void* head)
{
    for (int i = 0; i < 4; i++)
        if (!splice_of[i].at || splice_of[i].at == at) {
            splice_of[i].at = at, splice_of[i].head = head;
            return;
        }
}
void pc_frame_table(const void* base, int n, int reverse)
{
    const uint32_t* end = (const uint32_t*)base + n;
    int at = -1;
    /* (a table made over a range that overlaps another's, as the room teardown clears a sub-range of the frame's table, replaces it:
     * what was linked in the old one is gone with its links, and a lookup by head finds the one table) */
    for (int i = 0; i < TABLES; i++) {
        if (!tables[i].base || tables[i].base >= end || tables[i].base + tables[i].n <= (const uint32_t*)base)
            continue;
        for (int m = 0; m < marker_count; m++)
            if (markers[m].entry >= tables[i].base && markers[m].entry < tables[i].base + tables[i].n)
                markers[m].entry = NULL;
        if (at < 0)
            at = i;
        else
            tables[i].base = NULL;
    }
    if (at < 0)
        for (int i = 0; i < TABLES && at < 0; i++)
            if (!tables[i].base)
                at = i;
    if (at < 0)
        at = table_next++ % TABLES;
    tables[at].base = base, tables[at].n = n, tables[at].reverse = reverse;
}
/* Whether a run still has an item that draws (the others were suppressed: kind none). */
int pc_frame_run_live(int first, int count)
{
    for (int i = first; i < first + count && i < pc_item_frame.count; i++)
        if (pc_item_frame.item[i].kind != PC_ITEM_NONE)
            return 1;
    return 0;
}
/* The runs placed in the table `head` (a table drawn: pc_frame_table_draw's argument) lies in, in the order they draw: the slot the table's
 * drawing reaches first (a reverse table: the last), and at one slot the run placed last first (it was at the slot's head), those appended
 * at the end of a slot after them, and a spliced table's runs where the drawing reaches the entry it is drawn after (pc_frame_table_after),
 * before the runs placed there. The slots before the head are not reached; suppressed runs (kind none) draw nothing and are left out.
 * Returns how many runs, or -1 when no table holds `head`; pc_frame_table_run reads them. */
static int order_marker[ITEMS + 16384];
static const uint32_t* order_at[ITEMS + 16384]; /* (a spliced table's run: the entry it is drawn after) */
static int order_cell[ITEMS + 16384]; /* the run's cell packet (pc_frame_table_order), -1 none */
static int order_key_first[ITEMS + 16384 + 1];
static int64_t order_keys[ITEMS + 16384];
static int64_t order_slot_stride, order_head_key;
static int order_table;
typedef struct {
    long long key; /* (slot << 20, then the cell's place under it: past 32 bits for a table of 0x822 entries; Windows' long is 32 bits) */
    int marker, cell, cellno;
    const uint32_t* at;
} keyed;
static int keyed_cmp(const void* a, const void* b)
{
    const keyed *x = a, *y = b;
    return x->key < y->key ? -1 : x->key > y->key;
}
/* A batch item's cells (pc_frame_place_cells) are runs of their own at the draw: each takes the slot the item says (pc_frame_cell_depth: the
 * ordering table's slot past the marker's entry (it may lie before it), or 0 for a cell that is not drawn) and a marker packet of its own (the item's index and
 * the cell, past 16 bits: pc_frame_marker reads them), so the walk takes a cell as it takes any run. Within a slot the later cell draws first, as
 * the packets of one slot did. */
#define CELL_BITS 14
#define CELL_MAX (1 << CELL_BITS)
#define CELL_PACKETS 16384
extern int pc_frame_cell_depth(int first, int cell, int* depth) __attribute__((weak));
extern int pc_frame_cell_entry(int first, int cell) __attribute__((weak)); /* the cell's entry in its native list's sequence, -1 for a cell that is not native */
static uint32_t cell_packet[CELL_PACKETS][4];
static int cell_packets;
int pc_frame_table_order(const void* head)
{
    const uint32_t* h = head;
    int t = -1, n = 0;
    for (int i = 0; i < TABLES; i++)
        if (tables[i].base && h >= tables[i].base && h < tables[i].base + tables[i].n)
            t = i;
    if (t < 0)
        return -1;
    static keyed run[ITEMS + CELL_PACKETS];
    order_table = t;
    cell_packets = 0;
    for (int i = 0; i < marker_count && n < ITEMS + CELL_PACKETS; i++) {
        if (!markers[i].entry || !pc_frame_run_live(markers[i].first, markers[i].count))
            continue;
        if (markers[i].cells && !&pc_frame_cell_depth)
            continue;
        for (int cell = 0; cell < (markers[i].cells ? markers[i].cells : 1); cell++) {
            const uint32_t *e = markers[i].entry, *at = NULL;
            int packet = -1;
            if (markers[i].cells) {
                int depth = 0;
                if (cell >= CELL_MAX || cell_packets >= CELL_PACKETS || !pc_frame_cell_depth(markers[i].first, cell, &depth))
                    continue;
                e += depth;
                packet = cell_packets;
            }
            long long slot, sub;
            if (e >= tables[t].base && e < tables[t].base + tables[t].n) {
                slot = e - tables[t].base;
                sub = markers[i].tail ? (1LL << 19) + ITEMS + i : (1LL << 19) + (ITEMS - 1 - i);
            } else { /* a spliced table's run: at the entry the table is drawn after */
                slot = -1;
                for (int sp = 0; sp < 4 && slot < 0; sp++) {
                    int bt = -1;
                    for (int b = 0; b < TABLES; b++)
                        if (tables[b].base && b != t && splice_of[sp].head >= tables[b].base && splice_of[sp].head < tables[b].base + tables[b].n && e >= tables[b].base && e < tables[b].base + tables[b].n)
                            bt = b;
                    if (bt >= 0 && splice_of[sp].at >= tables[t].base && splice_of[sp].at < tables[t].base + tables[t].n) {
                        slot = splice_of[sp].at - tables[t].base;
                        at = splice_of[sp].at;
                        sub = (long long)(tables[bt].reverse ? tables[bt].n - 1 - (e - tables[bt].base) : e - tables[bt].base) * ITEMS + (ITEMS - 1 - i);
                    }
                }
                if (slot < 0)
                    continue;
            }
            long long from = h - tables[t].base;
            if (tables[t].reverse ? slot > from : slot < from) /* (drawing starts at `head`: the slots before it are not reached) */
                continue;
            /* (the key of a run, then the cell's place under it: the run's order is the key it had, scaled; the cells of one run draw last first) */
            run[n].key = (((tables[t].reverse ? -slot : slot) * (1LL << 20) + sub) * CELL_MAX) + (markers[i].tail ? cell : CELL_MAX - 1 - cell);
            run[n].marker = i, run[n].at = at, run[n].cell = packet, run[n].cellno = markers[i].cells ? cell : -1;
            if (packet >= 0) {
                uint32_t* w = cell_packet[cell_packets++];
                w[0] = 3u << 24, w[1] = MARKER, w[2] = ((uint32_t)markers[i].first & 0xffff) | (uint32_t)(cell + 1) << 16, w[3] = 1;
            }
            n++;
        }
    }
    qsort(run, (size_t)n, sizeof run[0], keyed_cmp);
    order_slot_stride = (tables[t].reverse ? -1 : 1) * (INT64_C(1) << 20) * CELL_MAX;
    order_head_key = (h - tables[t].base) * order_slot_stride;
    /* The cells of a native patch that follow each other in the walk and in its list (the list holds them in the order the table draws them) are one
     * run: the packet of the first names how many (past 16 bits of its last word). */
    int merged = 0;
    for (int i = 0; i < n; i++) {
        order_keys[i] = run[i].key;
        if (merged && run[i].cell >= 0 && run[i].marker == run[merged - 1].marker && run[i].at == run[merged - 1].at && &pc_frame_cell_entry) {
            keyed* head = &run[merged - 1];
            int length = (int)(cell_packet[head->cell][3] >> 16) + 1, first = markers[head->marker].first;
            int entry = pc_frame_cell_entry(first, head->cellno);
            if (entry >= 0 && length < 0xfff && pc_frame_cell_entry(first, run[i].cellno) == entry + length) {
                cell_packet[head->cell][3] = 1u | (uint32_t)(length + 1) << 16;
                continue;
            }
        }
        order_key_first[merged] = i;
        run[merged++] = run[i];
    }
    order_key_first[merged] = n;
    n = merged;
    for (int i = 0; i < n; i++)
        order_marker[i] = run[i].marker, order_at[i] = run[i].at, order_cell[i] = run[i].cell;
    return n;
}

const int64_t* pc_frame_table_keys(int run, int scene_from_head, int* count, int64_t* origin)
{
    *origin = order_head_key + scene_from_head * order_slot_stride;
    *count = order_key_first[run + 1] - order_key_first[run];
    return order_keys + order_key_first[run];
}
/* Run `k` of the last pc_frame_table_order: its marker packet, the entry it is placed at and (a spliced table's run) the entry of the
 * table drawn that its table is drawn after, else NULL. */
void pc_frame_table_run(int k, const void** packet, const void** entry, const void** at)
{
    *packet = order_cell[k] >= 0 ? (const void*)cell_packet[order_cell[k]] : markers[order_marker[k]].packet;
    *entry = markers[order_marker[k]].entry, *at = order_at[k];
}
/* The tripwire for a packet written into a table by hand: the frame's tables are made empty (pc_frame_table_clear writes no link) and
 * nothing is linked into them, so at the draw a slot with a link in it, or a marker whose tag got one, is a screen that still builds a
 * packet and links it. It would draw nothing now: logged (once per process; pc/tests/run.py and pc/tools/build_compare.py fail a suite or a
 * lane whose game log holds the line), the first slot's word with it. Returns how many linked words were found. */
int pc_frame_table_check(const void* head)
{
    static int told;
    const uint32_t* h = head;
    int found = 0;
    for (int t = 0; t < TABLES; t++) {
        if (!tables[t].base || h < tables[t].base || h >= tables[t].base + tables[t].n)
            continue;
        for (int i = 0; i < tables[t].n; i++)
            if (tables[t].base[i] & 0xffffff) {
                if (!found && !told++)
                    fprintf(stderr, "[ot] a raw packet is linked in a table: slot %d holds %08x\n", i, tables[t].base[i]);
                found++;
            }
    }
    for (int i = 0; i < marker_count; i++)
        if (markers[i].entry && (*(const uint32_t*)markers[i].packet & 0xffffff)) {
            if (!found && !told++)
                fprintf(stderr, "[ot] a raw packet is linked in a table: after a marker (%08x)\n", *(const uint32_t*)markers[i].packet);
            found++;
        }
    return found;
}

/* Developer coverage: the call sites that placed an item, by return address (dev_rpc.c effect_sites). */
#define SITES 4096
static int sites_on, sites_count, peak;
static const void* sites[SITES];
/* (a function's own return address: the call site of the effect that placed an item) */
#define NOTE_SITE() \
    do { \
        if (sites_on) { \
            const void* site = __builtin_return_address(0); \
            int i_; \
            for (i_ = 0; i_ < sites_count && sites[i_] != site; i_++) \
                ; \
            if (i_ == sites_count && sites_count < SITES) \
                sites[sites_count++] = site; \
        } \
    } while (0)

/* boot_runtime.c: one lowered packet drawn as a member of an ordering table. */
extern void pc_draw_item_packet(void* packet);
extern void pc_hwc_frame_room(void); /* hw_cmd.c */
extern void pc_hwc_begin_ot(void); /* hw_cmd.c */
extern void pc_hwc_end_ot(void);
extern void pc_gte_new_generation(void);

/* The frame's serial (a game frame's number: the classic UI's presenters keep what they read from one game frame for the next). */
static unsigned frame_serial;
static int sphere_item[ITEMS]; /* by item index: 1 + shape * 512 + point | intensity << 16 for a line item that is a segment of the targeting sphere, else 0 */
static short text_lift[ITEMS][2]; /* by item: pc_frame_text_lift's (dx, dy), and text_lifted 1 when set */
static unsigned char text_lifted[ITEMS];
void pc_frame_text_lift(int first, int end, int dx, int dy)
{
    if (first < 0)
        first = 0;
    if (end > pc_item_frame.count)
        end = pc_item_frame.count;
    for (int i = first; i < end; i++)
        text_lift[i][0] = (short)dx, text_lift[i][1] = (short)dy, text_lifted[i] = 1;
}

static pc_sphere_state sphere_now; /* the targeting sphere's shapes of this game frame (pc_sphere_begin) */
unsigned pc_frame_serial(void) { return frame_serial; }
/* Saved frames once stored rasterizer geometry with an optional exact bit.
 * The anchored flag distinguishes a saved centered placement from an unplaced item. */
void pc_frame_restore_placement(void)
{
    static const unsigned char layers[] = {
        PC_LAYER_FIXED_CENTER, PC_LAYER_FIXED_LEFT, PC_LAYER_FIXED_RIGHT, PC_LAYER_COVER_IMAGE,
        PC_LAYER_WORLD, PC_LAYER_VIEW_PIXELS, PC_LAYER_PROJECTED, PC_LAYER_SLIDING_MENU,
    };
    static const unsigned char exact_layers[] = {
        PC_LAYER_CENTERED_IMAGE, PC_LAYER_CLASSIC_LEFT, PC_LAYER_CLASSIC_RIGHT, PC_LAYER_EXACT_COVER_IMAGE,
        PC_LAYER_EXACT_WORLD, PC_LAYER_EXACT_VIEW_PIXELS, PC_LAYER_EXACT_PROJECTED, PC_LAYER_EXACT_SLIDING_MENU,
    };
    enum { saved_exact = 0x20 };
    for (int i = 0; i < pc_item_frame.count && i < ITEMS; i++) {
        pc_item* item = &pc_item_frame.item[i];
        if (!(item->flags & PC_ITEM_ANCHORED))
            continue;
        unsigned anchor = item->anchor;
        if (anchor < sizeof layers)
            item->anchor = layers[anchor];
        else if (anchor >= saved_exact && anchor - saved_exact < sizeof exact_layers)
            item->anchor = exact_layers[anchor - saved_exact];
    }
}

/* The game's state was put back (a save state loaded, a rewind, an engine reload resumed): what the presenters kept from the game frame before is another
 * time's. The serial skips, so no record is the frame before's of this one. */
static void variants_forget(void);
void pc_frame_restored(void)
{
    pc_frame_restore_placement();
    frame_serial += 2;
    clear_frame_dialogue();
    /* The items and the book are saved state and come back; the phase lists are host scratch attached to them by index, made in the other
     * time's frame: the restored frame has none and is drawn as the game draws it (else a rewind drew the lists of the frame before it, the
     * map's in-betweens at other items, into a picture its darkened background feeds on). */
    variants_forget();
}
const pc_present_path* pc_frame_drawing_present; /* the item being drawn's actor anchor (present_path.h; boot_runtime.c), NULL none */
int pc_frame_drawing_phase, pc_frame_drawing_phases; /* the item being drawn's phase tag (boot_runtime.c), 0 none */
const float* pc_frame_drawing_sub; /* the item being drawn's sub-pixel place (pc_item sub; boot_runtime.c), NULL none */

/* Phase lists (pc/docs/plans/2026-12-01-t2-display-rate.md, slice 1): an element the classic draw animates is drawn again by its own draw
 * function at the phases of the game frame the coming images show (k / phases of the way from the previous game frame), and each of
 * those lists is kept here with the tick's own items (phase `phases`, those of [first, end) of the frame). Host scratch of the frame being
 * built, not state: the items of the lists are never in the frame's list, the markers or the guest's packets; a frame restored from a
 * save state has none and is drawn as the game draws it. At draw a list is lowered where the tick's items of its depth are (before the
 * last of them drawn at that depth), each triangle tagged with its phase, and the renderer draws the one list its image is at. */
#define STRIDE 20 /* words per item in the packet arena: a mode packet (2) and the primitive (at most 15) */
#define PHASE_ITEMS 16384 /* (the map's rooms are 900 items a list: 12 lists at 144 Hz) */
#define PHASE_ELEMENTS 64
static struct {
    int phases, elements, count;
    struct {
        int first, end; /* the tick's items of the element */
        pc_present_path path; /* its anchor over an actor (present_path.h): its triangles follow it */
    } element[PHASE_ELEMENTS + 1];
    struct {
        pc_item item;
        int element, phase, attach; /* the element (1 ..); the phase (1 .. phases - 1); the tick's item index it draws before */
    } list[PHASE_ITEMS];
} variants;
static unsigned char variant_tick[ITEMS]; /* the tick's items of an element with phase lists: its number, tagged `phases` when drawn */
static unsigned char variant_attach[ITEMS];
static int variant_head[ITEMS]; /* the tick item's phase items as a chain: the last added first, as they draw (list index + 1, 0 none) */
static int variant_next[PHASE_ITEMS];
/* No phase lists: a new frame's start, or a restored frame's. */
static void variants_forget(void)
{
    if (variants.phases)
        memset(variant_tick, 0, sizeof variant_tick), memset(variant_attach, 0, sizeof variant_attach), memset(variant_head, 0, sizeof variant_head);
    variants.phases = variants.elements = variants.count = 0;
}
/* The nearest tick item by depth, for an element's items [first, end): they are sorted once by (depth, index), and an item of a phase list finds
 * its attachment by a search (the last item of the nearest depth: the first drawn there; what the scan over all of them found, in O(n) each). */
static struct {
    int element, first, end, count;
    unsigned serial;
    int order[ITEMS]; /* the tick's live items by depth, then by index */
    int last[ITEMS];  /* the last index of the depth a position holds */
} attach_index;
static int attach_cmp(const void* a, const void* b)
{
    int x = *(const int*)a, y = *(const int*)b, dx = pc_item_frame.item[x].depth, dy = pc_item_frame.item[y].depth;
    return dx != dy ? (dx < dy ? -1 : 1) : x - y;
}
static int attach_nearest(int element, int first, int end, int depth)
{
    int lo = 0, hi, i;
    if (attach_index.element != element || attach_index.first != first || attach_index.end != end || attach_index.serial != frame_serial) {
        int n = 0;
        for (i = first; i < end && i < pc_item_frame.count; i++)
            if (pc_item_frame.item[i].kind != PC_ITEM_NONE)
                attach_index.order[n++] = i;
        qsort(attach_index.order, (size_t)n, sizeof attach_index.order[0], attach_cmp);
        for (i = n - 1; i >= 0; i--)
            attach_index.last[i] = i + 1 < n && pc_item_frame.item[attach_index.order[i + 1]].depth == pc_item_frame.item[attach_index.order[i]].depth
                ? attach_index.last[i + 1] : attach_index.order[i];
        attach_index.element = element, attach_index.first = first, attach_index.end = end, attach_index.count = n, attach_index.serial = frame_serial;
    }
    hi = attach_index.count;
    if (!hi)
        return -1;
    while (lo < hi) { /* the first position whose depth is not under `depth` */
        int mid = (lo + hi) / 2;
        if (pc_item_frame.item[attach_index.order[mid]].depth < depth)
            lo = mid + 1;
        else
            hi = mid;
    }
    int above = lo < attach_index.count ? lo : -1, below = lo > 0 ? lo - 1 : -1;
    if (above < 0)
        return attach_index.last[below];
    if (below < 0)
        return attach_index.last[above];
    int da = pc_item_frame.item[attach_index.order[above]].depth - depth, db = depth - pc_item_frame.item[attach_index.order[below]].depth;
    if (da != db)
        return da < db ? attach_index.last[above] : attach_index.last[below];
    return attach_index.last[above] > attach_index.last[below] ? attach_index.last[above] : attach_index.last[below];
}
/* An element's tick items [first, end) are phase `phases` of its lists. Returns its number (0: none, too many elements in the frame). */
int pc_frame_variants_begin(int first, int end, int phases)
{
    if ((variants.phases && variants.phases != phases) || variants.elements == PHASE_ELEMENTS)
        return 0; /* (one set of phases a frame) */
    variants.phases = phases;
    int id = ++variants.elements;
    variants.element[id].first = first, variants.element[id].end = end, variants.element[id].path.has_world = 0;
    for (int i = first; i < end && i < pc_item_frame.count && i < ITEMS; i++)
        variant_tick[i] = (unsigned char)id;
    return id;
}
/* The element is drawn over an actor: the world point it is placed over at the previous frame and at this one (its triangles follow it). */
void pc_frame_variants_world(int element, const short prev[3], const short now[3])
{
    if (element < 1 || element > variants.elements)
        return;
    memcpy(variants.element[element].path.world_prev, prev, sizeof variants.element[element].path.world_prev);
    memcpy(variants.element[element].path.world_now, now, sizeof variants.element[element].path.world_now);
    variants.element[element].path.has_world = 1;
}
/* The items [first, count) just built (host-side, for phase k of the element whose tick's items are [tick_first, tick_end)): kept as the phase's list,
 * each attached to the tick's item of its depth (the nearest depth when the tick has none). */
/* One item of a phase list kept for the element: it is lowered at the tick's item of the nearest depth (the last of them). 0: the lists are full. */
static uint32_t* variant_arena; /* the lowered packets of the phase lists' items (draw_variants) */
static int bubble_phase_take(pc_item* it); /* bubble_native.inc */
static int variant_add(int element, int phase, const pc_item* it, int tick_first, int tick_end)
{
    int best;
    if (variants.count >= PHASE_ITEMS)
        return 0;
    best = attach_nearest(element, tick_first, tick_end, it->depth);
    if (best < 0)
        return 1;
    variants.list[variants.count].item = *it;
    variants.list[variants.count].item.flags &= (unsigned short)~PC_ITEM_PLACED;
    if (it->kind == PC_ITEM_BUBBLE && !bubble_phase_take(&variants.list[variants.count].item)) /* (its cells: the frame's table is not the list's) */
        return 0;
    variants.list[variants.count].element = element;
    variants.list[variants.count].phase = phase;
    variants.list[variants.count].attach = best;
    variant_next[variants.count] = variant_head[best];
    variant_head[best] = variants.count + 1;
    variant_attach[best] = 1;
    ++variants.count;
    return 1;
}
/* The items made from `first` on are the phase's list, in the order they were made (the last made draws first). 0: the lists are full. */
int pc_frame_variant_take(int element, int phase, int first, int tick_first, int tick_end)
{
    for (int i = first; i < pc_item_frame.count; i++)
        if (!variant_add(element, phase, &pc_item_frame.item[i], tick_first, tick_end))
            return 0;
    return 1;
}
/* The same for a list whose items were placed in an ordering table of the caller's (`base`, `n` entries, drawn from its last: a menu row's emit
 * links its glyphs, window, tile and gradient into five slots, which is what orders them, not the order they were made in): the runs placed
 * in it in the order they draw (the slot reached first, at one slot the run placed last), then any item not placed in it. 0: the lists are full. */
int pc_frame_variant_take_placed(int element, int phase, int first, int tick_first, int tick_end, const void* base, int n)
{
    static keyed run[ITEMS];
    static int order[ITEMS];
    static unsigned char taken[ITEMS];
    int runs = 0, count = 0;
    const uint32_t* b = base;
    for (int i = 0; i < marker_count && runs < ITEMS; i++) {
        const uint32_t* e = markers[i].entry;
        if (!e || e < b || e >= b + n || markers[i].first < first)
            continue;
        long long slot = e - b, sub = markers[i].tail ? (1LL << 19) + ITEMS + i : (1LL << 19) + (ITEMS - 1 - i);
        run[runs].key = ((-slot) << 20) + sub, run[runs].marker = i, run[runs].at = NULL;
        runs++;
    }
    qsort(run, (size_t)runs, sizeof run[0], keyed_cmp);
    memset(taken, 0, sizeof taken);
    for (int k = 0; k < runs; k++) {
        int m = run[k].marker;
        for (int i = markers[m].first; i < markers[m].first + markers[m].count && i < pc_item_frame.count; i++)
            if (!taken[i] && count < ITEMS)
                taken[i] = 1, order[count++] = i;
    }
    for (int i = pc_item_frame.count - 1; i >= first; i--) /* (what was not placed: drawn by the order it was made in, the last first) */
        if (!taken[i] && count < ITEMS)
            order[count++] = i;
    for (int k = count - 1; k >= 0; k--) /* (the list is drawn from its last: the first to draw goes in last) */
        if (!variant_add(element, phase, &pc_item_frame.item[order[k]], tick_first, tick_end))
            return 0;
    return 1;
}
/* Items [first, end) of the tick's are not in the phase lists (text that holds): drawn in every image. */
void pc_frame_variants_hold(int first, int end)
{
    for (int i = first; i < end && i < ITEMS; i++)
        variant_tick[i] = 0;
}
/* The element's phase lists are given up (one of them could not be made): its images show the tick's list alone. */
void pc_frame_variants_cancel(int element)
{
    if (element < 1 || element > variants.elements)
        return;
    int kept = 0;
    for (int i = variants.element[element].first; i < variants.element[element].end && i < ITEMS; i++)
        if (variant_tick[i] == element)
            variant_tick[i] = 0;
    for (int i = 0; i < variants.count; i++) {
        variant_attach[variants.list[i].attach] = 0, variant_head[variants.list[i].attach] = 0;
        if (variants.list[i].element != element)
            variants.list[kept++] = variants.list[i];
    }
    variants.count = kept;
    for (int i = 0; i < kept; i++) { /* (the lists that stay: chained again, their places in the list moved) */
        int at = variants.list[i].attach;
        variant_next[i] = variant_head[at], variant_head[at] = i + 1, variant_attach[at] = 1;
    }
}
/* A phase list is built in the frame's own list and taken out (pc_frame_variant_take): the items it makes past the frame's end, and the
 * frame's counts, are saved before and put back after, so the frame (saved state, hashed: the slots past its end hold the frame before's
 * items) is as it was; the markers it makes are cleared (markers past the count are zero, pc_snapshot_draw_book_links). A list that makes
 * more than SCRATCH_KEPT items is dropped (it overwrote what the frame holds past its end; pc_frame_scratch_end returns 0 and puts back
 * what it kept). */
#define SCRATCH_KEPT 384
static struct {
    int count, full, marks, keep;
    int bubbles[3]; /* the frame's bubble cells and the counts of them (bubble_native.inc) */
    pc_item item[PC_FRAME_SCRATCH_MAP];
} scratch_kept;
/* `keep` items and markers (0: SCRATCH_KEPT; at most PC_FRAME_SCRATCH_MAP: a list of the map's rooms) are kept: what it costs each time. */
static void bubble_mark(int mark[3]);          /* bubble_native.inc */
static void bubble_restore(const int mark[3]);
void pc_frame_scratch_begin_keep(int keep)
{
    keep = keep <= 0 ? SCRATCH_KEPT : keep > PC_FRAME_SCRATCH_MAP ? PC_FRAME_SCRATCH_MAP : keep;
    int n = ITEMS - pc_item_frame.count < keep ? ITEMS - pc_item_frame.count : keep;
    scratch_kept.keep = keep;
    bubble_mark(scratch_kept.bubbles);
    scratch_kept.count = pc_item_frame.count, scratch_kept.full = pc_item_frame.full, scratch_kept.marks = marker_count;
    memcpy(scratch_kept.item, &pc_item_frame.item[pc_item_frame.count], (size_t)n * sizeof scratch_kept.item[0]);
}
void pc_frame_scratch_begin(void) { pc_frame_scratch_begin_keep(0); }
int pc_frame_scratch_end(void)
{
    int keep = scratch_kept.keep, made = pc_item_frame.count - scratch_kept.count, marks = marker_count - scratch_kept.marks;
    int n = ITEMS - scratch_kept.count < keep ? ITEMS - scratch_kept.count : keep;
    memcpy(&pc_item_frame.item[scratch_kept.count], scratch_kept.item, (size_t)n * sizeof scratch_kept.item[0]);
    if (marks > 0)
        memset(&markers[scratch_kept.marks], 0, (size_t)marks * sizeof markers[0]);
    pc_item_frame.count = scratch_kept.count, pc_item_frame.full = scratch_kept.full, marker_count = scratch_kept.marks;
    bubble_restore(scratch_kept.bubbles);
    return made <= keep && marks <= keep;
}
unsigned long long pc_frame_variants_cost_begin(void) { return pc_cost_begin(); }
void pc_frame_variants_cost_end(unsigned long long start) { pc_cost_end(PC_COST_PHASES, start); }


/* ---- The item census (RPC item_census; pc/tools/effect_census.py): which game code made the frame's items ----
 * While on, each item added records the callers that made it (return addresses), and each finished frame tallies its items by that
 * site: items, polygons, triangles, the frames a site drew in and its most in one frame. The tool names the addresses from the binary's
 * symbols. Measurement only: it changes nothing the game or the renderer sees. */
#define CENSUS_SITES 4096 /* (a battle room with its enemies makes more than 768: a site lost is a glyph the text census cannot tell) */
#define CENSUS_DEPTH 8
/* Text (pc/tools/text_census.py): an item that is a glyph of the game's font pages or a word picture (ui_text.c identify, ui_labels.h) is
 * a glyph of the site, claimed when a record of a native presenter holds it (its kind: the presenter draws it, not the item) and free
 * when the item itself is drawn (the game's own quad, the typography swapping the glyph in its cell). Per site: glyphs free and claimed,
 * by style (PC_UI_TEXT_*, then the word pictures), the record kind last seen claiming one, and the text of its frame with the most. */
#define CENSUS_TEXT 72
typedef struct {
    void* at[CENSUS_DEPTH];
    unsigned items, polygons, triangles, frames, peak, kinds[16];
    unsigned in_frame, seen_frame;
    unsigned glyphs_free, glyphs_claimed, styles[8], glyph_frames, glyph_seen;
    int claim_kind;
    char text[CENSUS_TEXT], best[CENSUS_TEXT];
    unsigned text_n, best_n;
} census_site;
static census_site* census_table;
static unsigned census_count, census_frames, census_lost;
extern char* pc_game_stack(size_t*); /* boot_runtime.c */
static unsigned prim_triangles(const pc_item* it, unsigned* polygons); /* prim_native.inc */
static unsigned short census_of[ITEMS];

static void census_note(int index)
{
#ifndef _WIN32
    /* The callers: the words of the live stack that are return addresses (past a call instruction in the program's text). The C units keep
     * no frame pointer, and the unwinder of backtrace() crashes in the effect plugins' frames, so the stack is read, never followed. */
    extern char __executable_start, etext;
    extern char __start_rood_game_text[] __attribute__((weak)), __stop_rood_game_text[] __attribute__((weak)); /* (the game's code is a section of its own, past etext) */
    void* at[CENSUS_DEPTH] = { 0 };
    int n = 0, skipped = 0;
    void** word = __builtin_frame_address(0);
    size_t stack_size = 0;
    char* stack = pc_game_stack(&stack_size); /* (the game runs on a stack of its own: boot_runtime.c) */
    void** stack_end = stack && (char*)word >= stack && (char*)word < stack + stack_size ? (void**)(stack + stack_size) : word;
    for (int k = 0; k < 1536 && n < CENSUS_DEPTH && word + 1 <= stack_end; k++, word++) {
        const unsigned char* ret = (const unsigned char*)*word;
        const int in_program = ret >= (const unsigned char*)&__executable_start + 8 && ret < (const unsigned char*)&etext;
        const int in_game = __start_rood_game_text && ret >= (const unsigned char*)__start_rood_game_text + 8 && ret < (const unsigned char*)__stop_rood_game_text;
        if (!in_program && !in_game) /* (the two text ranges only: between them is not mapped) */
            continue;
        if (!(ret[-5] == 0xe8 || ret[-2] == 0xff || ret[-3] == 0xff || ret[-4] == 0xff || ret[-6] == 0xff || ret[-7] == 0xff))
            continue;
        if (skipped++ < 1) /* (pc_frame_add's own return into its caller's helper stays: the first is census_note's caller) */
            continue;
        at[n++] = (void*)ret;
    }
    unsigned i;
    for (i = 0; i < census_count; i++)
        if (!memcmp(census_table[i].at, at, (size_t)n * sizeof at[0]) && (n == CENSUS_DEPTH || !census_table[i].at[n]))
            break;
    if (i == census_count) {
        if (census_count == CENSUS_SITES) {
            census_lost++, census_of[index] = 0xffff;
            return;
        }
        memset(&census_table[i], 0, sizeof census_table[i]);
        memcpy(census_table[i].at, at, (size_t)n * sizeof at[0]);
        census_count++;
    }
    census_of[index] = (unsigned short)i;
#else
    (void)index;
#endif
}
/* A glyph's text into the site's frame text (UTF-8; a word picture in brackets). */
static void census_text(census_site* s, unsigned cp, const char* word)
{
    if (s->glyph_seen != census_frames) {
        if (s->text_n > s->best_n)
            memcpy(s->best, s->text, sizeof s->best), s->best_n = s->text_n;
        s->glyph_seen = census_frames, s->glyph_frames++, s->text_n = 0, s->text[0] = 0;
    }
    char buf[40];
    int n = 0;
    if (word)
        n = snprintf(buf, sizeof buf, "[%s]", word);
    else if (cp < 0x80)
        buf[n++] = (char)cp;
    else if (cp < 0x800)
        buf[n++] = (char)(0xc0 | cp >> 6), buf[n++] = (char)(0x80 | (cp & 63));
    else
        buf[n++] = (char)(0xe0 | cp >> 12), buf[n++] = (char)(0x80 | (cp >> 6 & 63)), buf[n++] = (char)(0x80 | (cp & 63));
    if (n > 0 && s->text_n + (unsigned)n < CENSUS_TEXT - 1)
        memcpy(s->text + s->text_n, buf, (size_t)n), s->text_n += (unsigned)n, s->text[s->text_n] = 0;
}
extern unsigned pc_ui_text_glyph_style_at(unsigned, unsigned, int, int, int, int, int*) __attribute__((weak));
extern const char* pc_ui_text_label_at(int, int, int, int, int, int) __attribute__((weak));
static short census_claim[ITEMS]; /* the record kind holding an item (0: none), -kind when its presenter is off */
/* The records' items, as the frame's records are handed to the renderer (pc_frame_ui_submit: they are cleared then, before the frame's tally). */
static void census_claims(void)
{
    for (int r = 0; r < book.ui_count; r++) {
        int on = !pc_present_ui_record_on || pc_present_ui_record_on(book.ui[r].kind);
        for (int k = book.ui_ticks[r][0]; k < book.ui_ticks[r][1] && k < ITEMS; k++)
            census_claim[k] = (short)(on ? book.ui[r].kind : -book.ui[r].kind);
    }
    for (int r = 0; r < ordered_ui_count; r++)
        for (int k = ordered_ui[r].first; k < ordered_ui[r].end && k < ITEMS; k++)
            census_claim[k] = (short)ordered_ui[r].ui.kind;
}
/* An item's glyph: the code point and style (PC_UI_TEXT_*), or a word picture (*word); 0 for none. */
static unsigned census_glyph(const pc_item* it, unsigned page, int* style, const char** word)
{
    int u0, v0, u1, v1;
    if (it->kind == PC_ITEM_SPRITE)
        u0 = it->u[0], v0 = it->v[0], u1 = it->u[0] + it->w - 1, v1 = it->v[0] + it->h - 1;
    else if (it->kind == PC_ITEM_POLY && (it->flags & PC_ITEM_TEXTURED)) {
        u0 = u1 = it->u[0], v0 = v1 = it->v[0];
        for (int k = 1; k < it->verts && k < 4; k++) {
            u0 = it->u[k] < u0 ? it->u[k] : u0, u1 = it->u[k] > u1 ? it->u[k] : u1;
            v0 = it->v[k] < v0 ? it->v[k] : v0, v1 = it->v[k] > v1 ? it->v[k] : v1;
        }
    } else
        return 0;
    *word = NULL;
    unsigned cp = pc_ui_text_glyph_style_at ? pc_ui_text_glyph_style_at(page, it->clut, u0, v0, u1, v1, style) : 0;
    if (!cp && it->kind == PC_ITEM_POLY && pc_ui_text_glyph_style_at) /* (a quad's corners one past its last texel) */
        cp = pc_ui_text_glyph_style_at(page, it->clut, u0, v0, u1 - 1, v1 - 1, style);
    if (cp)
        return cp;
    if (pc_ui_text_label_at && (page >> 7 & 3) == 0 && u1 - u0 >= 8 && v1 - v0 >= 5) {
        const char* w = pc_ui_text_label_at((int)(page & 15) * 64, (int)(page >> 4 & 1) * 256, u0, v0, u1, v1);
        if (w) {
            *word = w, *style = 7;
            return 1;
        }
    }
    return 0;
}

/* The finished frame's items, tallied by site. */
static void census_frame(void)
{
    census_frames++;
    unsigned page = 0;
    for (int i = 0; i < pc_item_frame.count; i++) {
        const pc_item* it = &pc_item_frame.item[i];
        if (it->kind == PC_ITEM_MODE_SET)
            page = it->mode;
        if (it->kind == PC_ITEM_NONE || census_of[i] == 0xffff)
            continue;
        census_site* s = &census_table[census_of[i]];
        int style = 0;
        const char* word = NULL;
        unsigned cp = census_glyph(it, it->mode == PC_ITEM_INHERIT ? page : it->mode, &style, &word);
        if (cp) {
            if (census_claim[i] > 0)
                s->glyphs_claimed++, s->claim_kind = census_claim[i];
            else
                s->glyphs_free++, s->claim_kind = census_claim[i] ? census_claim[i] : s->claim_kind;
            s->styles[style & 7]++;
            census_text(s, cp, word);
        }
        if (s->seen_frame != census_frames)
            s->seen_frame = census_frames, s->in_frame = 0, s->frames++;
        s->in_frame++, s->items++;
        if (s->in_frame > s->peak)
            s->peak = s->in_frame;
        s->kinds[it->kind & 15]++;
        if (it->kind == PC_ITEM_POLY || it->kind == PC_ITEM_SCREEN)
            s->polygons++, s->triangles += it->verts == 4 ? 2u : 1u;
        else if (it->kind == PC_ITEM_PRIM) /* (a batch: the polygons the renderer makes of it) */
            { unsigned drawn = 0; s->triangles += prim_triangles(it, &drawn), s->polygons += drawn; }
    }
    memset(census_claim, 0, sizeof census_claim);
}
int pc_item_census_json(char* out, int size, int on, int reset)
{
    int n = 0;
    if (on >= 0) {
        if (on && !census_table)
            census_table = calloc(CENSUS_SITES, sizeof *census_table);
        census_on = on && census_table != NULL;
    }
    n += snprintf(out + n, (size_t)(size - n), "{\"on\":%d,\"frames\":%u,\"lost\":%u,\"sites\":[", census_on, census_frames, census_lost);
    /* (the sites that drew glyphs first, then the others: a reply too long for `out` drops sites the text census does not read; `untold`
     * counts the dropped ones, `untold_glyphs` those of them that drew glyphs) */
    unsigned untold = 0, untold_glyphs = 0;
    for (int pass = 0; pass < 2; ++pass)
    for (unsigned i = 0; i < census_count; i++) {
        const census_site* s = &census_table[i];
        if (!s->items || (pass == 0) != (s->glyphs_free + s->glyphs_claimed != 0))
            continue;
        if (n >= size - 1200) {
            ++untold, untold_glyphs += pass == 0;
            continue;
        }
        n += snprintf(out + n, (size_t)(size - n), "%s{\"at\":[", out[n - 1] != '[' ? "," : "");
        for (int k = 0; k < CENSUS_DEPTH && s->at[k]; k++)
            n += snprintf(out + n, (size_t)(size - n), "%s%llu", k ? "," : "", (unsigned long long)(uintptr_t)s->at[k]);
        n += snprintf(out + n, (size_t)(size - n), "],\"items\":%u,\"polygons\":%u,\"triangles\":%u,\"frames\":%u,\"peak\":%u,\"kinds\":[", s->items, s->polygons,
            s->triangles, s->frames, s->peak);
        for (int k = 0; k < 15; k++)
            n += snprintf(out + n, (size_t)(size - n), "%s%u", k ? "," : "", s->kinds[k]);
        n += snprintf(out + n, (size_t)(size - n), "]");
        if (s->glyphs_free + s->glyphs_claimed) {
            const char* text = s->text_n > s->best_n ? s->text : s->best;
            n += snprintf(out + n, (size_t)(size - n), ",\"glyphs_free\":%u,\"glyphs_claimed\":%u,\"glyph_frames\":%u,\"claim\":%d,\"styles\":[",
                s->glyphs_free, s->glyphs_claimed, s->glyph_frames, s->claim_kind);
            for (int k = 0; k < 8; k++)
                n += snprintf(out + n, (size_t)(size - n), "%s%u", k ? "," : "", s->styles[k]);
            n += snprintf(out + n, (size_t)(size - n), "],\"text\":\"");
            for (const char* c = text; *c && n < size - 1100; c++)
                n += (*c == '"' || *c == '\\') ? snprintf(out + n, (size_t)(size - n), "\\%c", *c)
                    : (unsigned char)*c < 0x20 ? snprintf(out + n, (size_t)(size - n), " ") : snprintf(out + n, (size_t)(size - n), "%c", *c);
            n += snprintf(out + n, (size_t)(size - n), "\"");
        }
        n += snprintf(out + n, (size_t)(size - n), "}");
    }
    n += snprintf(out + n, (size_t)(size - n), "],\"untold\":%u,\"untold_glyphs\":%u}", untold, untold_glyphs);
    if (reset && census_table) {
        memset(census_table, 0, CENSUS_SITES * sizeof *census_table);
        census_count = census_frames = census_lost = 0;
    }
    return n;
}


static void bubble_begin(void); /* bubble_native.inc */
static void prim_begin(void);   /* prim_native.inc */
int pc_frame_has_sky(void)
{
    for (int i = 0; i < pc_item_frame.count; ++i)
        if (pc_item_frame.item[i].kind == PC_ITEM_SKY)
            return 1;
    return 0;
}

void pc_frame_begin(void)
{
    if (census_on)
        census_frame();
    if (pc_item_frame.count > peak)
        peak = pc_item_frame.count;
    if (!last_frame)
        last_frame = calloc(1, sizeof *last_frame);
    if (last_frame) {
        last_frame->count = pc_item_frame.count;
        memcpy(last_frame->item, pc_item_frame.item, (size_t)pc_item_frame.count * sizeof pc_item_frame.item[0]);
    }
    pc_item_frame.count = 0;
    pc_item_frame.full = 0;
    clear_frame_ui();
    ++frame_serial;
    text_swept = 0, text_mode = 0, text_left_count = 0;
    variants_forget();
    memset(markers, 0, (size_t)marker_count * sizeof markers[0]); /* (markers past the count are zero) */
    marker_count = 0;
    memset(splice_of, 0, sizeof splice_of);
    bubble_begin();
    prim_begin();
    sphere_now.shape[0].on = sphere_now.shape[1].on = 0;
    memset(sphere_item, 0, sizeof sphere_item);
}

extern int pc_hw_active __attribute__((weak));
extern int pc_ui_menus __attribute__((weak));
extern int pc_classic_capturing(void) __attribute__((weak));
extern int pc_classic_parity_on(void) __attribute__((weak));

/* The dialogue presenter draws every talk bubble, band and box text, whichever menus are on (the modern menus draw none of them). */
int pc_dialogue_present_on(void)
{
    return &pc_hw_active && pc_hw_active
        && (!pc_classic_capturing || !pc_classic_capturing())
        && (!pc_classic_parity_on || !pc_classic_parity_on());
}

static struct {
    unsigned serial, lifetime, identity;
    int state, x, y, center_x, center_y, scale;
} dialogue_box[8];

static pc_ui_record dialogue_sample(int kind, int box)
{
    pc_ui_record record = { .kind = kind };
    record.dialogue.box = box;
    record.dialogue.lifetime = dialogue_box[box].lifetime;
    record.dialogue.state = dialogue_box[box].state;
    record.dialogue.x = dialogue_box[box].x, record.dialogue.y = dialogue_box[box].y;
    record.dialogue.center_x = dialogue_box[box].center_x, record.dialogue.center_y = dialogue_box[box].center_y;
    record.dialogue.scale = dialogue_box[box].scale;
    return record;
}

void pc_dialogue_box(int box, int state, unsigned identity, int x, int y, int center_x, int center_y, int scale)
{
    if (!pc_dialogue_present_on())
        return;
    if (dialogue_box[box].serial != frame_serial - 1 || !dialogue_box[box].state
        || (state > 0 && state < dialogue_box[box].state)
        || (state > 0 && dialogue_box[box].state < 0)
        || dialogue_box[box].identity != identity)
        dialogue_box[box].lifetime = frame_serial;
    dialogue_box[box].serial = frame_serial;
    dialogue_box[box].identity = identity;
    dialogue_box[box].state = state;
    dialogue_box[box].x = x, dialogue_box[box].y = y;
    dialogue_box[box].center_x = center_x, dialogue_box[box].center_y = center_y;
    dialogue_box[box].scale = scale;
}

static pc_ui_record dialogue_text;
static int dialogue_arrow = -1;

void pc_dialogue_text_begin(int box, int fixed, int anchor)
{
    if (!pc_dialogue_present_on())
        return;
    dialogue_text = dialogue_sample(PC_UI_DIALOGUE_TEXT, box);
    dialogue_text.dialogue.text.fixed = fixed;
    dialogue_text.dialogue.text.anchor = anchor;
    dialogue_first = pc_item_frame.count;
    dialogue_arrow = -1;
}

void pc_dialogue_arrow(int frame)
{
    if (dialogue_first >= 0)
        dialogue_arrow = frame;
}

extern int pc_text_line_align_now(void) __attribute__((weak)); /* ui_text.c: how the printer at work says it sets its line */
void pc_dialogue_glyph(int code, int bank, int style, unsigned brightness,
    int x, int y, int advance, int scale)
{
    if (dialogue_first < 0)
        return;
    pc_ui_dialogue* run = &dialogue_text.dialogue;
    if (run->text.count < PC_UI_DIALOGUE_GLYPHS) {
        run->text.glyph[run->text.count++] = (pc_ui_dialogue_glyph){
            .code = code, .bank = bank, .style = style, .brightness = brightness,
            .x = x, .y = y, .advance = advance, .scale = scale, .arrow = dialogue_arrow,
            .align = (signed char)(&pc_text_line_align_now ? pc_text_line_align_now() : 0)
        };
    } else {
        run->text.count = 0;
        dialogue_first = -1;
    }
    dialogue_arrow = -1;
}

void pc_dialogue_text_end(int opacity)
{
    if (dialogue_first < 0)
        return;
    dialogue_text.dialogue.text.opacity = opacity;
    if (pc_item_frame.count > dialogue_first)
        pc_frame_ui_add_ordered(&dialogue_text, dialogue_first, pc_item_frame.count);
    dialogue_first = -1;
}

void pc_dialogue_frame(int box, const unsigned char* art, int size, int tail, int flip,
    int brightness, const int rect[4], int first)
{
    if (!pc_dialogue_present_on() || !dialogue_box[box].state || size > PC_UI_DIALOGUE_ART)
        return;
    pc_ui_record record = dialogue_sample(PC_UI_DIALOGUE_FACE, box);
    pc_ui_dialogue* window = &record.dialogue;
    window->frame.x = rect[0], window->frame.y = rect[1];
    window->frame.w = rect[2], window->frame.h = rect[3];
    window->frame.size = size, window->frame.tail = tail, window->frame.flip = flip;
    window->frame.brightness = brightness;
    memcpy(window->frame.art, art, (size_t)size);
    for (int i = first; i < pc_item_frame.count; ++i) {
        const pc_item* item = &pc_item_frame.item[i];
        if (item->kind != PC_ITEM_BUBBLE)
            continue;
        record.kind = item->verts == 1 ? PC_UI_DIALOGUE_FACE : PC_UI_DIALOGUE_SHADOW;
        pc_frame_ui_add_ordered(&record, i, i + 1);
    }
}

extern float pc_info_box_feather_min, pc_info_box_feather_max, pc_info_box_alpha_near, pc_info_box_alpha_far;
extern float pc_info_box_cover, pc_info_box_inset, pc_info_box_header_dy;

void pc_dialogue_band(int box, int top, int edge, int lines, int wh, int uv, int left, int first)
{
    if (!pc_dialogue_present_on() || !dialogue_box[box].state)
        return;
    pc_ui_record record = dialogue_sample(PC_UI_DIALOGUE_BAND, box);
    record.dialogue.band.top = top, record.dialogue.band.edge = edge, record.dialogue.band.lines = lines;
    record.dialogue.band.wh = wh, record.dialogue.band.uv = uv, record.dialogue.band.left = left;
    record.dialogue.band.feather_min = pc_info_box_feather_min;
    record.dialogue.band.feather_max = pc_info_box_feather_max;
    record.dialogue.band.alpha_near = pc_info_box_alpha_near;
    record.dialogue.band.alpha_far = pc_info_box_alpha_far;
    record.dialogue.band.cover = pc_info_box_cover;
    record.dialogue.band.inset = pc_info_box_inset;
    record.dialogue.band.header_dy = pc_info_box_header_dy;
    int end = pc_item_frame.count;
    if (wh && first < end && pc_item_frame.item[end - 1].kind == PC_ITEM_SPRITE) {
        --end;
        record.kind = PC_UI_DIALOGUE_HEADER;
        pc_frame_ui_add_ordered(&record, end, end + 1);
        record.kind = PC_UI_DIALOGUE_BAND;
    }
    if (first < end)
        pc_frame_ui_add_ordered(&record, first, end);
}

/* A full-screen fade the game draws (the screen transition, the credits' skip): published as a record of its level, sign and place in the
 * draw order, and not drawn as the quad it is; the present pass draws it at each image's level. `item` is the quad's item. */
int pc_screen_fade_present_on(void)
{
    return &pc_hw_active && pc_hw_active && (!&pc_ui_menus || !pc_ui_menus)
        && (!pc_classic_capturing || !pc_classic_capturing())
        && (!pc_classic_parity_on || !pc_classic_parity_on());
}

void pc_screen_fade(int item, int level, int white, int flat)
{
    if (!pc_screen_fade_present_on() || item < 0 || item >= pc_item_frame.count
        || (pc_item_frame.item[item].kind != PC_ITEM_SCREEN && pc_item_frame.item[item].kind != PC_ITEM_TILE))
        return;
    pc_ui_record record = { .kind = PC_UI_SCREEN_FADE,
        .dialogue.fade = { .level = level, .white = white, .flat = flat } };
    pc_frame_ui_add_ordered(&record, item, item + 1);
}

/* A fade the game draws as a step each frame over a picture it keeps (the title's 64 tiles): the game draws its tile as always, so its own picture
 * (and every byte of its memory) is the same; this is the step as a number, for the present pass to show the fraction of it each image has passed
 * since the frame arrived. Call after the tile's draw. `level` 0..255, `white` adds. */
void pc_screen_fade_step(int level, int white)
{
    if (!pc_screen_fade_present_on())
        return;
    pc_ui_record record = { .kind = PC_UI_SCREEN_FADE,
        .dialogue.fade = { .level = level, .white = white, .flat = 1, .step = 1 } };
    pc_frame_ui_add_immediate(&record);
    pc_frame_ui_submit();
}

/* The same for the tiles drawn at once (vs_now_tile, from item `first` on: the file menu's fade-out, a level over a picture it redraws each frame, drawn last): the tile
 * is left out of the hardware picture (drawn into the game's own, as ever) and the level is published for the present pass. Call before vs_now_end
 * with the first item of the draw. Both the game's own site and rood.classic's may make it in one frame: one record. */
void pc_screen_fade_immediate(int first, int level, int white)
{
    if (!pc_screen_fade_present_on() || first < 0)
        return;
    int found = 0;
    for (int i = first; i < pc_item_frame.count; ++i)
        if (pc_item_frame.item[i].kind == PC_ITEM_TILE && pc_item_frame.item[i].w >= 320 && pc_item_frame.item[i].h >= 224) /* (the screen's tile alone: the draw may hold others) */
            pc_item_frame.item[i].flags |= PC_ITEM_HW_HIDDEN, found = 1;
    if (!found)
        return;
    for (int i = 0; i < ordered_ui_count; ++i)
        if (ordered_ui[i].ui.kind == PC_UI_SCREEN_FADE && !ordered_ui[i].ui.dialogue.fade.step)
            return;
    pc_ui_record record = { .kind = PC_UI_SCREEN_FADE,
        .dialogue.fade = { .level = level, .white = white, .flat = 1, .last = 1 } };
    pc_frame_ui_add_immediate(&record);
    pc_frame_ui_submit();
}

/* Screen art that fades by its colour (the logos, the credits' backdrop, Game Over's choices, the OKs of the Workshop and Storage: ui_damage.h PC_UI_SCREEN_ART): the sprites
 * of items `first` .. `end` and their grey level this game frame, published for the present pass to draw at each image's level; the sprites are left out of
 * the hardware picture (drawn into the game's own, as ever).
 * `level` is the sprites' colour (0..255), `from` the level before the art's first frame. The edge the sprites hold is their items' placement; a run of
 * the raw printer's small capitals (one group, 10 high) is a word. `immediate`: the items are drawn at once (vs_now_end, after this call), not with the
 * frame's ordering table. */
void pc_frame_screen_art(int first, int end, int id, int level, int from, int immediate)
{
    if (!&pc_hw_active || !pc_hw_active
        || (pc_classic_capturing && pc_classic_capturing()) || (pc_classic_parity_on && pc_classic_parity_on())
        || first < 0 || end > pc_item_frame.count || first >= end || end - first > PC_UI_ART_CELLS)
        return;
    const pc_view_geometry edge = pc_frame_item_placement(&pc_item_frame.item[first]).geometry;
    pc_ui_record record = { .kind = PC_UI_SCREEN_ART, .art = { .id = id, .level = level, .from = from,
        .anchor = edge == PC_VIEW_LEFT ? PC_HUD_ANCHOR_LEFT : edge == PC_VIEW_RIGHT ? PC_HUD_ANCHOR_RIGHT : PC_HUD_ANCHOR_CENTRE,
        .word = pc_item_frame.item[first].group != 0 } };
    for (int i = first; i < end; ++i) {
        const pc_item* it = &pc_item_frame.item[i];
        if (it->kind != PC_ITEM_SPRITE)
            return;
        record.art.word &= it->group == pc_item_frame.item[first].group && it->h == 10;
        record.art.cell[record.art.count++] = (pc_ui_cell){ .x = it->x[0], .y = it->y[0], .w = it->w, .h = it->h,
            .u = it->u[0], .v = it->v[0], .tex_w = it->w, .tex_h = it->h, .tpage = it->mode & 0x1ffu, .clut = it->clut,
            .semi = (it->flags & PC_ITEM_SEMI) != 0, .raw = it->flags & PC_ITEM_RAW ? 1 : 0 };
    }
    if (!immediate) {
        pc_frame_ui_add_ordered(&record, first, end);
        return;
    }
    for (int i = first; i < end; ++i)
        pc_item_frame.item[i].flags |= PC_ITEM_HW_HIDDEN;
    pc_frame_ui_add_immediate(&record);
    pc_hwc_ui_position(ordered_ui[ordered_ui_count - 1].ui.order);
    pc_frame_ui_submit();
}

void pc_dialogue_terminal(int box, int opacity, int item)
{
    if (!pc_dialogue_present_on() || item < 0 || item >= pc_item_frame.count
        || dialogue_box[box].serial != frame_serial - 1)
        return;
    pc_ui_record record = dialogue_sample(opacity ? PC_UI_DIALOGUE_TEXT : PC_UI_DIALOGUE_FACE, box);
    dialogue_box[box].state = 0;
    record.dialogue.state = record.dialogue.scale = 0;
    record.dialogue.x = record.dialogue.center_x, record.dialogue.y = record.dialogue.center_y;
    pc_frame_ui_add_ordered(&record, item, item + 1);
}

/* Classic claims can replace a tick's travelling item markers. The
 * publication still belongs to that draw site and its new table positions. */
void pc_dialogue_retarget(int first, int end, int replacement, int last)
{
    for (int i = 0; i < ordered_ui_count; ++i) {
        const int kind = ordered_ui[i].ui.kind;
        const int begin = ordered_ui[i].first, finish = ordered_ui[i].end;
        if (kind != PC_UI_DIALOGUE_TEXT || begin < first || finish > end)
            continue;
        int lo = last, hi = last;
        for (int j = replacement; j < last; ++j) {
            if (pc_item_frame.item[j].kind == PC_ITEM_SPRITE) {
                if (lo == last)
                    lo = j;
                hi = j + 1;
            }
        }
        ordered_ui[i].first = lo, ordered_ui[i].end = hi;
    }
}

static pc_item spare; /* where a full frame's item goes: never drawn */

static pc_item spare; /* where a full frame's item goes: never drawn */

static pc_item spare; /* where a full frame's item goes: never drawn */

static pc_item spare; /* where a full frame's item goes: never drawn */

pc_item* pc_frame_add(int kind, int depth)
{
    if (pc_item_frame.count == ITEMS) {
        if (!pc_item_frame.full++)
            fprintf(stderr, "[items] a frame holds %d items: the rest are left out\n", ITEMS);
        return NULL;
    }
    pc_item* it = &pc_item_frame.item[pc_item_frame.count++];
    text_lifted[pc_item_frame.count - 1] = 0;
    if (census_on)
        census_note(pc_item_frame.count - 1);
    memset(it, 0, sizeof *it);
    it->kind = (uint8_t)kind;
    it->depth = depth;
    return it;
}

void pc_frame_tile(int depth, int x, int y, int w, int h, int rgb, int mode, int flags)
{
    pc_item* it = pc_frame_add(PC_ITEM_TILE, depth);
    if (!it)
        return;
    it->flags = (uint8_t)flags;
    it->mode = (uint16_t)mode;
    it->x[0] = (int16_t)x, it->y[0] = (int16_t)y, it->w = (int16_t)w, it->h = (int16_t)h;
    it->rgb[0][0] = (uint8_t)rgb, it->rgb[0][1] = (uint8_t)(rgb >> 8), it->rgb[0][2] = (uint8_t)(rgb >> 16);
}

void pc_frame_sprite(int depth, int x, int y, int w, int h, int u, int v, int rgb, int clut, int mode, int flags)
{
    pc_item* it = pc_frame_add(PC_ITEM_SPRITE, depth);
    if (!it)
        return;
    it->flags = (uint8_t)flags;
    it->mode = (uint16_t)mode;
    it->clut = (uint16_t)clut;
    it->x[0] = (int16_t)x, it->y[0] = (int16_t)y, it->w = (int16_t)w, it->h = (int16_t)h;
    it->u[0] = (uint8_t)u, it->v[0] = (uint8_t)v;
    it->rgb[0][0] = (uint8_t)rgb, it->rgb[0][1] = (uint8_t)(rgb >> 8), it->rgb[0][2] = (uint8_t)(rgb >> 16);
}

int pc_frame_count(void) { return pc_item_frame.count; }
void pc_frame_photo_layer(int first, int end, int layer)
{
    for (int i = first; i < end && i < pc_item_frame.count; ++i)
        if (!pc_item_frame.item[i].photo_layer)
            pc_item_frame.item[i].photo_layer = (unsigned char)layer;
}

/* The classic layer's site range (draw_items.h). */
static int site_first, site_end;
void pc_frame_site(int first, int end) { site_first = first, site_end = end; }
void pc_frame_site_range(int* first, int* end) { *first = site_first, *end = site_end; }

int pc_frame_suppress(int first, int end)
{
    int n = 0;
    for (int i = first < 0 ? 0 : first; i < end && i < pc_item_frame.count; i++)
        if (pc_item_frame.item[i].kind != PC_ITEM_NONE)
            pc_item_frame.item[i].kind = PC_ITEM_NONE, n++;
    return n;
}

void pc_frame_rewind(int count)
{
    if (count >= 0 && count < pc_item_frame.count)
        pc_item_frame.count = count, pc_item_frame.full = 0;
    /* (the markers of the dropped items go too: their packets lie in memory the game uses again, and a reader that looks a range
     * of packets up by address would find them) */
    int kept = 0;
    for (int i = 0; i < marker_count; i++) {
        if (markers[i].first >= pc_item_frame.count)
            continue;
        if (markers[i].first + markers[i].count > pc_item_frame.count)
            markers[i].count = pc_item_frame.count - markers[i].first;
        markers[kept++] = markers[i];
    }
    memset(&markers[kept], 0, (size_t)(marker_count - kept) * sizeof markers[0]);
    marker_count = kept;
}

int pc_frame_is_placed(int index)
{
    return index >= 0 && index < pc_item_frame.count && (pc_item_frame.item[index].flags & PC_ITEM_PLACED) != 0;
}

/* Draw items submitted together in their drawing order. */

void pc_frame_run_begin(pc_frame_run* run, int depth)
{
    *run = (pc_frame_run) { .start = pc_item_frame.count, .depth = depth, .mode = -1, .window = -1, .last_mode = -1, .last_window = -1 };
}
void pc_frame_run_state(pc_frame_run* run, int mode, int window)
{
    if (mode >= 0)
        run->mode = mode & 0x3fff;
    if (window >= 0)
        run->window = window & 0xfffff;
    run->state_after = 1;
}
static pc_item* run_item(pc_frame_run* run, int kind, int flags)
{
    pc_item* it = pc_frame_add(kind, run->depth);
    run->state_after = 0;
    if (!it) {
        run->bad = 1;
        return NULL;
    }
    it->flags = (uint16_t)flags;
    return it;
}
static pc_item* run_done(pc_frame_run* run, pc_item* it)
{
    if (run->window >= 0)
        it->flags |= PC_ITEM_WINDOW, it->tw = (unsigned)run->window;
    run->last_mode = run->mode, run->last_window = run->window, run->last = it;
    ++run->prims;
    return it;
}
pc_item* pc_frame_run_poly(pc_frame_run* run, int verts, int flags, int page, int clut)
{
    pc_item* it = run_item(run, PC_ITEM_POLY, flags);
    if (!it)
        return NULL;
    it->verts = (uint8_t)verts;
    if (flags & PC_ITEM_TEXTURED) {
        it->mode = (uint16_t)page, it->clut = (uint16_t)clut;
        if (run->mode >= 0)
            it->flags |= PC_ITEM_BEFORE, it->before = (uint16_t)run->mode;
    } else
        it->mode = run->mode < 0 ? PC_ITEM_INHERIT : (uint16_t)run->mode;
    return run_done(run, it);
}
pc_item* pc_frame_run_tile(pc_frame_run* run, int flags)
{
    pc_item* it = run_item(run, PC_ITEM_TILE, flags);
    if (!it)
        return NULL;
    it->mode = run->mode < 0 ? PC_ITEM_INHERIT : (uint16_t)run->mode;
    return run_done(run, it);
}
pc_item* pc_frame_run_line(pc_frame_run* run, int flags)
{
    pc_item* it = run_item(run, PC_ITEM_LINE, flags);
    if (!it)
        return NULL;
    it->mode = run->mode < 0 ? PC_ITEM_INHERIT : (uint16_t)run->mode;
    return run_done(run, it);
}
void pc_frame_run_append(pc_frame_run* run, const pc_item* primitive)
{
    pc_item* item;
    switch (primitive->kind) {
    case PC_ITEM_POLY:
        item = pc_frame_run_poly(run, primitive->verts, primitive->flags, primitive->mode, primitive->clut);
        break;
    case PC_ITEM_LINE:
        item = pc_frame_run_line(run, primitive->flags);
        break;
    case PC_ITEM_SPRITE:
        item = run_item(run, PC_ITEM_SPRITE, primitive->flags);
        if (item) {
            item->mode = run->mode < 0 ? PC_ITEM_INHERIT : (uint16_t)run->mode;
            item->clut = primitive->clut;
            run_done(run, item);
        }
        break;
    case PC_ITEM_TILE:
        item = pc_frame_run_tile(run, primitive->flags);
        break;
    case PC_ITEM_AREA:
        item = run_item(run, PC_ITEM_AREA, 0);
        if (item)
            run_done(run, item);
        break;
    default:
        run->bad = 1;
        return;
    }
    if (item) {
        memcpy(item->x, primitive->x, sizeof item->x);
        memcpy(item->y, primitive->y, sizeof item->y);
        memcpy(item->rgb, primitive->rgb, sizeof item->rgb);
        memcpy(item->u, primitive->u, sizeof item->u);
        memcpy(item->v, primitive->v, sizeof item->v);
        item->w = primitive->w;
        item->h = primitive->h;
    }
}

int pc_frame_run_end(pc_frame_run* run, int* first)
{
    int start = run->start;
    *first = start;
    if (run->bad)
        goto fail;
    if (!run->prims) { /* (state alone: one item that sets it) */
        pc_item* set;
        if ((run->mode < 0 && run->window < 0) || !(set = pc_frame_add(PC_ITEM_MODE_SET, run->depth)))
            goto fail;
        set->mode = run->mode < 0 ? PC_ITEM_INHERIT : (uint16_t)run->mode;
        if (run->window >= 0)
            set->flags |= PC_ITEM_WINDOW, set->tw = (unsigned)run->window;
        set->group = (unsigned short)(start + 1);
        return 1;
    }
    if (run->state_after && run->window != run->last_window) {
        pc_item* set = pc_frame_add(PC_ITEM_MODE_SET, run->depth);
        if (!set)
            goto fail;
        set->mode = run->mode != run->last_mode ? (uint16_t)run->mode : PC_ITEM_INHERIT;
        if (run->window >= 0)
            set->flags |= PC_ITEM_WINDOW, set->tw = (unsigned)run->window;
    } else if (run->state_after && run->mode != run->last_mode)
        run->last->flags |= PC_ITEM_AFTER, run->last->after = (uint16_t)run->mode;
    for (int a = start; a < pc_item_frame.count; a++)
        pc_item_frame.item[a].group = (unsigned short)(start + 1);
    for (int a = start, b = pc_item_frame.count - 1; a < b; a++, b--) { /* (items of one depth draw last first) */
        pc_item t = pc_item_frame.item[a];
        pc_item_frame.item[a] = pc_item_frame.item[b];
        pc_item_frame.item[b] = t;
    }
    return pc_item_frame.count - start;
fail:
    pc_frame_rewind(start);
    return 0;
}

pc_item* pc_frame_poly_at(int depth, int kind, int verts, int flags, unsigned* ot, unsigned** cursor)
{
    int index = pc_item_frame.count;
    pc_item* it = pc_frame_add(kind, depth);
    if (!it) {
        memset(&spare, 0, sizeof spare);
        return &spare;
    }
    it->verts = (uint8_t)verts;
    it->flags = (uint8_t)flags;
    if (ot) /* (a frame of items alone has no table to place it in) */
        *cursor = pc_frame_place(index, 1, ot + depth, *cursor);
    NOTE_SITE();
    return it;
}

/* The sites seen since recording began (return addresses); `on` starts or stops recording, `reset` clears.
 * `peak` is the most items one frame has held. */
int pc_frame_sites(int on, int reset, const void*** list, int* peak_items)
{
    sites_on = on;
    if (reset)
        sites_count = 0, peak = 0;
    *list = sites;
    *peak_items = peak;
    return sites_count;
}

/* ---- the lowering: an item as the GP0 packet the game used to write ---- */

static uint32_t* arena;

const void* pc_frame_packet(int index)
{
    if (!arena && !(arena = malloc((size_t)ITEMS * STRIDE * sizeof *arena)))
        return NULL;
    return arena + (size_t)index * STRIDE;
}

void pc_frame_group(int first, int count)
{
    for (int i = first; i < first + count && i < pc_item_frame.count; i++) /* (the run's first index: the frame's state only) */
        pc_item_frame.item[i].group = (unsigned short)(first + 1);
}

void pc_frame_mode_item(int depth, int mode)
{
    pc_item* it = pc_frame_add(PC_ITEM_MODE_SET, depth);
    if (it)
        it->mode = (uint16_t)mode;
}

int pc_frame_marker_count(void)
{
    return marker_count;
}

int pc_frame_marker_range(const void* start, const void* end, int* first, int* last)
{
    int lo = -1, hi = -1;
    for (int i = 0; i < marker_count; i++)
        if (markers[i].packet >= start && markers[i].packet < end && markers[i].count > 0) {
            if (lo < 0 || markers[i].first < lo)
                lo = markers[i].first;
            if (markers[i].first + markers[i].count > hi)
                hi = markers[i].first + markers[i].count;
        }
    if (lo < 0)
        return 0;
    *first = lo, *last = hi;
    return 1;
}

int pc_frame_marker_span(const void* start, const void* end, const void** lo, const void** hi)
{
    int first = -1, last = -1;
    for (int i = 0; i < marker_count; i++)
        if (markers[i].packet >= start && markers[i].packet < end && markers[i].count > 0) {
            if (first < 0 || markers[i].first < first)
                first = markers[i].first;
            if (markers[i].first + markers[i].count > last)
                last = markers[i].first + markers[i].count;
        }
    *lo = *hi = NULL;
    if (first < 0 || !pc_frame_packet(first))
        return 0;
    *lo = pc_frame_packet(first);
    *hi = (const char*)pc_frame_packet(last - 1) + STRIDE * sizeof *arena;
    return 1;
}

static int bubble_packet_words(const pc_item* host, unsigned* out, int max); /* bubble_native.inc */
int pc_frame_packet_words(int index, unsigned* out, int max)
{
    unsigned words[3][16];
    const frame_list* f = view();
    if (index >= 0 && index < f->count && f->item[index].kind == PC_ITEM_BUBBLE)
        return bubble_packet_words(&f->item[index], out, max);
    int lengths[3], n = 0, packets = pc_frame_lower(index, words, lengths);
    for (int k = 0; k < packets; k++) {
        if (n + 1 + lengths[k] > max)
            break;
        out[n++] = (unsigned)lengths[k] << 24;
        memcpy(out + n, words[k], (size_t)lengths[k] * sizeof words[k][0]);
        n += lengths[k];
    }
    return n;
}

void pc_frame_restyle(int first, int count, int mode, int clut, int semi)
{
    for (int i = first; i < first + count && i < pc_item_frame.count; i++) {
        pc_item* it = &pc_item_frame.item[i];
        if (it->kind != PC_ITEM_SPRITE)
            continue;
        it->mode = (uint16_t)(mode & 0x3fff), it->clut = (uint16_t)clut;
        it->flags = (uint16_t)(semi ? it->flags | PC_ITEM_SEMI : it->flags & ~PC_ITEM_SEMI);
    }
}

pc_item* pc_frame_item(int index)
{
    return index >= 0 && index < pc_item_frame.count ? &pc_item_frame.item[index] : NULL;
}
/* (the primitive's tag is word 2 of an item's 20, its command word 3) */
const void* pc_frame_command(int index)
{
    const uint32_t* at = pc_frame_packet(index);
    return at ? at + 3 : NULL;
}
int pc_frame_command_item(const void* command)
{
    const uint32_t* at = (const uint32_t*)command - 3;
    if (!arena || !command || at < arena || at >= arena + (size_t)pc_item_frame.count * STRIDE || (size_t)(at - arena) % STRIDE)
        return -1;
    return (int)((size_t)(at - arena) / STRIDE);
}

/* The anchor (and opacity) an item draws with are its own fields: a range of items sets them on its items, the innermost range
 * (the fewest items) winning, as the smallest range of packets did. They used to be ranges of the item arena's addresses in
 * the hardware path's tables, which outlived the frame whose items they named. */
pc_view_placement pc_frame_item_placement(const pc_item* item)
{
    return pc_view_layer_geometry(item->flags & PC_ITEM_ANCHORED ? item->anchor : PC_LAYER_DEFAULT);
}

extern int pc_hw_layout_enabled(void) __attribute__((weak));
extern int pc_hw_scene_enabled(void) __attribute__((weak));
extern int pc_hw_slide_enabled(void) __attribute__((weak));
extern int pc_hw_anchor_muted __attribute__((weak)), pc_hw_anchor_muted_as __attribute__((weak));

static int layer_enabled(pc_view_layer layer)
{
    switch (layer) {
    case PC_LAYER_DEFAULT: return 0;
    case PC_LAYER_FIXED_CENTER:
    case PC_LAYER_FIXED_LEFT:
    case PC_LAYER_FIXED_RIGHT:
    case PC_LAYER_MINIMAP: return 1;
    default: break;
    }
    if (!pc_hw_layout_enabled || !pc_hw_layout_enabled())
        return 0;
    if (layer == PC_LAYER_WORLD || layer == PC_LAYER_VIEW_PIXELS)
        return pc_hw_scene_enabled && pc_hw_scene_enabled();
    if (layer == PC_LAYER_SLIDING_MENU)
        return pc_hw_slide_enabled && pc_hw_slide_enabled();
    return 1;
}

int pc_frame_wipe_span(int edges[2])
{
    pc_view_world_span_now(edges);
    return edges[0] != 0 && pc_hw_scene_enabled && pc_hw_scene_enabled() && pc_hw_layout_enabled && pc_hw_layout_enabled();
}

static void place_items(int first, int end, pc_view_layer layer)
{
    /* A sliding panel supplies viewport clipping to items without a more specific placement. */
    int sliding = layer == PC_LAYER_SLIDING_MENU;
    for (int i = first; i < end && i < pc_item_frame.count; i++) {
        pc_item* it = &pc_item_frame.item[i];
        int held = it->flags & PC_ITEM_ANCHORED;
        int held_slide = held && pc_frame_item_placement(it).geometry == PC_VIEW_SLIDE;
        if (!held || (!sliding && (held_slide || end - first < it->anchor_span))) {
            it->flags |= PC_ITEM_ANCHORED;
            it->anchor = (unsigned char)layer;
            it->anchor_span = end - first;
        }
    }
}

int pc_frame_layer_recorded(pc_view_layer layer)
{
    return layer_enabled(layer) ? pc_view_layer_geometry(layer).geometry : PC_VIEW_CENTER;
}

static int pc_frame_accept_layer(pc_view_layer layer)
{
    if (layer == PC_LAYER_DEFAULT)
        return 0;
    if (&pc_hw_anchor_muted && pc_hw_anchor_muted) {
        pc_hw_anchor_muted_as = pc_frame_layer_recorded(layer);
        return 0;
    }
    return layer_enabled(layer);
}

void pc_frame_view_layer_markers(int first, pc_view_layer layer)
{
    if (first < 0 || first >= marker_count || !pc_frame_accept_layer(layer))
        return;
    /* A submission can place several disjoint runs. Join only the runs that touch,
     * so the span used to resolve overlapping item placement stays the same. */
    int lo = -1, hi = -1;
    for (;;) {
        int next = -1;
        for (int i = first; i < marker_count; i++) {
            if (markers[i].first + markers[i].count <= hi)
                continue;
            if (next < 0 || markers[i].first < markers[next].first)
                next = i;
        }
        if (next < 0)
            break;
        if (lo >= 0 && markers[next].first <= hi) {
            if (markers[next].first + markers[next].count > hi)
                hi = markers[next].first + markers[next].count;
        } else {
            if (lo >= 0)
                place_items(lo, hi, layer);
            lo = markers[next].first, hi = lo + markers[next].count;
        }
    }
    if (lo >= 0)
        place_items(lo, hi, layer);
}

void pc_frame_view_layer_range(int first, int end, pc_view_layer layer)
{
    if (end > first && pc_frame_accept_layer(layer))
        place_items(first, end, layer);
}

void pc_frame_view_layer(int first, pc_view_layer layer)
{
    int end = pc_item_frame.count;
    /* Native placement lives on the items, including the temporary items built for a classic draw.
     * Use the display gates without the side effects of the muted legacy range path. */
    if (end > first && layer != PC_LAYER_DEFAULT && layer != PC_LAYER_FIXED_CENTER && layer_enabled(layer))
        place_items(first, end, layer);
}

static pc_view_layer immediate_layer;

void pc_frame_hold_layer(pc_view_layer layer)
{
    immediate_layer = pc_frame_accept_layer(layer) ? layer : PC_LAYER_DEFAULT;
}

pc_view_placement pc_frame_immediate_placement(void)
{
    return pc_view_layer_geometry(immediate_layer);
}

/* Items [first, end) drawn at `opacity` (16.16: 0x10000 opaque), as the packets of a range were (the last range to name an item wins). */
int pc_frame_drawing_hidden; /* the item being drawn is PC_ITEM_HW_HIDDEN (boot_runtime.c) */
const float* pc_frame_drawing_span; /* the item being drawn's fill shape (boot_runtime.c), NULL none */
const float* pc_frame_drawing_wire; /* the item being drawn's unrounded line ends (boot_runtime.c), NULL none */
int pc_frame_drawing_sphere;
static float wire_pending[4];
static int wire_is_pending;
static int sphere_pending, sphere_is_pending; /* the next line item's segment (pc_frame_sphere_next): shape * 512 + point, intensity << 16 */
void pc_frame_wire_next(float x0, float y0, float x1, float y1)
{
    wire_pending[0] = x0, wire_pending[1] = y0, wire_pending[2] = x1, wire_pending[3] = y1;
    wire_is_pending = 1;
}
/* The line the game did not make an item of (its depth test sent it away) leaves nothing for the next one to take. */
void pc_frame_wire_clear(void)
{
    wire_is_pending = 0;
    sphere_is_pending = 0;
}
/* The line item `it` takes the ends set by pc_frame_wire_next, if any. */
void pc_frame_wire_take(pc_item* it)
{
    if (!wire_is_pending)
        return;
    wire_is_pending = 0;
    it->flags |= PC_ITEM_WIRE;
    memcpy(it->wire, wire_pending, sizeof it->wire);
    if (sphere_is_pending) { /* (kept beside the frame's items, not in them: the items are saved state, and the sphere's is not the game's) */
        sphere_is_pending = 0;
        long at = it - pc_item_frame.item;
        if (at >= 0 && at < ITEMS)
            sphere_item[at] = sphere_pending + 1;
    }
}
pc_view_placement pc_frame_drawing_placement = { PC_VIEW_UNPLACED, 0 };
int pc_frame_drawing_opacity = -1;
void pc_frame_fade_extent(int first, int end, int a0, int a1)
{
    int lo = 0x7fff, hi = -0x7fff;
    for (int i = first < 0 ? 0 : first; i < end && i < pc_item_frame.count; i++) {
        const pc_item* it = &pc_item_frame.item[i];
        int n = it->kind == PC_ITEM_POLY ? it->verts : it->kind == PC_ITEM_LINE ? 2 : 0;
        if (it->kind == PC_ITEM_TILE || it->kind == PC_ITEM_SPRITE) {
            lo = it->y[0] < lo ? it->y[0] : lo, hi = it->y[0] + it->h > hi ? it->y[0] + it->h : hi;
        }
        for (int k = 0; k < n; k++) {
            lo = it->y[k] < lo ? it->y[k] : lo, hi = it->y[k] + 1 > hi ? it->y[k] + 1 : hi;
        }
    }
    if (hi > lo)
        pc_frame_fade(first, end, lo, a0, hi, a1);
}
int pc_frame_drawing_screen; /* the item being drawn is a screen quad (PC_ITEM_SCREEN): boot_runtime.c hands it on as the packet's attribute */
float pc_frame_drawing_fade[5]; /* the item being drawn's edge fade (PC_ITEM_FADE): y0, y1, a0, a1, on */
void pc_frame_fade(int first, int end, float y0, int a0, float y1, int a1)
{
    for (int i = first < 0 ? 0 : first; i < end && i < pc_item_frame.count; i++) {
        pc_item* it = &pc_item_frame.item[i];
        it->flags |= PC_ITEM_FADE;
        it->fade_y[0] = y0, it->fade_y[1] = y1;
        it->fade_a[0] = (unsigned char)(a0 < 0 ? 0 : a0 > 255 ? 255 : a0), it->fade_a[1] = (unsigned char)(a1 < 0 ? 0 : a1 > 255 ? 255 : a1);
    }
}
void pc_frame_span(int item, int length, float top_left, float top_right, float bottom_left, float bottom_right)
{
    pc_item* it = item >= 0 && item < pc_item_frame.count ? &pc_item_frame.item[item] : NULL;
    if (!it)
        return;
    it->flags |= PC_ITEM_SPAN;
    it->span[0] = (float)length, it->span[1] = top_left, it->span[2] = top_right, it->span[3] = bottom_left, it->span[4] = bottom_right;
}
void pc_frame_opacity(int first, int end, int opacity)
{
    for (int i = first; i < end && i < pc_item_frame.count; i++) {
        pc_item* it = &pc_item_frame.item[i];
        it->flags |= PC_ITEM_OPACITY;
        it->opacity = (unsigned short)(opacity <= 0 ? 0 : opacity >= 0x10000 ? 256 : opacity >> 8);
    }
}

static uint32_t rgb_word(const pc_item* it, int i)
{
    return (uint32_t)it->rgb[i][0] | (uint32_t)it->rgb[i][1] << 8 | (uint32_t)it->rgb[i][2] << 16;
}
static uint32_t xy_word(const pc_item* it, int i)
{
    return (uint16_t)it->x[i] | (uint32_t)(uint16_t)it->y[i] << 16;
}

/* The words of `it` at `p` (after a tag word); returns how many. */
static unsigned lower(const pc_item* it, uint32_t* p)
{
    unsigned n = 0;
    uint32_t semi = it->flags & PC_ITEM_SEMI ? 2u : 0u, raw = it->flags & PC_ITEM_RAW ? 1u : 0u;
    if (it->flags & PC_ITEM_BRACKET) /* (dither off: a textured polygon's page is in its own words) */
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
        p[n++] = xy_word(it, 0);
        p[n++] = xy_word(it, 1);
        p[n++] = (uint16_t)it->w | (uint32_t)(uint16_t)it->h << 16;
        break;
    case PC_ITEM_MASK:
        p[n++] = 0xe6000000u | (it->x[0] ? 1u : 0u);
        break;
    case PC_ITEM_AREA:
        p[n++] = 0xe3000000u | ((uint32_t)it->y[0] & 0x3ffu) << 10 | ((uint32_t)it->x[0] & 0x3ffu);
        p[n++] = 0xe4000000u | ((uint32_t)(it->y[0] + it->h - 1) & 0x3ffu) << 10 | ((uint32_t)(it->x[0] + it->w - 1) & 0x3ffu);
        if (it->flags & PC_ITEM_OFFSET)
            p[n++] = 0xe5000000u | ((uint32_t)it->y[1] & 0x7ffu) << 11 | ((uint32_t)it->x[1] & 0x7ffu);
        break;
    case PC_ITEM_LINE:
        if (it->flags & PC_ITEM_SHADED) {
            p[n++] = rgb_word(it, 0) | (0x50u | semi) << 24;
            p[n++] = xy_word(it, 0);
            p[n++] = rgb_word(it, 1);
            p[n++] = xy_word(it, 1);
            break;
        }
        p[n++] = rgb_word(it, 0) | (0x40u | semi) << 24;
        p[n++] = xy_word(it, 0);
        p[n++] = xy_word(it, 1);
        break;
    case PC_ITEM_TILE:
        p[n++] = rgb_word(it, 0) | (0x60u | semi) << 24;
        p[n++] = xy_word(it, 0);
        p[n++] = (uint16_t)it->w | (uint32_t)(uint16_t)it->h << 16;
        break;
    case PC_ITEM_SPRITE:
        p[n++] = rgb_word(it, 0) | (0x64u | semi | raw) << 24;
        p[n++] = xy_word(it, 0);
        p[n++] = it->u[0] | (uint32_t)it->v[0] << 8 | (uint32_t)it->clut << 16;
        p[n++] = (uint16_t)it->w | (uint32_t)(uint16_t)it->h << 16;
        break;
    case PC_ITEM_SCREEN: /* (a screen quad lowers as the flat polygon it is: what the renderer does with it is its attribute) */
    case PC_ITEM_POLY: {
        int quad = it->verts == 4, textured = (it->flags & PC_ITEM_TEXTURED) != 0, shaded = (it->flags & PC_ITEM_SHADED) != 0;
        uint32_t code = 0x20u | raw | semi | (textured ? 4u : 0u) | (quad ? 8u : 0u) | (shaded ? 0x10u : 0u);
        for (int i = 0; i < (quad ? 4 : 3); i++) {
            if (i == 0)
                p[n++] = rgb_word(it, 0) | code << 24;
            else if (shaded)
                p[n++] = rgb_word(it, i);
            p[n++] = xy_word(it, i);
            if (textured)
                p[n++] = it->u[i] | (uint32_t)it->v[i] << 8 | (i == 0 ? (uint32_t)it->clut << 16 : i == 1 ? (uint32_t)it->mode << 16 : 0u);
        }
        break;
    }
    }
    if (it->flags & PC_ITEM_BRACKET)
        p[n++] = 0xe1000200u;
    if (it->flags & PC_ITEM_AFTER)
        p[n++] = 0xe1000000u | it->after;
    return n;
}

/* Items [first, first + count) in draw order: larger depth first, then the later submission first. */
static int ordered(int first, int count, uint64_t* keys)
{
    const frame_list* f = view();
    int n = 0;
    for (int i = first; i < first + count && i < f->count; i++)
        if (f->item[i].kind != PC_ITEM_NONE)
            keys[n++] = (uint64_t)((int64_t)INT32_MAX - f->item[i].depth) << 32 | (uint32_t)(0xffffffffu - (uint32_t)i);
    for (int a = 1; a < n; a++) { /* (insertion sort: the list is nearly in order, a few depths) */
        uint64_t k = keys[a];
        int b = a;
        for (; b > 0 && keys[b - 1] > k; b--)
            keys[b] = keys[b - 1];
        keys[b] = k;
    }
    return n;
}

int pc_frame_order(int first, int count, int unplaced, int* out, int max)
{
    const frame_list* f = view();
    uint64_t keys[ITEMS];
    int n = ordered(first, count, keys), m = 0;
    for (int k = 0; k < n && m < max; k++) {
        int index = (int)(0xffffffffu - (uint32_t)keys[k]);
        if (!unplaced || !(f->item[index].flags & PC_ITEM_PLACED))
            out[m++] = index;
    }
    return m;
}

/* The packets an item stands for: its texture window and draw mode words, then its primitive. */
static int lower_item(const pc_item* it, unsigned words[3][16], int lengths[3])
{
    uint32_t tmp[16];
    unsigned n, packets = 0;
    if (it->kind == PC_ITEM_NONE)
        return 0;
    n = lower(it, tmp);
    if (it->flags & PC_ITEM_WINDOW) {
        words[packets][0] = 0xe2000000u | (it->tw & 0xfffffu);
        lengths[packets++] = 1;
    }
    if (it->kind == PC_ITEM_POLY && (it->flags & PC_ITEM_TEXTURED) && (it->flags & PC_ITEM_BEFORE)) {
        words[packets][0] = 0xe1000000u | it->before;
        lengths[packets++] = 1;
    } else if (it->kind != PC_ITEM_AREA && it->kind != PC_ITEM_MODE_SET && it->kind != PC_ITEM_MASK && it->kind != PC_ITEM_COPY && it->kind != PC_ITEM_NATIVE && it->mode != PC_ITEM_INHERIT && !(it->flags & PC_ITEM_BRACKET)
        && !(it->kind == PC_ITEM_POLY && (it->flags & PC_ITEM_TEXTURED))) {
        words[packets][0] = 0xe1000000u | it->mode;
        lengths[packets++] = 1;
    }
    memcpy(words[packets], tmp, n * sizeof tmp[0]);
    lengths[packets++] = (int)n;
    return (int)packets;
}

int pc_frame_lower(int index, unsigned words[3][16], int lengths[3])
{
    const frame_list* f = view();
    if (index < 0 || index >= f->count || f->item[index].kind == PC_ITEM_BUBBLE || f->item[index].kind == PC_ITEM_PRIM) /* (a bubble's part, or a batch of cells, is many: pc_frame_packet_words) */
        return 0;
    return lower_item(&f->item[index], words, lengths);
}

/* Studio has no immediate packet renderer. The game sends the packet through
 * the classic capture before submitting it to the renderer. */
extern void pc_draw_immediate_packet(void* packet) __attribute__((weak));
static unsigned immediate_packet[1 + 8 * 48];
/* The packet of the items from `first`; `commands` (when not NULL) takes the primitive of item first + k as commands[k] (up to `room` of them). */
static const unsigned* immediate_build(int first, const void** commands, int room)
{
    unsigned words[3][16];
    int lengths[3], n = 0, last = 0;
    for (int i = first; i < pc_item_frame.count; i++) {
        int packets = pc_frame_lower(i, words, lengths);
        for (int k = 0; k < packets && n + lengths[k] <= 8 * 48; k++) {
            memcpy(immediate_packet + 1 + n, words[k], (size_t)lengths[k] * sizeof words[k][0]);
            last = n;
            n += lengths[k];
        }
        if (commands && i - first < room)
            commands[i - first] = n ? immediate_packet + 1 + last : NULL;
    }
    immediate_packet[0] = (unsigned)n << 24;
    return n ? immediate_packet + 1 + last : NULL;
}
const void* pc_frame_immediate_command(int first) { return immediate_build(first, NULL, 0); }
void pc_frame_immediate_commands(int first, const void** commands, int room) { immediate_build(first, commands, room); }
void pc_frame_immediate_words(const unsigned* words, int n)
{
    static unsigned packet[1 + 16];
    if (n > 16)
        n = 16;
    memcpy(packet + 1, words, (size_t)n * sizeof *words);
    packet[0] = (unsigned)n << 24;
    if (pc_draw_immediate_packet)
        pc_draw_immediate_packet(packet);
}
extern int pc_ui_window_now_items(int first, int end, int run) __attribute__((weak)); /* hud_bridge.c: a window drawn at once takes them */
void pc_frame_immediate_run(int first)
{
    if (pc_ui_window_now_items)
        pc_ui_window_now_items(first, pc_item_frame.count, 1);
    int count = pc_item_frame.count - first, index[ITEMS], n, last = 0, words_n = 0;
    uint64_t keys[ITEMS];
    unsigned words[3][16];
    int lengths[3];
    if (count > 0) {
        n = ordered(first, count, keys);
        int hidden = 0;
        /* (the packet is drawn in pieces where an item the hardware picture leaves out meets one it keeps: the one draw state is per packet) */
        for (int k = 0; k <= n; k++) {
            int i = k < n ? (int)(0xffffffffu - (uint32_t)keys[k]) : -1;
            int item_hidden = i >= 0 && (pc_item_frame.item[i].flags & PC_ITEM_HW_HIDDEN) != 0;
            if (words_n && (k == n || item_hidden != hidden)) {
                immediate_packet[0] = (unsigned)words_n << 24;
                pc_frame_drawing_hidden = hidden;
                if (pc_draw_immediate_packet)
                    pc_draw_immediate_packet(immediate_packet);
                pc_frame_drawing_hidden = 0;
                words_n = 0;
            }
            if (k == n)
                break;
            hidden = item_hidden;
            index[k] = i;
            int packets = pc_frame_lower(i, words, lengths);
            for (int p = 0; p < packets && words_n + lengths[p] <= 8 * 48; p++) {
                memcpy(immediate_packet + 1 + words_n, words[p], (size_t)lengths[p] * sizeof words[p][0]);
                last = words_n;
                words_n += lengths[p];
            }
        }
        (void)last;
        for (int k = 0; k < n; k++)
            pc_item_frame.item[index[k]].flags &= ~PC_ITEM_HW_HIDDEN; /* (the item list is the game's memory: left as it was) */
    }
    pc_frame_rewind(first);
}
void pc_frame_immediate(int first)
{
    if (pc_ui_window_now_items && first >= 0)
        pc_ui_window_now_items(first, pc_item_frame.count, 0);
    if (immediate_build(first, NULL, 0)) {
        pc_frame_drawing_hidden = first >= 0 && first < pc_item_frame.count && (pc_item_frame.item[first].flags & PC_ITEM_HW_HIDDEN);
        if (pc_draw_immediate_packet)
            pc_draw_immediate_packet(immediate_packet);
        pc_frame_drawing_hidden = 0;
        for (int i = first; i >= 0 && i < pc_item_frame.count; ++i)
            pc_item_frame.item[i].flags &= ~PC_ITEM_HW_HIDDEN; /* (the item list is the game's memory: left as it was) */
    }
    pc_frame_rewind(first);
}

/* Draws a run. `mode` is the draw mode the GPU is in; a packet sets it only when an item needs another
 * (a textured polygon sets its page itself, as it did). */
/* One item lowered at `at` of the arena and drawn; `mode` and `window` are the draw mode and texture window the GPU is in. */
extern void pc_draw_area_background(pc_view_background background) __attribute__((weak));
static void draw_one(const pc_item* it, uint32_t* at, int* mode_in, unsigned* window_in, int index, int element)
{
    if (it->kind == PC_ITEM_BACKGROUND) {
        if (pc_draw_area_background)
            pc_draw_area_background(it->verts);
        return;
    }
    int mode = *mode_in;
    unsigned window = *window_in;
    int textured_poly = it->kind == PC_ITEM_POLY && (it->flags & PC_ITEM_TEXTURED);
    pc_frame_drawing_placement = pc_frame_item_placement(it);
    pc_frame_drawing_opacity = it->flags & PC_ITEM_OPACITY ? it->opacity : -1;
    pc_frame_drawing_screen = it->kind == PC_ITEM_SCREEN;
    if (it->flags & PC_ITEM_FADE)
        pc_frame_drawing_fade[0] = it->fade_y[0], pc_frame_drawing_fade[1] = it->fade_y[1], pc_frame_drawing_fade[2] = it->fade_a[0],
            pc_frame_drawing_fade[3] = it->fade_a[1], pc_frame_drawing_fade[4] = 1;
    else
        pc_frame_drawing_fade[4] = 0;
    pc_frame_drawing_span = it->flags & PC_ITEM_SPAN ? it->span : NULL;
    pc_frame_drawing_wire = it->flags & PC_ITEM_WIRE ? it->wire : NULL;
    pc_frame_drawing_sphere = index >= 0 && index < ITEMS && it->kind == PC_ITEM_LINE ? sphere_item[index] : 0;
    pc_frame_drawing_sub = it->has_sub ? it->sub : NULL;
    if (index >= 0 && variant_tick[index]) {
        element = variant_tick[index];
        pc_frame_drawing_phase = pc_frame_drawing_phases = variants.phases; /* (the tick's own list: the phase the frame itself is) */
    }
    pc_frame_drawing_present = element > 0 && variants.element[element].path.has_world ? &variants.element[element].path : NULL;
    if ((it->flags & PC_ITEM_WINDOW) && it->tw != window) {
        at[18] = 0x01ffffffu; /* one word: GP0 E2, the texture window */
        at[19] = 0xe2000000u | (it->tw & 0xfffffu);
        window = (int)it->tw;
        pc_draw_item_packet(at + 18);
    }
    if (textured_poly && (it->flags & PC_ITEM_BEFORE) && it->before != mode) {
        at[0] = 0x01ffffffu; /* one word: GP0 E1, set before the polygon (its dither bits stay) */
        at[1] = 0xe1000000u | it->before;
        mode = it->before;
        pc_draw_item_packet(at);
    }
    if (it->kind == PC_ITEM_MODE_SET && it->mode != PC_ITEM_INHERIT)
        mode = it->mode; /* (its packet is the mode) */
    if (it->kind == PC_ITEM_AREA || it->kind == PC_ITEM_MODE_SET || it->kind == PC_ITEM_MASK || it->kind == PC_ITEM_COPY || it->kind == PC_ITEM_NATIVE) {
        /* (a state: no draw mode of its own) */
    } else if (it->flags & PC_ITEM_BRACKET)
        mode = 0x200; /* (its words end with the mode set) */
    else if (!textured_poly && it->mode != PC_ITEM_INHERIT && it->mode != mode) {
        at[0] = 0x01ffffffu; /* one word: GP0 E1, as SetDrawTPage wrote */
        at[1] = 0xe1000000u | it->mode;
        mode = it->mode;
        pc_draw_item_packet(at);
    } else if (textured_poly && mode >= 0)
        mode = (mode & ~0x1ff) | (it->mode & 0x1ff);
    unsigned words = lower(it, at + 3);
    at[2] = words << 24;
    pc_frame_drawing_hidden = (it->flags & PC_ITEM_HW_HIDDEN) != 0 || (index >= 0 && index == ui_published_item);
    pc_draw_item_packet(at + 2);
    pc_frame_drawing_hidden = 0;
    pc_frame_drawing_placement.geometry = PC_VIEW_UNPLACED;
    pc_frame_drawing_opacity = -1;
    pc_frame_drawing_screen = 0;
    pc_frame_drawing_fade[4] = 0;
    pc_frame_drawing_span = NULL;
    pc_frame_drawing_wire = NULL;
    pc_frame_drawing_sphere = 0;
    pc_frame_drawing_present = NULL;
    pc_frame_drawing_sub = NULL;
    pc_frame_drawing_phase = pc_frame_drawing_phases = 0;
    if (it->flags & PC_ITEM_AFTER)
        mode = it->after; /* (left set after it) */
    *mode_in = mode;
    *window_in = window;
}

/* Convert a native layer's coordinate space to the rasterizer's placement. */
static void place_view_overlay(pc_item* item, pc_view_layer layer)
{
    if (pc_frame_accept_layer(layer)) {
        item->flags |= PC_ITEM_ANCHORED;
        item->anchor = (unsigned char)layer;
    }
}

#include "sky_native.inc"
#include "weather_native.inc"
#include "bubble_native.inc"
#include "prim_native.inc"

void pc_frame_table_photo_patches(const void* scene)
{
    const uint32_t* base = tables[order_table].base;
    const uint32_t* end = base + tables[order_table].n;
    const uint32_t* scene_entry = scene;
    if (scene_entry < base || scene_entry >= end)
        return;
    for (int i = 0; i < marker_count; ++i) {
        if (!markers[i].entry || markers[i].entry < base || markers[i].entry >= end || !markers[i].cells)
            continue;
        const pc_item* item = &pc_item_frame.item[markers[i].first];
        if (item->kind != PC_ITEM_PRIM || item->verts != PRIM_PATCH)
            continue;
        const prim_patch_rec* patch = &prim_now.patch[item->native_first];
        if (!patch->native || !patch->native_list)
            continue;
        long long sub = markers[i].tail ? (1LL << 19) + ITEMS + i : (1LL << 19) + (ITEMS - 1 - i);
        photo_patch_placement placement = {
            .order = sub * CELL_MAX, .slot_stride = order_slot_stride,
            .slot = (int)(markers[i].entry - scene_entry), .add = patch->depth_add,
            .mode = patch->depth_mode, .near_depth = patch->near_clip,
        };
        photo_effect_submission submission = { .item = *item,
            .state_bytes = sizeof placement, .table_bytes = (unsigned)markers[i].cells };
        submission.item.native_list = patch->native_list;
        submission.item.native_first = patch->native_first;
        submission.item.native_count = markers[i].cells;
        submission.item.flags = markers[i].tail;
        pc_photo_effect_draw_state(&submission.draw);
        pc_hwc_photo_effect(&submission, &placement, patch->rank);
        pc_hwc_photo_effect_end();
    }
}

static void photo_effect_submit(const pc_item* item, int element, int phase, int phases)
{
    photo_effect_submission submission = { .item = *item, .element = element,
        .phase = phase, .phases = phases };
    const void* state = NULL;
    const void* table = NULL;
    photo_weather_view weather = {0};
    photo_sparkle_state sparkles = {0};
    static photo_sparkle world[WEATHER_MAX];
    switch (item->kind) {
    case PC_ITEM_SKY:
        state = &sky_now;
        submission.state_bytes = offsetof(pc_sky_state, tile);
        table = sky_now.tile;
        submission.table_bytes = (unsigned)(sky_now.columns * sky_now.rows) * sizeof sky_now.tile[0];
        break;
    case PC_ITEM_WEATHER:
        if (item->verts == WEATHER_SPARKLES) {
            const unsigned char* matrix = PC_VIEW_MATRIX;
            memcpy(sparkles.view.rot, matrix, sizeof sparkles.view.rot);
            memcpy(sparkles.view.t, matrix + offsetof(vs_gte_view, t), sizeof sparkles.view.t);
            sparkles.view.screen = vs_gte_screen_current();
            sparkles.count = render_photo_sparkles(&sparkles.view, weather_now.sparkle, weather_now.count, world);
            sparkles.fade = weather_now.fade;
            state = &sparkles;
            submission.state_bytes = sizeof sparkles;
            table = world;
            submission.table_bytes = (unsigned)sparkles.count * sizeof world[0];
        } else {
            weather = (photo_weather_view){ weather_view, weather_blend, weather_rate,
                fmaxf(pc_weather_box_size, 256.0f), box_count() };
            state = &weather;
            submission.state_bytes = sizeof weather;
            if (item->verts == WEATHER_POOL) {
                table = &pool_now;
                submission.table_bytes = sizeof pool_now;
            }
        }
        break;
    case PC_ITEM_BUBBLE:
        if (item->verts) {
            const bubble_cell* cells = item->native_list ? bubble_phase : bubble_now.cell;
            int held = item->native_list ? bubble_phase_count : bubble_now.count;
            int first = item->native_first, count = item->native_count;
            if (first < 0 || first > held || count < 0 || count > held - first)
                return;
            table = cells + first;
            submission.table_bytes = (unsigned)count * sizeof *cells;
            submission.item.native_first = 0;
            submission.item.native_list = 0;
        }
        break;
    }
    pc_photo_effect_draw_state(&submission.draw);
    pc_hwc_photo_effect(&submission, state, table);
}

/* The lists of the phases attached to tick item `index`: each phase's items of its attachment, in the order a frame draws items of one depth
 * (the later submission first), lowered in a part of the arena of their own (a packet address names a draw: ui_text and the anchors read it) and
 * tagged with the phase. */
/* Whether a lowered packet is one of a phase list's (ui_text's popup record is the game frame's alone). */
int pc_frame_packet_is_variant(const void* packet)
{
    return variant_arena && (const uint32_t*)packet >= variant_arena && (const uint32_t*)packet < variant_arena + (size_t)(PHASE_ITEMS + 1) * STRIDE;
}
static void draw_variants(int index, int* mode, unsigned* window)
{
    if (!variant_arena && !(variant_arena = malloc((size_t)(PHASE_ITEMS + 1) * STRIDE * sizeof *variant_arena)))
        return;
    int mode_was = *mode;
    unsigned window_was = *window;
    for (int v = variant_head[index] - 1; v >= 0; v = variant_next[v] - 1) {
        pc_frame_drawing_phase = variants.list[v].phase, pc_frame_drawing_phases = variants.phases;
        if (variants.list[v].item.kind == PC_ITEM_BUBBLE) {
            photo_effect_submit(&variants.list[v].item, variants.list[v].element, variants.list[v].phase, variants.phases);
            draw_bubble(&variants.list[v].item, variant_arena + (size_t)v * STRIDE, mode, window, -1, variants.list[v].element, variants.list[v].phase);
            pc_hwc_photo_effect_end();
        } else
            draw_one(&variants.list[v].item, variant_arena + (size_t)v * STRIDE, mode, window, -1, variants.list[v].element);
    }
    /* The GPU is left as the tick's items found it (what the next of them relies on is the state its predecessor left, with or without
     * the lists): the draw mode and window set back, by words no phase's image has a triangle of. */
    uint32_t* spare = variant_arena + (size_t)PHASE_ITEMS * STRIDE;
    pc_frame_drawing_phase = 1, pc_frame_drawing_phases = variants.phases;
    if (*window != window_was && window_was != ~0u) {
        spare[18] = 0x01ffffffu;
        spare[19] = 0xe2000000u | (window_was & 0xfffffu);
        pc_draw_item_packet(spare + 18);
    }
    if (*mode != mode_was && mode_was >= 0) {
        spare[0] = 0x01ffffffu;
        spare[1] = 0xe1000000u | (unsigned)mode_was;
        pc_draw_item_packet(spare);
    }
    pc_frame_drawing_phase = pc_frame_drawing_phases = 0;
    *mode = mode_was;
    *window = window_was;
}

/* The game's text no other presenter holds, made a presenter's (pc/docs/plans/2026-12-21-text-census.md): before the walk draws items, each run of
 * the items made since the last sweep that are glyphs of the game's printers (the font's 12 x 12 cells, vs_battle_printVariableWidthFontChar; the
 * raw printer's small capitals, vs_battle_renderTextRawColor's runs) and that no record holds is published as a text record (hud_bridge.c
 * pc_ui_text_run): the present pass draws it, its text the typography's, and its items are not drawn. A run is cut where the items' screen edge
 * changes and at most PC_UI_HUD_CELLS cells long, not inside a raw printer's word when it can be helped. */
extern int pc_ui_text_run(int first, int end, unsigned mode, float dx, float dy) __attribute__((weak)); /* hud_bridge.c */
void pc_frame_text_leave(int first, int end)
{
    if (first < end && text_left_count < TEXT_LEFT)
        text_left[text_left_count][0] = first, text_left[text_left_count++][1] = end;
}
static int text_held(int index)
{
    for (int i = 0; i < text_left_count; ++i)
        if (index >= text_left[i][0] && index < text_left[i][1])
            return 1;
    if (index < ITEMS && (variant_attach[index] || variant_tick[index])) /* (an element drawn by its claim at each image's phase: its phase lists hang on
                                                                       * its items (pc_frame_variants_begin), the Map's rooms and their icons) */
        return 1;
    for (int i = 0; i < ordered_ui_count; ++i)
        if (index >= ordered_ui[i].first && index < ordered_ui[i].end)
            return 1;
    for (int i = 0; i < book.ui_count; ++i)
        if (index >= book.ui_ticks[i][0] && index < book.ui_ticks[i][1])
            return 1;
    return 0;
}
static int text_glyph(const pc_item* it, unsigned mode)
{
    const int quad = it->kind == PC_ITEM_POLY && it->verts == 4 && (it->flags & PC_ITEM_TEXTURED); /* (a word picture may be a textured quad: the Map's SAVE) */
    if ((it->kind != PC_ITEM_SPRITE && !quad) || it->has_sub || (it->flags & (PC_ITEM_HW_HIDDEN | PC_ITEM_WINDOW | PC_ITEM_WIRE | PC_ITEM_FADE)))
        return 0;
    if (!quad && ((it->w == 12 && it->h == 12 && (it->clut & 0xffc0) == 0x3780) /* (the font: its cells, its styles' CLUTs) */
        || (it->group && it->h == 10 && it->clut == 0x37f6))) /* (the raw printer's small capitals: a run of it is a word) */
        return 1;
    /* (the small digits' font, _renderDigit's, and the words baked into the UI's pictures (ui_labels.h: the Map's SAVE): the typography paints
     * them into their cells, a record's as the game's own. The status words and the pictures of text are set from the game's packets: not these) */
    int style = -1;
    const char* word = NULL;
    return census_glyph(it, it->mode == PC_ITEM_INHERIT ? mode : it->mode, &style, &word)
        && ((!quad && style == 3) /* PC_UI_TEXT_DIGITS */ || word);
}
static void text_mode_after(const pc_item* it, unsigned* mode)
{
    if (it->kind == PC_ITEM_MODE_SET || (it->kind != PC_ITEM_NONE && it->mode != PC_ITEM_INHERIT))
        *mode = it->mode;
    if (it->kind != PC_ITEM_NONE && it->kind != PC_ITEM_MODE_SET && (it->flags & PC_ITEM_AFTER))
        *mode = it->after;
}
extern int pc_ui_text_glyph_call(int x, int y, int u, int v, unsigned* string, float* advance, int* align) __attribute__((weak)); /* ui_text.c */
/* A glyph's word for where a run may end: the font's, its printer's string (a run cut inside one would lay its halves out apart: a value
 * set to its right edge would end over its own first half); the raw printer's, its word (its group); else none (0). */
static unsigned text_word(const pc_item* it)
{
    if (it->kind == PC_ITEM_SPRITE && it->w == 12 && it->h == 12 && (it->clut & 0xffc0) == 0x3780) {
        unsigned string = 0;
        float advance = 0;
        int align = 0;
        if (pc_ui_text_glyph_call && pc_ui_text_glyph_call(it->x[0], it->y[0], it->u[0], it->v[0], &string, &advance, &align) && string)
            return 0x80000000u | string;
        return 0;
    }
    return it->group;
}
static void sweep_text(void)
{
    const int count = pc_item_frame.count;
    int i = text_swept;
    if (i >= count)
        return;
    text_swept = count;
    if (!pc_ui_text_run) {
        for (; i < count; ++i)
            text_mode_after(&pc_item_frame.item[i], &text_mode);
        return;
    }
    while (i < count) {
        const pc_item* it = &pc_item_frame.item[i];
        if (!text_glyph(it, text_mode) || text_held(i)) {
            text_mode_after(it, &text_mode);
            ++i;
            continue;
        }
        const unsigned mode = text_mode;
        const pc_view_geometry edge = pc_frame_item_placement(it).geometry;
        int end = i, cells = 0, cut = i, last = i;
        unsigned group = 0, run_mode = mode;
        for (; end < count; ++end) {
            const pc_item* at = &pc_item_frame.item[end];
            if (at->kind == PC_ITEM_NONE || at->kind == PC_ITEM_MODE_SET) {
                text_mode_after(at, &run_mode);
                continue;
            }
            if (!text_glyph(at, run_mode) || text_held(end) || pc_frame_item_placement(at).geometry != edge
                || (end < ITEMS && i < ITEMS && (text_lifted[end] != text_lifted[i] || text_lift[end][0] != text_lift[i][0]
                    || text_lift[end][1] != text_lift[i][1])))
                break;
            text_mode_after(at, &run_mode);
            const unsigned word = text_word(at);
            if (!word || word != group)
                cut = end; /* (a place the record may end: not inside a word or a string) */
            group = word;
            if (++cells > PC_UI_HUD_CELLS)
                break;
            last = end;
        }
        if (cells > PC_UI_HUD_CELLS && cut > i)
            last = cut - 1;
        const int stop = last + 1; /* (the run's last glyph: what follows it is the next run's, or not text) */
        /* (a run that slides (pc_frame_text_lift: a target row's name) is lifted from where the game had it, as the row's plate is) */
        const int lifted = i < ITEMS && text_lifted[i];
        pc_ui_text_run(i, stop, mode, lifted ? (float)text_lift[i][0] : 0.0f, lifted ? (float)text_lift[i][1] : 0.0f);
        for (; i < stop; ++i)
            text_mode_after(&pc_item_frame.item[i], &text_mode);
    }
}

/* Draws a run. `mode` is the draw mode the GPU is in; a packet sets it only when an item needs another
 * (a textured polygon sets its page itself, as it did). */
static void draw_run(int first, int count)
{
    sweep_text();
    uint64_t keys[ITEMS];
    int n = ordered(first, count, keys), mode = -1;
    unsigned window = ~0u; /* (the texture window the GPU is in, when an item set it) */
    if (!arena && !(arena = malloc((size_t)ITEMS * STRIDE * sizeof *arena)))
        return;
    for (int k = 0; k < n; k++) {
        int index = (int)(0xffffffffu - (uint32_t)keys[k]);
        const int published = ui_walk_item(index);
        ui_published_item = published ? index : -1;
        if (published)
            walk_blend[index] = 0;
        if (!published && variants.phases && variant_attach[index])
            draw_variants(index, &mode, &window);
        if (pc_item_frame.item[index].kind == PC_ITEM_BUBBLE) {
            if (published && !pc_item_frame.item[index].verts)
                continue;
            photo_effect_submit(&pc_item_frame.item[index], 0, 0, 0);
            draw_bubble(&pc_item_frame.item[index], arena + (size_t)index * STRIDE, &mode, &window, index, 0, 0);
            pc_hwc_photo_effect_end();
            continue;
        }
        if (pc_item_frame.item[index].kind == PC_ITEM_PRIM) {
            draw_prim_cells(&pc_item_frame.item[index], draw_cell, draw_cells, &mode, &window);
            continue;
        }
        if (pc_item_frame.item[index].kind == PC_ITEM_WEATHER) {
            photo_effect_submit(&pc_item_frame.item[index], 0, 0, 0);
            draw_weather(&pc_item_frame.item[index], &mode, &window);
            pc_hwc_photo_effect_end();
            continue;
        }
        if (pc_item_frame.item[index].kind == PC_ITEM_SKY) {
            photo_effect_submit(&pc_item_frame.item[index], 0, 0, 0);
            draw_sky(&mode, &window);
            pc_hwc_photo_effect_end();
            continue;
        }
        const pc_item* item = &pc_item_frame.item[index];
        if (item->photo_layer)
            photo_effect_submit(item, 0, 0, 0);
        draw_one(item, arena + (size_t)index * STRIDE, &mode, &window, index, 0);
        if (item->photo_layer)
            pc_hwc_photo_effect_end();
    }
    ui_published_item = -1;
}

void pc_frame_draw(void)
{
    uint64_t cost = pc_cost_begin();
    pc_hwc_frame_room(); /* (the room this frame is drawn in: emissive scopes) */
    pc_hwc_begin_ot();
    draw_run(0, pc_item_frame.count);
    pc_hwc_end_ot();
    pc_gte_new_generation();
    pc_cost_end(PC_COST_DRAW, cost);
}

/* ---- placing a run in an ordering table ---- */

uint32_t* pc_frame_place(int first, int count, uint32_t* ot_entry, uint32_t* packet)
{
    for (int i = first; i < first + count && i < pc_item_frame.count; i++)
        pc_item_frame.item[i].flags |= PC_ITEM_PLACED;
    if (marker_count < ITEMS)
        markers[marker_count].tail = 0, markers[marker_count].cells = 0, markers[marker_count].packet = packet, markers[marker_count].entry = ot_entry, markers[marker_count].first = first, markers[marker_count++].count = count;
    /* Not linked into the table: the entry is the run's key, where the table's drawing takes it in (pc_frame_table_order), and the readers
     * that followed the chain from an entry ask for the runs placed there (pc_frame_markers_at). */
    packet[0] = 3u << 24;
    packet[1] = MARKER;
    packet[2] = (uint32_t)first & 0xffffff;
    packet[3] = (uint32_t)count & 0xffffff;
    return packet + 4;
}

/* A batch item's marker: the item `first` (one item) whose `cells` cells each take the slot pc_frame_cell_depth names at the draw (the ordering
 * table's entry `ot_entry` plus it). One marker is the whole batch; the walk takes a cell as a run of its own. */
uint32_t* pc_frame_place_cells(int first, int cells, uint32_t* ot_entry, uint32_t* packet)
{
    if (first >= 0 && first < pc_item_frame.count)
        pc_item_frame.item[first].flags |= PC_ITEM_PLACED;
    if (marker_count < ITEMS)
        markers[marker_count].tail = 0, markers[marker_count].cells = cells, markers[marker_count].packet = packet, markers[marker_count].entry = ot_entry,
        markers[marker_count].first = first, markers[marker_count++].count = 1;
    packet[0] = 3u << 24;
    packet[1] = MARKER;
    packet[2] = (uint32_t)first & 0xffff;
    packet[3] = 1;
    return packet + 4;
}

/* boot_runtime.c's walk: whether `packet` is a marker, and the run it names. A batch item's cell packet names its item and, past 16 bits of the
 * first word, the cell (+ 1): the run is the item, and the cell it is for is what the next pc_frame_draw_run draws (-1: the whole run). */
int pc_frame_marker(const uint32_t* packet, int* first, int* count)
{
    if ((packet[0] >> 24) != 3 || packet[1] != MARKER)
        return 0;
    *first = (int)(packet[2] & 0xffff);
    *count = (int)(packet[3] & 0xffff);
    marker_cell = (int)(packet[2] >> 16) - 1;
    marker_cells = (int)(packet[3] >> 16) ? (int)(packet[3] >> 16) : 1;
    return 1;
}
void pc_frame_draw_run(int first, int count)
{
    draw_cell = marker_cell, draw_cells = marker_cells, marker_cell = -1, marker_cells = 1;
    draw_run(first, count);
    draw_cell = -1, draw_cells = 1;
}
int pc_frame_run_has_native(int first, int count)
{
    for (int i = first; i < first + count && i < pc_item_frame.count; i++)
        if (pc_item_frame.item[i].kind == PC_ITEM_NATIVE || (pc_item_frame.item[i].kind == PC_ITEM_PRIM && prim_native_item(&pc_item_frame.item[i])))
            return 1;
    return 0;
}
/* Whether a run has a textured item drawn from a page `wanted` takes (an item that inherits the mode: `current`). */
int pc_frame_run_pages(int first, int count, unsigned current, int (*wanted)(unsigned page))
{
    for (int i = first; i < first + count && i < pc_item_frame.count; i++) {
        const pc_item* it = &pc_item_frame.item[i];
        if (it->kind == PC_ITEM_PRIM) {
            if (prim_wants_page(it, marker_cell, current, wanted))
                return 1;
            continue;
        }
        int textured = it->kind == PC_ITEM_SPRITE || (it->kind == PC_ITEM_POLY && (it->flags & PC_ITEM_TEXTURED)) || (it->kind == PC_ITEM_BUBBLE && it->verts == BUBBLE_FACE);
        if (textured && it->kind != PC_ITEM_NONE && wanted(it->mode == PC_ITEM_INHERIT ? current : it->mode & 0x7ff))
            return 1;
    }
    return 0;
}

extern void* vs_render_legacyCurrentOrderingTable __attribute__((weak));
void pc_frame_move(unsigned* packet, const short* rect, int x, int y)
{
    /* the copy of the rectangle (x, y, w, h: rect[0..3]) to (x, y), an item drawn after what the top slot of the frame's table holds; a copy with
     * no size draws nothing. `packet` is the four words of memory its marker takes (a DR_MOVE's room: the cursor moves past it). */
    if (!rect[2] || !rect[3] || !&vs_render_legacyCurrentOrderingTable)
        return;
    uint32_t* top = (uint32_t*)((char*)vs_render_legacyCurrentOrderingTable + 0x2084);
    int first = pc_item_frame.count;
    pc_item* it = pc_frame_add(PC_ITEM_COPY, 0);
    if (!it)
        return;
    it->mode = PC_ITEM_INHERIT;
    it->x[0] = rect[0], it->y[0] = rect[1];
    it->x[1] = (int16_t)x, it->y[1] = (int16_t)y;
    it->w = rect[2], it->h = rect[3];
    it->flags |= PC_ITEM_PLACED;
    if (marker_count < ITEMS)
        markers[marker_count].packet = packet, markers[marker_count].entry = top, markers[marker_count].first = first,
        markers[marker_count].count = 1, markers[marker_count].cells = 0, markers[marker_count++].tail = 1;
    packet[0] = 3u << 24;
    packet[1] = MARKER;
    packet[2] = (uint32_t)first & 0xffffff;
    packet[3] = 1;
}

/* The marker packets placed at `entry` that lie in [lo, hi) of packet memory, in the order the table draws them (the head's: the last
 * placed first, then those appended at the end), for the readers that followed the chain from an entry (the classic layer). */
int pc_frame_markers_at(const void* entry, const void* lo, const void* hi, const void** out, int max)
{
    int n = 0;
    for (int tail = 0; tail < 2; tail++)
        for (int k = 0; k < marker_count && n < max; k++) {
            int i = tail ? k : marker_count - 1 - k;
            if (markers[i].entry == (const uint32_t*)entry && markers[i].tail == tail && (const void*)markers[i].packet >= lo
                && (const void*)markers[i].packet < hi)
                out[n++] = markers[i].packet;
        }
    return n;
}
/* The runs placed at the entries [lo, hi] (a table's slots from the one drawn last of them to the one first), for a reader that deforms them all. */
int pc_frame_runs_between(const void* lo, const void* hi, int* firsts, int* counts, int max)
{
    int n = 0;
    for (int i = 0; i < marker_count && n < max; i++)
        if (markers[i].entry && (const void*)markers[i].entry >= lo && (const void*)markers[i].entry <= hi)
            firsts[n] = markers[i].first, counts[n++] = markers[i].count;
    return n;
}

/* ---- The battle targeting sphere as a world object (draw_items.h) ---- */
int pc_native_sphere = 1;
int pc_sphere_begin(int shape, int type, int count, const short* points, const short* matrix, const short* origin, int divisor, int bias, unsigned colour)
{
    if (!pc_native_sphere || shape < 0 || shape > 1 || count < 2 || count > PC_SPHERE_POINTS)
        return 0;
    pc_sphere_shape* s = &sphere_now.shape[shape];
    s->on = 1, s->type = (unsigned char)type, s->count = (unsigned short)count;
    s->divisor = divisor, s->bias = bias, s->colour = colour;
    for (int i = 0; i < 9; i++)
        s->m[i] = (float)matrix[i] / 4096.0f;
    for (int i = 0; i < 3; i++)
        s->origin[i] = (float)origin[i];
    for (int i = 0; i < count; i++)
        memcpy(s->pts[i], points + i * 4, sizeof s->pts[i]);
    return 1;
}
void pc_frame_sphere_next(int shape, int point, int intensity)
{
    sphere_pending = (shape * 512 + point) | (intensity & 63) << 16;
    sphere_is_pending = 1;
}
int pc_sphere_segment(int attribute, pc_hw_sphere_seg* out)
{
    int tag = (attribute - 1) & 0xffff, shape = tag >> 9, point = tag & 511;
    if (attribute <= 0 || shape > 1)
        return 0;
    const pc_sphere_shape* s = &sphere_now.shape[shape];
    if (!s->on || point < 1 || point >= s->count)
        return 0;
    out->tag = (unsigned short)tag, out->type = s->type, out->intensity = (unsigned char)(((attribute - 1) >> 16) & 63);
    out->count = s->count, out->colour = s->colour, out->divisor = s->divisor, out->bias = s->bias;
    memcpy(out->m, s->m, sizeof out->m), memcpy(out->origin, s->origin, sizeof out->origin);
    memcpy(out->pts[0], s->pts[point], sizeof out->pts[0]), memcpy(out->pts[1], s->pts[point - 1], sizeof out->pts[1]);
    return 1;
}
