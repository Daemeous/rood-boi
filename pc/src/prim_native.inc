/* The effect primitives (T24, pc/docs/plans/2026-12-05-t24-effects.md): included by draw_items.c, after bubble_native.inc.
 *
 * The effect plugins' shared renderers (pc/src/game/EFFECT/*.h) projected control points and made one item and one marker per polygon: up to
 * 2048 items a frame in one cast. Two primitives replace them, each ONE item (PC_ITEM_PRIM) per call with one marker (pc_frame_place_cells):
 *
 *   PRIM_PATCH  rows x cols projected points (the GTE's screen word and depth), a wrap flag, per-row colours, per-column and per-row texels:
 *               grids, rings, tiled rings, rotating, radial and mirrored surfaces. The renderer forms the quads at the draw: the corners, their
 *               colours and texels, the cell's depth (the mean of its four corners' depths, plus the effect's offset, the near and far culls and
 *               the effect's depth mode).
 *   PRIM_POLYS  a list of polygons or lines the game already placed (ribbons, trails, the ten-vertex meshes, spline lines): one cell each.
 *
 * A cell is a run of its own in the ordering table's walk (the walker change before this one): the item names the slot of each cell at the draw
 * (pc_frame_cell_depth), so the picture at the game's tick is the one the per-polygon items drew, cell for cell. The records are the frame's
 * state (prim_now, saved with the items that name them: `native_first`, `native_count`). The Lua `rood.effects` primitives queue the same
 * records (prim_lua_*), projected through the battle camera at the frame's end.
 *
 * Look as data (settings key effect_brightness; the dev tools' slider; RPC `prims`): a scale on every effect cell's colour (1: the game's). */

int prim_lua_count(void);
enum { PRIM_PATCH = 1, PRIM_POLYS = 2 };
#define PRIM_RECORDS 256 /* patches and polygon batches of a frame, each */
#define PRIM_POINTS 16384
#define PRIM_CELLS 4096
#define PRIM_ROWS 9 /* the most point rows of a patch, its columns */
#define PRIM_COLS 16
#define PRIM_MAX_CELLS 144 /* the most cells of a patch (8 rows of 16, wrapped 9 columns of 8: under 144) */
#define PRIM_FLAT (PC_ITEM_TEXTURED | PC_ITEM_SEMI | PC_ITEM_BRACKET)
#define PRIM_SHADED (PC_ITEM_TEXTURED | PC_ITEM_SHADED | PC_ITEM_SEMI | PC_ITEM_BRACKET)

typedef struct {
    unsigned short rows, cols, ncols; /* points; the cells of a row (cols - 1, or cols when wrapped) */
    unsigned char wrap, transposed, flat, plain;
    unsigned short tpage, clut;
    int depth_add, depth_mode, near_clip, point; /* point: the first of its points in the pool */
    unsigned native_list; /* the effects list that holds its cells as world-space polygons (`native`: they are drawn from it; else from the points below) */
    unsigned char native;
    unsigned char rank[PRIM_MAX_CELLS]; /* native: where each cell stands in the list's entries (the order the table draws them in) */
    int native_first; /* ... and the entry of cell 0 in the list's translucent sequence (cell k is native_first + k) */
    int row_rgb[PRIM_ROWS];
    unsigned char ua[PRIM_COLS], ub[PRIM_COLS], va[PRIM_ROWS - 1], vb[PRIM_ROWS - 1];
} prim_patch_rec;
typedef struct {
    short x[4], y[4];
    unsigned char u[4], v[4], rgb[4][3];
    unsigned char kind, verts;
    unsigned short flags, mode, clut;
    unsigned short rank; /* its batch is native: where the cell stands in the list's entries */
    int depth;
} prim_cell;
typedef struct {
    int first, count;
    unsigned native_list; /* the effects list that holds its cells as world-space polygons (`native`), whose entries start at native_first */
    int native, native_first;
} prim_batch;
static struct {
    int patches, points, batches, cells;
    prim_patch_rec patch[PRIM_RECORDS];
    prim_batch batch[PRIM_RECORDS];
    int sxy[PRIM_POINTS], otz[PRIM_POINTS];
    prim_cell cell[PRIM_CELLS];
} prim_now PC_SAVED_STATE = { 0 };
static pc_item prim_stage[PRIM_CELLS];
static float prim_stage_world[PRIM_CELLS][4][3]; /* the staged cells' corners in the world (pc_prim_stage_corner) */
static short prim_stage_offset[PRIM_CELLS][4][2]; /* a ribbon's corners' screen offsets (pc_prim_stage_ribbon) */
static unsigned char prim_stage_ribbon[PRIM_CELLS]; /* ... which corners are one's (a bit each) */
static unsigned char prim_stage_corners[PRIM_CELLS]; /* ... which of them were given (a bit each) */
static int prim_staged, prim_full;
/* Screen cells publish the same corners that the game draws. A key names a
 * staged cell before the plugin's near clip can compact the batch. */
#define PRIM_HISTORY 8192
typedef struct {
    const void* owner;
    const void* start;
    uintptr_t end;
    uint32_t frame;
    short x[4], y[4];
    unsigned short mode, clut, flags;
    unsigned char kind, verts;
    int cell;
} prim_history;
static prim_history projected[2][PRIM_HISTORY];
static const short* prim_stage_points[PRIM_CELLS][2];
static const void* prim_stage_source[PRIM_CELLS];
static unsigned prim_stage_index[PRIM_CELLS];
static unsigned char prim_stage_birth[PRIM_CELLS];
static int prim_patch_first[PRIM_RECORDS], prim_patch_cells;
enum { PRIM_SCREEN_CELLS = PRIM_CELLS * 2 };
static uint32_t projected_stamp;
static short prim_screen_delta[PRIM_SCREEN_CELLS][4][2];
static unsigned char prim_screen_moves[PRIM_SCREEN_CELLS];
const short (*pc_frame_screen_effect)[2];

static prim_history* prim_history_slot(uint32_t frame, const void* owner, const void* start, uintptr_t end)
{
    uintptr_t key = ((uintptr_t)owner >> 4) ^ ((uintptr_t)start >> 2) ^ end * 0x9e3779b9u;
    unsigned at = (unsigned)key & (PRIM_HISTORY - 1);
    prim_history* table = projected[frame & 1];
    for (int n = 0; n < PRIM_HISTORY; n++, at = (at + 1) & (PRIM_HISTORY - 1)) {
        prim_history* h = &table[at];
        if (!h->owner || h->frame != frame || (h->owner == owner && h->start == start && h->end == end))
            return h;
    }
    return NULL;
}

static void prim_remember(const void* owner, const void* start, uintptr_t end,
    const pc_item* cell, int at, int stable_source, int newly_born)
{
    prim_history* now = prim_history_slot(projected_stamp, owner, start, end);
    if (!now)
        return;
    if (now->owner && now->frame == projected_stamp) {
        /* A producer can reuse a temporary set of points within one batch. */
        if (now->cell >= 0)
            prim_screen_moves[now->cell] = 0;
        now->cell = -1;
        return;
    }
    *now = (prim_history){ .owner = owner, .start = start, .end = end, .frame = projected_stamp,
        .mode = cell->mode, .clut = cell->clut, .flags = cell->flags, .kind = cell->kind,
        .verts = cell->verts, .cell = at };
    memcpy(now->x, cell->x, sizeof now->x);
    memcpy(now->y, cell->y, sizeof now->y);

    if (newly_born)
        return;
    const prim_history* previous = prim_history_slot(projected_stamp - 1, owner, start, end);
    if (!previous || !previous->owner || previous->frame + 1 != projected_stamp || previous->cell < 0
        || (!stable_source && (previous->mode != cell->mode || previous->clut != cell->clut))
        || previous->flags != cell->flags
        || previous->kind != cell->kind || previous->verts != cell->verts)
        return;
    int moved = 0;
    for (int i = 0; i < cell->verts; i++) {
        int dx = previous->x[i] - cell->x[i], dy = previous->y[i] - cell->y[i];
        if (abs(dx) > 160 || abs(dy) > 160)
            return;
        prim_screen_delta[at][i][0] = (short)dx;
        prim_screen_delta[at][i][1] = (short)dy;
        moved |= dx || dy;
    }
    prim_screen_moves[at] = (unsigned char)moved;
}
/* What the game made this frame and the frame before (not state: for the RPC). */
static int prim_patches_now, prim_cells_now, prim_polys_now, prim_patches_last, prim_cells_last, prim_polys_last, prim_native_now, prim_native_last, prim_batches_native_now, prim_batches_native_last, prim_ribbons_now, prim_ribbons_last;
extern unsigned long long pc_effect_patches_blended, pc_effect_patches_attached, pc_effect_patches_ringed, pc_effect_patches_gridded; /* effect_native.c */
static uint32_t prim_words[STRIDE];
float pc_effect_brightness = 1.0f; /* settings key effect_brightness */

static void prim_begin(void)
{
    prim_now.patches = prim_now.points = prim_now.batches = prim_now.cells = 0;
    ++projected_stamp;
    prim_patch_cells = 0;
    memset(prim_screen_moves, 0, sizeof prim_screen_moves);
    prim_staged = 0;
    prim_patches_last = prim_patches_now, prim_cells_last = prim_cells_now, prim_polys_last = prim_polys_now;
    prim_native_last = prim_native_now;
    prim_batches_native_last = prim_batches_native_now, prim_batches_native_now = 0;
    prim_ribbons_last = prim_ribbons_now, prim_ribbons_now = 0;
    prim_patches_now = prim_cells_now = prim_polys_now = prim_native_now = 0;
}

static void prim_full_note(const char* what)
{
    if (!prim_full++)
        fprintf(stderr, "[prims] a frame's %s are full: the rest are left out\n", what);
}

extern int pc_effect_patch_native(const pc_patch* p, const unsigned char* order, unsigned* list, int* first) __attribute__((weak));
static int prim_key_desc(const void* a, const void* b)
{
    long long x = *(const long long*)a, y = *(const long long*)b;
    return x < y ? 1 : x > y ? -1 : 0;
}
static void prim_note_drawn(const prim_patch_rec* r, int cells);
static int prim_patch_depth(const prim_patch_rec* p, int cell, int* out);
static void prim_build_patch(const prim_patch_rec* p, int cell, int depth, pc_item* out);

/* One patch as one item and one marker; 0 when the frame cannot hold it. `ot` is the table the cells are placed in (NULL: none). */
int pc_prim_patch(const pc_patch* p, unsigned* ot, unsigned** cursor)
{
    NOTE_SITE();
    if (p->rows < 2 || p->rows > PRIM_ROWS || p->cols < 2 || p->cols > PRIM_COLS)
        return 0;
    int n = p->rows * p->cols, ncols = p->cols - 1 + (p->wrap != 0), cells = (p->rows - 1) * ncols;
    if (prim_now.patches >= PRIM_RECORDS || prim_now.points + n > PRIM_POINTS) {
        prim_full_note("patches");
        return 0;
    }
    int index = pc_item_frame.count;
    pc_item* it = pc_frame_add(PC_ITEM_PRIM, 0);
    if (!it)
        return 0;
    prim_patch_rec* r = &prim_now.patch[prim_now.patches];
    memset(r, 0, sizeof *r);
    r->rows = (unsigned short)p->rows, r->cols = (unsigned short)p->cols, r->ncols = (unsigned short)ncols;
    r->wrap = (unsigned char)(p->wrap != 0), r->transposed = (unsigned char)(p->transposed != 0), r->flat = (unsigned char)(p->flat != 0), r->plain = (unsigned char)(p->plain != 0);
    r->tpage = (unsigned short)p->tpage, r->clut = (unsigned short)p->clut;
    r->depth_add = p->depth_add, r->depth_mode = p->depth_mode, r->near_clip = p->near_clip, r->point = prim_now.points;
    for (int k = 0; k < p->rows; k++)
        r->row_rgb[k] = p->row_rgb[p->flat ? 0 : k];
    for (int c = 0; c < ncols; c++)
        r->ua[c] = p->ua[c], r->ub[c] = p->ub[c];
    for (int k = 0; k < p->rows - 1; k++)
        r->va[k] = p->va[k], r->vb[k] = p->vb[k];
    for (int k = 0; k < p->rows; k++) {
        memcpy(&prim_now.sxy[prim_now.points + k * p->cols], p->sxy + k * p->stride, (size_t)p->cols * sizeof(int));
        memcpy(&prim_now.otz[prim_now.points + k * p->cols], p->otz + k * p->stride, (size_t)p->cols * sizeof(int));
    }
    prim_now.points += n;
    if (&pc_effect_patch_native) { /* the cells as world-space polygons of an effects list: the slots stay the game's */
        unsigned list = 0;
        int first = 0;
        unsigned char order[PRIM_MAX_CELLS];
        if (cells <= PRIM_MAX_CELLS) { /* the entries in the order the table draws the cells in: the farthest slot first, within a slot the later cell first */
            long long keys[PRIM_MAX_CELLS];
            int drawn = 0, depth;
            for (int k = 0; k < cells; k++)
                if (prim_patch_depth(r, k, &depth))
                    keys[drawn++] = (long long)depth * 256 + k;
            qsort(keys, (size_t)drawn, sizeof keys[0], prim_key_desc);
            int at = 0;
            for (int k = 0; k < drawn; k++)
                order[at++] = (unsigned char)(keys[k] & 255);
            for (int k = 0; k < cells; k++)
                if (!prim_patch_depth(r, k, &depth))
                    order[at++] = (unsigned char)k;
            if (pc_effect_patch_native(p, order, &list, &first)) {
                r->native = 1, r->native_list = list, r->native_first = first, prim_native_now++;
                for (int k = 0; k < cells; k++)
                    r->rank[order[k]] = (unsigned char)k;
            }
        }
    }
    prim_patch_first[prim_now.patches] = -1;
    if (r->native)
        prim_note_drawn(r, cells);
    else if (p->owner && p->source && prim_patch_cells + cells <= PRIM_CELLS) {
        int first = PRIM_CELLS + prim_patch_cells;
        prim_patch_cells += cells;
        prim_patch_first[prim_now.patches] = first;
        /* Topology and cell number come from the source grid before
         * clipping, so a newly visible neighbour cannot take its key. */
        unsigned shape = (((p->rows * (PRIM_COLS + 1) + p->cols) * 2 + r->wrap) * 2 + r->transposed);
        for (int k = 0, depth; k < cells; k++) {
            if (!prim_patch_depth(r, k, &depth))
                continue;
            pc_item polygon;
            prim_build_patch(r, k, depth, &polygon);
            uintptr_t key = (shape * PRIM_MAX_CELLS + k) * 4u + 3u;
            prim_remember(p->owner, p->source, key, &polygon, first + k, 1, 0);
        }
    }
    it->verts = PRIM_PATCH, it->native_first = prim_now.patches++, it->native_count = cells, it->mode = r->tpage;
    prim_patches_now++, prim_cells_now += cells;
    if (ot)
        *cursor = pc_frame_place_cells(index, cells, ot, *cursor);
    return 1;
}

/* A polygon (or line) of the next batch: an item to fill as the game fills one (corners, texels, colours, `mode`, `clut`), kept in the stage. A full
 * stage hands out a spare that is never drawn. */
pc_item* pc_prim_stage(int kind, int verts, int flags, int depth)
{
    static pc_item spare_cell;
    NOTE_SITE();
    if (prim_staged >= PRIM_CELLS) {
        prim_full_note("polygons");
        memset(&spare_cell, 0, sizeof spare_cell);
        return &spare_cell;
    }
    pc_item* it = &prim_stage[prim_staged];
    prim_stage_ribbon[prim_staged] = 0;
    prim_stage_source[prim_staged] = NULL;
    prim_stage_points[prim_staged][0] = prim_stage_points[prim_staged][1] = NULL;
    prim_stage_corners[prim_staged++] = 0;
    memset(it, 0, sizeof *it);
    it->kind = (unsigned char)kind, it->verts = (unsigned char)verts, it->flags = (unsigned short)flags, it->depth = depth;
    return it;
}

void pc_prim_stage_identity(pc_item* item, const void* source, unsigned index, int newly_born)
{
    if (prim_staged && item == &prim_stage[prim_staged - 1]) {
        prim_stage_source[prim_staged - 1] = source;
        prim_stage_index[prim_staged - 1] = index;
        prim_stage_birth[prim_staged - 1] = (unsigned char)(newly_born != 0);
    }
}

extern int pc_effect_corner_world(const void* view, const short* point, int sx, int sy, float out[3]) __attribute__((weak));
int pc_prim_stage_corner(pc_item* item, int corner, const void* view, const short* point, int sx, int sy)
{
    long at = item - prim_stage;
    if (!&pc_effect_corner_world || at < 0 || at >= prim_staged || corner < 0 || corner > 3)
        return 0;
    if (corner < 2)
        prim_stage_points[at][corner] = point;
    if (!pc_effect_corner_world(view, point, sx, sy, prim_stage_world[at][corner]))
        return 0;
    prim_stage_corners[at] |= (unsigned char)(1 << corner);
    return 1;
}

extern int pc_effect_ribbon_corner(const void* view, const short* point, int sx, int sy, float world[3], short offset[2]) __attribute__((weak));
int pc_prim_stage_ribbon(pc_item* item, int corner, const void* view, const short* point, int sx, int sy)
{
    long at = item - prim_stage;
    if (!&pc_effect_ribbon_corner || at < 0 || at >= prim_staged || corner < 0 || corner > 3)
        return 0;
    if (corner < 2)
        prim_stage_points[at][corner] = point;
    if (!pc_effect_ribbon_corner(view, point, sx, sy, prim_stage_world[at][corner], prim_stage_offset[at][corner]))
        return 0;
    prim_stage_corners[at] |= (unsigned char)(1 << corner);
    prim_stage_ribbon[at] |= (unsigned char)(1 << corner);
    return 1;
}

extern int pc_effect_batch_native(const void* owner, const pc_native_cell* cells, int count, const int* order, unsigned* list, int* first) __attribute__((weak));
static void prim_note_drawn_batch(const prim_batch* b);

/* The staged polygons as one item and one marker (none staged: 0). */
int pc_prim_commit(unsigned* ot, unsigned** cursor)
{
    return pc_prim_commit_owned(NULL, ot, cursor);
}

/* ... drawn from an effects list when `owner` is given and every staged cell has its corners in the world. */
int pc_prim_commit_owned(const void* owner, unsigned* ot, unsigned** cursor)
{
    int n = prim_staged;
    prim_staged = 0;
    if (!n)
        return 0;
    if (prim_now.batches >= PRIM_RECORDS || prim_now.cells + n > PRIM_CELLS) {
        prim_full_note("polygon batches");
        return 0;
    }
    int index = pc_item_frame.count;
    pc_item* it = pc_frame_add(PC_ITEM_PRIM, 0);
    if (!it)
        return 0;
    prim_batch* b = &prim_now.batch[prim_now.batches];
    b->first = prim_now.cells, b->count = n;
    for (int k = 0; k < n; k++) {
        const pc_item* s = &prim_stage[k];
        prim_cell* c = &prim_now.cell[prim_now.cells + k];
        memset(c, 0, sizeof *c);
        for (int i = 0; i < 4; i++)
            c->x[i] = s->x[i], c->y[i] = s->y[i], c->u[i] = s->u[i], c->v[i] = s->v[i], memcpy(c->rgb[i], s->rgb[i], 3);
        c->kind = s->kind, c->verts = s->verts, c->flags = s->flags, c->mode = s->mode, c->clut = s->clut, c->depth = s->depth;
        if (owner && (c->kind == PC_ITEM_POLY || c->kind == PC_ITEM_LINE)) {
            if (prim_stage_source[k])
                prim_remember(owner, prim_stage_source[k], prim_stage_index[k] * 4u + 1u,
                    s, b->first + k, 1, prim_stage_birth[k]);
            else if (prim_stage_points[k][0] && prim_stage_points[k][1])
                prim_remember(owner, prim_stage_points[k][0], (uintptr_t)prim_stage_points[k][1], s, b->first + k, 0, 0);
        }
    }
    prim_now.cells += n;
    b->native = 0;
    if (owner && &pc_effect_batch_native) {
        int whole = 1;
        for (int k = 0; k < n && whole; k++)
            whole = prim_stage_corners[k] == (1 << prim_stage[k].verts) - 1 && prim_stage[k].mode != PC_ITEM_INHERIT
                && ((prim_stage[k].kind == PC_ITEM_POLY && (prim_stage[k].verts == 3 || prim_stage[k].verts == 4)) || (prim_stage[k].kind == PC_ITEM_LINE && prim_stage_ribbon[k] == 3));
        if (whole) {
            static pc_native_cell cells[PRIM_CELLS];
            static long long keys[PRIM_CELLS];
            static int order[PRIM_CELLS];
            for (int k = 0; k < n; k++) {
                const pc_item* s = &prim_stage[k];
                pc_native_cell* c = &cells[k];
                memcpy(c->world, prim_stage_world[k], sizeof c->world);
                if (s->verts == 3)
                    memcpy(c->world[3], c->world[2], sizeof c->world[3]);
                memcpy(c->offset, prim_stage_offset[k], sizeof c->offset);
                c->ribbon = prim_stage_ribbon[k] != 0;
                memcpy(c->u, s->u, 4), memcpy(c->v, s->v, 4), memcpy(c->rgb, s->rgb, sizeof c->rgb);
                c->verts = s->verts, c->flags = s->flags, c->mode = s->mode, c->clut = s->clut;
                if (s->kind == PC_ITEM_LINE) {
                    /* a line is a quad one pixel wide: both points twice, each side half a pixel from the line the game drew on the screen */
                    float dx = (float)(s->x[1] - s->x[0]), dy = (float)(s->y[1] - s->y[0]), length = sqrtf(dx * dx + dy * dy);
                    short px = length > 0 ? (short)lroundf(-dy / length * 8) : 0, py = length > 0 ? (short)lroundf(dx / length * 8) : 0;
                    memcpy(c->world[2], c->world[0], sizeof c->world[2]), memcpy(c->world[3], c->world[1], sizeof c->world[3]);
                    c->offset[2][0] = c->offset[0][0] - px, c->offset[2][1] = c->offset[0][1] - py;
                    c->offset[3][0] = c->offset[1][0] - px, c->offset[3][1] = c->offset[1][1] - py;
                    c->offset[0][0] += px, c->offset[0][1] += py, c->offset[1][0] += px, c->offset[1][1] += py;
                    memset(c->u, 0, sizeof c->u), memset(c->v, 0, sizeof c->v);
                    for (int v = 1; v < 4; v++)
                        memcpy(c->rgb[v], s->rgb[0], 3);
                    memcpy(c->rgb[0], s->rgb[0], 3);
                    c->verts = 4;
                }
                keys[k] = (long long)s->depth * 8192 + k; /* (the order the table draws them in: the farthest slot first, within a slot the later cell first) */
            }
            qsort(keys, (size_t)n, sizeof keys[0], prim_key_desc);
            for (int k = 0; k < n; k++)
                order[k] = (int)(keys[k] & 8191);
            unsigned list;
            int first;
            if (pc_effect_batch_native(owner, cells, n, order, &list, &first)) {
                b->native = 1, b->native_list = list, b->native_first = first, prim_native_now++, prim_batches_native_now++;
                for (int k = 0; k < n; k++)
                    prim_ribbons_now += prim_stage_ribbon[k] != 0;
                for (int k = 0; k < n; k++)
                    prim_now.cell[b->first + order[k]].rank = (unsigned short)k;
                prim_note_drawn_batch(b);
            }
        }
    }
    it->verts = PRIM_POLYS, it->native_first = prim_now.batches++, it->native_count = n;
    prim_polys_now++, prim_cells_now += n;
    if (ot)
        *cursor = pc_frame_place_cells(index, n, ot, *cursor);
    return 1;
}

/* Whether an item's cells are drawn from an effects list (a native patch). */
static int prim_native_item(const pc_item* it)
{
    return it->verts == PRIM_PATCH ? prim_now.patch[it->native_first].native : prim_now.batch[it->native_first].native;
}

/* The entry of a cell of a native patch in its list's sequence (-1: the cell is not one). */
int pc_frame_cell_entry(int first, int cell)
{
    if (first < 0 || first >= pc_item_frame.count)
        return -1;
    const pc_item* it = &pc_item_frame.item[first];
    if (it->kind != PC_ITEM_PRIM || !prim_native_item(it) || cell < 0 || cell >= it->native_count)
        return -1;
    if (it->verts == PRIM_POLYS) {
        const prim_batch* b = &prim_now.batch[it->native_first];
        return b->native_first + prim_now.cell[b->first + cell].rank;
    }
    const prim_patch_rec* p = &prim_now.patch[it->native_first];
    return p->native_first + p->rank[cell];
}

/* The slot (past the marker's entry) of cell `cell` of item `first`, 0 when the cell is not drawn. */
static int prim_patch_depth(const prim_patch_rec* p, int cell, int* out)
{
    int r = cell / p->ncols, c = cell % p->ncols, c1 = c + 1 == p->cols ? 0 : c + 1;
    const int* z = prim_now.otz + p->point;
    int d = (z[r * p->cols + c] + z[r * p->cols + c1] + z[(r + 1) * p->cols + c] + z[(r + 1) * p->cols + c1]) / 4 + p->depth_add;
    if (!(d < 0x800 && p->near_clip < d))
        return 0;
    switch (p->depth_mode) {
    case 1:
        d = 0x7FE;
        break;
    case 2:
        d = -15;
        break;
    case 3:
        d = -13;
        break;
    case 4:
        d = -11;
        break;
    case 5:
        if (d - 16 > p->near_clip)
            d -= 16;
        break;
    }
    *out = d;
    return 1;
}

int pc_frame_cell_depth(int first, int cell, int* depth)
{
    if (first < 0 || first >= pc_item_frame.count)
        return 0;
    const pc_item* it = &pc_item_frame.item[first];
    if (it->kind != PC_ITEM_PRIM || cell < 0 || cell >= it->native_count)
        return 0;
    if (it->verts == PRIM_PATCH)
        return prim_patch_depth(&prim_now.patch[it->native_first], cell, depth);
    *depth = prim_now.cell[prim_now.batch[it->native_first].first + cell].depth;
    return 1;
}

static void prim_rgb(pc_item* out, int corner, int word)
{
    out->rgb[corner][0] = (unsigned char)word, out->rgb[corner][1] = (unsigned char)(word >> 8), out->rgb[corner][2] = (unsigned char)(word >> 16);
}
static void prim_xy(pc_item* out, int corner, int sxy)
{
    out->x[corner] = (short)sxy, out->y[corner] = (short)(sxy >> 16);
}

/* The polygon of patch cell `cell`, as the plugin's own item was. */
static void prim_build_patch(const prim_patch_rec* p, int cell, int depth, pc_item* out)
{
    static const int normal[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 0 }, { 1, 1 } }, flipped[4][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } };
    int r = cell / p->ncols, c = cell % p->ncols;
    const int* sxy = prim_now.sxy + p->point;
    memset(out, 0, sizeof *out);
    out->kind = PC_ITEM_POLY, out->verts = 4, out->flags = (unsigned short)((p->flat ? PRIM_FLAT : PRIM_SHADED) & ~(p->plain ? PC_ITEM_TEXTURED : 0)), out->depth = depth;
    out->mode = p->tpage, out->clut = p->clut;
    for (int k = 0; k < 4; k++) {
        int dr = (p->transposed ? flipped : normal)[k][0], dc = (p->transposed ? flipped : normal)[k][1];
        int cc = c + dc == p->cols ? 0 : c + dc;
        prim_xy(out, k, sxy[(r + dr) * p->cols + cc]);
        if (!p->flat || k == 0)
            prim_rgb(out, k, p->row_rgb[r + dr]);
        int u = dc ? p->ub[c] : p->ua[c], v = dr ? p->vb[r] : p->va[r];
        out->u[k] = (unsigned char)(p->transposed ? v : u), out->v[k] = (unsigned char)(p->transposed ? u : v);
    }
}

/* The draw of a cell of a native patch: its entry of the effects list, drawn as a native translucent run. */
static void prim_build_native(const prim_patch_rec* p, int cell, int count, pc_item* out)
{
    memset(out, 0, sizeof *out);
    out->kind = PC_ITEM_NATIVE, out->mode = PC_ITEM_INHERIT, out->verts = 1;
    out->native_list = p->native_list, out->native_first = p->native_first + p->rank[cell], out->native_count = count;
}

static void prim_build_cell(const prim_cell* c, pc_item* out)
{
    memset(out, 0, sizeof *out);
    out->kind = c->kind, out->verts = c->verts, out->flags = c->flags, out->mode = c->mode, out->clut = c->clut, out->depth = c->depth;
    for (int i = 0; i < 4; i++)
        out->x[i] = c->x[i], out->y[i] = c->y[i], out->u[i] = c->u[i], out->v[i] = c->v[i], memcpy(out->rgb[i], c->rgb[i], 3);
}

/* The effects' look (effect_brightness): the colours scaled, 1 leaving them as built. */
static void prim_look(pc_item* out)
{
    if (pc_effect_brightness == 1.0f)
        return;
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 3; k++) {
            float v = (float)out->rgb[i][k] * pc_effect_brightness;
            out->rgb[i][k] = (unsigned char)(v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v);
        }
}

/* The colours a native patch's drawn cells carry, as the RPC prims counts them (the cells the walk reaches; the look is applied when the polygons are made). */
static unsigned long long prim_drawn_rgb, prim_drawn_cells;
static void prim_note_drawn(const prim_patch_rec* r, int cells)
{
    pc_item built;
    int depth;
    for (int k = 0; k < cells; k++) {
        if (!prim_patch_depth(r, k, &depth))
            continue;
        prim_build_patch(r, k, depth, &built);
        prim_look(&built);
        for (int i = 0; i < built.verts; i++)
            prim_drawn_rgb += (unsigned)built.rgb[i][0] + built.rgb[i][1] + built.rgb[i][2];
        prim_drawn_cells += built.verts;
    }
}

static void prim_note_drawn_batch(const prim_batch* b)
{
    pc_item built;
    for (int k = 0; k < b->count; k++) {
        prim_build_cell(&prim_now.cell[b->first + k], &built);
        prim_look(&built);
        for (int i = 0; i < built.verts; i++)
            prim_drawn_rgb += (unsigned)built.rgb[i][0] + built.rgb[i][1] + built.rgb[i][2];
        prim_drawn_cells += built.verts;
    }
}

/* What the draws made since the RPC prims last read it: cells and the sum of their colour bytes after the look (a test sees the look in numbers). */
static void prim_draw_cell(const pc_item* host, const pc_item* built, int cell, int* mode, unsigned* window)
{
    pc_item one = *built;
    if (one.kind == PC_ITEM_NATIVE) { /* (a native patch's cell: the polygons were made with the look) */
        draw_one(&one, prim_words, mode, window, -1, 0);
        return;
    }
    prim_look(&one);
    for (int i = 0; i < one.verts; i++)
        prim_drawn_rgb += (unsigned)one.rgb[i][0] + one.rgb[i][1] + one.rgb[i][2];
    prim_drawn_cells += one.verts;
    if (host->flags & PC_ITEM_ANCHORED) /* (the scene anchor the frame's widescreen pass gave the item: the cells it made carry it) */
        one.flags |= PC_ITEM_ANCHORED, one.anchor = host->anchor, one.anchor_span = host->anchor_span;
    int first = host->verts == PRIM_POLYS ? prim_now.batch[host->native_first].first : prim_patch_first[host->native_first];
    if (first >= 0 && first + cell < PRIM_SCREEN_CELLS && prim_screen_moves[first + cell])
        pc_frame_screen_effect = prim_screen_delta[first + cell];
    draw_one(&one, prim_words, mode, window, -1, 0);
    pc_frame_screen_effect = NULL;
}

/* The slot `cell` takes, then the cell's polygon: false when it is not drawn. */
static int prim_cell_item(const pc_item* host, int cell, int* depth, pc_item* out)
{
    if (host->verts == PRIM_PATCH) {
        const prim_patch_rec* p = &prim_now.patch[host->native_first];
        if (!prim_patch_depth(p, cell, depth))
            return 0;
        if (p->native)
            prim_build_native(p, cell, 1, out);
        else
            prim_build_patch(p, cell, *depth, out);
        return 1;
    }
    const prim_batch* b = &prim_now.batch[host->native_first];
    prim_build_cell(&prim_now.cell[b->first + cell], out);
    *depth = out->depth;
    if (b->native) { /* (the cell's entry of its list) */
        memset(out, 0, sizeof *out);
        out->kind = PC_ITEM_NATIVE, out->mode = PC_ITEM_INHERIT, out->verts = 1;
        out->native_list = b->native_list, out->native_first = b->native_first + prim_now.cell[b->first + cell].rank, out->native_count = 1;
    }
    return 1;
}

typedef struct {
    int depth, cell;
} prim_order;
static int prim_order_cmp(const void* a, const void* b)
{
    const prim_order *x = a, *y = b;
    return x->depth != y->depth ? (x->depth < y->depth ? 1 : -1) : (x->cell < y->cell ? 1 : -1);
}

/* An item of cells: one cell (`cell` >= 0: the walk reached its slot), or the whole item in the order its slots give (a frame of items alone). */
static void draw_prim_cells(const pc_item* host, int cell, int cells, int* mode, unsigned* window)
{
    pc_item built;
    int depth;
    if (cell >= 0) {
        if (cell < host->native_count && prim_cell_item(host, cell, &depth, &built)) {
            if (cells > 1 && built.kind == PC_ITEM_NATIVE) /* (a merged run: the next cells' entries follow this one's) */
                built.native_count = cells;
            prim_draw_cell(host, &built, cell, mode, window);
        }
        return;
    }
    static prim_order order[PRIM_CELLS * 4];
    int n = 0;
    for (int k = 0; k < host->native_count && n < (int)(sizeof order / sizeof order[0]); k++)
        if (prim_cell_item(host, k, &depth, &built))
            order[n].depth = depth, order[n++].cell = k;
    qsort(order, (size_t)n, sizeof order[0], prim_order_cmp);
    for (int k = 0; k < n; k++)
        if (prim_cell_item(host, order[k].cell, &depth, &built))
            prim_draw_cell(host, &built, order[k].cell, mode, window);
}

/* Whether the cell (or the whole item) samples a texture page `wanted` takes: pc_frame_run_pages. */
static int prim_wants_page(const pc_item* host, int cell, unsigned current, int (*wanted)(unsigned page))
{
    if (host->verts == PRIM_PATCH)
        return !prim_now.patch[host->native_first].native && wanted(prim_now.patch[host->native_first].tpage & 0x7ff);
    const prim_batch* b = &prim_now.batch[host->native_first];
    if (b->native)
        return 0;
    for (int k = cell >= 0 ? cell : 0; k < (cell >= 0 ? cell + 1 : b->count); k++) {
        const prim_cell* c = &prim_now.cell[b->first + k];
        if (c->kind == PC_ITEM_POLY && (c->flags & PC_ITEM_TEXTURED) && wanted(c->mode == PC_ITEM_INHERIT ? current : c->mode & 0x7ff))
            return 1;
    }
    return 0;
}

/* The triangles (and polygons) the cells of an item that are drawn make (the census). */
static unsigned prim_triangles(const pc_item* it, unsigned* polygons)
{
    unsigned n = 0;
    if (it->verts == PRIM_PATCH) {
        int depth;
        for (int k = 0; k < it->native_count; k++)
            if (prim_patch_depth(&prim_now.patch[it->native_first], k, &depth))
                n += 2, ++*polygons;
        return n;
    }
    const prim_batch* b = &prim_now.batch[it->native_first];
    for (int k = 0; k < b->count; k++) {
        const prim_cell* c = &prim_now.cell[b->first + k];
        if (c->kind == PC_ITEM_POLY)
            n += c->verts == 4 ? 2u : 1u, ++*polygons;
    }
    return n;
}

int pc_prim_json(char* out, int size)
{
    int n = snprintf(out, (size_t)size, "{\"patches\":%d,\"native\":%d,\"blended\":%llu,\"attached\":%llu,\"rings\":%llu,\"grids\":%llu,\"batches\":%d,\"batches_native\":%d,\"ribbons\":%d,\"cells\":%d,\"effect_brightness\":%.3f,\"lua\":%d,\"drawn_corners\":%llu,\"drawn_rgb\":%llu}", prim_patches_last,
        prim_native_last, pc_effect_patches_blended, pc_effect_patches_attached, pc_effect_patches_ringed, pc_effect_patches_gridded, prim_polys_last, prim_batches_native_last, prim_ribbons_last, prim_cells_last, (double)pc_effect_brightness, prim_lua_count(), prim_drawn_cells, prim_drawn_rgb);
    prim_drawn_rgb = prim_drawn_cells = 0;
    return n;
}

/* ---- The Lua primitives (rood.effects): retained by id, projected through the battle camera at each frame's end ---- */

#define PRIM_LUA 32
#define PRIM_LUA_ID 48
#define PRIM_LUA_QUADS 64
typedef struct {
    char id[PRIM_LUA_ID];
    int used, kind, tpage, clut, flat, wrap, transposed, rows, cols, depth_add, depth_mode;
    int row_rgb[PRIM_ROWS];
    unsigned char ua[PRIM_COLS], ub[PRIM_COLS], va[PRIM_ROWS - 1], vb[PRIM_ROWS - 1];
    int count; /* the quads */
    short world[PRIM_ROWS * PRIM_COLS][3]; /* the patch's points, or the quads' corners (four a quad) */
    unsigned char quad_uv[PRIM_LUA_QUADS][4], quad_rgb[PRIM_LUA_QUADS][3];
} prim_lua_entry;
static prim_lua_entry prim_lua[PRIM_LUA];

static int prim_lua_slot(const char* id)
{
    int free_slot = -1;
    for (int i = 0; i < PRIM_LUA; i++) {
        if (prim_lua[i].used && !strncmp(prim_lua[i].id, id, PRIM_LUA_ID))
            return i;
        if (!prim_lua[i].used && free_slot < 0)
            free_slot = i;
    }
    if (free_slot >= 0) {
        memset(&prim_lua[free_slot], 0, sizeof prim_lua[free_slot]);
        snprintf(prim_lua[free_slot].id, PRIM_LUA_ID, "%s", id);
    }
    return free_slot;
}
int prim_lua_count(void)
{
    int n = 0;
    for (int i = 0; i < PRIM_LUA; i++)
        n += prim_lua[i].used;
    return n;
}
/* A retained patch of world points (x, y, z a point, row by row): replaces the entry of the same id. 0: no room or a bad shape. */
int pc_prim_lua_patch(const char* id, const pc_lua_patch* p)
{
    if (p->rows < 2 || p->rows > PRIM_ROWS || p->cols < 2 || p->cols > PRIM_COLS)
        return 0;
    int slot = prim_lua_slot(id);
    if (slot < 0)
        return 0;
    prim_lua_entry* e = &prim_lua[slot];
    e->used = 1, e->kind = PRIM_PATCH, e->tpage = p->tpage, e->clut = p->clut, e->flat = p->flat, e->wrap = p->wrap != 0, e->transposed = 0;
    e->rows = p->rows, e->cols = p->cols, e->depth_add = p->depth_add, e->depth_mode = 0;
    int ncols = p->cols - 1 + e->wrap;
    for (int k = 0; k < p->rows; k++)
        e->row_rgb[k] = p->row_rgb[p->flat ? 0 : k];
    for (int c = 0; c < ncols; c++) /* the texel rectangle spread over the cell columns and rows */
        e->ua[c] = (unsigned char)(p->u0 + p->uw * c / ncols), e->ub[c] = (unsigned char)(p->u0 + p->uw * (c + 1) / ncols);
    for (int k = 0; k < p->rows - 1; k++)
        e->va[k] = (unsigned char)(p->v0 + p->vh * k / (p->rows - 1)), e->vb[k] = (unsigned char)(p->v0 + p->vh * (k + 1) / (p->rows - 1));
    memcpy(e->world, p->world, (size_t)(p->rows * p->cols) * sizeof e->world[0]);
    return 1;
}
/* A retained list of quads (four world corners each, in the patch's corner order); `rgb` a colour word and `uv` the texel rectangle (u0, v0, u1, v1) a quad. */
int pc_prim_lua_quads(const char* id, const pc_lua_quads* q)
{
    if (q->count < 1 || q->count > PRIM_LUA_QUADS)
        return 0;
    int slot = prim_lua_slot(id);
    if (slot < 0)
        return 0;
    prim_lua_entry* e = &prim_lua[slot];
    e->used = 1, e->kind = PRIM_POLYS, e->tpage = q->tpage, e->clut = q->clut, e->flat = q->textured ? 0 : 1, e->count = q->count;
    memcpy(e->world, q->world, (size_t)(q->count * 4) * sizeof e->world[0]);
    memcpy(e->quad_uv, q->uv, (size_t)q->count * sizeof e->quad_uv[0]);
    for (int k = 0; k < q->count; k++)
        e->quad_rgb[k][0] = (unsigned char)q->rgb[k], e->quad_rgb[k][1] = (unsigned char)(q->rgb[k] >> 8), e->quad_rgb[k][2] = (unsigned char)(q->rgb[k] >> 16);
    return 1;
}
void pc_prim_lua_remove(const char* id)
{
    for (int i = 0; i < PRIM_LUA; i++)
        if (prim_lua[i].used && !strncmp(prim_lua[i].id, id, PRIM_LUA_ID))
            prim_lua[i].used = 0;
}
void pc_prim_lua_remove_prefix(const char* prefix)
{
    size_t n = strlen(prefix);
    for (int i = 0; i < PRIM_LUA; i++)
        if (prim_lua[i].used && !strncmp(prim_lua[i].id, prefix, n))
            prim_lua[i].used = 0;
}
void pc_prim_lua_clear(void)
{
    memset(prim_lua, 0, sizeof prim_lua);
}

/* The retained primitives as this frame's items, in the battle's table `ot`; `view` the camera (a vs_gte_view) they are projected through, `near_clip`
 * the game's near plane. Returns the packet cursor past the markers. */
unsigned* pc_prim_lua_flush(unsigned* packet, unsigned* ot, const void* view, int near_clip)
{
    for (int i = 0; i < PRIM_LUA; i++) {
        const prim_lua_entry* e = &prim_lua[i];
        if (!e->used || !ot)
            continue;
        if (e->kind == PRIM_PATCH) {
            int sxy[PRIM_ROWS * PRIM_COLS], otz[PRIM_ROWS * PRIM_COLS];
            for (int k = 0; k < e->rows * e->cols; k++) {
                vs_gte_result r = vs_gte_run(VS_GTE_RTPS, view, e->world[k], 0);
                sxy[k] = r.sxy, otz[k] = r.otz;
            }
            short points[PRIM_ROWS * PRIM_COLS][4]; /* (the points as the game's helpers hand them: a pad word each) */
            for (int k = 0; k < e->rows * e->cols; k++)
                points[k][0] = e->world[k][0], points[k][1] = e->world[k][1], points[k][2] = e->world[k][2], points[k][3] = 0;
            pc_patch p = { e->rows, e->cols, e->cols, sxy, otz, e->wrap, 0, e->flat, e->row_rgb, e->ua, e->ub, e->va, e->vb, e->tpage, e->clut, e->depth_add, 0, near_clip,
                &points[0][0], view, e, 0, e };
            pc_prim_patch(&p, ot, &packet);
            continue;
        }
        for (int k = 0; k < e->count; k++) { /* a quad is a patch of one cell: flat, textured by its rectangle or plain */
            int sxy[4], otz[4], row_rgb[2] = { 0, 0 };
            short points[4][4];
            unsigned char ua[1] = { e->quad_uv[k][0] }, ub[1] = { e->quad_uv[k][2] }, va[1] = { e->quad_uv[k][1] }, vb[1] = { e->quad_uv[k][3] };
            for (int j = 0; j < 4; j++) {
                vs_gte_result r = vs_gte_run(VS_GTE_RTPS, view, e->world[k * 4 + j], 0);
                sxy[j] = r.sxy, otz[j] = r.otz;
                points[j][0] = e->world[k * 4 + j][0], points[j][1] = e->world[k * 4 + j][1], points[j][2] = e->world[k * 4 + j][2], points[j][3] = 0;
            }
            row_rgb[0] = row_rgb[1] = e->quad_rgb[k][0] | e->quad_rgb[k][1] << 8 | e->quad_rgb[k][2] << 16;
            pc_patch p = { 2, 2, 2, sxy, otz, 0, 0, 1, row_rgb, ua, ub, va, vb, e->tpage, e->clut, 0, 0, near_clip, &points[0][0], view, e, e->flat, &e->quad_uv[k] };
            pc_prim_patch(&p, ot, &packet);
        }
    }
    return packet;
}
