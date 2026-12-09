/* The talk bubbles (T24, pc/docs/plans/2026-12-05-t24-effects.md): included by draw_items.c, after weather_native.inc.
 *
 * vs_menu_drawTextBoxFrame (the game's) places the shape's points in the box and draws the outline as tiles; for each face cell of the
 * shape (a triangle or a quad of the bubble's fill) it used to make a textured polygon and, one slot under, a black polygon and four black
 * lines for its shadow: 136 items a frame in the opening. It now hands over each cell's corner points (pc_bubble_cell) and makes two
 * items per box (pc_bubble_items): the faces at the box's face slot (PC_ITEM_BUBBLE, `verts` BUBBLE_FACE) and the shadows one slot under
 * (BUBBLE_SHADOW). The outline's edges (the game's flat lines) are staged first and drawn with the faces, in their item. The cells are the frame's state (bubble_now, saved state with the items that name them: `native_first`, `native_count`).
 * The renderer owns the look: the face's texels (the paper texture's 64 x 64 grid, anchored to the screen), and the shadow, its
 * offset, colour and the outline's colour and width. The polygons and lines are made at the frame's draw from the cells and handed on as
 * the typed items the walk draws, in the order the game's own items drew in, so the picture at the game's tick is the one the game built;
 * a phase list's bubble (the classic layer's display-rate frames) is the same item over its own cells.
 *
 * Look parameters, all data (settings keys bubble_shadow_dx, bubble_shadow_dy, bubble_shadow_color, bubble_outline_color,
 * bubble_outline_width; the dev tools' panel): the shadow's offset in pixels (the game's: 2, 2), the shadow's colour and the colour of its
 * outline (0xRRGGBB; the game's: black), the outline's width in pixels (1: the game's one-pixel lines; more: flat quads). */


#define BUBBLE_STAGE 512 /* cells of one box: its outline's edges and its face cells (a shape has up to 256 points and 255 faces:
                          * the opening's widest bubbles passed 128, and their right end was left out, its shadow showing) */
#define BUBBLE_CELLS 4096 /* cells of a frame, its phase lists' boxes too */
#define BUBBLE_PAGE 0x17 /* the face's page: the paper texture's, and its CLUT */
#define BUBBLE_CLUT 0x373E
#define BUBBLE_FRAME 0x303030 /* the outline's colour, 0xBBGGRR: the game's */
#define BUBBLE_EDGE 2 /* a cell with two points: an outline edge */

extern void pc_draw_item_dialogue_end(int id, int slide, int x) __attribute__((weak));

/* Retain the ordering slot for the final interval. The marker draws no
 * primitives at the terminal game sample. */
static void* ui_terminal(int id, int slide, int x, unsigned* mark, unsigned* slot)
{
    int first = pc_frame_count();
    pc_item* item = pc_frame_add(PC_ITEM_BUBBLE, 0);
    if (!item)
        return mark;
    item->native_first = id;
    item->native_count = slide;
    item->x[0] = (short)x;
    return pc_frame_place(first, 1, slot, mark);
}

void* pc_bubble_terminal(int id, int opacity, unsigned* mark, unsigned* slot)
{
    return ui_terminal(opacity ? PC_UI_MOTION_TEXT_FADE + id : id, 0, 0, mark, slot);
}

void* pc_ui_slide_terminal(int id, int x, unsigned* mark, unsigned* slot)
{
    return ui_terminal(id, 1, x, mark, slot);
}

static struct {
    int count;
    bubble_cell cell[BUBBLE_CELLS];
} bubble_now PC_SAVED_STATE = { 0 };
static bubble_cell bubble_stage[BUBBLE_STAGE];
static int bubble_staged;
static int bubble_full;
/* The cells of the frame's phase lists (host scratch, as the lists are: the classic layer's display-rate frames of a zooming bubble): a list's
 * item names its cells here (`native_list` 1), not in the frame's, which a phase list leaves as it found it. */
#define BUBBLE_PHASE_CELLS 8192
static bubble_cell bubble_phase[BUBBLE_PHASE_CELLS];
static int bubble_phase_count;
/* What the game made this frame and the frame before (not state: for the RPC). */
static int bubble_boxes_now, bubble_cells_now, bubble_boxes, bubble_cells;
/* Tuning (settings keys bubble_shadow_dx, bubble_shadow_dy, bubble_shadow_color, bubble_outline_color, bubble_outline_width). */
int pc_bubble_shadow_dx = 2, pc_bubble_shadow_dy = 2;
int pc_bubble_shadow_color = 0, pc_bubble_outline_color = 0;
int pc_bubble_outline_width = 1;

static void bubble_begin(void)
{
    bubble_now.count = 0;
    bubble_phase_count = 0;
    bubble_boxes = bubble_boxes_now, bubble_cells = bubble_cells_now;
    bubble_boxes_now = bubble_cells_now = 0;
}

void pc_bubble_edge(int from, int to)
{
    const int both[4] = { from, to, 0, 0 };
    pc_bubble_cell(BUBBLE_EDGE, both);
}

void pc_bubble_cell(int verts, const int xy[4])
{
    if (bubble_staged >= BUBBLE_STAGE) {
        static int warned;
        if (!warned++)
            fprintf(stderr, "[bubbles] a box holds more than %d cells: the rest are left out\n", BUBBLE_STAGE);
        return;
    }
    bubble_cell* c = &bubble_stage[bubble_staged++];
    c->verts = (unsigned char)verts;
    for (int i = 0; i < 4; i++)
        c->x[i] = (short)xy[i], c->y[i] = (short)(xy[i] >> 16);
}

/* The staged cells become the frame's (`first`, `count`); 0 when there are none (or the frame's table is full: they are left out). */
int pc_bubble_commit(int* first, int* count)
{
    int n = bubble_staged;
    bubble_staged = 0;
    if (!n)
        return 0;
    /* A classic claim can re-emit the box immediately after the game's draw.
     * Both sets of items can refer to the same immutable geometry. */
    int previous = bubble_now.count - n;
    if (previous >= 0 &&
        memcmp(&bubble_now.cell[previous], bubble_stage, (size_t)n * sizeof bubble_stage[0]) == 0) {
        *first = previous, *count = n;
        return 1;
    }
    if (bubble_now.count + n > BUBBLE_CELLS) {
        if (!bubble_full++)
            fprintf(stderr, "[bubbles] a frame holds %d bubble cells: the rest are left out\n", BUBBLE_CELLS);
        return 0;
    }
    memcpy(&bubble_now.cell[bubble_now.count], bubble_stage, (size_t)n * sizeof bubble_stage[0]);
    *first = bubble_now.count, *count = n;
    bubble_now.count += n;
    bubble_boxes_now++, bubble_cells_now += n;
    return 1;
}

/* The frame's cells and the counts of boxes and cells made, as a phase list's building starts and the frame put back after it (pc_frame_scratch_*). */
static void bubble_mark(int mark[3])
{
    mark[0] = bubble_now.count, mark[1] = bubble_boxes_now, mark[2] = bubble_cells_now;
}
static void bubble_restore(const int mark[3])
{
    /* (the cells a phase list made are gone from the table: it is saved state, hashed whole) */
    if (bubble_now.count > mark[0])
        memset(&bubble_now.cell[mark[0]], 0, (size_t)(bubble_now.count - mark[0]) * sizeof bubble_now.cell[0]);
    bubble_now.count = mark[0], bubble_boxes_now = mark[1], bubble_cells_now = mark[2];
}

/* A phase list's bubble item takes its cells out of the frame's into the phase cells. 0: they are full. */
static int bubble_phase_take(pc_item* it)
{
    if (bubble_phase_count + it->native_count > BUBBLE_PHASE_CELLS)
        return 0;
    memcpy(&bubble_phase[bubble_phase_count], &bubble_now.cell[it->native_first], (size_t)it->native_count * sizeof bubble_phase[0]);
    it->native_first = bubble_phase_count, it->native_list = 1;
    bubble_phase_count += it->native_count;
    return 1;
}

/* One part of a box as an item over cells [first, first + count): `rgb` the face's brightness colour (0xBBGGRR). 0 when the frame is full. */
int pc_bubble_item(int first, int count, int part, int rgb)
{
    pc_item* it = pc_frame_add(PC_ITEM_BUBBLE, 0);
    if (!it)
        return 0;
    it->verts = (unsigned char)part;
    it->native_first = first, it->native_count = count;
    if (part == BUBBLE_FACE)
        it->mode = BUBBLE_PAGE; /* (the page its polygons sample: a run of them is seen as textured items of it, pc_frame_run_pages) */
    it->rgb[0][0] = (unsigned char)rgb, it->rgb[0][1] = (unsigned char)(rgb >> 8), it->rgb[0][2] = (unsigned char)(rgb >> 16);
    return 1;
}

static void bubble_rgb(pc_item* it, int rgb)
{
    it->rgb[0][0] = (unsigned char)(rgb >> 16), it->rgb[0][1] = (unsigned char)(rgb >> 8), it->rgb[0][2] = (unsigned char)rgb;
}

/* An outline edge of the frame: the game's flat line. */
static int bubble_frame_edge(const bubble_cell* c, pc_item* out)
{
    memset(out, 0, sizeof *out);
    out->kind = PC_ITEM_LINE, out->mode = PC_ITEM_INHERIT;
    out->x[0] = c->x[0], out->y[0] = c->y[0], out->x[1] = c->x[1], out->y[1] = c->y[1];
    out->rgb[0][0] = BUBBLE_FRAME & 255, out->rgb[0][1] = BUBBLE_FRAME >> 8 & 255, out->rgb[0][2] = BUBBLE_FRAME >> 16 & 255;
    return 1;
}

/* A cell's face: a flat-coloured textured triangle or quad (page 0x17, CLUT 0x373E) whose texels are the corners' offsets from the top
 * left of the 64 grid its corners lie in (the paper texture is anchored to the screen). */
static int bubble_face(const bubble_cell* c, const pc_item* host, pc_item* out)
{
    int x = c->x[0], y = c->y[0];
    for (int i = 1; i < c->verts; i++)
        x = c->x[i] < x ? c->x[i] : x, y = c->y[i] < y ? c->y[i] : y;
    x = (x >> 6) << 6, y = (y >> 6) << 6;
    memset(out, 0, sizeof *out);
    out->kind = PC_ITEM_POLY, out->verts = c->verts, out->flags = PC_ITEM_TEXTURED, out->mode = BUBBLE_PAGE, out->clut = BUBBLE_CLUT;
    memcpy(out->rgb[0], host->rgb[0], 3);
    for (int i = 0; i < c->verts; i++) {
        out->x[i] = c->x[i], out->y[i] = c->y[i];
        out->u[i] = (unsigned char)(c->x[i] - x), out->v[i] = (unsigned char)(c->y[i] - y);
    }
    return 1;
}

/* An outline edge from (x0, y0) to (x1, y1): the game's one-pixel line; wider, a flat quad `width` across (a point: a square tile). */
static void bubble_edge(pc_item* out, int x0, int y0, int x1, int y1)
{
    int width = pc_bubble_outline_width;
    memset(out, 0, sizeof *out);
    out->mode = PC_ITEM_INHERIT;
    bubble_rgb(out, pc_bubble_outline_color);
    if (width <= 1) {
        out->kind = PC_ITEM_LINE;
        out->x[0] = (short)x0, out->y[0] = (short)y0, out->x[1] = (short)x1, out->y[1] = (short)y1;
        return;
    }
    if (x0 == x1 && y0 == y1) {
        out->kind = PC_ITEM_TILE;
        out->x[0] = (short)(x0 - width / 2), out->y[0] = (short)(y0 - width / 2), out->w = out->h = (short)width;
        return;
    }
    float dx = (float)(x1 - x0), dy = (float)(y1 - y0), len = sqrtf(dx * dx + dy * dy), half = (float)width * 0.5f;
    float nx = -dy / len * half, ny = dx / len * half;
    out->kind = PC_ITEM_POLY, out->verts = 4;
    out->x[0] = (short)lrintf((float)x0 + nx), out->y[0] = (short)lrintf((float)y0 + ny);
    out->x[1] = (short)lrintf((float)x0 - nx), out->y[1] = (short)lrintf((float)y0 - ny);
    out->x[2] = (short)lrintf((float)x1 + nx), out->y[2] = (short)lrintf((float)y1 + ny);
    out->x[3] = (short)lrintf((float)x1 - nx), out->y[3] = (short)lrintf((float)y1 - ny);
}

/* A cell's shadow, in the order the game added its items: the outline (the polygon's corners 0, 1, 1 (a triangle) or 3, 2, 0: four lines,
 * the last first) then the polygon, all offset. Returns the items made. */
static int bubble_shadow(const bubble_cell* c, pc_item* out)
{
    const int ring[5] = { 0, 1, c->verts == 4 ? 3 : 1, 2, 0 };
    int n = 0;
    short x[4], y[4];
    for (int i = 0; i < 4; i++)
        x[i] = (short)(c->x[i] + pc_bubble_shadow_dx), y[i] = (short)(c->y[i] + pc_bubble_shadow_dy);
    for (int k = 3; k >= 0; k--)
        bubble_edge(&out[n++], x[ring[k]], y[ring[k]], x[ring[k + 1]], y[ring[k + 1]]);
    memset(&out[n], 0, sizeof out[n]);
    out[n].kind = PC_ITEM_POLY, out[n].verts = c->verts, out[n].mode = PC_ITEM_INHERIT;
    bubble_rgb(&out[n], pc_bubble_shadow_color);
    for (int i = 0; i < c->verts; i++)
        out[n].x[i] = x[i], out[n].y[i] = y[i];
    return n + 1;
}

/* The items of a box's part in the order the game added them (cell by cell). */
static int bubble_build(const pc_item* host, pc_item* out, int max)
{
    int n = 0;
    const bubble_cell* cells = host->native_list ? bubble_phase : bubble_now.cell;
    int held = host->native_list ? bubble_phase_count : bubble_now.count;
    for (int k = 0; k < host->native_count && host->native_first + k < held; k++) {
        const bubble_cell* c = &cells[host->native_first + k];
        if (n + 5 > max)
            break;
        if (host->verts == BUBBLE_FACE)
            n += c->verts == BUBBLE_EDGE ? bubble_frame_edge(c, &out[n]) : bubble_face(c, host, &out[n]);
        else if (c->verts != BUBBLE_EDGE)
            n += bubble_shadow(c, &out[n]);
    }
    return n;
}

#define BUBBLE_MAX_ITEMS (BUBBLE_STAGE * 5)
/* The host item's range fields (anchor, opacity, fade, the sub-pixel place) a made item draws with. */
static void bubble_inherit(pc_item* it, const pc_item* host)
{
    const unsigned short keep = PC_ITEM_ANCHORED | PC_ITEM_OPACITY | PC_ITEM_FADE | PC_ITEM_HW_HIDDEN;
    it->flags = (unsigned short)(it->flags | (host->flags & keep));
    it->anchor = host->anchor, it->anchor_span = host->anchor_span, it->opacity = host->opacity;
    memcpy(it->fade_y, host->fade_y, sizeof it->fade_y), memcpy(it->fade_a, host->fade_a, sizeof it->fade_a);
    it->has_sub = host->has_sub, memcpy(it->sub, host->sub, sizeof it->sub);
}

/* Draws a box's part: its cells' items, the last made first as the walk draws items of one slot, each lowered at `at`. */
static void draw_bubble(const pc_item* host, uint32_t* at, int* mode, unsigned* window, int index, int element, int phase)
{
    if (!host->verts) {
        if (pc_draw_item_dialogue_end)
            pc_draw_item_dialogue_end(host->native_first, host->native_count, host->x[0]);
        return;
    }
    static pc_item list[BUBBLE_MAX_ITEMS];
    int n = bubble_build(host, list, BUBBLE_MAX_ITEMS);
    for (int k = n - 1; k >= 0; k--) {
        bubble_inherit(&list[k], host);
        if (phase) /* (a phase list's: each drawn item carries its phase, which a draw gives back) */
            pc_frame_drawing_phase = phase, pc_frame_drawing_phases = variants.phases;
        draw_one(&list[k], at, mode, window, index, element);
    }
}

/* The packets a box's part stands for, in the order they were added (the vector bubbles check them against the shape): `max` words. */
static int bubble_packet_words(const pc_item* host, unsigned* out, int max)
{
    static pc_item list[BUBBLE_MAX_ITEMS];
    int n = bubble_build(host, list, BUBBLE_MAX_ITEMS), words = 0;
    for (int k = 0; k < n; k++) {
        unsigned w[3][16];
        int lengths[3], packets = lower_item(&list[k], w, lengths);
        for (int p = 0; p < packets; p++) {
            if (words + 1 + lengths[p] > max)
                return words;
            out[words++] = (unsigned)lengths[p] << 24;
            memcpy(out + words, w[p], (size_t)lengths[p] * sizeof w[p][0]);
            words += lengths[p];
        }
    }
    return words;
}

int pc_bubble_json(char* out, int size)
{
    return snprintf(out, (size_t)size,
        "{\"boxes\":%d,\"faces\":%d,\"shadows\":%d,\"cells\":%d,\"shadow_dx\":%d,\"shadow_dy\":%d,\"shadow_color\":%d,\"outline_color\":%d,\"outline_width\":%d}",
        bubble_boxes, bubble_boxes, bubble_boxes, bubble_cells, pc_bubble_shadow_dx, pc_bubble_shadow_dy, pc_bubble_shadow_color, pc_bubble_outline_color,
        pc_bubble_outline_width);
}
