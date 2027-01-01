/* The images' key cells (the actors' twins, S3, and the rooms' pages, A7; pc/docs/plans/2026-12-29-actors-by-image-handle.md "S3 as built"): the per-texel keys the draw shaders
 * read (emissive.h: the emissive slot, its amount and glow colour, the nine material planes, the studio's tint) for an image by its own
 * coordinates, not by its place in the 1024 x 512 space. image_cells.h has the layout and the rules; this file is the CPU's half, and
 * emissive.glsl plane_cell the shaders'. */
#include "image_cells.h"
#include "emissive.h"
#include "vk_hooks.h"
#include "room_polygon.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* An image id's place, as its draws name it (the page word, the image's first texel and size in the page's texels): its cells' rectangle in
 * the planes (x in cells, 4 a halfword; y in rows). */
typedef struct {
    int known;           /* its place was seen (pc_image_cells_draw) */
    unsigned page;       /* the page word (0xffff: no place, an unplaced image: none of its planes has an area until S6) */
    int place[4];        /* u, v, w, h in the page's texels */
    int x, y, w, h;      /* its cells in the planes (PC_EMISSIVE_MAP_W wide; x wraps) */
    unsigned seen;       /* the sync it was last drawn before */
} image_place;
_Static_assert(ROOM_IMAGE_FIRST + ROOM_IMAGES - 1 == PC_IMAGE_CELL_IDS, "the rooms' ids end the table");
static image_place places[PC_IMAGE_CELL_IDS];
/* By id - 1 and plane: the area + 1 (0 none, PC_IMAGE_CELL_SPACE: the card refused the memory, the plane read from the space). */
static uint16_t table[PC_IMAGE_CELL_PLANES][PC_IMAGE_CELL_IDS];
static uint8_t area_used[PC_IMAGE_CELL_AREAS];
/* The image's CPU copy (PC_IMAGE_CELL_W wide, `rows` rows) and the rows to upload. */
static uint8_t* cells;
static int rows, upload0 = 1 << 30, upload1;
static unsigned syncs = 1;
static unsigned long long copies, bytes, refused, areas_peak;

int pc_image_cells_plane_row(int plane)
{
    return plane == 0 ? 0 : plane == 1 ? PC_EMISSIVE_AMOUNT_ROW : plane < 5 ? PC_EMISSIVE_COLOR_ROW + (plane - 2) * 512
        : plane < 14 ? PC_MATERIAL_ROW + (plane - 5) * 512 : PC_TINT_ROW + (plane - 14) * 512;
}
unsigned pc_image_cells_none(int plane) { return plane == 5 ? 255u : 0u; } /* (roughness: 255 with no material) */
static void area_origin(int area, int* x, int* y)
{
    *x = area % PC_IMAGE_CELL_AREAS_ACROSS * PC_IMAGE_CELL_AREA_W;
    *y = PC_IMAGE_CELL_TABLE_H + area / PC_IMAGE_CELL_AREAS_ACROSS * PC_IMAGE_CELL_AREA_H;
}
static void touched(int row0, int row1)
{
    upload0 = row0 < upload0 ? row0 : upload0, upload1 = row1 > upload1 ? row1 : upload1;
}
/* Room for area `area` in the CPU copy (grown by doubling, as the GPU image is): 0 when it cannot be had. */
static int room_for(int area)
{
    int x, y;
    area_origin(area, &x, &y);
    int need = y + PC_IMAGE_CELL_AREA_H;
    if (need <= rows)
        return 1;
    int grown = rows ? rows : PC_IMAGE_CELL_TABLE_H + PC_IMAGE_CELL_AREA_H;
    while (grown < need)
        grown = grown * 2 - PC_IMAGE_CELL_TABLE_H; /* (twice the bands) */
    if (grown > PC_IMAGE_CELL_MAX_H)
        grown = PC_IMAGE_CELL_MAX_H;
    static int refuse = -1; /* (a test's: ROOD_TEST_IMAGE_CELLS_REFUSE=1, as if the card had no memory for any area: image_cells_smoke) */
    if (refuse < 0) {
        const char* e = getenv("ROOD_TEST_IMAGE_CELLS_REFUSE");
        refuse = e && *e == '1';
    }
    if (refuse || need > grown || !pc_vk_hw_image_cells_room(grown))
        return 0;
    uint8_t* more = realloc(cells, (size_t)grown * PC_IMAGE_CELL_W);
    if (!more)
        return 0;
    memset(more + (size_t)rows * PC_IMAGE_CELL_W, 0, (size_t)(grown - rows) * PC_IMAGE_CELL_W);
    if (!rows) /* (the table as it stands: entries set while there was no image, the card's refusals) */
        for (int plane = 0; plane < PC_IMAGE_CELL_PLANES; plane++)
            for (int id = 0; id < PC_IMAGE_CELL_IDS; id++) {
                more[(size_t)plane * PC_IMAGE_CELL_W + (size_t)id] = (uint8_t)table[plane][id];
                more[(size_t)(PC_IMAGE_CELL_PLANES + plane) * PC_IMAGE_CELL_W + (size_t)id] = (uint8_t)(table[plane][id] >> 8);
            }
    cells = more, rows = grown;
    touched(0, rows); /* (a new GPU image: all of it, the table too) */
    return 1;
}
static void set_table(int plane, int id, int value)
{
    if (table[plane][id - 1] == value)
        return;
    table[plane][id - 1] = (uint16_t)value;
    if (cells) { /* (none yet: the shaders read every plane from the space, image_cells.h) */
        cells[(size_t)plane * PC_IMAGE_CELL_W + (size_t)(id - 1)] = (uint8_t)value;
        cells[(size_t)(PC_IMAGE_CELL_PLANES + plane) * PC_IMAGE_CELL_W + (size_t)(id - 1)] = (uint8_t)(value >> 8);
        touched(plane, plane + 1), touched(PC_IMAGE_CELL_PLANES + plane, PC_IMAGE_CELL_PLANES + plane + 1);
    }
}
static void release(int plane, int id)
{
    int a = table[plane][id - 1];
    if (a >= 1 && a <= PC_IMAGE_CELL_AREAS)
        area_used[a - 1] = 0;
    set_table(plane, id, 0);
}
/* The plane's rows as the CPU holds them (emissive.h), `row` of its 512. */
static const uint8_t* plane_row(const pc_image_cells_planes* p, int plane, int row)
{
    const uint8_t* base = plane < 5 ? p->map + (size_t)pc_image_cells_plane_row(plane) * PC_EMISSIVE_MAP_W
        : plane < 14 ? p->material + (size_t)(plane - 5) * 512 * PC_EMISSIVE_MAP_W : p->tint + (size_t)(plane - 14) * 512 * PC_EMISSIVE_MAP_W;
    return base + (size_t)row * PC_EMISSIVE_MAP_W;
}
static int plane_there(const pc_image_cells_planes* p, int plane)
{
    return plane < 2 ? p->map != NULL : plane < 5 ? p->map != NULL && p->colours : plane < 14 ? p->material != NULL : p->tint != NULL;
}
/* Whether rows [r0, r1) of the image's rectangle in `plane` hold a key (a cell other than the plane's none). */
static int keyed(const pc_image_cells_planes* p, int plane, const image_place* at, int r0, int r1)
{
    uint8_t none = (uint8_t)pc_image_cells_none(plane);
    for (int r = r0; r < r1; r++) {
        const uint8_t* row = plane_row(p, plane, at->y + r);
        for (int c = 0; c < at->w; c++)
            if (row[(at->x + c) & (PC_EMISSIVE_MAP_W - 1)] != none)
                return 1;
    }
    return 0;
}
/* Rows [r0, r1) of the image's rectangle in `plane` copied into its area where they differ (counted); how many differed. */
static int copy_rows(const pc_image_cells_planes* p, int plane, const image_place* at, int area, int r0, int r1)
{
    int ax, ay, changed = 0;
    area_origin(area, &ax, &ay);
    for (int r = r0; r < r1; r++) {
        const uint8_t* row = plane_row(p, plane, at->y + r);
        uint8_t* to = cells + (size_t)(ay + r) * PC_IMAGE_CELL_W + ax;
        uint8_t line[PC_IMAGE_CELL_AREA_W];
        int first = at->x & (PC_EMISSIVE_MAP_W - 1), run = at->w < PC_EMISSIVE_MAP_W - first ? at->w : PC_EMISSIVE_MAP_W - first;
        memcpy(line, row + first, (size_t)run);
        memcpy(line + run, row, (size_t)(at->w - run)); /* (the cells wrap at the space's right edge, as the shaders' & 4095) */
        if (!memcmp(to, line, (size_t)at->w))
            continue;
        memcpy(to, line, (size_t)at->w);
        touched(ay + r, ay + r + 1);
        ++copies, bytes += (unsigned long long)at->w, ++changed;
    }
    return changed;
}
/* Plane `plane` of image `id` brought up to date over rows [r0, r1) of its rectangle: an area made when it gains a key (all its rows
 * copied), let go when it has none left. */
static void refresh(const pc_image_cells_planes* p, int id, int plane, int r0, int r1)
{
    image_place* at = &places[id - 1];
    int a = table[plane][id - 1];
    if (at->page == 0xffffu || !plane_there(p, plane)) {
        release(plane, id); /* (an unplaced image: empty cells until S6) */
        return;
    }
    if (a == PC_IMAGE_CELL_SPACE) /* (refused before: tried again, whole) */
        set_table(plane, id, 0), a = 0, r0 = 0, r1 = at->h;
    if (r1 <= r0)
        return;
    if (a) {
        if (copy_rows(p, plane, at, a - 1, r0, r1) && !keyed(p, plane, at, 0, at->h)) /* (rows the same: nothing to look at) */
            release(plane, id);
        return;
    }
    if (!keyed(p, plane, at, r0, r1))
        return;
    int free = -1;
    for (int k = 0; k < PC_IMAGE_CELL_AREAS && free < 0; k++)
        if (!area_used[k])
            free = k;
    if (free < 0 || !room_for(free)) {
        /* (the card, or the table, has no room: this plane of this image is read from the space, where its keys are until S6; counted and
         * said once, never dropped) */
        if (!refused++)
            fprintf(stderr, "[image_cells] no room for image %d's plane %d: read from the space (render_stats image_cells_refused)\n", id, plane);
        set_table(plane, id, PC_IMAGE_CELL_SPACE);
        return;
    }
    area_used[free] = 1;
    int ax, ay, used = 0;
    area_origin(free, &ax, &ay);
    for (int r = 0; r < PC_IMAGE_CELL_AREA_H; r++)
        memset(cells + (size_t)(ay + r) * PC_IMAGE_CELL_W + ax, (int)pc_image_cells_none(plane), PC_IMAGE_CELL_AREA_W);
    touched(ay, ay + PC_IMAGE_CELL_AREA_H);
    (void)copy_rows(p, plane, at, free, 0, at->h);
    set_table(plane, id, free + 1);
    for (int k = 0; k < PC_IMAGE_CELL_AREAS; k++)
        used += area_used[k];
    if ((unsigned long long)used > areas_peak)
        areas_peak = (unsigned long long)used;
}
static pc_image_cells_planes last_planes;
void pc_image_cells_draw(unsigned id, unsigned page, const int16_t place[4])
{
    if (id < 1 || id > PC_IMAGE_CELL_IDS)
        return;
    image_place* at = &places[id - 1];
    at->seen = syncs;
    unsigned depth = (page >> 7 & 3u) > 2 ? 2 : (page >> 7 & 3u);
    image_place now = { 1, page, { place[0], place[1], place[2], place[3] }, 0, 0, 0, 0, syncs };
    if (page != 0xffffu) {
        now.x = (int)(page & 15u) * 256 + (place[0] << depth), now.y = (int)(page >> 4 & 1u) * 256 + place[1];
        now.w = place[2] << depth, now.h = place[3];
        if (now.w <= 0 || now.h <= 0 || now.w > PC_IMAGE_CELL_AREA_W || now.h > PC_IMAGE_CELL_AREA_H || now.y + now.h > 512)
            now.page = 0xffffu; /* (larger than an area, which no twin is: images.h PC_IMAGE_HOST_W; none) */
    }
    if (at->known && at->page == now.page && at->x == now.x && at->y == now.y && at->w == now.w && at->h == now.h)
        return;
    *at = now;
    if (!last_planes.map)
        return; /* (no planes yet: the first sync reads every image) */
    for (int plane = 0; plane < PC_IMAGE_CELL_PLANES; plane++)
        refresh(&last_planes, (int)id, plane, 0, at->h);
    pc_image_cells_upload();
}
void pc_image_cells_sync(const pc_image_cells_planes* p)
{
    int first = !last_planes.map;
    last_planes = *p;
    ++syncs;
    for (int id = 1; id <= PC_IMAGE_CELL_IDS; id++) {
        image_place* at = &places[id - 1];
        if (!at->known)
            continue;
        if (syncs - at->seen > 600) { /* (not drawn for 600 game frames: its areas let go, made again at its next draw) */
            for (int plane = 0; plane < PC_IMAGE_CELL_PLANES; plane++)
                release(plane, id);
            at->known = 0;
            continue;
        }
        /* The rows of its rectangle each plane changed in: the map's rows (planes 0-4), the material and tint planes' own. */
        for (int plane = 0; plane < PC_IMAGE_CELL_PLANES; plane++) {
            int c0, c1;
            if (plane < 5) {
                int base = pc_image_cells_plane_row(plane);
                c0 = p->map_row0 - base, c1 = p->map_row1 - base;
            } else if (plane < 14)
                c0 = p->material_row0, c1 = p->material_row1;
            else
                c0 = p->tint_row0, c1 = p->tint_row1;
            if (first)
                c0 = 0, c1 = 512;
            c0 = (c0 > at->y ? c0 : at->y) - at->y, c1 = (c1 < at->y + at->h ? c1 : at->y + at->h) - at->y;
            if (c1 > c0 || table[plane][id - 1] == PC_IMAGE_CELL_SPACE)
                refresh(p, id, plane, c0, c1);
        }
    }
    pc_image_cells_upload();
}
void pc_image_cells_upload(void)
{
    if (upload1 > upload0 && cells)
        pc_vk_hw_upload_image_cells(cells, rows, upload0, upload1 < rows ? upload1 : rows);
    upload0 = 1 << 30, upload1 = 0;
}
int pc_image_cells_area(unsigned id, int plane, int* x, int* y)
{
    if (id < 1 || id > PC_IMAGE_CELL_IDS || plane < 0 || plane >= PC_IMAGE_CELL_PLANES)
        return PC_IMAGE_CELL_NONE;
    int a = table[plane][id - 1];
    if (a == PC_IMAGE_CELL_SPACE)
        return PC_IMAGE_CELL_FROM_SPACE;
    if (!a)
        return PC_IMAGE_CELL_NONE;
    area_origin(a - 1, x, y);
    return PC_IMAGE_CELL_AREA;
}
/* The cell the shaders' rule (emissive.glsl plane_cell) reads for texel (u, v) of image `id`'s page, drawn at the place it was seen at: its
 * area's cell, the plane's none, or the space's cell (refused: at its cells' rectangle in the space). */
static unsigned rule_value(int id, int plane, unsigned u, unsigned v, unsigned depth, const uint8_t* space_plane)
{
    const image_place* at = &places[id - 1];
    int x, y, c = ((int)u - at->place[0]) << depth, r = (int)v - at->place[1];
    int how = pc_image_cells_area((unsigned)id, plane, &x, &y);
    if (how == PC_IMAGE_CELL_NONE)
        return pc_image_cells_none(plane);
    if (how == PC_IMAGE_CELL_AREA)
        return cells[(size_t)(y + r) * PC_IMAGE_CELL_W + (size_t)(x + c)];
    return space_plane[(size_t)(at->y + r) * PC_EMISSIVE_MAP_W + (size_t)((at->x + c) & (PC_EMISSIVE_MAP_W - 1))];
}
/* The two rules against each other (RPC render_stats image_cells, on the renderer's thread): for every cell of every image drawn, each plane,
 * the cell rule_value gives for it against the space's cell there (the bridge's promise: equal until S6), and the image the
 * shaders read (plane_cell: read back) against the CPU's copy, the table and every area in use. */
static void check(unsigned long long* differ, unsigned long long* gpu_differ)
{
    *differ = *gpu_differ = 0;
    for (int id = 1; id <= PC_IMAGE_CELL_IDS && last_planes.map; id++) {
        const image_place* at = &places[id - 1];
        if (!at->known || at->page == 0xffffu)
            continue;
        unsigned depth = (at->page >> 7 & 3u) > 2 ? 2 : (at->page >> 7 & 3u);
        for (int plane = 0; plane < PC_IMAGE_CELL_PLANES; plane++) {
            if (!plane_there(&last_planes, plane))
                continue;
            const uint8_t* space = plane_row(&last_planes, plane, 0);
            for (int v = 0; v < at->h; v++)
                for (int c = 0; c < at->w; c += 1 << depth) { /* (a texel's first cell: the one the shaders read) */
                    unsigned u = (unsigned)(at->place[0] + (c >> depth)), vv = (unsigned)(at->place[1] + v);
                    unsigned want = space[(size_t)(at->y + v) * PC_EMISSIVE_MAP_W + (size_t)((at->x + c) & (PC_EMISSIVE_MAP_W - 1))];
                    *differ += rule_value(id, plane, u, vv, depth, space) != want;
                }
        }
    }
    if (!cells || !rows)
        return;
    uint8_t* got = malloc((size_t)PC_IMAGE_CELL_AREA_H * PC_IMAGE_CELL_W);
    if (!got || !pc_vk_hw_read_image_cells(0, PC_IMAGE_CELL_TABLE_H, got)) {
        ++*gpu_differ;
        free(got);
        return;
    }
    for (size_t k = 0; k < (size_t)PC_IMAGE_CELL_TABLE_H * PC_IMAGE_CELL_W; k++)
        *gpu_differ += got[k] != cells[k];
    for (int a = 0; a < PC_IMAGE_CELL_AREAS; a++) {
        int x, y;
        area_origin(a, &x, &y);
        if (!area_used[a] || y + PC_IMAGE_CELL_AREA_H > rows)
            continue;
        if (!pc_vk_hw_read_image_cells(y, PC_IMAGE_CELL_AREA_H, got)) {
            ++*gpu_differ;
            continue;
        }
        for (int r = 0; r < PC_IMAGE_CELL_AREA_H; r++)
            for (int c = 0; c < PC_IMAGE_CELL_AREA_W; c++)
                *gpu_differ += got[(size_t)r * PC_IMAGE_CELL_W + x + c] != cells[(size_t)(y + r) * PC_IMAGE_CELL_W + x + c];
    }
    free(got);
}
void pc_image_cells_stats(int* areas, int* room_areas, int* areas_most, int* height, unsigned long long* copied, unsigned long long* copied_bytes,
    unsigned long long* refusals, unsigned long long* differ, unsigned long long* gpu_differ)
{
    check(differ, gpu_differ);
    int used = 0, rooms = 0;
    for (int k = 0; k < PC_IMAGE_CELL_AREAS; k++)
        used += area_used[k];
    for (int id = ROOM_IMAGE_FIRST; id < ROOM_IMAGE_FIRST + ROOM_IMAGES; id++)
        for (int plane = 0; plane < PC_IMAGE_CELL_PLANES; plane++)
            rooms += table[plane][id - 1] >= 1 && table[plane][id - 1] <= PC_IMAGE_CELL_AREAS;
    *areas = used, *room_areas = rooms, *areas_most = (int)areas_peak, *height = rows, *copied = copies, *copied_bytes = bytes, *refusals = refused;
}
