/* Native room geometry (phase 2): the room's groups as render.h meshes,
 * built once per room from the same packed data vs_render_drawRoomGeometry walks
 * (room_geometry.c; decoded as scene_capture.c does), and submitted each
 * frame as instances in one draw list linked into the ordering table where
 * the room's polygons would be. room_geometry.c keeps deciding which groups
 * are visible (hide flags, the alternate set, the cutaway facing masks) and
 * calls in here for each one. Opaque polygons draw with the list; each
 * semi-transparent polygon the game keeps (its back-face and ordering-table
 * tests) draws at a translucent marker linked right where its packet is
 * so it keeps its place among everything else in the ordering table. Only
 * the semi-transparent room packets are built; the hardware path skips those
 * the native draws cover.
 *
 * Other blocks (the floor trigger marker's quad, pc_room_native_marker) become layered lists: room rules, drawn
 * over the native surfaces so far instead of resetting depth. Their meshes are keyed by a hash of the whole block
 * and kept for a few frames. */
#define _POSIX_C_SOURCE 200809L
#include "view.h"
#include "psx_types.h"
#include "render.h"
#include "photo_actor_pose.h"
#include "photo_room.h"
#include "room_editor.h"
#include "room_effects.h"
#include "scene_capture.h"
#include "blend_style.h"
#include "gameplay_walls.h" /* pc_gameplay_walls_outside: a wall's dark outside */
#include "see_player.h" /* seeing Ashley through walls: the cut and its region list */
#include "room_flames.h" /* candle and torch flames drawn on their wicks */
#include <math.h>
#include "view_state.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gte_value_core.h" /* vs_gte_screen_current: the projection the game set */
extern float pc_gte_view_ofx(void);
extern int pc_hw_active;
extern const void* pc_scene_room_data(void) __attribute__((weak));
extern int pc_room_block_tinted(unsigned offset) __attribute__((weak)); /* dev_state.c: the moving platforms' frozen tint */
extern int pc_room_group_moves(unsigned index) __attribute__((weak)); /* dev_state.c: a group the room's data moves */
extern int pc_scene_group_motion(unsigned group, float rotation[3][3], float translation[3]) __attribute__((weak));
extern int pc_scene_serial(void) __attribute__((weak));

/* A moving group moves now: its record's place changed in the last game frames, or it stands away from where the scene
 * capture has it (scene_capture.c pc_scene_group_motion: the baked lighting and the room's other readers have it there). */
static int group_moving_now(const unsigned char* data, unsigned index)
{
    enum { GROUPS = 4096 };
    static struct {
        int place[6];
        uint8_t still;
    } seen[GROUPS];
    static int seen_for = -1; /* the scene capture (pc_scene_serial) it follows: a new room starts again */
    int serial = pc_scene_serial ? pc_scene_serial() : 0;
    if (seen_for != serial) {
        seen_for = serial;
        memset(seen, 0, sizeof seen);
        for (unsigned i = 0; i < GROUPS; i++)
            seen[i].still = 255;
    }
    if (index >= GROUPS)
        return 1;
    const unsigned char* group = data + 4 + index * 0x40;
    int place[6];
    memcpy(place, group + 4, sizeof place); /* position int[3], then the angles at 0x10 */
    if (memcmp(place, seen[index].place, sizeof place)) {
        memcpy(seen[index].place, place, sizeof place);
        seen[index].still = seen[index].still == 255 ? 2 : 0; /* (the first look: not a move) */
    } else if (seen[index].still < 2)
        ++seen[index].still;
    if (seen[index].still < 2)
        return 1;
    float rotation[3][3], translation[3];
    if (!pc_scene_group_motion || !pc_scene_group_motion(index, rotation, translation))
        return 0;
    float away = fabsf(translation[0]) + fabsf(translation[1]) + fabsf(translation[2]);
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            away += fabsf(rotation[r][c] - (float)(r == c)) * 1000.0f;
    return away > 0.5f;
}
/* scene_capture.c (scene_capture.h): the loaded room block, group geometry. */
extern const void* pc_scene_room_block(unsigned* length) __attribute__((weak));
extern const unsigned* pc_room_group_geometry(
    const void* data, unsigned length, unsigned index, unsigned* tris, unsigned* quads) __attribute__((weak));
extern void pc_room_render_rules(int* near_bucket, int* far_bucket, int* lod_bucket) __attribute__((weak));
extern int pc_room_texture_lod; /* render.c */
#include "hw_cmd.h" /* pc_hwc_emissive_room_mesh: a mesh of the current room's geometry block at byte `offset` of the room data (emissive scopes) */

typedef struct {
    short m[3][3];
    short pad;
    int t[3];
} gte_matrix; /* libgte MATRIX */

/* ---- meshes, per room data block ---- */

/* The save point's light left out of the room's vertex colours (pc_room_savelight): the floor polygons around it take the room's own floor
 * colour in place of the pool of light the data bakes into them; the mesh is written again under the new setting. */
static unsigned savelight_serial; /* 0: the colours as the data has them; else the setting in force (changes with each set) */
static void savelight_apply(const void* data, render_polygon* polygons, int count);
typedef struct {
    unsigned offset, shift;
    render_mesh mesh;
    int16_t* polygon; /* geometry polygon index -> mesh polygon (-1: none) */
    unsigned polygons;
    unsigned words; /* the geometry block's (counts and polygons) */
    unsigned* snapshot; /* its words when the mesh was written */
    uint32_t checked; /* frame serial of the last comparison (mesh_follow) */
    unsigned savelight; /* the save light setting (pc_room_savelight) the mesh was written under */
    int tinted; /* the moving platforms' frozen tint (pc_room_block_tinted) the mesh was written with */
    /* Animated materials (room_effects.c): the effects' generation the mesh was tagged with, and its polygons' effects (NULL: none). */
    unsigned generation;
    uint8_t* tags;
} group_mesh;
typedef struct {
    const void* data;
    unsigned signature;
    int room; /* the current room (else a layered block) */
    uint32_t used; /* frame serial */
    group_mesh* meshes;
    int count, capacity;
    int failed;
} room_block;
#define MAX_BLOCKS 32
static room_block blocks[MAX_BLOCKS];
static int block_count;

static unsigned hash_words(unsigned hash, const unsigned* words, unsigned count)
{
    for (unsigned i = 0; i < count; i++)
        hash = (hash ^ words[i]) * 16777619u;
    return hash;
}
/* The room's signature: group geometry offsets and the first words of each
 * geometry block (rooms are not rewritten while shown). A layered block's
 * covers all of its geometry. */
static unsigned signature(const unsigned char* data, int whole)
{
    unsigned count = *(const unsigned*)data, hash = count * 2654435761u;
    for (unsigned i = 0; i < count && i < 4096; ++i) {
        const unsigned char* group = data + 4 + i * 0x40;
        unsigned offset = *(const unsigned*)(group + 0x1c);
        const unsigned* geometry = (const unsigned*)(data + offset);
        hash = (hash ^ offset ^ (*(const unsigned*)group & 0x800)) * 16777619u;
        unsigned words = 4;
        if (whole && geometry[0] <= 256 && geometry[1] <= 256)
            words = 2 + geometry[0] * 8 + geometry[1] * 10;
        hash = hash_words(hash, geometry, words);
    }
    return hash;
}
static void forget_block(room_block* b)
{
    for (int i = 0; i < b->count; i++) {
        render_mesh_destroy(b->meshes[i].mesh);
        free(b->meshes[i].polygon);
        free(b->meshes[i].tags);
        free(b->meshes[i].snapshot);
    }
    free(b->meshes);
    memset(b, 0, sizeof *b);
}
/* A geometry block's words: the counts and every polygon (8 words per
 * triangle, 10 per quad); 0 when the counts are not a room block's. */
static unsigned geometry_words(const unsigned* geometry)
{
    unsigned tris = geometry[0], quads = geometry[1];
    if (tris > 65535 || quads > 65535 || !(tris + quads) || tris + quads > 32767)
        return 0;
    return 2 + tris * 8 + quads * 10;
}
/* The animated materials of the geometry block at byte `offset` of `data`
 * (room_effects.c): tags[i] the effect (1-based) moving polygon i's texture,
 * once that effect has stepped. Returns the tags (NULL: out of memory; the
 * caller frees them). */
static uint8_t* tag_mesh(const void* data, unsigned offset, const unsigned* geometry)
{
    unsigned tris = geometry[0], quads = geometry[1];
    uint8_t* tags = calloc(tris + quads, 1);
    if (!tags)
        return NULL;
    int count = 0;
    const pc_uv_effect* effects = pc_uv_effects(&count);
    for (int i = 0; i < count; i++) {
        int effect = pc_uv_effect_at(data, effects[i].polygon);
        if (!effect || effects[i].polygon < offset + 8)
            continue;
        unsigned at = effects[i].polygon - (offset + 8);
        if (at < tris * 32 && !(at % 32))
            tags[at / 32] = (uint8_t)effect;
        else if (at >= tris * 32 && at - tris * 32 < quads * 40 && !((at - tris * 32) % 40))
            tags[tris + (at - tris * 32) / 40] = (uint8_t)effect;
    }
    return tags;
}
/* All of a geometry block's polygons in group-local coordinates, decoded as
 * room_geometry.c does; `map` (geometry polygon index -> mesh polygon) may be
 * NULL; `tags` (may be NULL): each polygon's animated material, whose
 * polygons keep the effect's base UVs. Returns the polygon count (0: none or
 * out of memory). */
extern float pc_stage_crease; /* studio_stage.c */
static int decode_polygons(const unsigned* geometry, unsigned shift, render_polygon** out_polygons, int16_t* map,
    const uint8_t* tags, int tinted)
{
    unsigned tris = geometry[0], quads = geometry[1], total = tris + quads;
    render_polygon* polygons = calloc(total, sizeof *polygons);
    *out_polygons = polygons;
    if (!polygons)
        return 0;
    int count = 0, any_smooth = 0;
    const unsigned* poly = geometry + 2;
    for (unsigned i = 0; i < total; ++i) {
        int quad = i >= tris;
        unsigned code = poly[3] >> 24;
        if (map)
            map[i] = (int16_t)count;
        render_polygon* out = &polygons[count++];
        int x = (short)poly[0], y = (short)(poly[0] >> 16), z = (short)poly[1];
        const signed char* d = (const signed char*)poly + 6;
        const signed char* deltas[4] = { NULL, d, d + 3, (const signed char*)(poly + 8) };
        unsigned colors[4] = { poly[3], poly[4], poly[5], quad ? poly[9] : 0 };
        unsigned uv[4] = { poly[6], poly[7], (poly[4] >> 24) | ((poly[5] >> 24) << 8),
            quad ? (poly[8] >> 24) | ((poly[9] >> 24) << 8) : 0 };
        for (int k = 0; k < (quad ? 4 : 3); k++) {
            int vx = x, vy = y, vz = z;
            if (k) {
                vx += (int)((unsigned)(int)deltas[k][0] << shift);
                vy += (int)((unsigned)(int)deltas[k][1] << shift);
                vz += (int)((unsigned)(int)deltas[k][2] << shift);
            }
            /* the GTE takes 16-bit vertex components */
            out->position[k][0] = (float)(short)vx;
            out->position[k][1] = (float)(short)vy;
            out->position[k][2] = (float)(short)vz;
            out->rgb[k][tinted] = colors[k] & 0xff; /* (the frozen tint: red and green swapped) */
            out->rgb[k][!tinted] = (colors[k] >> 8) & 0xff;
            out->rgb[k][2] = (colors[k] >> 16) & 0xff;
            out->uv[k][0] = uv[k] & 0xff;
            out->uv[k][1] = (uv[k] >> 8) & 0xff;
        }
        if (tags && tags[i]) {
            int effects = 0;
            const pc_uv_effect* e = &pc_uv_effects(&effects)[tags[i] - 1];
            for (int k = 0; k < (quad ? 4 : 3); k++)
                out->uv[k][0] = e->u[k], out->uv[k][1] = e->v[k];
            out->uv_effect = tags[i];
        }
        out->tpage = (uint16_t)(poly[7] >> 16);
        out->clut = (uint16_t)(poly[6] >> 16);
        /* Bit 0 of the data's code byte is the double-sided flag; the
         * packet clears it (textures are always modulated). Bit 1:
         * semi-transparent (drawn at translucent markers). */
        out->code = (uint8_t)(code & 0xfe);
        out->flags = (uint8_t)((quad ? RENDER_POLY_QUAD : 0) | (code & 1 ? RENDER_POLY_DOUBLE_SIDED : 0));
        /* The studio's stage (untextured: no page, palette or texel coordinates) is smooth: its vertices share the normal of the surface the polygons approximate. */
        if (pc_stage_crease > 0 && !(code & 4) && !poly[6] && !poly[7])
            out->flags |= RENDER_POLY_SMOOTH, any_smooth = 1;
        poly += quad ? 10 : 8;
    }
    if (any_smooth)
        render_polygons_smooth(polygons, count, pc_stage_crease);
    return count;
}
/* One mesh per distinct geometry block (groups may share one): all of its
 * polygons in group-local coordinates, decoded as room_geometry.c does. */
static group_mesh* mesh_for(room_block* b, unsigned offset, unsigned shift)
{
    for (int i = 0; i < b->count; i++)
        if (b->meshes[i].offset == offset && b->meshes[i].shift == shift)
            return &b->meshes[i];
    const unsigned* geometry = (const unsigned*)((const unsigned char*)b->data + offset);
    unsigned words = geometry_words(geometry);
    render_mesh mesh = 0;
    int16_t* map = NULL;
    uint8_t* tags = NULL;
    unsigned total = 0;
    int tinted = 0;
    if (words) {
        total = geometry[0] + geometry[1];
        render_polygon* polygons = NULL;
        map = malloc(total * sizeof *map);
        tags = b->room ? tag_mesh(b->data, offset, geometry) : NULL;
        tinted = b->room && pc_room_block_tinted && pc_room_block_tinted(offset);
        int count = map ? decode_polygons(geometry, shift, &polygons, map, tags, tinted) : 0;
        if (count && b->room && savelight_serial)
            savelight_apply(b->data, polygons, count);
        if (count)
            mesh = render_mesh_create(polygons, count);
        if (mesh && b->room)
            pc_hwc_emissive_room_mesh(mesh, offset, geometry[0], geometry[1]);
        free(polygons);
    }
    if (!mesh) {
        free(map);
        free(tags);
        map = NULL;
        tags = NULL;
        total = 0;
    }
    if (b->count == b->capacity) {
        int capacity = b->capacity ? b->capacity * 2 : 64;
        group_mesh* grown = realloc(b->meshes, (size_t)capacity * sizeof *grown);
        if (!grown) {
            render_mesh_destroy(mesh);
            free(map);
            free(tags);
            return NULL;
        }
        b->meshes = grown;
        b->capacity = capacity;
    }
    group_mesh* g = &b->meshes[b->count++];
    g->offset = offset;
    g->shift = shift;
    g->mesh = mesh;
    g->polygon = map;
    g->polygons = total;
    g->snapshot = mesh ? malloc((size_t)words * sizeof *g->snapshot) : NULL;
    if (g->snapshot)
        memcpy(g->snapshot, geometry, (size_t)words * sizeof *g->snapshot);
    g->words = g->snapshot ? words : 0; /* (without a snapshot: not followed) */
    g->tags = tags;
    g->generation = pc_uv_effects_generation();
    g->checked = render_frame_serial();
    g->savelight = b->room ? savelight_serial : 0;
    g->tinted = tinted;
    return g;
}
/* Room texture animations move polygons' textures with no write to the
 * room data (room_effects.c: the effect's record holds the offset, the mesh
 * keeps base UVs and the draw list carries the offsets); a mesh is tagged
 * again when an effect first steps. Anything else rewriting the block (other
 * game code) is followed: a mesh compares its geometry block with a copy
 * once per frame and re-decodes it when the words changed
 * (render_mesh_update; render_stats mesh_updates). */
static void mesh_follow(room_block* b, group_mesh* g)
{
    uint32_t serial = render_frame_serial();
    if (!g->mesh || !g->words || g->checked == serial)
        return;
    g->checked = serial;
    const unsigned* geometry = (const unsigned*)((const unsigned char*)b->data + g->offset);
    if (geometry_words(geometry) != g->words)
        return; /* counts rewritten: not a room block any more */
    unsigned generation = b->room ? pc_uv_effects_generation() : g->generation;
    int retag = 0;
    if (generation != g->generation) {
        /* The stepped effects changed: the mesh is decoded again only when its own polygons' tags did. */
        g->generation = generation;
        uint8_t* tags = tag_mesh(b->data, g->offset, geometry);
        retag = !tags || !g->tags || memcmp(tags, g->tags, g->polygons);
        free(g->tags);
        g->tags = tags;
    }
    unsigned light = b->room ? savelight_serial : 0;
    int tinted = b->room && pc_room_block_tinted && pc_room_block_tinted(g->offset);
    if (!retag && !memcmp(g->snapshot, geometry, (size_t)g->words * sizeof *geometry) && light == g->savelight && tinted == g->tinted)
        return;
    g->savelight = light;
    g->tinted = tinted;
    memcpy(g->snapshot, geometry, (size_t)g->words * sizeof *geometry); /* (a failed update is not retried) */
    render_polygon* polygons = NULL;
    int count = decode_polygons(geometry, g->shift, &polygons, NULL, g->tags, tinted);
    if (count && light)
        savelight_apply(b->data, polygons, count);
    if (count)
        render_mesh_update(g->mesh, polygons, count);
    free(polygons);
}
/* The block's meshes (built on first use); NULL when it cannot be native. */
static room_block* block_for(const void* data, int room, uint32_t serial)
{
    unsigned sig = signature(data, !room);
    room_block* oldest = NULL;
    for (int i = 0; i < block_count; i++) {
        room_block* b = &blocks[i];
        if (b->data == data && b->signature == sig && b->room == room) {
            b->used = serial;
            return b->failed ? NULL : b;
        }
        if (!oldest || (uint32_t)(serial - b->used) > (uint32_t)(serial - oldest->used))
            oldest = b;
    }
    /* A new room replaces the old one at once; layered blocks stay a few
     * frames (replays of the frames before may still draw them). */
    for (int i = 0; i < block_count;) {
        room_block* b = &blocks[i];
        if ((room && b->room) || (!b->room && (uint32_t)(serial - b->used) > 8)) {
            forget_block(b);
            blocks[i] = blocks[--block_count];
            memset(&blocks[block_count], 0, sizeof blocks[block_count]);
        } else
            ++i;
    }
    room_block* b;
    if (block_count < MAX_BLOCKS)
        b = &blocks[block_count++];
    else {
        b = oldest;
        for (int i = 0; i < block_count; i++)
            if (!blocks[i].room && (uint32_t)(serial - blocks[i].used) >= (uint32_t)(serial - b->used))
                b = &blocks[i];
        forget_block(b);
    }
    b->data = data;
    b->signature = sig;
    b->room = room;
    b->used = serial;
    unsigned count = *(const unsigned*)data;
    int polygons = 0, meshes = 0, translucent = 0;
    for (unsigned g = 0; g < count; g++) {
        const unsigned char* group = (const unsigned char*)data + 4 + g * 0x40;
        unsigned flags = *(const unsigned*)group;
        group_mesh* m = mesh_for(b, *(const unsigned*)(group + 0x1c), flags & 0x800 ? 0 : 3);
        if (!m)
            b->failed = 1;
    }
    for (int i = 0; i < b->count; i++) {
        int n = render_mesh_polygons(b->meshes[i].mesh);
        if (n > 0) {
            polygons += n, ++meshes;
            const unsigned* geometry = (const unsigned*)((const unsigned char*)data + b->meshes[i].offset);
            const unsigned* poly = geometry + 2;
            for (unsigned k = 0; k < geometry[0] + geometry[1]; k++) {
                translucent += (poly[3] >> 25) & 1;
                poly += k >= geometry[0] ? 10 : 8;
            }
        }
    }
    static int logged_blocks;
    if (room || logged_blocks++ < 4 || !(serial & 255))
        fprintf(stderr, "[render] native %s: %u groups, %d meshes, %d polygons (%d semi-transparent)\n",
            room ? "room" : "room block", count, meshes, polygons, translucent);
    return b->failed ? NULL : b;
}

/* ---- per frame ---- */

static uint32_t list; /* this call's list (0: legacy) */
static int list_mode, list_blend;
static room_block* list_block;
static const unsigned* list_first; /* the first packet of the call (tint range) */
static double camera_inverse[3][3], camera_translation[3];
static int near_bucket, far_bucket;
static uint32_t last_list, room_candidate_list;
static uint32_t see_list_last; /* the last call's see-through list (its tint follows the room's) */
static int instance_index; /* of the group being walked (-1: none) */
static const group_mesh* instance_mesh;
static int translucent_failed;
static float next_cut, next_cut_previous; /* pc_room_native_group_cut */
/* See-through cut walls (pc_room_native_see_through): this call's list (0: none yet), made with the room list's
 * camera and rules. */
static uint32_t see_list;
/* Seeing Ashley through walls (render_rules.hole 2): this call's region list (0: none yet), the
 * room list's instances again; the last call's (its tint follows the room's). */
static uint32_t hole_list, hole_list_last;
static render_camera list_camera;
static render_rules list_rules;

extern int pc_live_camera_active(void) __attribute__((weak));
extern int pc_camera_float(const void* view_matrix, double rotation[3][3], double translation[3]); /* actor_native.c */
extern int pc_photo_hide_savepoints __attribute__((weak)); /* photo_ui.cpp */
static const signed char* save_point_groups(const void* data);
static const signed char* list_save_points;
static void room_candidates(const unsigned char* data, unsigned count);
static unsigned photo_room_traits(const void* data, unsigned index);

/* vs_render_drawRoomGeometry begins: returns 2 when the native list takes this block's opaque
 * polygons (the semi-transparent ones stay packets with a marker), 0 to draw them
 * all as packets (the hardware path is off). */
int pc_room_native_begin(const void* data, unsigned mode, const unsigned* first)
{
    list = 0;
    instance_index = -1;
    instance_mesh = NULL;
    next_cut = next_cut_previous = 0;
    see_list = 0;
    hole_list = 0;
    /* The room's texture effects this frame (animated materials, and the
     * ray-traced scene's UVs). */
    pc_uv_effects_frame(data);
    if (!pc_hw_active)
        return 0;
    /* The current room (vs_field_drawRoomGeometry); other blocks (pc_room_native_marker) are layered over it. */
    int room = pc_scene_room_data && data == pc_scene_room_data();
    unsigned count = *(const unsigned*)data;
    if (!count || count > 4096)
        return 0;
    room_block* block = block_for(data, room, render_frame_serial());
    if (!block)
        return 0;
    /* The camera: the view matrix vs_field_drawRoomGeometry set (scratch 0x1F800014)
     * and the GTE projection. */
    const gte_matrix* view = (const gte_matrix*)PC_VIEW_MATRIX;
    render_camera camera;
    double r[3][3], exact[3][3], exact_t[3];
    for (int a = 0; a < 3; a++) {
        for (int b = 0; b < 3; b++)
            camera.rotation[a][b] = (float)(r[a][b] = view->m[a][b] / 4096.0);
        camera.translation[a] = (float)(camera_translation[a] = view->t[a]);
    }
    if (pc_camera_float(view, exact, exact_t)) /* the camera as built without the game's truncations (actor_native.c) */
        for (int a = 0; a < 3; a++) {
            for (int b = 0; b < 3; b++)
                camera.rotation[a][b] = (float)exact[a][b];
            camera.translation[a] = (float)exact_t[a];
        }
    camera.h = (float)((unsigned)vs_gte_screen_current().h & 0xffff);
    camera.ofx = pc_gte_view_ofx(); /* widescreen: as narrowed (PsyX_GTE.cpp) */
    camera.ofy = vs_gte_screen_current().ofy / 65536.0f;
    camera.view_n = pc_view_n();
    double c[3][3] = {
        { r[1][1] * r[2][2] - r[1][2] * r[2][1], r[0][2] * r[2][1] - r[0][1] * r[2][2], r[0][1] * r[1][2] - r[0][2] * r[1][1] },
        { r[1][2] * r[2][0] - r[1][0] * r[2][2], r[0][0] * r[2][2] - r[0][2] * r[2][0], r[0][2] * r[1][0] - r[0][0] * r[1][2] },
        { r[1][0] * r[2][1] - r[1][1] * r[2][0], r[0][1] * r[2][0] - r[0][0] * r[2][1], r[0][0] * r[1][1] - r[0][1] * r[1][0] },
    };
    double det = r[0][0] * c[0][0] + r[0][1] * c[1][0] + r[0][2] * c[2][0];
    if (det > -1e-9 && det < 1e-9)
        return 0;
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++)
            camera_inverse[a][b] = c[a][b] / det;
    render_rules rules = { 8, 0x7ff, 0x200, (int)(mode & 1) };
    if (pc_room_render_rules)
        pc_room_render_rules(&rules.near_bucket, &rules.far_bucket, &rules.lod_bucket);
    if (!pc_room_texture_lod)
        rules.lod_bucket = 1 << 20; /* past every bucket: no halving */
    rules.layered = !room;
    near_bucket = rules.near_bucket, far_bucket = rules.far_bucket;
    if (room) {
        static render_rules logged;
        if (logged.far_bucket != rules.far_bucket || logged.lod_bucket != rules.lod_bucket
            || logged.subdivision != rules.subdivision) { /* the near bucket animates with the camera */
            logged = rules;
            fprintf(stderr, "[render] room rules: buckets %d..%d, UV halving from %d, subdivision %d\n",
                rules.near_bucket, rules.far_bucket, rules.lod_bucket, rules.subdivision);
        }
    }
    /* (The markers keep the table's range: near_bucket/far_bucket above.)
     * The editor's live free camera: the room's ordering-table range is the
     * game camera's (its near bucket animates with the camera, the far end
     * is the table's); the renderer clips at its own near plane instead, so
     * flying close to or far from the room keeps it. The game's own tests
     * for the semi-transparent polygons it keeps still apply. */
    if (pc_live_camera_active && pc_live_camera_active())
        render_rules_free_camera(&rules);
    /* Seeing Ashley through walls: the current room's surfaces between the eye and him are cut (see_player.c). */
    if (room) {
        float hole = pc_see_player_frame(pc_live_camera_active && pc_live_camera_active());
        if (hole > 0)
            rules.hole = 1, rules.hole_strength = hole;
    }
    list = render_list_begin(RENDER_LIST_ROOM, &camera, &rules);
    if (!list)
        return 0;
    list_camera = camera, list_rules = rules;
    if (room)
        pc_room_flames_frame(data, camera.rotation, camera.translation); /* (a new room: its flames' wicks) */
    if (room) {
        int effects = 0;
        pc_room_texture_motion(list);
        const render_uv_effect* table = pc_uv_effects_table(&effects);
        if (effects)
            render_list_uv_effects(list, table, effects);
    }
    list_mode = 2; /* native only: no opaque room packets, a marker for each semi-transparent one */
    list_blend = 1;
    list_block = block;
    list_first = first;
    instance_index = -1;
    translucent_failed = 0;
    list_save_points = room ? save_point_groups(data) : NULL;
    if (room)
        room_candidates(data, count);
    return list_mode;
}
/* The next group's dithered share left out (gameplay_walls.c's fades;
 * draw_room_groups.zig sets it before each pc_room_native_group). */
void pc_room_native_group_cut(float cut, float cut_previous)
{
    next_cut = cut, next_cut_previous = cut_previous;
}
/* The next group is one the game's mask cuts, drawn all the same (a wall piece out of the way, the cutaway
 * angle): its dark outside is left out and its back faces drawn (RENDER_SEE_SOLID; draw_room_groups.zig, before
 * pc_room_native_group). */
static int next_masked;
void pc_room_native_group_masked(void)
{
    next_masked = 1;
}
static group_mesh* room_instance(const unsigned char* group, unsigned gp, render_instance* out)
{
    unsigned flags = *(const unsigned*)group;
    group_mesh* m = mesh_for(list_block, *(const unsigned*)(group + 0x1c), flags & 0x800 ? 0 : 3);
    if (!m || !m->mesh)
        return NULL;
    mesh_follow(list_block, m);
    const gte_matrix* mv = (const gte_matrix*)(group + 0x20);
    render_instance instance;
    memset(&instance, 0, sizeof instance);
    instance.mesh = m->mesh;
    /* world = camera^-1 * model-view */
    for (int a = 0; a < 3; a++) {
        for (int b = 0; b < 3; b++) {
            double sum = 0;
            for (int k = 0; k < 3; k++)
                sum += camera_inverse[a][k] * (mv->m[k][b] / 4096.0);
            instance.rotation[a][b] = (float)sum;
        }
        double sum = 0;
        for (int k = 0; k < 3; k++)
            sum += camera_inverse[a][k] * ((double)mv->t[k] - camera_translation[k]);
        instance.translation[a] = (float)sum;
    }
    /* The group's own position and angles (vs_render_buildRoomGeometryViewMatrix: the translation is the camera
     * times the group's position, truncated to whole view units, so deriving the world position from it moves each
     * group by up to a unit of view space, differently as the camera moves: seams between groups and groups that
     * shimmer against each other). The position the game started from is exact. */
    /* A flame (camera-facing quad): on its wick, facing the render camera (room_flames.h). */
    if ((flags & 0x400) && list_block->room)
        pc_room_flame_transform(list_block->data, (unsigned)(group - (const unsigned char*)list_block->data - 4) / 0x40, mv,
            instance.rotation, instance.translation);
    if (!pc_vertex_snap && !(flags & 0x400)) {
        const short* position = (const short*)(group + 4);
        const int words[3] = { position[0], position[2], position[4] };
        const short* angles = (const short*)(group + 0x10);
        if (!(angles[0] | angles[2] | angles[4])) {
            for (int a = 0; a < 3; a++) {
                for (int b = 0; b < 3; b++)
                    instance.rotation[a][b] = a == b;
                instance.translation[a] = (float)words[a];
            }
        }
    }
    instance.bias = (int)gp >> 16;
    instance.subdivision_level = (int)((gp >> 13) & 3);
    instance.rigid_mover = list_block->room && pc_room_group_moves
                        && pc_room_group_moves((unsigned)(group - (const unsigned char*)list_block->data - 4) / 0x40);
    instance.rigid_moving = instance.rigid_mover
                         && group_moving_now(list_block->data, (unsigned)(group - (const unsigned char*)list_block->data - 4) / 0x40);
    *out = instance;
    return m;
}

static void room_candidates(const unsigned char* data, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) {
        const unsigned char* group = data + 4 + i * 0x40;
        unsigned flags = *(const unsigned*)group;
        if (flags & 0x100)
            continue; /* no view matrix and never submitted, even for the whole room */
        unsigned gp = (flags & 0xffff6000) | (flags & 0x800 ? 0 : 3);
        render_instance instance;
        if (room_instance(group, gp, &instance)) {
            const short* position = (const short*)(group + 4);
            const short* angles = (const short*)(group + 0x10);
            const gte_matrix* view = (const gte_matrix*)(group + 0x20);
            const photo_room_pose pose = {
                .position = {position[0], position[2], position[4]},
                .angles = {angles[0], angles[2], angles[4]},
                .fixed_axes = {view->m[0][2], view->m[1][2], view->m[2][0], view->m[2][1]},
            };
            render_list_room_candidate(list, i, flags, photo_room_traits(data, i), &instance, &pose);
        }
    }
}

/* Seeing Ashley through walls: a group of the room list into this call's region list (render_rules.hole 2), which
 * draws what the room list cut back over what it hid (blended, or the dither's share), and keeps it solid where
 * nothing is behind it. */
static void hole_region_add(const render_instance* instance)
{
    if (!hole_list) {
        render_rules rules = list_rules;
        rules.layered = 1, rules.hole = 2;
        hole_list = render_list_begin(RENDER_LIST_ROOM_HOLE, &list_camera, &rules);
        if (!hole_list)
            return;
        pc_room_texture_motion(hole_list);
        int effects = 0;
        const render_uv_effect* table = pc_uv_effects_table(&effects);
        if (effects)
            render_list_uv_effects(hole_list, table, effects);
    }
    render_list_add(hole_list, instance);
}

/* The group the live game's hide, facing and smart-wall tests selected. */
void pc_room_native_group(const void* group_record, unsigned gp)
{
    instance_mesh = NULL;
    if (!list)
        return;
    render_instance instance;
    group_mesh* m = room_instance(group_record, gp, &instance);
    if (!m)
        return;
    if (list_save_points) {
        unsigned index = (unsigned)((const unsigned char*)group_record - (const unsigned char*)list_block->data - 4) / 0x40;
        if (list_save_points[index])
            instance.blend_effect = PC_BLEND_EFFECT_SAVE_POINT;
    }
    instance.cut = next_cut, instance.cut_previous = next_cut_previous;
    instance.see_faces = next_masked ? RENDER_SEE_SOLID | pc_gameplay_walls_outside() << 8 | pc_gameplay_walls_back() << 16 : 0;
    next_cut = next_cut_previous = 0;
    next_masked = 0;
    render_list_add(list, &instance);
    ++instance_index;
    instance_mesh = m;
    if (list_rules.hole == 1)
        hole_region_add(&instance);
}
/* The floor trigger marker (draw_room_groups.zig pc_room_trigger_marker): the record's quad as a mesh at the origin in a
 * neutral shade, so that one mesh serves every marker of every frame (the place and the shade are no words of a block
 * to decode again), drawn at (x, y, z) in the marker's shade `fill` as a block layered over the room. Begins the
 * marker's list and adds its one instance (the caller links its semi-transparent quad and ends the list); returns 2,
 * or 0 when nothing draws it (the hardware path off). */
int pc_room_native_marker(const void* record, unsigned mode, const unsigned* first, int x, int y, int z, unsigned fill)
{
    enum { RECORD_BYTES = 0x7c, GROUP = 4, POLYGON = 0x4c, SHADES = 0x58, LAST_SHADE = 0x70 };
    static unsigned char block[RECORD_BYTES] __attribute__((aligned(4)));
    memcpy(block, record, sizeof block);
    memset(block + POLYGON, 0, 6); /* the quad's first vertex, the others' deltas from it: at the origin */
    for (int row = 0; row < 3; row++)
        memset(block + SHADES + row * 4, 0x80, 3);
    memset(block + LAST_SHADE, 0x80, 3);
    if (pc_room_native_begin(block, mode, first) != 2)
        return 0;
    const unsigned char* group = block + GROUP;
    unsigned flags = *(const unsigned*)group;
    render_instance instance;
    group_mesh* m = room_instance(group, (flags & 0xffff6000) | (flags & 0x800 ? 0 : 3), &instance);
    if (!m)
        return 2; /* (an empty list: pc_room_native_end links it all the same) */
    instance.translation[0] += (float)x, instance.translation[1] += (float)y, instance.translation[2] += (float)z;
    instance.override = RENDER_OVERRIDE_COLOR;
    instance.color[0] = instance.color[1] = instance.color[2] = (uint8_t)fill;
    render_list_add(list, &instance);
    ++instance_index;
    instance_mesh = m;
    return 2;
}
/* A cut wall of the current room drawn see-through (gameplay_walls_see_through, draw_room_groups.zig): into this
 * call's see-through list (render_rules.see_through: layered over everything else of the frame, its marker the
 * room's last), `faces` RENDER_SEE_BOTH or RENDER_SEE_BACK, the region applying `strength` (1 fully) now and in
 * the game frame before. Its semi-transparent polygons are not drawn. */
void pc_room_native_see_through(const void* group_record, unsigned gp, int faces, float strength, float strength_previous)
{
    if (!list || !list_block || !list_block->room)
        return;
    if (!see_list) {
        render_rules rules = list_rules;
        rules.layered = 1, rules.see_through = 1;
        see_list = render_list_begin(RENDER_LIST_ROOM_SEE, &list_camera, &rules);
        if (!see_list)
            return;
        pc_room_texture_motion(see_list);
        int effects = 0;
        const render_uv_effect* table = pc_uv_effects_table(&effects);
        if (effects)
            render_list_uv_effects(see_list, table, effects);
    }
    render_instance instance;
    if (!room_instance(group_record, gp, &instance))
        return;
    instance.see_faces = faces | pc_gameplay_walls_outside() << 8 | pc_gameplay_walls_back() << 16;
    instance.cut = strength, instance.cut_previous = strength_previous;
    render_list_add(see_list, &instance);
}
/* room_geometry.c kept semi-transparent polygon `index` of the current
 * group: its packet was just linked at `ot_entry` (the bucket `bucket`, or
 * for a subdivided polygon the top level's, which may be out of range).
 * Links a translucent marker in front of it; returns the next free packet
 * word. `halve`: the game halved its UVs. */
unsigned* pc_room_native_translucent(unsigned index, unsigned* packet, unsigned* ot, int bucket, int halve,
    const unsigned* limit)
{
    if (!list || !list_blend || !instance_mesh || translucent_failed || index >= instance_mesh->polygons
        || instance_mesh->polygon[index] < 0)
        return packet;
    if (bucket < near_bucket)
        bucket = near_bucket;
    int layered = list_block && !list_block->room; /* its list's marker is a bucket nearer */
    if (bucket > far_bucket - 1 - layered)
        bucket = far_bucket - 1 - layered;
    if (bucket < 0 || packet + 5 > limit) {
        translucent_failed = 1; /* all of them stay packets */
        return packet;
    }
    uint32_t entry = ((uint32_t)instance_index << 16) | (uint16_t)instance_mesh->polygon[index];
    uint8_t flags = RENDER_TRANSLUCENT_DECIDED | (halve ? RENDER_TRANSLUCENT_HALVE : 0);
    int first = render_list_translucent(list, &entry, &flags, 1);
    if (first < 0) {
        translucent_failed = 1;
        return packet;
    }
    return render_list_link_translucent(list, first, 1, ot + bucket, packet);
}
/* vs_render_drawRoomGeometry ends with its packets written up to `packet`: link the
 * list's marker into the room's ordering table at the farthest room bucket
 * (drawn before any room polygon), mark the range for the hardware path,
 * and return the next free packet word. */
unsigned* pc_room_native_end(unsigned* packet, unsigned* ot)
{
    if (!list)
        return packet;
    /* A layered block one bucket nearer: after the room's marker (it is
     * drawn over the room). */
    int layered = list_block && !list_block->room;
    int bucket = far_bucket - 1 - layered;
    if (bucket > 0x7ff - layered)
        bucket = 0x7ff - layered;
    if (bucket < near_bucket)
        bucket = near_bucket;
    if (translucent_failed) {
        /* Markers already linked draw nothing: the room's translucent polygons are not drawn. */
        static int logged;
        if (!logged++)
            fprintf(stderr, "[render] room translucent polygons are not drawn (packet space)\n");
        render_list_translucent_clear(list);
    }
    packet = render_list_link(list, ot + bucket, packet);
    /* The see-through walls after everything else in the table (the characters, effects and the room's
     * semi-transparent polygons): its marker in the nearest bucket, linked first so drawn last there. */
    if (see_list)
        packet = render_list_link(see_list, ot, packet);
    see_list_last = see_list;
    see_list = 0;
    /* Seeing Ashley through walls: the region list in the same bucket, drawn before the see-through walls. */
    if (hole_list)
        packet = render_list_link(hole_list, ot, packet);
    hole_list_last = hole_list;
    hole_list = 0;
    last_list = list_block && list_block->room ? list : 0;
    if (last_list)
        room_candidate_list = last_list;
    list = 0;
    instance_mesh = NULL;
    return packet;
}
void pc_room_native_shadow_candidate(render_mesh mesh, const render_transform* transform, int actor,
    const photo_bone_pose pose[2])
{
    render_list_shadow_candidate(room_candidate_list, mesh, transform, actor, pose);
}

/* vs_render_tintRoomGeometryPrimitives tints the room packets of [start, ...): the same tint for
 * the native list built with them. */
void pc_room_native_tint(const unsigned* start, int dr, int dg, int db, int fade)
{
    if (last_list && start == list_first) {
        render_list_tint(last_list, dr, dg, db, fade);
        if (see_list_last)
            render_list_tint(see_list_last, dr, dg, db, fade);
        if (hole_list_last)
            render_list_tint(hole_list_last, dr, dg, db, fade);
        static int logged[4];
        if (memcmp(logged, (int[4]) { dr, dg, db, fade }, sizeof logged)) {
            memcpy(logged, (int[4]) { dr, dg, db, fade }, sizeof logged);
            fprintf(stderr, "[render] room tint %d %d %d fade %d\n", dr, dg, db, fade);
        }
    }
}

/* ---- the editor's view into rooms (live free camera only) ----
 *
 * Vagrant Story builds its rooms for a camera that stays inside them,
 * looking at Ashley from above:
 *
 * - Every wall group carries a facing mask (flags low byte, one bit per 45
 *   degrees of camera yaw); scene_submit.inc sets the camera's three bits
 *   (left, front, right) each frame and vs_render_drawRoomGeometry draws only the groups
 *   whose mask has all three: the walls between the camera and the room are
 *   left out ("cutaway walls").
 * - Each wall group has a black shell group (every vertex colour 0, the same
 *   facing mask, flag 0x8000, ordering-table bias -12): the wall's thickness,
 *   its top and its outside, drawn black over whatever lies beyond the room.
 *   The game camera only ever sees them as the black void around the room.
 *
 * The free camera used to keep every group, so from outside or above the
 * near walls and their black shells covered the room. While the free camera
 * flies, vs_render_drawRoomGeometry asks here instead (room_geometry.c): the facing mask
 * comes from the free camera's own yaw (pc_editor_game_cutaway), black shell
 * groups are skipped (pc_editor_hide_masks), and groups hidden in the
 * editor's Outliner stay hidden. Gameplay never calls these. The ray-traced
 * scene (scene_capture.c) keeps the whole room, so shadows are unchanged. */
int pc_editor_hide_masks = 1;
int pc_editor_game_cutaway = 1;
/* A plugin's free camera (the photo mode, the cutscene player) is not the
 * editor's: the facing masks are for the game camera's directions only (a
 * room the game's camera sees from a few yaws marks its walls for those
 * alone, so other directions lost whole walls and floors), so it keeps every
 * group the room shows (room_editor.h). Never in gameplay: only while
 * editor_view.cpp's photo camera flies. */
int pc_photo_full_room = 1;
extern int pc_editor_photo_camera(void) __attribute__((weak));
int pc_room_photo_whole(void)
{
    return pc_photo_full_room && pc_editor_photo_camera && pc_editor_photo_camera();
}

#define EDITOR_MAX_GROUPS 4096
static const void* editor_data; /* the room block the per-group state belongs to */
static unsigned editor_count, editor_signature, editor_length;
static unsigned char editor_hidden[EDITOR_MAX_GROUPS]; /* hidden in the Outliner */
static signed char editor_black[EDITOR_MAX_GROUPS]; /* -1 unknown, else 0/1 */
static signed char editor_save[EDITOR_MAX_GROUPS]; /* holds the save point's scrolling materials: -1 unknown, else 0/1 */

static unsigned editor_block_signature(const void* data, unsigned count)
{
    const unsigned* w = (const unsigned*)data;
    unsigned h = 2166136261u;
    /* The groups' geometry offsets (word 7 of each 16-word record). */
    for (unsigned i = 0; i < count; ++i)
        h = (h ^ w[1 + i * 16 + 7]) * 16777619u;
    return h ^ count;
}
/* The room block the editor reads: the game's loaded room as captured
 * (scene_capture.c), never a block freed by a room change (the disc reads
 * the next room into that memory: a half-written block) and never before
 * the new room is captured; `data` (when given) must be it. Group records
 * lie inside its editor_length bytes (checked by scene_capture.c); group
 * geometry is checked per access (pc_room_group_geometry). The per-group
 * state follows the room block: a new room clears it. */
static const void* editor_block(const void* data)
{
    unsigned length = 0;
    const void* room = pc_scene_room_block ? pc_scene_room_block(&length) : NULL;
    if (!room || (data && data != room))
        return NULL;
    unsigned count = *(const unsigned*)room;
    if (!count || count > EDITOR_MAX_GROUPS || 4 + count * 0x40 > length)
        return NULL;
    unsigned sig = editor_block_signature(room, count);
    if (room != editor_data || count != editor_count || sig != editor_signature || length != editor_length) {
        editor_data = room;
        editor_count = count;
        editor_signature = sig;
        editor_length = length;
        memset(editor_hidden, 0, sizeof editor_hidden);
        memset(editor_black, -1, sizeof editor_black);
        memset(editor_save, -1, sizeof editor_save);
    }
    return room;
}
/* RPC room_groups "room": 1 when the editor reads the loaded room's groups,
 * 0 while a room loads (or none is loaded). */
int pc_room_editor_ready(void) { return editor_block(NULL) != NULL; }
/* A black shell: every polygon of the group has all vertex colours 0 (the
 * texel is modulated to black) and is not a raw texture. */
static int group_is_black(const void* data, unsigned index)
{
    if (editor_black[index] >= 0)
        return editor_black[index];
    unsigned tris = 0, quads = 0;
    const unsigned* geometry = pc_room_group_geometry(data, editor_length, index, &tris, &quads);
    int black = geometry && tris + quads > 0;
    const unsigned* poly = geometry ? geometry + 2 : NULL;
    for (unsigned i = 0; black && i < tris + quads; ++i) {
        int quad = i >= tris;
        if ((poly[3] & 0xffffff) || (poly[4] & 0xffffff) || (poly[5] & 0xffffff)
            || (quad && (poly[9] & 0xffffff)) || ((poly[3] >> 24) & 1))
            black = 0;
        poly += quad ? 10 : 8;
    }
    editor_black[index] = (signed char)black;
    return black;
}
/* A black shell group of the current room block (gameplay_walls.c keeps
 * them hidden). */
int pc_room_group_black(const void* data, unsigned index)
{
    if (!editor_block(data) || index >= editor_count)
        return 0;
    return group_is_black(data, index);
}
/* The save point's groups. Its column holds a polygon of a UV scroll (room texture effect type 2: scrolling materials are
 * also used elsewhere, so the group must hold a semi-transparent polygon too, as the column is: additive light); the
 * sigil under it, its caps and the rest of the fixture are the semi-transparent polygons that touch it (bounds within 24
 * units: glows.c groups the fixture's polygons the same way). Worked out for the whole room at once. */
static void group_bounds(const void* data, unsigned index, int box[6], int* semi, int* scroll)
{
    unsigned tris = 0, quads = 0;
    const unsigned* geometry = pc_room_group_geometry(data, editor_length, index, &tris, &quads);
    const unsigned char* record = (const unsigned char*)data + 4 + index * 0x40;
    unsigned shift = (*(const unsigned*)record & 0x800) ? 0 : 3;
    int count = 0;
    const pc_uv_effect* effects = pc_uv_effects(&count);
    *semi = *scroll = 0;
    for (int k = 0; k < 3; k++)
        box[k] = 1 << 30, box[k + 3] = -(1 << 30);
    if (!geometry)
        return;
    unsigned first = (unsigned)((const char*)geometry - (const char*)data) + 8;
    const unsigned* poly = geometry + 2;
    for (unsigned i = 0; i < tris + quads; ++i) {
        int quad = i >= tris;
        if ((poly[3] >> 24) & 2)
            *semi = 1;
        unsigned at = first + (quad ? tris * 32 + (i - tris) * 40 : i * 32);
        for (int e = 0; e < count; e++)
            if (effects[e].type == 2 && effects[e].polygon == at)
                *scroll = 1;
        int v[3] = { (short)poly[0], (short)(poly[0] >> 16), (short)poly[1] };
        const signed char* d = (const signed char*)poly + 6;
        const signed char* deltas[4] = { NULL, d, d + 3, (const signed char*)(poly + 8) };
        for (int k = 0; k < (quad ? 4 : 3); k++)
            for (int a = 0; a < 3; a++) {
                int c = v[a] + (k ? (int)((unsigned)(int)deltas[k][a] << shift) : 0);
                if (c < box[a])
                    box[a] = c;
                if (c > box[a + 3])
                    box[a + 3] = c;
            }
        poly += quad ? 10 : 8;
    }
}
static int save_lo[3], save_hi[3], save_found; /* the save point's groups' bounds (work_out_save_points) */
static void work_out_save_points(const void* data)
{
    static int box[EDITOR_MAX_GROUPS][6];
    static signed char semi[EDITOR_MAX_GROUPS], scroll[EDITOR_MAX_GROUPS];
    for (unsigned i = 0; i < editor_count; i++) {
        int s, c;
        group_bounds(data, i, box[i], &s, &c);
        semi[i] = (signed char)s, scroll[i] = (signed char)c;
        editor_save[i] = (signed char)(s && c);
    }
    for (int changed = 1; changed;) {
        changed = 0;
        for (unsigned i = 0; i < editor_count; i++) {
            if (editor_save[i] || !semi[i])
                continue;
            for (unsigned j = 0; j < editor_count && !editor_save[i]; j++) {
                if (!editor_save[j] || i == j)
                    continue;
                int touch = 1;
                for (int k = 0; k < 3 && touch; k++)
                    touch = box[i][k] <= box[j][k + 3] + 24 && box[j][k] <= box[i][k + 3] + 24;
                if (touch)
                    editor_save[i] = 1, changed = 1;
            }
        }
    }
    save_found = 0;
    for (unsigned i = 0; i < editor_count; i++) {
        if (!editor_save[i] || box[i][0] > box[i][3])
            continue;
        for (int k = 0; k < 3; k++) {
            save_lo[k] = save_found ? (save_lo[k] < box[i][k] ? save_lo[k] : box[i][k]) : box[i][k];
            save_hi[k] = save_found ? (save_hi[k] > box[i][k + 3] ? save_hi[k] : box[i][k + 3]) : box[i][k + 3];
        }
        save_found = 1;
    }
}
static int group_is_save_point(const void* data, unsigned index)
{
    if (editor_save[index] < 0)
        work_out_save_points(data);
    return editor_save[index];
}
static const signed char* save_point_groups(const void* data)
{
    if (!editor_block(data))
        return NULL;
    group_is_save_point(data, 0); /* fills the classification for the loaded room */
    return editor_save;
}
/* vs_render_drawRoomGeometry, while the photo mode hides save points (photo.h): 1 when group `index` of block `data` is
 * the save point's circle or column. */
int pc_room_savepoint_hidden(const void* data, unsigned index)
{
    if (!&pc_photo_hide_savepoints || !pc_photo_hide_savepoints || !data || !editor_block(data) || index >= editor_count)
        return 0;
    return group_is_save_point(data, index);
}
static unsigned photo_room_traits(const void* data, unsigned index)
{
    if (!list_save_points || index >= editor_count)
        return 0;
    return (group_is_black(data, index) ? PHOTO_ROOM_BLACK : 0)
        | (editor_hidden[index] ? PHOTO_ROOM_OUTLINER_HIDDEN : 0)
        | (list_save_points[index] ? PHOTO_ROOM_SAVE_POINT : 0);
}

/* The facing mask vs_render_drawRoomGeometry tests while the free camera flies: the bits
 * scene_submit.inc sets for a game camera with the free camera's yaw (from
 * the view matrix vs_render_buildCameraViewMatrix built from it), or 0x10000 (as first-person
 * view: every group) with pc_editor_game_cutaway off. */
unsigned pc_room_editor_facing(void)
{
    const gte_matrix* view = (const gte_matrix*)PC_VIEW_MATRIX;
    return photo_room_facing(view->m[2], pc_editor_game_cutaway && !pc_room_photo_whole());
}
/* vs_render_drawRoomGeometry, free camera: 1 when group `index` of block `data` is left
 * out (a black shell, or hidden in the Outliner). */
int pc_room_editor_hidden(const void* data, unsigned index)
{
    if (!data || !editor_block(data) || index >= editor_count)
        return 0;
    if (pc_room_photo_whole()) /* the black shells only: they mask the void around the room */
        return group_is_black(data, index);
    if (editor_hidden[index])
        return 1;
    return pc_editor_hide_masks && group_is_black(data, index);
}
/* The current room's groups (Outliner, RPC room_groups, the editor's undo
 * snapshot every overlay frame): none while a room loads. */
int pc_room_editor_groups(pc_room_group_info* out, int max)
{
    const void* data = editor_block(NULL);
    if (!data)
        return 0;
    unsigned facing = pc_room_editor_facing();
    int n = 0;
    for (unsigned i = 0; i < editor_count && n < max; ++i, ++n) {
        const unsigned char* group = (const unsigned char*)data + 4 + i * 0x40;
        unsigned tris = 0, quads = 0;
        const unsigned* geometry = pc_room_group_geometry(data, editor_length, i, &tris, &quads);
        unsigned flags = *(const unsigned*)group;
        pc_room_group_info* g = &out[n];
        g->flags = flags;
        g->polygons = geometry ? (int)(tris + quads) : 0;
        g->black = group_is_black(data, i);
        g->hidden = editor_hidden[i];
        g->game_hidden = (flags & 0x1100) != 0;
        g->cutaway = !(facing >> 16) && ((flags ^ 255) & facing & 255) != 0;
        const int* position = (const int*)(group + 4);
        for (int k = 0; k < 3; k++)
            g->position[k] = position[k];
    }
    return n;
}
/* Hide or show group `index` in the free camera's view; -1 shows them all. */
void pc_room_editor_set_hidden(int index, int hidden)
{
    if (!editor_block(NULL))
        return;
    if (index < 0)
        memset(editor_hidden, 0, sizeof editor_hidden);
    else if ((unsigned)index < editor_count)
        editor_hidden[index] = hidden != 0;
}

/* ---- the save point's light left out (save_picture.h: its capture only) ---- */
static float savelight_radius = 320, savelight_strength = 1;
static const void* savelight_for; /* the room block the values below were worked out for */
static unsigned savelight_scene;
static int savelight_ok;
static float savelight_centre[3], savelight_ambient[3];
static float smooth01(float x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
static int floor_polygon(const float p[3][3])
{
    float a[3], b[3], n[3];
    for (int k = 0; k < 3; k++)
        a[k] = p[1][k] - p[0][k], b[k] = p[2][k] - p[0][k];
    n[0] = a[1] * b[2] - a[2] * b[1], n[1] = a[2] * b[0] - a[0] * b[2], n[2] = a[0] * b[1] - a[1] * b[0];
    float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    return l > 1e-3f && fabsf(n[1]) / l > 0.7f;
}
/* The room's own floor colour: the mean of the lit floor vertices beyond the pool, level with the save point. */
static void savelight_prepare(const void* data)
{
    savelight_for = data, savelight_scene = (unsigned)pc_scene_serial(), savelight_ok = 0;
    if (!editor_block(data))
        return;
    group_is_save_point(data, 0);
    if (!save_found)
        return;
    savelight_centre[0] = 0.5f * (save_lo[0] + save_hi[0]);
    savelight_centre[1] = (float)save_hi[1]; /* the floor under the sigil (y points down) */
    savelight_centre[2] = 0.5f * (save_lo[2] + save_hi[2]);
    int count = 0;
    const scene_triangle* tris = pc_scene_triangle_data(&count);
    double sum[3] = { 0, 0, 0 }, weight = 0;
    for (int pass = 0; pass < 2 && weight <= 0; pass++)
        for (int i = 0; i < count; i++) {
            const scene_triangle* t = &tris[i];
            float p[3][3];
            if (t->code & 2)
                continue;
            for (int j = 0; j < 3; j++)
                memcpy(p[j], t->vertex[j].position, sizeof p[j]);
            if (!floor_polygon(p))
                continue;
            for (int j = 0; j < 3; j++) {
                float dx = p[j][0] - savelight_centre[0], dz = p[j][2] - savelight_centre[2];
                float d = sqrtf(dx * dx + dz * dz);
                if (fabsf(p[j][1] - savelight_centre[1]) > 160 || d < (pass ? 0.5f : 1.0f) * savelight_radius)
                    continue;
                float lum = 0.299f * t->vertex[j].rgb[0] + 0.587f * t->vertex[j].rgb[1] + 0.114f * t->vertex[j].rgb[2];
                if (lum < 8)
                    continue; /* (black voids) */
                for (int k = 0; k < 3; k++)
                    sum[k] += t->vertex[j].rgb[k];
                weight += 1;
            }
        }
    if (weight <= 0)
        return;
    for (int k = 0; k < 3; k++)
        savelight_ambient[k] = (float)(sum[k] / weight);
    savelight_ok = 1;
    fprintf(stderr, "[save light] centre %.0f %.0f %.0f radius %.0f, floor colour %.0f %.0f %.0f from %.0f vertices\n", savelight_centre[0], savelight_centre[1],
        savelight_centre[2], savelight_radius, savelight_ambient[0], savelight_ambient[1], savelight_ambient[2], weight);
}
static void savelight_apply(const void* data, render_polygon* polygons, int count)
{
    if (savelight_for != data || savelight_scene != (unsigned)pc_scene_serial())
        savelight_prepare(data);
    if (!savelight_ok)
        return;
    for (int i = 0; i < count; i++) {
        render_polygon* poly = &polygons[i];
        int corners = (poly->flags & RENDER_POLY_QUAD) ? 4 : 3;
        if ((poly->code & 2) || !floor_polygon(poly->position))
            continue;
        for (int k = 0; k < corners; k++) {
            const float* p = poly->position[k];
            float dx = p[0] - savelight_centre[0], dz = p[2] - savelight_centre[2];
            if (fabsf(p[1] - savelight_centre[1]) > 160)
                continue;
            float d = sqrtf(dx * dx + dz * dz);
            float w = smooth01((savelight_radius - d) / (0.4f * savelight_radius)) * savelight_strength;
            for (int c = 0; c < 3; c++) {
                float v = poly->rgb[k][c] + (savelight_ambient[c] - poly->rgb[k][c]) * (w > 1 ? 1 : w);
                poly->rgb[k][c] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5f);
            }
        }
    }
}
/* The save point's light off (radius: world units around the sigil; strength 0..1) or back on. The room's floor meshes are written again
 * the next time they are drawn (mesh_follow). */
void pc_room_savelight(int off, float radius, float strength)
{
    unsigned want = off ? savelight_serial | 1u : 0;
    if (off && (savelight_serial == 0 || radius != savelight_radius || strength != savelight_strength)) {
        savelight_radius = radius < 64 ? 64 : radius, savelight_strength = strength;
        savelight_for = NULL;
        want = (savelight_serial + 2) | 1u;
    }
    savelight_serial = want;
}
