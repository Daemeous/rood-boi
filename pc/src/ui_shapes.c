/* Drawings of flat shapes that turn, zoom or pan between game frames, as records (ui_damage.h pc_ui_shapes: T2 native presenters).
 *
 * The classic Map's rooms (MENU5 4D8.c _renderRoom) and the field's minimap (game/battle/pc/draw_area_map.zig) are the game's projections of
 * the area's rooms: gouraud faces, lines, the markers' tiles and icons. The game draws them once a game frame, from that frame's camera. Here
 * the untextured items of one such drawing become a record: each item a shape with its corners and colours as drawn, and, when the frame
 * before drew the same shape, its corners and colours then. The present pass draws every image's shapes between the two (gpu_hw.c
 * draw_shapes), so each game frame's own image is the game's picture:
 * - a corner the game projected from a room vertex (pc_ui_shapes_refs: the Map's rooms and markers) is projected again at each image from the
 *   camera between the two frames' (pc_ui_shapes_camera: the game's yaw, pitch, distance, offset and lens), so the rooms turn, zoom and pan as
 *   the game's camera does, exactly at any display rate;
 * - the others (the minimap's) move on the line between the two frames' corners.
 * The textured items (the markers' icons) stay the game's drawing: the record leaves them to the walk.
 *
 * A shape is the same shape a frame later by its key: the group it was drawn in (pc_ui_shapes_group: the game's draw names each room's faces
 * and lines and each of its markers) and its place in the group. A frame that jumped (a snap to another room, the scale, a slide in, a
 * camera cut: the caller's `jumped`), a frame that is not the next, or a shape the frame before did not draw has nothing in between: the
 * shape is drawn where this frame has it, unless the drawing enters (the caller's `enter`: the minimap's first step sliding in, where the frame
 * before drew none): then every shape comes from `enter` pixels to the right of where this frame has it, the place the step before would put
 * it (outside the drawing's clip, so it enters through its edge). */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "draw_items.h"
#include "hud/ui_damage.h"
#include "hud/hud.h"

int pc_frame_ui_add_shapes(const pc_ui_shapes* record, const pc_ui_shape* shapes, const int* items, int count, int first, int end);

/* The groups of the drawings made this game frame: from item `item` on, the items are group `key`'s. */
enum { GROUPS = 4096 };
static struct {
    int item, key;
} groups[GROUPS];
static int group_count;
static unsigned group_serial;
static int pending_clip[4];

static void groups_frame(void)
{
    const unsigned serial = pc_frame_serial();
    if (serial != group_serial)
        group_serial = serial, group_count = 0;
}

void pc_ui_shapes_group(int key)
{
    groups_frame();
    if (group_count < GROUPS)
        groups[group_count].item = pc_frame_count(), groups[group_count++].key = key;
}

/* The room vertices the corners of the item just drawn were projected from (MENU5 _renderRoom): `vertices` the room's (the game's SVECTORs, 4
 * shorts each), a .. d the corners' indexes (-1: none). Kept by item for this drawing (pc_ui_shapes_camera starts one). */
enum { REFS = PC_FRAME_ITEMS };
static const short* ref_vertices[REFS];
static short ref_index[REFS][4];
static unsigned ref_drawing[REFS], drawing;
void pc_ui_shapes_refs(const void* vertices, int a, int b, int c, int d)
{
    const int item = pc_frame_count() - 1;
    if (item < 0 || item >= REFS)
        return;
    ref_vertices[item] = vertices, ref_drawing[item] = drawing;
    ref_index[item][0] = (short)a, ref_index[item][1] = (short)b, ref_index[item][2] = (short)c, ref_index[item][3] = (short)d;
}

/* The camera the drawing that follows projects from (MENU5 _renderRooms): consumed by the next publish. */
static pc_ui_shape_camera pending_camera;
static int camera_pending;
void pc_ui_shapes_camera(int yaw, int pitch, int distance, int ofx, int ofy, int h)
{
    pending_camera = (pc_ui_shape_camera) { yaw, pitch, distance, ofx, ofy, h };
    if (!camera_pending)
        ++drawing; /* (a drawing's refs: those made since) */
    camera_pending = 1;
}

void pc_ui_shapes_clip(int x, int y, int w, int h)
{
    pending_clip[0] = x, pending_clip[1] = y, pending_clip[2] = w, pending_clip[3] = h;
}

/* The shapes a site drew the game frame before, by key (sorted), for the next frame's in-between. */
enum { SITES = 2 };
typedef struct {
    unsigned key;
    int at;
} keyed;
static struct {
    int site;
    unsigned serial;
    int count, has_camera;
    pc_ui_shape_camera camera;
    keyed keys[PC_UI_SHAPES_MAX];
    pc_ui_shape shape[PC_UI_SHAPES_MAX];
} kept[SITES];

static int compare_keyed(const void* a, const void* b)
{
    const keyed *x = a, *y = b;
    return x->key != y->key ? (x->key > y->key) - (x->key < y->key) : x->at - y->at;
}

static const pc_ui_shape* kept_shape(int slot, unsigned key)
{
    int lo = 0, hi = kept[slot].count;
    while (lo < hi) {
        const int mid = lo + (hi - lo) / 2;
        if (kept[slot].keys[mid].key < key)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < kept[slot].count && kept[slot].keys[lo].key == key ? &kept[slot].shape[kept[slot].keys[lo].at] : NULL;
}

static void colour(unsigned char out[3], const unsigned char in[3])
{
    out[0] = in[0], out[1] = in[1], out[2] = in[2];
}

/* An item as a shape: 1; 0: a textured item, left to the game's drawing; -1: an item this presenter cannot draw (the drawing stays the game's). */
static int item_shape(const pc_item* it, unsigned mode, pc_ui_shape* s)
{
    if (it->kind == PC_ITEM_SPRITE || (it->kind == PC_ITEM_POLY && (it->flags & PC_ITEM_TEXTURED)))
        return 0;
    if (it->has_sub || (it->flags & (PC_ITEM_WIRE | PC_ITEM_FADE | PC_ITEM_OPACITY)))
        return -1;
    memset(s, 0, sizeof *s);
    s->semi = (it->flags & PC_ITEM_SEMI) != 0;
    s->blend = (unsigned char)(((it->mode == PC_ITEM_INHERIT ? mode : it->mode) >> 5) & 3); /* (the walk's own when it is drawn: draw_items.c) */
    switch (it->kind) {
    case PC_ITEM_TILE:
        s->kind = PC_UI_SHAPE_TILE;
        s->x[0] = it->x[0], s->y[0] = it->y[0], s->x[1] = it->w, s->y[1] = it->h;
        colour(s->rgb[0], it->rgb[0]);
        return 1;
    case PC_ITEM_POLY: {
        if (it->verts != 3 && it->verts != 4)
            return -1;
        const int shaded = (it->flags & PC_ITEM_SHADED) != 0, n = it->verts;
        s->kind = n == 3 ? PC_UI_SHAPE_TRIANGLE : PC_UI_SHAPE_QUAD;
        for (int k = 0; k < 4; ++k) {
            const int c = k < n ? k : n - 1; /* (a triangle's last corner twice) */
            s->x[k] = it->x[c], s->y[k] = it->y[c];
            colour(s->rgb[k], it->rgb[shaded ? c : 0]);
        }
        return 1;
    }
    case PC_ITEM_LINE:
        s->kind = PC_UI_SHAPE_LINE;
        s->x[0] = it->x[0], s->y[0] = it->y[0], s->x[1] = it->x[1], s->y[1] = it->y[1];
        colour(s->rgb[0], it->rgb[0]);
        colour(s->rgb[1], it->rgb[(it->flags & PC_ITEM_SHADED) ? 1 : 0]);
        return 1;
    default:
        return -1;
    }
}

/* The room vertices the item's corners were projected from, into the shape (`projected`: how many corners have one; a triangle's last twice). */
static void shape_world(const pc_item* it, int item, pc_ui_shape* s)
{
    if (item < 0 || item >= REFS || ref_drawing[item] != drawing || !ref_vertices[item])
        return;
    const int corners = s->kind == PC_UI_SHAPE_TILE ? 1 : s->kind == PC_UI_SHAPE_LINE ? 2 : 4;
    for (int k = 0; k < corners; ++k) {
        const int c = s->kind == PC_UI_SHAPE_TRIANGLE && k == 3 ? 2 : k, at = ref_index[item][c];
        if (at < 0)
            return;
        memcpy(s->world[k], ref_vertices[item] + at * 4, sizeof s->world[k]);
    }
    s->projected = (unsigned char)corners;
    (void)it;
}

/* Whether every corner of the shape is a point the GTE projected to this frame (boot_runtime.c narrowed_2d, the game's own 2D's test: the
 * Map's rooms): the projection narrowed it already, so it is drawn where it lies (PC_UI_SHAPE_AS_DRAWN), not compressed again. A line's
 * ends within a pixel. */
extern int pc_gte_projected(int, int) __attribute__((weak));
extern int pc_view_n(void) __attribute__((weak));
static int projected(const pc_ui_shape* s)
{
    if (!pc_gte_projected || !pc_view_n || !pc_view_n() || s->kind == PC_UI_SHAPE_TILE)
        return 0;
    const int corners = s->kind == PC_UI_SHAPE_LINE ? 2 : s->kind == PC_UI_SHAPE_TRIANGLE ? 3 : 4;
    for (int k = 0; k < corners; ++k) {
        int found = pc_gte_projected(s->x[k], s->y[k]);
        for (int n = 0; corners == 2 && !found && n < 9; ++n)
            found = n != 4 && pc_gte_projected(s->x[k] + n % 3 - 1, s->y[k] + n / 3 - 1);
        if (!found)
            return 0;
    }
    return 1;
}

/* The corners a shape has (a tile's are its place and size, which move by its place). */
static int shape_points(const pc_ui_shape* s)
{
    return s->kind == PC_UI_SHAPE_TILE ? 1 : s->kind == PC_UI_SHAPE_LINE ? 2 : 4;
}

/* Publish the drawing items first .. end made at `site` as a record of shapes; `place` is how its 2D is placed (0: as drawn; else
 * hud.h PC_HUD_ANCHOR_* + 1), `jumped` that the frame before is no frame to move from, `near` how far (screen pixels; -1: any) a corner
 * moves for the shape to move between the two (the look's: hud.h pc_hud_shape_limits), `enter` (pixels, 0 none) how far right of its place
 * each shape comes from when the frame before drew nothing at this site. 0: the items stay the game's drawing. */
int pc_ui_shapes_publish(int site, int first, int end, int place, int jumped, int near_px, int enter)
{
    static pc_ui_shape shapes[PC_UI_SHAPES_MAX];
    static int items[PC_UI_SHAPES_MAX];
    static keyed keys[PC_UI_SHAPES_MAX];
    int clip[4];
    memcpy(clip, pending_clip, sizeof clip);
    memset(pending_clip, 0, sizeof pending_clip);
    groups_frame();
    int slot = -1;
    for (int k = 0; k < SITES && slot < 0; ++k)
        if (kept[k].site == site)
            slot = k;
    for (int k = 0; k < SITES && slot < 0; ++k)
        if (!kept[k].site)
            slot = k, kept[k].site = site;
    if (slot < 0 || first >= end)
        return 0;
    const unsigned serial = pc_frame_serial();
    const int follows = !jumped && kept[slot].serial && kept[slot].serial + 1 == serial;
    const int enters = enter && !(kept[slot].serial && kept[slot].serial + 1 == serial);
    int count = 0, group = -1;
    unsigned mode = 0;
    for (int i = first; i < end; ++i) {
        const pc_item* it = pc_frame_item(i);
        if (!it || it->kind == PC_ITEM_NONE)
            continue;
        if (it->kind == PC_ITEM_MODE_SET) {
            mode = it->mode;
            continue;
        }
        const int taken = count < PC_UI_SHAPES_MAX ? item_shape(it, mode, &shapes[count]) : -1;
        if (taken < 0)
            return 0;
        if (it->mode != PC_ITEM_INHERIT)
            mode = it->mode;
        if (it->flags & PC_ITEM_AFTER)
            mode = it->after;
        if (!taken)
            continue;
        while (group + 1 < group_count && groups[group + 1].item <= i)
            ++group;
        const int from = group >= 0 && groups[group].item >= first ? groups[group].item : first;
        const unsigned ordinal = (unsigned)(i - from) & 0xfff;
        keys[count].key = (group >= 0 && groups[group].item >= first ? (unsigned)groups[group].key + 1 : 0) << 12 | ordinal;
        keys[count].at = count;
        pc_ui_shape* s = &shapes[count];
        if (camera_pending)
            shape_world(it, i, s);
        s->place = (unsigned char)(!place && projected(s) ? PC_UI_SHAPE_AS_DRAWN : place); /* (held to an edge: the edge's, as pc_hw_set_attr) */
        const pc_ui_shape* was = follows ? kept_shape(slot, keys[count].key) : NULL;
        if (was && was->kind == s->kind) {
            int near = 1;
            for (int k = 0; k < shape_points(s) && near; ++k)
                near = near_px < 0 || (abs(was->x[k] - s->x[k]) <= near_px && abs(was->y[k] - s->y[k]) <= near_px);
            if (near && s->kind == PC_UI_SHAPE_TILE)
                near = was->x[1] == s->x[1] && was->y[1] == s->y[1];
            if (near) {
                s->moved = 1;
                memcpy(s->bx, was->x, sizeof s->bx), memcpy(s->by, was->y, sizeof s->by), memcpy(s->brgb, was->rgb, sizeof s->brgb);
            }
        } else if (enters) {
            s->moved = 1;
            memcpy(s->bx, s->x, sizeof s->bx), memcpy(s->by, s->y, sizeof s->by), memcpy(s->brgb, s->rgb, sizeof s->brgb);
            for (int k = 0; k < shape_points(s); ++k)
                s->bx[k] = (short)(s->bx[k] + enter);
        }
        items[count++] = i;
    }
    /* (kept for the next frame, keyed) */
    qsort(keys, (size_t)count, sizeof *keys, compare_keyed);
    memcpy(kept[slot].keys, keys, (size_t)count * sizeof *keys);
    memcpy(kept[slot].shape, shapes, (size_t)count * sizeof *shapes);
    kept[slot].count = count, kept[slot].serial = serial;
    /* (the cameras it was projected from: the frame before's when it follows) */
    pc_ui_shapes record = { .site = site, .clip = { clip[0], clip[1], clip[2], clip[3] } };
    if (camera_pending) {
        record.camera[1] = pending_camera;
        record.camera[0] = follows && kept[slot].has_camera ? kept[slot].camera : pending_camera;
        record.cameras = follows && kept[slot].has_camera ? 2 : 1;
    }
    kept[slot].has_camera = camera_pending, kept[slot].camera = pending_camera;
    camera_pending = 0;
    return count && pc_frame_ui_add_shapes(&record, shapes, items, count, first, end);
}
