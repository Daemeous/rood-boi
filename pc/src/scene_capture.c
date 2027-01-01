/* Scene capture for lighting: the current room's polygons in world space with
 * their baked vertex colours and texture references, plus the camera of the
 * latest frame. The original renders rooms straight from packed group-local
 * geometry with camera-composed matrices (vs_render_drawRoomGeometry); the same data with
 * an identity camera gives world space. Captured once per room data block;
 * the camera every frame. Consumers: the RPC (scene, scene_dump), light
 * estimation, and the hardware renderer's lighting. */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include "view_state.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    short m[3][3];
    int t[3];
} pc_matrix; /* libgte MATRIX layout on the 32-bit host */
typedef struct {
    short vx, vy, vz, pad;
} pc_svector;
#include "gte_value_core.h" /* vs_gte_screen_current: the projection the game set */

#include "psx_types.h"
#include "scene_capture.h"
#include "room_effects.h"
#include "floor_grid.h"
#include "render_thread.h"
#include "present_guard.h" /* PC_PRESENT_GUARD (T1 R4a) */

/* The game's room (vs_battle_roomData, BATTLE 146C.h _mpdRoomSection):
 * unk0 is 1 while a room is loaded (vs_field_enableOwnedRoomRendering, vs_field_releaseOwnedRoomSections),
 * header.geometrySectionLen the geometry section's size, geometrySection
 * the block vs_render_drawRoomGeometry draws.
 * A room change frees the block and clears all of it (vs_field_releaseOwnedRoomSections); the
 * disc then reads the next room, possibly into the freed memory, and
 * _loadMpdRoomSection sets the new block only once it is copied whole. */
/* dev_state.c: the loaded room and its geometry block */
extern int pc_room_loaded(void) __attribute__((weak));
extern const unsigned char* pc_room_geometry(unsigned* length) __attribute__((weak));
/* dev_state.c: the moving platforms' frozen tint (red and green swapped) of the block at a byte offset, and a signature of it */
extern int pc_room_block_tinted(unsigned offset) __attribute__((weak));
extern unsigned pc_room_tint_signature(void) __attribute__((weak));
extern int pc_room_group_moves(unsigned index) __attribute__((weak)); /* dev_state.c: a group the room's data moves */
#define ROOM_GROUPS_MAX 4096

static scene_triangle* triangles;
static int triangle_count, triangle_capacity;
static const void* captured_data;
static unsigned captured_signature, captured_length;
static int scene_serial;
static float camera_rotation[3][3], camera_translation[3];
extern float pc_gte_view_ofx(void);
static float camera_h, camera_ofx, camera_ofy;
static int camera_valid;
static unsigned camera_facing; /* scratch 0x1F800010: cutaway direction mask */
unsigned pc_scene_facing(void) { return camera_facing; }

static void add_triangle(const scene_triangle* t)
{
    if (triangle_count == triangle_capacity) {
        triangle_capacity = triangle_capacity ? triangle_capacity * 2 : 4096;
        triangles = realloc(triangles, (size_t)triangle_capacity * sizeof *triangles);
        if (!triangles) {
            triangle_count = triangle_capacity = 0;
            return;
        }
    }
    triangles[triangle_count++] = *t;
}

static unsigned signature(const unsigned char* data)
{
    unsigned count = *(const unsigned*)data, hash = count * 2654435761u;
    for (unsigned i = 0; i < count && i < 64; ++i)
        hash = (hash ^ *(const unsigned*)(data + 4 + i * 0x40 + 0x1c)) * 16777619u;
    return hash;
}

/* The game's RotMatrixYXZ_gte (31724.s; boot_sdk.c) without the GTE or the game's sine table: the table is round(4096 sin) of the angle in 4096ths of a turn (each of
 * its 4096 values checked against the table in the executable), and each GPF is (IR0 * IRn) >> 12 held to 16 bits. Checked against the routine itself: every angle
 * of each axis and four million turns. The group matrix of a room is built by this and not by the game's, so a capture reads nothing from the game's data: rood-studio
 * has none loaded (its sine table is empty or whatever the memory held, which gave the stage's triangles a different size and turn on every run). */
static int trig_sin(int a) { return (int)lround(4096.0 * sin(6.283185307179586 * (double)(a & 4095) / 4096.0)); }
static int gpf12(int ir0, int ir)
{
    long long m = ((long long)ir0 * ir) >> 12;
    return m < -32768 ? -32768 : m > 32767 ? 32767 : (int)m;
}
static void rotation_yxz(const pc_svector* angles, pc_matrix* out)
{
    int sx = trig_sin(angles->vx), cx = trig_sin(angles->vx + 0x400);
    int sy2 = trig_sin(angles->vy) * 2, cy2 = trig_sin(angles->vy + 0x400) * 2;
    int sz2 = trig_sin(angles->vz) * 2, cz2 = trig_sin(angles->vz + 0x400) * 2;
    int a0 = gpf12(sz2, sy2), a1 = gpf12(sz2, cy2), m10 = gpf12(sz2, cx) >> 1;
    int a2 = gpf12(cz2, sy2), a3 = gpf12(cz2, cy2), m11 = gpf12(cz2, cx) >> 1;
    int r9 = gpf12(sx, a0), r10 = gpf12(sx, a2), r11 = gpf12(sx, a1);
    out->m[0][0] = (short)((r9 + a3) >> 2);
    out->m[0][1] = (short)((r10 - a1) >> 2);
    out->m[0][2] = (short)((cx * sy2) >> 13);
    out->m[1][0] = (short)m10;
    out->m[1][1] = (short)m11;
    out->m[1][2] = (short)-sx;
    out->m[2][0] = (short)((r11 - a2) >> 2);
    out->m[2][1] = (short)((((sx * a3) >> 12) + a0) >> 2);
    out->m[2][2] = (short)((cx * cy2) >> 13);
}

/* The game's loaded room geometry block and its size, or NULL while no
 * room is loaded (or the block is too small for its group records). */
static const unsigned char* studio_room;
static unsigned studio_room_length;

static const unsigned char* live_block(unsigned* length)
{
    if (studio_room) {
        *length = studio_room_length;
        return studio_room;
    }
    if (!pc_room_loaded || !pc_room_loaded())
        return NULL;
    unsigned size;
    const unsigned char* data = pc_room_geometry(&size);
    if (!data || size < 4 || size > 0x200000)
        return NULL;
    unsigned count = *(const unsigned*)data;
    if (!count || count > ROOM_GROUPS_MAX || 4 + count * 0x40 > size)
        return NULL;
    *length = size;
    return data;
}
const unsigned* pc_room_group_geometry(
    const void* data, unsigned length, unsigned index, unsigned* tris, unsigned* quads)
{
    const unsigned char* bytes = data;
    if (!data || length < 4)
        return NULL;
    unsigned count = *(const unsigned*)bytes;
    if (index >= count || count > ROOM_GROUPS_MAX || 4 + count * 0x40 > length)
        return NULL;
    unsigned at = *(const unsigned*)(bytes + 4 + index * 0x40 + 0x1c);
    if ((at & 3) || length < 8 || at > length - 8)
        return NULL;
    const unsigned* geometry = (const unsigned*)(bytes + at);
    unsigned t = geometry[0], q = geometry[1];
    if (t > 65535 || q > 65535 || (unsigned long long)t * 32 + (unsigned long long)q * 40 > length - 8 - at)
        return NULL;
    *tris = t, *quads = q;
    return geometry;
}

/* ---- the room's polygons, decoded once (scene_capture.h room_polygon) ---- */

extern uint32_t render_frame_serial(void) __attribute__((weak)); /* (none in rood-studio: compared at every call) */

/* One polygon's words (8 for a triangle, 10 for a quad): the first vertex and the deltas of the others from it, shifted by
 * the group's shift, each vertex 16 bits as the GTE takes it; the colours, texel coordinates, page, palette and code. */
static void decode_polygon(const unsigned* poly, unsigned shift, int quad, room_polygon* out)
{
    const int base[3] = { (short)poly[0], (short)(poly[0] >> 16), (short)poly[1] };
    const signed char* d = (const signed char*)poly + 6;
    const signed char* deltas[4] = { NULL, d, d + 3, (const signed char*)(poly + 8) };
    unsigned colors[4] = { poly[3], poly[4], poly[5], quad ? poly[9] : 0 };
    unsigned uv[4] = { poly[6], poly[7], (poly[4] >> 24) | ((poly[5] >> 24) << 8), quad ? (poly[8] >> 24) | ((poly[9] >> 24) << 8) : 0 };
    memset(out, 0, sizeof *out);
    for (int k = 0; k < (quad ? 4 : 3); k++) {
        for (int c = 0; c < 3; c++)
            out->v[k][c] = (int16_t)(base[c] + (k ? (int)((unsigned)(int)deltas[k][c] << shift) : 0));
        out->rgb[k][0] = colors[k] & 0xff;
        out->rgb[k][1] = (colors[k] >> 8) & 0xff;
        out->rgb[k][2] = (colors[k] >> 16) & 0xff;
        out->uv[k][0] = uv[k] & 0xff;
        out->uv[k][1] = (uv[k] >> 8) & 0xff;
    }
    out->texture = room_texture_make(poly[7] >> 16, poly[6] >> 16);
    out->blend = (uint8_t)room_texture_blend_of(poly[7] >> 16);
    out->code = (uint8_t)(poly[3] >> 24);
    out->quad = (uint8_t)quad;
}
typedef struct {
    unsigned offset, shift, first, tris, quads;
    size_t words; /* its words' place in the table's copy */
} polygon_run;
typedef struct {
    const void* data;
    unsigned generation, signature;
    uint32_t used;
    polygon_run* runs;
    int run_count;
    room_polygon* polygons;
    unsigned* words; /* the geometry blocks' words as decoded */
    uint32_t checked; /* the frame (render_frame_serial) they were last compared with the block's */
} polygon_table;
enum { POLYGON_TABLES = 4 }; /* the room, the trigger marker's quad, the studio's stage, one more */
static polygon_table polygon_tables[POLYGON_TABLES];
static unsigned polygon_generation;
static uint32_t polygon_clock;
static void table_free(polygon_table* t)
{
    free(t->runs);
    free(t->polygons);
    free(t->words);
    memset(t, 0, sizeof *t);
}
void pc_room_polygons_forget(const void* data)
{
    for (int i = 0; i < POLYGON_TABLES; i++)
        if (polygon_tables[i].data == data && data)
            table_free(&polygon_tables[i]);
}
/* Every geometry block the block's groups name, decoded (once per block and shift). */
static int table_build(polygon_table* t, const void* data)
{
    const unsigned char* bytes = data;
    unsigned count = *(const unsigned*)bytes, length = 0;
    if (!count || count > ROOM_GROUPS_MAX)
        return 0;
    int bounded = live_block(&length) == bytes; /* the game's room: its size is known */
    polygon_run* runs = calloc(count, sizeof *runs);
    if (!runs)
        return 0;
    int run_count = 0;
    unsigned total = 0;
    size_t words = 0;
    for (unsigned g = 0; g < count; g++) {
        const unsigned char* group = bytes + 4 + g * 0x40;
        unsigned offset = *(const unsigned*)(group + 0x1c), shift = *(const unsigned*)group & 0x800 ? 0 : 3, tris, quads;
        const unsigned* geometry = bounded ? pc_room_group_geometry(bytes, length, g, &tris, &quads) : (const unsigned*)(bytes + offset);
        if (!geometry || (offset & 3))
            continue;
        tris = geometry[0], quads = geometry[1];
        if (tris > 65535 || quads > 65535 || tris + quads > 32767)
            continue;
        int seen = 0;
        for (int r = 0; r < run_count && !seen; r++)
            seen = runs[r].offset == offset && runs[r].shift == shift;
        if (seen)
            continue;
        runs[run_count++] = (polygon_run) { offset, shift, total, tris, quads, words };
        words += 2 + (size_t)tris * 8 + (size_t)quads * 10;
        total += tris + quads;
    }
    room_polygon* polygons = malloc((size_t)(total ? total : 1) * sizeof *polygons);
    unsigned* copy = malloc((words ? words : 1) * sizeof *copy);
    if (!polygons || !copy) {
        free(runs);
        free(polygons);
        free(copy);
        return 0;
    }
    for (int r = 0; r < run_count; r++) {
        memcpy(copy + runs[r].words, bytes + runs[r].offset, (2 + (size_t)runs[r].tris * 8 + (size_t)runs[r].quads * 10) * sizeof *copy);
        const unsigned* poly = (const unsigned*)(bytes + runs[r].offset) + 2;
        for (unsigned i = 0; i < runs[r].tris + runs[r].quads; i++) {
            int quad = i >= runs[r].tris;
            room_polygon* out = &polygons[runs[r].first + i];
            decode_polygon(poly, runs[r].shift, quad, out);
            out->offset = (uint32_t)((const unsigned char*)poly - bytes);
            poly += quad ? 10 : 8;
        }
    }
    t->data = data;
    t->runs = runs;
    t->run_count = run_count;
    t->polygons = polygons;
    t->words = copy;
    t->checked = render_frame_serial ? render_frame_serial() : 0;
    t->generation = ++polygon_generation;
    return 1;
}
/* The group records' geometry blocks and shifts, hashed: a table whose block still hashes the same has every geometry block of
 * it (a geometry offset it lacks is no block's). */
static unsigned groups_signature(const unsigned char* bytes)
{
    unsigned count = *(const unsigned*)bytes, hash = count * 2654435761u;
    for (unsigned g = 0; g < count && g < ROOM_GROUPS_MAX; g++) {
        const unsigned char* group = bytes + 4 + g * 0x40;
        hash = (hash ^ *(const unsigned*)(group + 0x1c) ^ (*(const unsigned*)group & 0x800)) * 16777619u;
    }
    return hash;
}
const room_polygon* pc_room_polygons(const void* data, unsigned offset, unsigned shift, unsigned* tris, unsigned* quads,
    unsigned* generation)
{
    if (!data)
        return NULL;
    polygon_table* t = NULL;
    for (int i = 0; i < POLYGON_TABLES && !t; i++)
        if (polygon_tables[i].data == data)
            t = &polygon_tables[i];
    /* Once a frame the table's words are compared with the block's: another room loaded where the last one was, a save state
     * put back, the texture ids offset in place as a room loads. (The comparison room_native.c made of each mesh's words
     * every frame, made once.) */
    uint32_t serial = render_frame_serial ? render_frame_serial() : 0;
    if (t && (!render_frame_serial || t->checked != serial)) {
        t->checked = serial;
        int same = groups_signature(data) == t->signature;
        for (int r = 0; same && r < t->run_count; r++)
            same = !memcmp((const unsigned char*)data + t->runs[r].offset, t->words + t->runs[r].words,
                (2 + (size_t)t->runs[r].tris * 8 + (size_t)t->runs[r].quads * 10) * sizeof *t->words);
        if (!same)
            table_free(t);
        if (!same)
            t = NULL;
    }
    for (int pass = 0; pass < 2; pass++) {
        if (t) {
            for (int r = 0; r < t->run_count; r++) {
                const polygon_run* run = &t->runs[r];
                if (run->offset != offset || run->shift != shift)
                    continue;
                t->used = ++polygon_clock;
                *tris = run->tris, *quads = run->quads;
                if (generation)
                    *generation = t->generation;
                return t->polygons + run->first;
            }
            if (pass || groups_signature(data) == t->signature)
                return NULL;
            table_free(t);
        } else {
            for (int i = 0; i < POLYGON_TABLES; i++) {
                if (!polygon_tables[i].data) {
                    t = &polygon_tables[i];
                    break;
                }
                if (!t || polygon_tables[i].used < t->used)
                    t = &polygon_tables[i];
            }
            table_free(t);
        }
        if (!table_build(t, data))
            return NULL;
        t->signature = groups_signature(data);
        t->used = ++polygon_clock;
    }
    return NULL;
}

/* Each group's place when it was captured (world = rotation * local + position), for the groups the room's data moves:
 * where they are now against it (pc_scene_group_motion). */
static float captured_rotation[ROOM_GROUPS_MAX][3][3], captured_position[ROOM_GROUPS_MAX][3];
static uint8_t captured_moving[ROOM_GROUPS_MAX], captured_tinted[ROOM_GROUPS_MAX];
static unsigned captured_tint; /* pc_room_tint_signature as the triangles' colours have it */
static unsigned captured_groups;
static void group_place(const unsigned char* group, float rotation[3][3], float position[3])
{
    const int* at = (const int*)(group + 4);
    const int* angles = (const int*)(group + 0x10);
    pc_svector turn = { (short)angles[0], (short)angles[1], (short)angles[2], 0 };
    pc_matrix m;
    rotation_yxz(&turn, &m);
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++)
            rotation[r][c] = m.m[r][c] / 4096.0f;
        position[r] = (float)at[r];
    }
}
int pc_scene_group_motion(unsigned group, float rotation[3][3], float translation[3])
{
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++)
            rotation[r][c] = r == c;
        translation[r] = 0;
    }
    const unsigned char* live = pc_scene_room_data();
    if (!live || group >= captured_groups || !captured_moving[group])
        return 0;
    float now[3][3], position[3];
    group_place(live + 4 + group * 0x40, now, position);
    /* now * captured^-1 (a rotation's inverse is its transpose) */
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            rotation[r][c] = now[r][0] * captured_rotation[group][c][0] + now[r][1] * captured_rotation[group][c][1]
                           + now[r][2] * captured_rotation[group][c][2];
    for (int r = 0; r < 3; r++)
        translation[r] = position[r] - (rotation[r][0] * captured_position[group][0] + rotation[r][1] * captured_position[group][1]
                                        + rotation[r][2] * captured_position[group][2]);
    return 1;
}
int pc_scene_motions(uint16_t groups[], float motion[][12], int max, unsigned* signature)
{
    unsigned sig = 2166136261u ^ (unsigned)scene_serial;
    int n = 0;
    for (unsigned g = 0; g < captured_groups && n < max; g++) {
        float r[3][3], t[3];
        if (!captured_moving[g] || !pc_scene_group_motion(g, r, t))
            continue;
        groups[n] = (uint16_t)g;
        for (int k = 0; k < 3; k++) {
            motion[n][k * 4] = r[k][0], motion[n][k * 4 + 1] = r[k][1], motion[n][k * 4 + 2] = r[k][2];
            motion[n][k * 4 + 3] = t[k];
        }
        sig = (sig ^ g) * 16777619u;
        for (int k = 0; k < 12; k++) {
            unsigned bits;
            memcpy(&bits, &motion[n][k], sizeof bits);
            sig = (sig ^ bits) * 16777619u;
        }
        n++;
    }
    *signature = sig;
    return n;
}
void pc_scene_moved_point(unsigned group, const float in[3], float out[3])
{
    float r[3][3], t[3];
    if (!pc_scene_group_motion(group, r, t)) {
        memcpy(out, in, 3 * sizeof *out);
        return;
    }
    float p[3] = { in[0], in[1], in[2] };
    for (int k = 0; k < 3; k++)
        out[k] = r[k][0] * p[0] + r[k][1] * p[1] + r[k][2] * p[2] + t[k];
}

/* Called by vs_render_drawRoomGeometry with the room geometry block before it is drawn. */
void pc_scene_room(const void* data)
{
    const unsigned char* bytes = data;
    unsigned length = 0;
    if (!data || live_block(&length) != bytes)
        return; /* not the game's loaded room block */
    unsigned count = *(const unsigned*)bytes, sig = signature(bytes);
    if (data == captured_data && sig == captured_signature && length == captured_length) {
        /* A moving platform's frozen tint (red and green swapped) is a change of its triangles' colours alone: no new
         * capture (its serial stays, so nothing built from the capture is rebuilt for a blink). */
        unsigned tint = pc_room_tint_signature ? pc_room_tint_signature() : 0;
        if (tint == captured_tint)
            return;
        captured_tint = tint;
        for (unsigned g = 0; g < captured_groups; ++g) {
            unsigned tris, quads;
            const unsigned* geometry = captured_moving[g] ? pc_room_group_geometry(bytes, length, g, &tris, &quads) : NULL;
            int tinted = geometry && pc_room_block_tinted && pc_room_block_tinted((unsigned)((const unsigned char*)geometry - bytes));
            if (!geometry || tinted == captured_tinted[g])
                continue;
            captured_tinted[g] = (uint8_t)tinted;
            for (int i = 0; i < triangle_count; ++i)
                if (triangles[i].group == g)
                    for (int j = 0; j < 3; ++j) {
                        uint8_t red = triangles[i].vertex[j].rgb[0];
                        triangles[i].vertex[j].rgb[0] = triangles[i].vertex[j].rgb[1];
                        triangles[i].vertex[j].rgb[1] = red;
                    }
        }
        return;
    }
    captured_tint = pc_room_tint_signature ? pc_room_tint_signature() : 0;
    pc_room_polygons_forget(data); /* a new block, or the same memory holding another room: decoded again */
    captured_data = data;
    captured_signature = sig;
    captured_length = length;
    captured_groups = count < ROOM_GROUPS_MAX ? count : ROOM_GROUPS_MAX;
    memset(captured_moving, 0, sizeof captured_moving);
    memset(captured_tinted, 0, sizeof captured_tinted);
    triangle_count = 0;
    ++scene_serial;
    int bad = 0;
    for (unsigned g = 0; g < count; ++g) {
        const unsigned char* group = bytes + 4 + g * 0x40;
        unsigned flags = *(const unsigned*)group;
        if (flags & 0x500) /* disabled, or a camera-facing plane */
            continue;
        const int* position = (const int*)(group + 4);
        const int* angles = (const int*)(group + 0x10);
        pc_svector rotation = { (short)angles[0], (short)angles[1], (short)angles[2], 0 };
        pc_matrix world;
        rotation_yxz(&rotation, &world);
        unsigned shift = flags & 0x800 ? 0 : 3;
        unsigned tris, quads, offset = *(const unsigned*)(group + 0x1c);
        const unsigned* geometry = pc_room_group_geometry(bytes, length, g, &tris, &quads);
        const room_polygon* polygon = geometry ? pc_room_polygons(bytes, offset, shift, &tris, &quads, NULL) : NULL;
        if (!polygon) {
            ++bad;
            continue;
        }
        int tinted = pc_room_block_tinted && pc_room_block_tinted(offset);
        int moving = pc_room_group_moves && pc_room_group_moves(g);
        if (g < ROOM_GROUPS_MAX) {
            captured_moving[g] = (uint8_t)moving;
            captured_tinted[g] = (uint8_t)tinted;
            group_place(group, captured_rotation[g], captured_position[g]);
        }
        for (unsigned i = 0; i < tris + quads; ++i, ++polygon) {
            int quad = polygon->quad;
            scene_vertex v[4];
            for (int j = 0; j < (quad ? 4 : 3); ++j) {
                for (int r = 0; r < 3; ++r)
                    v[j].position[r] = (world.m[r][0] * (float)polygon->v[j][0]
                                           + world.m[r][1] * (float)polygon->v[j][1]
                                           + world.m[r][2] * (float)polygon->v[j][2])
                                           / 4096.0f
                                     + (float)position[r];
                v[j].rgb[tinted] = polygon->rgb[j][0];
                v[j].rgb[!tinted] = polygon->rgb[j][1];
                v[j].rgb[2] = polygon->rgb[j][2];
                v[j].u = polygon->uv[j][0];
                v[j].v = polygon->uv[j][1];
            }
            scene_triangle t;
            t.texture = polygon->texture;
            t.blend = polygon->blend;
            t.group = (uint16_t)g;
            t.flags = flags;
            t.code = polygon->code;
            t.quad = quad ? 1 : 0;
            t.moving = (uint8_t)moving;
            t.polygon = polygon->offset;
            t.vertex[0] = v[0], t.vertex[1] = v[1], t.vertex[2] = v[2];
            add_triangle(&t);
            if (quad) {
                t.quad = 2;
                t.vertex[0] = v[1], t.vertex[1] = v[3], t.vertex[2] = v[2];
                add_triangle(&t);
            }
        }
    }
    if (bad)
        fprintf(stderr, "[scene] %d room groups outside the %u-byte block left out\n", bad, length);
    fprintf(stderr, "[scene] room geometry captured: %d triangles\n", triangle_count);
    if (getenv("ROOD_SCENE_DEBUG")) {
        const pc_matrix* cam = (const pc_matrix*)PC_VIEW_MATRIX;
        for (unsigned g = 0; g < count && g < 3; ++g) {
            const unsigned char* group = bytes + 4 + g * 0x40;
            const pc_matrix* actual = (const pc_matrix*)(group + 0x20);
            const int* position = (const int*)(group + 4);
            const int* angles = (const int*)(group + 0x10);
            fprintf(stderr, "[scene] group %u flags %08x pos %d %d %d ang %d %d %d\n", g,
                *(const unsigned*)group, position[0], position[1], position[2], angles[0], angles[1], angles[2]);
            fprintf(stderr, "[scene]   actual R %d %d %d / %d %d %d / %d %d %d T %d %d %d\n",
                actual->m[0][0], actual->m[0][1], actual->m[0][2], actual->m[1][0], actual->m[1][1],
                actual->m[1][2], actual->m[2][0], actual->m[2][1], actual->m[2][2], actual->t[0],
                actual->t[1], actual->t[2]);
            fprintf(stderr, "[scene]   camera R %d %d %d / %d %d %d / %d %d %d T %d %d %d\n",
                cam->m[0][0], cam->m[0][1], cam->m[0][2], cam->m[1][0], cam->m[1][1], cam->m[1][2],
                cam->m[2][0], cam->m[2][1], cam->m[2][2], cam->t[0], cam->t[1], cam->t[2]);
        }
    }
}

void pc_scene_studio_room(const void* data, unsigned length)
{
    if (!studio_room && !data)
        return;
    pc_room_polygons_forget(studio_room); /* the stage is rewritten in place */
    pc_room_polygons_forget(data);
    studio_room = data;
    studio_room_length = length;
    const void* room = live_block(&length);
    if (room)
        pc_scene_room(room);
}

void pc_scene_rebuild_room(void)
{
    unsigned length;
    const void* room = live_block(&length);
    if (room)
        pc_scene_room(room);
}

/* ---- animated UVs (room texture effects) ---- */

static int* animated; /* triangle indices */
static int animated_count, animated_capacity, animated_scene = -1, uv_serial;
static unsigned animated_generation;
/* Once per game frame (room_effects.c, after its update): the UVs of the
 * triangles whose polygons an effect moves, as drawn. Once the effect has
 * stepped, its offset (overrides included) on its base UVs; before, the
 * polygon's own UVs, as captured. */
void pc_scene_uv_refresh(void)
{
    int count = 0;
    const pc_uv_effect* effects = pc_uv_effects(&count);
    if (!pc_scene_room_data())
        return; /* no room loaded, or the loaded one not captured yet */
    unsigned generation = pc_uv_effects_generation();
    if (animated_scene != scene_serial || animated_generation != generation) {
        animated_scene = scene_serial;
        animated_generation = generation;
        animated_count = 0;
        for (int i = 0; count && i < triangle_count; i++) {
            int hit = 0;
            for (int e = 0; e < count && !hit; e++)
                hit = effects[e].polygon == triangles[i].polygon;
            if (!hit)
                continue;
            if (animated_count == animated_capacity) {
                int capacity = animated_capacity ? animated_capacity * 2 : 64;
                int* grown = realloc(animated, (size_t)capacity * sizeof *grown);
                if (!grown)
                    break;
                animated = grown;
                animated_capacity = capacity;
            }
            animated[animated_count++] = i;
        }
    }
    int changed = 0;
    for (int n = 0; n < animated_count; n++) {
        scene_triangle* t = &triangles[animated[n]];
        const pc_uv_effect* x = NULL;
        for (int e = 0; e < count && !x; e++)
            if (effects[e].polygon == t->polygon)
                x = &effects[e];
        if (!x)
            continue;
        /* the triangle's corners in the polygon (a quad's second half: 1, 3, 2) */
        static const int corners[3][3] = { { 0, 1, 2 }, { 0, 1, 2 }, { 1, 3, 2 } };
        if (t->polygon > captured_length - (t->quad ? 0x28 : 0x20))
            continue; /* (captured from inside the block: never) */
        static const int u_byte[4] = { 0x18, 0x1c, 0x13, 0x23 }, v_byte[4] = { 0x19, 0x1d, 0x17, 0x27 };
        const unsigned char* p = (const unsigned char*)captured_data + t->polygon; /* its own UVs (nothing writes them) */
        for (int j = 0; j < 3; j++) {
            int k = corners[t->quad < 3 ? t->quad : 0][j];
            uint8_t u = x->stepped ? (uint8_t)(x->u[k] + x->offset[0]) : p[u_byte[k]];
            uint8_t v = x->stepped ? (uint8_t)(x->v[k] + x->offset[1]) : p[v_byte[k]];
            if (t->vertex[j].u != u || t->vertex[j].v != v) {
                t->vertex[j].u = u, t->vertex[j].v = v;
                changed = 1;
            }
        }
    }
    uv_serial += changed;
}
const int* pc_scene_animated(int* count)
{
    PC_PRESENT_GUARD("pc_scene_animated");
    *count = animated_scene == scene_serial ? animated_count : 0;
    return animated;
}
int pc_scene_uv_serial(void) { PC_PRESENT_GUARD("pc_scene_uv_serial"); return uv_serial; }
int pc_scene_triangle_at(const float p[3], float slack)
{
    int best = -1;
    float best_d = slack;
    for (int i = 0; i < triangle_count; i++) {
        const float *a = triangles[i].vertex[0].position, *b = triangles[i].vertex[1].position,
                    *c = triangles[i].vertex[2].position;
        float e0[3], e1[3], q[3], n[3];
        for (int k = 0; k < 3; k++)
            e0[k] = b[k] - a[k], e1[k] = c[k] - a[k], q[k] = p[k] - a[k];
        n[0] = e0[1] * e1[2] - e0[2] * e1[1];
        n[1] = e0[2] * e1[0] - e0[0] * e1[2];
        n[2] = e0[0] * e1[1] - e0[1] * e1[0];
        float nn = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
        if (nn <= 0)
            continue;
        float d = fabsf(q[0] * n[0] + q[1] * n[1] + q[2] * n[2]) / sqrtf(nn);
        if (d > best_d)
            continue;
        /* barycentric inside test (a little slack at the edges) */
        float d00 = e0[0] * e0[0] + e0[1] * e0[1] + e0[2] * e0[2], d01 = e0[0] * e1[0] + e0[1] * e1[1] + e0[2] * e1[2];
        float d11 = e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2], d20 = q[0] * e0[0] + q[1] * e0[1] + q[2] * e0[2];
        float d21 = q[0] * e1[0] + q[1] * e1[1] + q[2] * e1[2], den = d00 * d11 - d01 * d01;
        if (den == 0)
            continue;
        float v = (d11 * d20 - d01 * d21) / den, w = (d00 * d21 - d01 * d20) / den;
        if (v < -0.02f || w < -0.02f || v + w > 1.02f)
            continue;
        best = i, best_d = d;
    }
    return best;
}

/* A mark and a save state keep the camera of their moment (state_rewind.c, snapshot.c CHUNK_CAMERA): a restore puts it back (the frame it
 * lands in sets it only later; a screen that draws no world, the Map, sets none). */
typedef struct {
    float rotation[3][3], translation[3], h, ofx, ofy;
    unsigned facing;
    int valid;
} camera_state;
int pc_scene_camera_state_size(void) { return (int)sizeof(camera_state); }
void pc_scene_camera_state_save(void* out)
{
    camera_state s = { .h = camera_h, .ofx = camera_ofx, .ofy = camera_ofy, .facing = camera_facing, .valid = camera_valid };
    memcpy(s.rotation, camera_rotation, sizeof s.rotation);
    memcpy(s.translation, camera_translation, sizeof s.translation);
    memcpy(out, &s, sizeof s);
}
void pc_scene_camera_state_load(const void* in)
{
    camera_state s;
    memcpy(&s, in, sizeof s);
    memcpy(camera_rotation, s.rotation, sizeof s.rotation);
    memcpy(camera_translation, s.translation, sizeof s.translation);
    camera_h = s.h, camera_ofx = s.ofx, camera_ofy = s.ofy, camera_facing = s.facing, camera_valid = s.valid;
}

/* Called each frame with the camera view matrix (0x1F800014) in effect. */
void pc_scene_camera(const void* view)
{
    const pc_matrix* m = view;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c)
            camera_rotation[r][c] = m->m[r][c] / 4096.0f;
        camera_translation[r] = (float)m->t[r];
    }
    camera_h = (float)((unsigned)vs_gte_screen_current().h & 0xffff);
    camera_ofx = pc_gte_view_ofx(); /* widescreen: as narrowed (PsyX_GTE.cpp) */
    camera_ofy = vs_gte_screen_current().ofy / 65536.0f;
    camera_valid = 1;
    camera_facing = PC_VIEW_FACING;
}

/* ---- queries (RPC, light estimation, renderer) ---- */

int pc_scene_triangles(void) { return triangle_count; }
/* The room data block last captured (the native room draws only it), while
 * it is still the game's loaded room (scene_capture.h). */
const void* pc_scene_room_block(unsigned* length)
{
    PC_PRESENT_GUARD("pc_scene_room_block");
    unsigned live_length = 0;
    const void* live = live_block(&live_length);
    if (!captured_data || live != captured_data || live_length != captured_length)
        return NULL;
    if (length)
        *length = captured_length;
    return captured_data;
}
const void* pc_scene_room_data(void) { return pc_scene_room_block(NULL); }
const scene_triangle* pc_scene_triangle_data(int* count)
{
    PC_PRESENT_GUARD("pc_scene_triangle_data");
    *count = triangle_count;
    return triangles;
}
/* World-space positions, 9 floats per triangle, for shadow rendering; valid
 * until the next room capture (compare pc_scene_serial). */
const float* pc_scene_positions(int* count)
{
    if (pc_rt_on_thread()) {
        pc_render_guard_refuse("[scene] error: live shadow positions called from the renderer thread (refused)\n");
        *count = 0;
        return NULL;
    }
    static float* positions;
    static int positions_serial = -1, capacity, opaque;
    if (positions_serial != scene_serial) {
        if (triangle_count > capacity) {
            capacity = triangle_count;
            positions = realloc(positions, (size_t)capacity * 9 * sizeof(float));
        }
        /* Translucent surfaces (glows, glass) don't cast. */
        opaque = 0;
        for (int i = 0; positions && i < triangle_count; i++) {
            if (triangles[i].code & 2)
                continue;
            for (int j = 0; j < 3; j++)
                memcpy(positions + opaque * 9 + j * 3, triangles[i].vertex[j].position, 3 * sizeof(float));
            ++opaque;
        }
        positions_serial = scene_serial;
    }
    *count = positions ? opaque : 0;
    return positions;
}
/* While an interpolated frame is presented, its camera (gpu_hw.c). */
extern int pc_hw_replay_camera(float r[3][3], float t[3]) __attribute__((weak));
extern int pc_hw_replay_projection(float* h, float* ofx, float* ofy) __attribute__((weak));
/* The camera the presented picture was drawn with (gpu_hw.c): the game
 * shows each frame a frame after building it, so while the camera moves the
 * GTE camera captured here is ahead of the picture. */
extern int pc_hw_view_camera(float r[3][3], float t[3], float* h, float* ofx, float* ofy) __attribute__((weak));
/* The GTE camera of the frame the game is building (no overrides). */
int pc_scene_game_camera(float rotation[3][3], float translation[3], float* h, float* ofx, float* ofy)
{
    PC_PRESENT_GUARD("pc_scene_game_camera");
    if (!camera_valid)
        return 0;
    memcpy(rotation, camera_rotation, sizeof camera_rotation);
    memcpy(translation, camera_translation, sizeof camera_translation);
    *h = camera_h, *ofx = camera_ofx, *ofy = camera_ofy;
    return 1;
}
/* The camera of the picture being presented (or last presented): the one
 * its surfaces were drawn with, else (no native room) the replay's or the
 * game's. Lighting, path tracing and the editor reconstruct world positions
 * from the picture's depth through it. */
int pc_scene_camera_get(float rotation[3][3], float translation[3], float* h, float* ofx, float* ofy)
{
    PC_PRESENT_GUARD("pc_scene_camera_get");
    if (!pc_scene_game_camera(rotation, translation, h, ofx, ofy))
        return 0;
    if (pc_hw_view_camera && pc_hw_view_camera(rotation, translation, h, ofx, ofy))
        return 1;
    if (pc_hw_replay_camera)
        pc_hw_replay_camera(rotation, translation);
    if (pc_hw_replay_projection)
        pc_hw_replay_projection(h, ofx, ofy);
    return 1;
}
/* Inverse of a camera's 3x3 (its rows carry different scales: X is
 * stretched for the display's pixel aspect, so R^T / s^2 is not enough). */
int pc_scene_invert_camera(const float r[3][3], float inverse[3][3]);
static int invert_camera(const float r[3][3], float inverse[3][3])
{
    float c[3][3] = {
        { r[1][1] * r[2][2] - r[1][2] * r[2][1], r[0][2] * r[2][1] - r[0][1] * r[2][2], r[0][1] * r[1][2] - r[0][2] * r[1][1] },
        { r[1][2] * r[2][0] - r[1][0] * r[2][2], r[0][0] * r[2][2] - r[0][2] * r[2][0], r[0][2] * r[1][0] - r[0][0] * r[1][2] },
        { r[1][0] * r[2][1] - r[1][1] * r[2][0], r[0][1] * r[2][0] - r[0][0] * r[2][1], r[0][0] * r[1][1] - r[0][1] * r[1][0] },
    };
    float det = r[0][0] * c[0][0] + r[0][1] * c[1][0] + r[0][2] * c[2][0];
    if (fabsf(det) < 1e-9f)
        return 0;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            inverse[i][j] = c[i][j] / det;
    return 1;
}
int pc_scene_invert_camera(const float r[3][3], float inverse[3][3]) { return invert_camera(r, inverse); } /* (present_header.c) */
int pc_scene_camera_inverse(float inverse[3][3])
{
    PC_PRESENT_GUARD("pc_scene_camera_inverse");
    float r[3][3], t[3], h, ofx, ofy;
    return pc_scene_camera_get(r, t, &h, &ofx, &ofy) && invert_camera(r, inverse);
}
/* The game camera's inverse and projection (GTE drawing as it happens:
 * packets are unprojected with the camera in effect). */
int pc_scene_game_inverse(float inverse[3][3]) { PC_PRESENT_GUARD("pc_scene_game_inverse"); return camera_valid && invert_camera(camera_rotation, inverse); }
int pc_scene_game_projection(float* h, float* ofx, float* ofy)
{
    PC_PRESENT_GUARD("pc_scene_game_projection");
    if (!camera_valid || camera_h <= 0)
        return 0;
    *h = camera_h, *ofx = camera_ofx, *ofy = camera_ofy;
    return 1;
}
int pc_scene_projection(float* h, float* ofx, float* ofy)
{
    PC_PRESENT_GUARD("pc_scene_projection");
    float r[3][3], t[3];
    if (!camera_valid || camera_h <= 0)
        return 0;
    return pc_scene_camera_get(r, t, h, ofx, ofy);
}
int pc_scene_serial(void) { PC_PRESENT_GUARD("pc_scene_serial"); return scene_serial; }
void pc_scene_bounds(float lo[3], float hi[3])
{
    PC_PRESENT_GUARD("pc_scene_bounds");
    /* Cached per capture: the present passes ask every frame. */
    static float cached_lo[3], cached_hi[3];
    static int cached_serial = -1, cached_count = -1;
    if (cached_serial != scene_serial || cached_count != triangle_count) {
        for (int k = 0; k < 3; ++k)
            cached_lo[k] = triangle_count ? 1e30f : 0, cached_hi[k] = triangle_count ? -1e30f : 0;
        for (int i = 0; i < triangle_count; ++i)
            for (int j = 0; j < 3; ++j)
                for (int k = 0; k < 3; ++k) {
                    float p = triangles[i].vertex[j].position[k];
                    cached_lo[k] = p < cached_lo[k] ? p : cached_lo[k];
                    cached_hi[k] = p > cached_hi[k] ? p : cached_hi[k];
                }
        cached_serial = scene_serial, cached_count = triangle_count;
    }
    for (int k = 0; k < 3; ++k)
        lo[k] = cached_lo[k], hi[k] = cached_hi[k];
}
/* The room's main floor height (world y, y down): of its level faces, the
 * height (in 8-unit bins) that has the most area. The ground fog lies on
 * it (atmosphere.cpp). Returns 0 without a captured room. */
int pc_scene_floor(float* y)
{
    static float cached;
    static int cached_serial = -1, cached_count = -1, cached_ok;
    if (cached_serial != scene_serial || cached_count != triangle_count) {
        enum { BINS = 1024 };
        static float area[BINS];
        float lo[3], hi[3];
        pc_scene_bounds(lo, hi);
        memset(area, 0, sizeof area);
        float bin = 8.0f;
        for (int i = 0; i < triangle_count; ++i) {
            const float *a = triangles[i].vertex[0].position, *b = triangles[i].vertex[1].position,
                        *c = triangles[i].vertex[2].position;
            float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
            float n[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };
            float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len < 1e-3f || fabsf(n[1]) < 0.9f * len)
                continue; /* not level */
            int k = (int)(((a[1] + b[1] + c[1]) / 3.0f - lo[1]) / bin);
            if (k >= 0 && k < BINS)
                area[k] += len * 0.5f;
        }
        int best = -1;
        for (int k = 0; k < BINS; ++k)
            if (area[k] > 0 && (best < 0 || area[k] > area[best]))
                best = k;
        cached_ok = best >= 0;
        cached = cached_ok ? fminf(lo[1] + (best + 1) * bin, hi[1]) : 0; /* the bin's lower edge (larger y) */
        cached_serial = scene_serial, cached_count = triangle_count;
    }
    *y = cached;
    return cached_ok;
}
/* The floor seen from above (scene_capture.h). Up-facing: the room's
 * polygons wind one way seen from their front (b - a) x (c - a) has +y (y
 * down) on a floor seen from above, -y on a ceiling or an arch's underside;
 * a room whose level faces all wind the other way takes them all. */
/* atmosphere.cpp: room settings haze_interior, haze_interior_fill, haze_interior_slope */
extern float pc_haze_interior __attribute__((weak)), pc_haze_interior_fill __attribute__((weak)),
    pc_haze_interior_slope __attribute__((weak));
static int floor_fill(void)
{
    int n = &pc_haze_interior_fill ? (int)lroundf(pc_haze_interior_fill) : 1;
    return n < 0 ? 0 : n > 4 ? 4 : n;
}
/* The steepest up-facing face that still counts as floor (degrees; level faces always do). */
static int floor_slope(void)
{
    int d = &pc_haze_interior_slope ? (int)lroundf(pc_haze_interior_slope) : 60;
    return d < 37 ? 37 : d > 89 ? 89 : d;
}
/* Black shells leave the grid only with the interior on (off: the old grid exactly). */
static int floor_shells_out(void) { return &pc_haze_interior ? pc_haze_interior > 0.5f : 1; }
/* A triangle drawn black whatever its texture: every vertex colour 0 and not
 * a raw texture (room_native.c group_is_black's test). */
static int black_triangle(const scene_triangle* t)
{
    if (t->code & 1)
        return 0;
    for (int j = 0; j < 3; ++j)
        if (t->vertex[j].rgb[0] || t->vertex[j].rgb[1] || t->vertex[j].rgb[2])
            return 0;
    return 1;
}
enum { FLOOR_N = PC_SCENE_FLOOR_GRID };
static float floor_heights[FLOOR_N * FLOOR_N], floor_corner[2], floor_cell[2];
static unsigned char floor_cells[FLOOR_N * FLOOR_N];
static int floor_serial = -1, floor_count = -1, floor_key = -1, floor_ok;
/* Per room group: 1 when any of its captured triangles is not black (a black
 * shell: every one is, room_native.c group_is_black). */
static unsigned char floor_group_lit[65536];
static void floor_mark(int at, float y, int level, float* lowest, unsigned char* has, unsigned char* occupied)
{
    occupied[at] = 1;
    if (level && (!has[at] || y > lowest[at]))
        lowest[at] = y, has[at] = 1;
}
/* The cells whose centre the triangle covers, and the cells of its corners and centroid. */
static void floor_raster(const float* a, const float* b, const float* c, const float lo[3], int level, float* lowest,
    unsigned char* has, unsigned char* occupied)
{
    float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
    float y = (a[1] + b[1] + c[1]) / 3.0f;
    float px[4] = { a[0], b[0], c[0], (a[0] + b[0] + c[0]) / 3 }, pz[4] = { a[2], b[2], c[2], (a[2] + b[2] + c[2]) / 3 };
    int i0 = FLOOR_N, i1 = -1, j0 = FLOOR_N, j1 = -1;
    for (int k = 0; k < 4; ++k) {
        int i = (int)((px[k] - lo[0]) / floor_cell[0]), j = (int)((pz[k] - lo[2]) / floor_cell[1]);
        i = i < 0 ? 0 : i >= FLOOR_N ? FLOOR_N - 1 : i, j = j < 0 ? 0 : j >= FLOOR_N ? FLOOR_N - 1 : j;
        i0 = i < i0 ? i : i0, i1 = i > i1 ? i : i1, j0 = j < j0 ? j : j0, j1 = j > j1 ? j : j1;
        floor_mark(j * FLOOR_N + i, y, level, lowest, has, occupied);
    }
    float area2 = u[0] * v[2] - u[2] * v[0]; /* twice the signed area in x, z */
    if (fabsf(area2) < 1e-6f)
        return;
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            float x = lo[0] + (i + 0.5f) * floor_cell[0] - a[0], z = lo[2] + (j + 0.5f) * floor_cell[1] - a[2];
            float s = (x * v[2] - z * v[0]) / area2, r = (u[0] * z - u[2] * x) / area2;
            if (s < 0 || r < 0 || s + r > 1)
                continue;
            floor_mark(j * FLOOR_N + i, y, level, lowest, has, occupied);
        }
}
static void floor_update(void)
{
    int fill = floor_fill(), slope = floor_slope(), shells_out = floor_shells_out();
    int key = fill | slope << 4 | shells_out << 12;
    if (floor_serial == scene_serial && floor_count == triangle_count && floor_key == key)
        return;
    floor_serial = scene_serial, floor_count = triangle_count, floor_key = key;
    float steepest = fminf(cosf(slope * 3.14159265f / 180.0f), 0.8f);
    if (shells_out) {
        memset(floor_group_lit, 0, sizeof floor_group_lit);
        for (int t = 0; t < triangle_count; ++t)
            if (!black_triangle(&triangles[t]))
                floor_group_lit[triangles[t].group] = 1;
    }
    float lo[3], hi[3];
    pc_scene_bounds(lo, hi);
    floor_corner[0] = lo[0], floor_corner[1] = lo[2];
    floor_cell[0] = fmaxf((hi[0] - lo[0]) / FLOOR_N, 1.0f), floor_cell[1] = fmaxf((hi[2] - lo[2]) / FLOOR_N, 1.0f);
    static float lowest[FLOOR_N * FLOOR_N];
    static unsigned char has[FLOOR_N * FLOOR_N], occupied[FLOOR_N * FLOOR_N];
    float up_area = 0, all_area = 0;
    for (int pass = 0; pass < 2; ++pass) {
        /* pass 0 counts the level faces; pass 1 rasterises (up-facing only, unless almost none are) */
        int up_only = pass == 1 && up_area > all_area * 0.05f;
        memset(has, 0, sizeof has);
        memset(occupied, 0, sizeof occupied);
        for (int t = 0; t < triangle_count; ++t) {
            const float *a = triangles[t].vertex[0].position, *b = triangles[t].vertex[1].position,
                        *c = triangles[t].vertex[2].position;
            float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
            float n[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };
            float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len < 1e-3f || fabsf(n[1]) < steepest * len)
                continue; /* a wall */
            if (shells_out && !floor_group_lit[triangles[t].group])
                continue; /* the void's black shell (a group all black; a black face in a lit group counts) */
            int level = fabsf(n[1]) >= 0.8f * len; /* stairs' treads and gentle slopes are */
            if (pass == 0) {
                if (level)
                    all_area += len, up_area += n[1] > 0 ? len : 0;
                continue;
            }
            if (up_only && n[1] <= 0)
                continue;
            floor_raster(a, b, c, lo, level, lowest, has, occupied);
        }
    }
    floor_ok = pc_floor_grid_finish(FLOOR_N, fill, lowest, has, occupied, floor_heights, floor_cells);
}
int pc_scene_floor_grid(float heights[PC_SCENE_FLOOR_GRID * PC_SCENE_FLOOR_GRID], float corner[2], float cell[2])
{
    floor_update();
    if (floor_ok) {
        memcpy(heights, floor_heights, sizeof floor_heights);
        corner[0] = floor_corner[0], corner[1] = floor_corner[1];
        cell[0] = floor_cell[0], cell[1] = floor_cell[1];
    }
    return floor_ok;
}
int pc_scene_floor_cells(unsigned char cells[PC_SCENE_FLOOR_GRID * PC_SCENE_FLOOR_GRID])
{
    floor_update();
    if (floor_ok)
        memcpy(cells, floor_cells, sizeof floor_cells);
    return floor_ok;
}
/* Wavefront OBJ with per-vertex colours (x y z r g b) and a comment header
 * carrying the camera; texture page and CLUT per face as comments. */
int pc_scene_dump(const char* path)
{
    FILE* f = fopen(path, "w");
    if (!f)
        return -1;
    fprintf(f, "# rood-boi scene capture serial %d, %d triangles\n", scene_serial, triangle_count);
    if (camera_valid)
        fprintf(f,
            "# camera R %g %g %g %g %g %g %g %g %g T %g %g %g H %g OF %g %g\n",
            camera_rotation[0][0], camera_rotation[0][1], camera_rotation[0][2],
            camera_rotation[1][0], camera_rotation[1][1], camera_rotation[1][2],
            camera_rotation[2][0], camera_rotation[2][1], camera_rotation[2][2],
            camera_translation[0], camera_translation[1], camera_translation[2], camera_h,
            camera_ofx, camera_ofy);
    for (int i = 0; i < triangle_count; ++i)
        for (int j = 0; j < 3; ++j) {
            const scene_vertex* v = &triangles[i].vertex[j];
            fprintf(f, "v %g %g %g %.4f %.4f %.4f\n", v->position[0], v->position[1],
                v->position[2], v->rgb[0] / 255.0, v->rgb[1] / 255.0, v->rgb[2] / 255.0);
        }
    for (int i = 0; i < triangle_count; ++i)
        fprintf(f, "f %d %d %d # tpage %04x clut %04x group %d flags %08x uv %d %d %d %d %d %d code %02x quad %d polygon %x\n", i * 3 + 1,
            i * 3 + 2, i * 3 + 3, scene_triangle_page_word(&triangles[i]), scene_triangle_palette_word(&triangles[i]), triangles[i].group, triangles[i].flags,
            triangles[i].vertex[0].u, triangles[i].vertex[0].v, triangles[i].vertex[1].u, triangles[i].vertex[1].v,
            triangles[i].vertex[2].u, triangles[i].vertex[2].v, triangles[i].code, triangles[i].quad, triangles[i].polygon);
    return fclose(f) ? -1 : 0;
}
