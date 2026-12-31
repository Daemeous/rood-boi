/* Cutaway walls in gameplay: the choice of how (gameplay_walls) and wall pieces (Native_Rendering.md "Wall pieces").
 *
 * gameplay_walls classic, the default, is the game's own cutaway (vs_render_drawRoomGeometry's facing mask, narrowed
 * by gameplay_walls_angle); the pieces below decide only with gameplay_walls cut or fade.
 *
 * The game hides every wall group whose facing mask lacks one of the game camera's three bits
 * (vs_render_drawRoomGeometry), whether or not the wall stands between the camera and Ashley: in rooms that
 * are not a simple box that cuts walls off to the side and opens the room onto the black outside. Here the
 * mask (narrowed by gameplay_walls_angle) only names the candidates; a wall is cut only while it is in the
 * way, and always whole:
 *
 * - pieces, once per room (the captured scene, scene_capture.c: world-space triangles on the room's integer
 *   vertices): groups the mask can cut (not floors, low byte 0xFF; not cut from every direction, low byte 0;
 *   not black shells, the alternate set, camera-facing planes or hidden by the room's flags) that share an edge
 *   join one piece when their masks are equal. A ledge, frame, trim or wall top is built with its wall's mask
 *   and so goes with it; two walls meeting at a corner face different directions, so the game gave them
 *   different masks and they stay apart;
 * - covers: a piece most of whose area lies flat (a roof, a ceiling, an overhang) is no piece: the game's mask decides
 *   it in every mode, so no mode draws a roof the original hides;
 * - mounts (build_mounts): a small piece hung on a wall (a lantern on its bracket, saws on a rack) shares no edge with
 *   it; it joins its wall's piece, or on a wall the mask never cuts goes while the eye is behind that wall's face;
 * - each frame the pieces the mask and the angle cut are the candidates. A candidate is in the way when a face
 *   of it lies, nearer than the subject, in the subject's screen
 *   region: Ashley's body, a capsule from his feet to his head widened by gameplay_walls_radius, and the battle
 *   camera's target and (gameplay_walls_see_enemies) the enemies the see-through window keeps clear. The faces
 *   are rasterised on the CPU into a coarse grid (80 x 60 cells over the 320 x 240 screen) as the game camera
 *   sees them;
 * - the play space: the floor within gameplay_walls_play_radius of Ashley's feet (low byte 0xFF, facing up, a
 *   storey up or down at most) is rasterised with its depth; a piece the mask cuts (whatever the angle) whose faces,
 *   nearer than that floor, cover more than gameplay_walls_play_share of it in view is in the way too (near blocks
 *   framing the view while Ashley stands free; walls beside the room hide little or none of it);
 * - a piece the mask cuts but the angle keeps is in the way too while it hides a subject's body itself (no
 *   clearance), or (zoomed in) while a face of it nearer than gameplay_walls_near covers the subject's region or the
 *   screen's middle. The faces tested are those drawn: a wall the mask cuts shows both (its inside where its outside
 *   would face the camera), never its dark outside (gameplay_walls_outside_shade);
 * - hysteresis per piece: in the way from the first frame, clear again after gameplay_walls_clear frames outside
 *   a region 1.3 times as wide; its drawn share fades out over gameplay_walls_fade_out game frames and in over
 *   gameplay_walls_fade_in (an ordered dither, render_instance.cut, or with gameplay_walls fade the
 *   see-through region's strength);
 * - a piece out of the way is drawn whole, solid, both faces but its dark outside (RENDER_SEE_SOLID; with
 *   gameplay_walls fade its back faces see-through in the window too); a piece in the way is left out whole
 *   or drawn see-through.
 *
 * Black shells are never drawn where the mask cuts them, at any angle. During event scripts (cutscenes), the
 * editor's free camera and first-person views the game's mask decides alone. The ray-traced scene already holds
 * every group. */
#define _POSIX_C_SOURCE 200809L
#include "view.h"
#include "gameplay_walls.h"
#include "dev_state.h"
#include "occlusion.h"
#include "scene_capture.h"
#include <math.h>
#include "view_state.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gte_value_core.h" /* vs_gte_screen_current: the projection the game set */
extern int pc_room_group_black(const void* data, unsigned index) __attribute__((weak));
extern const void* pc_scene_room_data(void) __attribute__((weak));
/* scene_submit.inc (battle builds): an event script runs; the battle
 * camera's target (weapon drawn, a target chosen). */
extern int pc_battle_event_running(void) __attribute__((weak));
extern int pc_battle_camera_target(int position[3]) __attribute__((weak));
extern int pc_occlusion_bodies(pc_occlusion_body* out, int max, int enemies) __attribute__((weak));

float pc_gameplay_walls_radius = 64; /* world units around Ashley's body */
float pc_gameplay_walls_near = 600; /* world units from the eye: near pieces over the subject or the middle */
float pc_gameplay_walls_play_radius = 768; /* world units around Ashley's feet: the floor that is the play space */
float pc_gameplay_walls_play_share = 0.04f; /* share of that floor in view a piece may hide and stay */
int pc_gameplay_walls_reference = 0; /* RPC only: the game's mask (and the angle) alone, no pieces */
int pc_gameplay_walls_outside_shade = 15; /* a wall's outside: every vertex colour channel at most this */
int pc_gameplay_walls = PC_WALLS_CLASSIC;
const char* const pc_gameplay_walls_names[PC_WALLS_MODES] = { "classic", "cut", "fade", "hole", "circle" };
float pc_gameplay_walls_see_radius = 150;
float pc_gameplay_walls_see_softness = 0.5f;
float pc_gameplay_walls_see_opacity = 0.2f;
float pc_gameplay_walls_see_whole = 0.35f; /* a piece in the way, whole, faded to this (1: only the window) */
int pc_gameplay_walls_see_style = PC_WALLS_SEE_SOFT;
const char* const pc_gameplay_walls_see_style_names[2] = { "soft", "dither" };
float pc_gameplay_walls_see_dither_scale = 1;
int pc_gameplay_walls_see_dither_noise = 0;
int pc_gameplay_walls_see_enemies = 1;
int pc_gameplay_walls_fade_out = 4; /* game frames to fade out */
int pc_gameplay_walls_fade_in = 7; /* game frames to fade in */
int pc_gameplay_walls_clear = 10; /* game frames clear before a piece stops being in the way */
float pc_gameplay_walls_angle = 45; /* the original mask's cut, narrowed: 45 the game's, 0 never */
float pc_gameplay_walls_mount_distance = 32; /* world units: a small piece this near a wall is mounted on it */
float pc_gameplay_walls_mount_size = 384; /* world units: a mount's largest extent at most */
float pc_gameplay_walls_mount_gap = 16; /* world units: a piece this near a surface below it stands on it */

typedef struct {
    short m[3][3];
    short pad;
    int t[3];
} gte_matrix;

#define MAX_GROUPS 4096
#define MAX_SUBJECTS 6
#define GRID_W 80
#define GRID_H 60
#define CELL 4.0f
#define NEAR_Z 16.0f
#define PLAY_MIN_CELLS 24 /* less play floor in view than this: the rule rests */

typedef struct {
    float shown, previous; /* drawn share (1 solid, 0 cut), last frame's */
    unsigned char occluding, candidate, masked, seen;
    unsigned char gone; /* a mount on a never-cut wall whose face looks away from the eye (the wall is not drawn) */
    unsigned short clear; /* frames in a row clear of the wide region */
    unsigned short focus_cells, near_cells, play_cells; /* this frame's cells (RPC room_groups) */
} piece_state;

/* The room's pieces (rebuilt when the room block or its capture changes). */
static const void* piece_data;
static unsigned piece_count_groups, piece_signature;
static int piece_serial = -1;
static short piece_of[MAX_GROUPS]; /* the group's piece, -1 none */
static unsigned piece_total;
/* Mounts (build_mounts): the group's anchor wall group (-1 none) and whether it is a mount joined into its anchor's
 * piece (it follows the piece; its own mask and faces decide nothing); per piece mounted on a never-cut wall that
 * wall's face (front: x . n + d > 0), has_face 0 none. */
static short mount_anchor[MAX_GROUPS];
static unsigned char mount_joined[MAX_GROUPS];
/* Covers (build_pieces): groups of a piece that lies flat (a roof, a ceiling, an overhang): no piece, the mask decides. */
static unsigned char group_cover[MAX_GROUPS];
static float piece_face[MAX_GROUPS][4];
static unsigned char piece_has_face[MAX_GROUPS];
static float built_mount[3]; /* the mount settings the pieces were built with */
static piece_state pieces[MAX_GROUPS];
static int state_fresh; /* the first frame in this room: no fades */
static int active_frame; /* pieces decided the latest frame */
static int see_frame; /* see-through cut walls apply to the latest frame */
/* The play space this frame: per grid cell the view depth of the nearest floor within gameplay_walls_play_radius
 * of Ashley (0 none), and how many cells hold it; per cell the last piece that counted it. */
static float play_z[GRID_W * GRID_H];
static int play_total;
static unsigned play_stamp[GRID_W * GRID_H], play_token;
extern int pc_vk_active __attribute__((weak));

static unsigned block_signature(const void* data, unsigned count)
{
    const unsigned* w = (const unsigned*)data;
    unsigned h = 2166136261u;
    for (unsigned i = 0; i < count; ++i)
        h = (h ^ w[1 + i * 16 + 7]) * 16777619u;
    return h ^ count;
}

static unsigned group_flags(const void* data, unsigned index)
{
    return *(const unsigned*)((const unsigned char*)data + 4 + index * 0x40);
}

/* A group the mask can cut and a piece may hold. */
static int piece_group(const void* data, unsigned index)
{
    unsigned flags = group_flags(data, index), mask = flags & 255;
    if (flags & (0x1100 | 0x8000 | 0x400) || mask == 0 || mask == 255)
        return 0;
    return !(pc_room_group_black && pc_room_group_black(data, index));
}

/* ---- the pieces ---- */

typedef struct {
    int a[3], b[3]; /* the edge's ends, welded (sorted) */
    unsigned short group;
} edge_t;

static int edge_order(const void* x, const void* y)
{
    const edge_t *p = (const edge_t*)x, *q = (const edge_t*)y;
    int c = memcmp(p->a, q->a, sizeof p->a);
    if (!c)
        c = memcmp(p->b, q->b, sizeof p->b);
    return c ? c : (int)p->group - (int)q->group;
}

static short parent[MAX_GROUPS];
static short find(short g)
{
    while (parent[g] != g)
        g = parent[g] = parent[parent[g]];
    return g;
}

static void weld(const float p[3], int out[3])
{
    for (int k = 0; k < 3; k++)
        out[k] = (int)lrintf(p[k]);
}

/* ---- mounts ----
 *
 * Things hung on a wall (a lantern on its bracket, saws on a rack) are groups of their own that touch the wall
 * without sharing an edge with it, so the edge weld leaves them apart and they would stand in the air where their
 * wall is cut. A mount is a small piece (gameplay_walls_mount_size) that stands on nothing (no surface within
 * gameplay_walls_mount_gap below its lowest points) and lies within gameplay_walls_mount_distance of a larger wall:
 * - of another piece: it joins that piece and is cut or faded with it (its own mask and faces then decide nothing);
 * - else of a wall the mask never cuts (low byte 0xFF), which is drawn only from its front: the piece keeps that
 *   wall's face, and while the eye is behind it (the wall not drawn) the mount goes too.
 * Only pieces mount: groups the game gave a cut mask. The rooms' furniture (benches, barrels, crates, a lantern
 * on a barrel) is built never cut and keeps its place. */

static float tri_area(const scene_triangle* t, float n[3])
{
    const float *a = t->vertex[0].position, *b = t->vertex[1].position, *c = t->vertex[2].position;
    float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
    float x = u[1] * v[2] - u[2] * v[1], y = u[2] * v[0] - u[0] * v[2], z = u[0] * v[1] - u[1] * v[0];
    float l = sqrtf(x * x + y * y + z * z);
    /* The rooms' winding: the drawn (front) side is against the cross product. */
    n[0] = l > 0 ? -x / l : 0, n[1] = l > 0 ? -y / l : 0, n[2] = l > 0 ? -z / l : 0;
    return l * 0.5f;
}

static float dot3(const float* a, const float* b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* The distance from p to the triangle (Ericson, Real-Time Collision Detection 5.1.5). */
static float point_triangle(const float p[3], const scene_triangle* t)
{
    const float *a = t->vertex[0].position, *b = t->vertex[1].position, *c = t->vertex[2].position;
    float ab[3], ac[3], ap[3], bp[3], cp[3], q[3];
    for (int k = 0; k < 3; k++)
        ab[k] = b[k] - a[k], ac[k] = c[k] - a[k], ap[k] = p[k] - a[k], bp[k] = p[k] - b[k], cp[k] = p[k] - c[k];
    float d1 = dot3(ab, ap), d2 = dot3(ac, ap), d3 = dot3(ab, bp), d4 = dot3(ac, bp), d5 = dot3(ab, cp), d6 = dot3(ac, cp);
    float va = d3 * d6 - d5 * d4, vb = d5 * d2 - d1 * d6, vc = d1 * d4 - d3 * d2;
    if (d1 <= 0 && d2 <= 0)
        memcpy(q, a, sizeof q);
    else if (d3 >= 0 && d4 <= d3)
        memcpy(q, b, sizeof q);
    else if (d6 >= 0 && d5 <= d6)
        memcpy(q, c, sizeof q);
    else if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        float w = d1 / (d1 - d3);
        for (int k = 0; k < 3; k++)
            q[k] = a[k] + w * ab[k];
    } else if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        float w = d2 / (d2 - d6);
        for (int k = 0; k < 3; k++)
            q[k] = a[k] + w * ac[k];
    } else if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) {
        float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        for (int k = 0; k < 3; k++)
            q[k] = b[k] + w * (c[k] - b[k]);
    } else {
        float den = 1 / (va + vb + vc), v = vb * den, w = vc * den;
        for (int k = 0; k < 3; k++)
            q[k] = a[k] + ab[k] * v + ac[k] * w;
    }
    float dx = p[0] - q[0], dy = p[1] - q[1], dz = p[2] - q[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

/* The height (y, down) of a non-vertical triangle's plane over (x, z), 1 when (x, z) lies inside it seen from above. */
static int height_over(const scene_triangle* t, float x, float z, float* y)
{
    const float *a = t->vertex[0].position, *b = t->vertex[1].position, *c = t->vertex[2].position;
    float e1 = (b[0] - a[0]) * (z - a[2]) - (b[2] - a[2]) * (x - a[0]);
    float e2 = (c[0] - b[0]) * (z - b[2]) - (c[2] - b[2]) * (x - b[0]);
    float e3 = (a[0] - c[0]) * (z - c[2]) - (a[2] - c[2]) * (x - c[0]);
    if (!((e1 >= 0 && e2 >= 0 && e3 >= 0) || (e1 <= 0 && e2 <= 0 && e3 <= 0)))
        return 0;
    float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
    float nx = u[1] * v[2] - u[2] * v[1], ny = u[2] * v[0] - u[0] * v[2], nz = u[0] * v[1] - u[1] * v[0];
    if (fabsf(ny) < 1e-6f)
        return 0;
    *y = a[1] - (nx * (x - a[0]) + nz * (z - a[2])) / ny;
    return 1;
}

typedef struct {
    float lo[3], hi[3], area; /* a piece so far: its bounds and area */
} unit_t;

static float root_face[MAX_GROUPS][4];
static unsigned char root_has_face[MAX_GROUPS];

static void build_mounts(const void* data, unsigned count, const scene_triangle* tris, int tri_count, const unsigned char* eligible)
{
    for (unsigned g = 0; g < count; g++)
        mount_anchor[g] = -1, mount_joined[g] = 0;
    memset(root_has_face, 0, sizeof root_has_face);
    float reach = pc_gameplay_walls_mount_distance, size = pc_gameplay_walls_mount_size, gap = pc_gameplay_walls_mount_gap;
    if (reach < 0 || size <= 0 || tri_count <= 0)
        return;
    /* The groups' triangles, group by group; each group's area, bounds and floor share. */
    int* order = (int*)malloc(sizeof(int) * (size_t)tri_count);
    static int gstart[MAX_GROUPS + 1];
    static float garea[MAX_GROUPS], gup[MAX_GROUPS];
    if (!order)
        return;
    memset(gstart, 0, sizeof(int) * (count + 1));
    memset(garea, 0, sizeof(float) * count);
    memset(gup, 0, sizeof(float) * count);
    for (int t = 0; t < tri_count; t++)
        if (tris[t].group < count)
            gstart[tris[t].group + 1]++;
    for (unsigned g = 0; g < count; g++)
        gstart[g + 1] += gstart[g];
    {
        static int fill[MAX_GROUPS];
        memcpy(fill, gstart, sizeof(int) * count);
        for (int t = 0; t < tri_count; t++)
            if (tris[t].group < count) {
                float n[3], a = tri_area(&tris[t], n);
                order[fill[tris[t].group]++] = t;
                garea[tris[t].group] += a;
                if (n[1] < -0.7f)
                    gup[tris[t].group] += a; /* facing up (y is down) */
            }
    }
    /* The units: the pieces so far (their roots). */
    static unit_t units[MAX_GROUPS];
    static short unit_of[MAX_GROUPS], anchor_root[MAX_GROUPS], anchor_group[MAX_GROUPS];
    for (unsigned g = 0; g < count; g++) {
        unit_of[g] = -1;
        anchor_root[g] = anchor_group[g] = -1;
    }
    for (unsigned g = 0; g < count; g++) {
        if (!eligible[g])
            continue;
        short r = find((short)g);
        unit_t* u = &units[r];
        if (unit_of[r] < 0) {
            unit_of[r] = r;
            u->area = 0;
            for (int k = 0; k < 3; k++)
                u->lo[k] = 1e30f, u->hi[k] = -1e30f;
        }
        u->area += garea[g];
        for (int i = gstart[g]; i < gstart[g + 1]; i++)
            for (int v = 0; v < 3; v++)
                for (int k = 0; k < 3; k++) {
                    float x = tris[order[i]].vertex[v].position[k];
                    u->lo[k] = fminf(u->lo[k], x), u->hi[k] = fmaxf(u->hi[k], x);
                }
    }
    for (unsigned r = 0; r < count; r++) {
        if (unit_of[r] != (short)r)
            continue;
        unit_t* u = &units[r];
        float extent = fmaxf(u->hi[0] - u->lo[0], fmaxf(u->hi[1] - u->lo[1], u->hi[2] - u->lo[2]));
        if (extent > size)
            continue;
        float centre[3] = { (u->lo[0] + u->hi[0]) / 2, (u->lo[1] + u->hi[1]) / 2, (u->lo[2] + u->hi[2]) / 2 };
        /* Standing: a surface of another group within the gap below one of its lowest points. */
        int standing = 0;
        for (unsigned g = 0; g < count && !standing; g++) {
            if (!eligible[g] || find((short)g) != (short)r)
                continue;
            for (int i = gstart[g]; i < gstart[g + 1] && !standing; i++)
                for (int v = 0; v < 3 && !standing; v++) {
                    const float* p = tris[order[i]].vertex[v].position;
                    if (p[1] < u->hi[1] - 4)
                        continue; /* not one of its lowest points (y down) */
                    for (int t = 0; t < tri_count && !standing; t++) {
                        const scene_triangle* s = &tris[t];
                        if (s->group < count && eligible[s->group] && find((short)s->group) == (short)r)
                            continue;
                        float y;
                        if (height_over(s, p[0], p[2], &y) && y >= p[1] - 1 && y <= p[1] + gap)
                            standing = 1;
                    }
                }
        }
        if (standing)
            continue;
        /* The walls within reach: another piece (any face), or a never-cut wall's upright faces with the mount in
         * front; larger than the mount. */
        static float piece_reach[MAX_GROUPS], group_reach[MAX_GROUPS];
        memset(piece_reach, 0, sizeof(float) * count);
        memset(group_reach, 0, sizeof(float) * count);
        float face[3] = { 0, 0, 0 }, at[3] = { 0, 0, 0 }, face_area = 0;
        for (unsigned g = 0; g < count; g++) {
            if (gstart[g + 1] == gstart[g] || (eligible[g] && find((short)g) == (short)r))
                continue;
            unsigned flags = group_flags(data, g);
            int piece = eligible[g];
            if (!piece) {
                if ((flags & 255) != 255 || flags & (0x1100 | 0x8000 | 0x400) || garea[g] <= u->area || gup[g] > 0.5f * garea[g])
                    continue;
                if (pc_room_group_black && pc_room_group_black(data, g))
                    continue;
            } else if (units[find((short)g)].area <= u->area)
                continue;
            for (int i = gstart[g]; i < gstart[g + 1]; i++) {
                const scene_triangle* t = &tris[order[i]];
                int out = 0;
                for (int k = 0; k < 3 && !out; k++) {
                    float lo = fminf(t->vertex[0].position[k], fminf(t->vertex[1].position[k], t->vertex[2].position[k]));
                    float hi = fmaxf(t->vertex[0].position[k], fmaxf(t->vertex[1].position[k], t->vertex[2].position[k]));
                    out = lo > u->hi[k] + reach || hi < u->lo[k] - reach;
                }
                if (out)
                    continue;
                float n[3], area = tri_area(t, n);
                if (!piece) {
                    float tc[3];
                    for (int k = 0; k < 3; k++)
                        tc[k] = (t->vertex[0].position[k] + t->vertex[1].position[k] + t->vertex[2].position[k]) / 3 - centre[k];
                    if (fabsf(n[1]) > 0.35f || -dot3(tc, n) <= 0.5f)
                        continue; /* not upright, or the mount behind it */
                }
                /* The nearest approach: the mount's points to the face, the face's corners to the mount. */
                float d = 1e30f;
                for (unsigned m = 0; m < count && d > reach; m++) {
                    if (!eligible[m] || find((short)m) != (short)r)
                        continue;
                    for (int j = gstart[m]; j < gstart[m + 1] && d > reach; j++) {
                        const scene_triangle* q = &tris[order[j]];
                        for (int v = 0; v < 3; v++) {
                            d = fminf(d, point_triangle(q->vertex[v].position, t));
                            d = fminf(d, point_triangle(t->vertex[v].position, q));
                        }
                    }
                }
                if (d > reach)
                    continue;
                if (piece)
                    piece_reach[find((short)g)] += area;
                else {
                    group_reach[g] += area;
                    for (int k = 0; k < 3; k++) {
                        face[k] += n[k] * area;
                        at[k] += area * (t->vertex[0].position[k] + t->vertex[1].position[k] + t->vertex[2].position[k]) / 3;
                    }
                    face_area += area;
                }
            }
        }
        short best = -1;
        for (unsigned g = 0; g < count; g++)
            if (piece_reach[g] > 0 && (best < 0 || piece_reach[g] > piece_reach[best]))
                best = (short)g;
        if (best >= 0) {
            anchor_root[r] = best; /* joins that piece */
            float most = 0;
            for (unsigned g = 0; g < count; g++)
                if (eligible[g] && find((short)g) == best && gstart[g + 1] > gstart[g] && garea[g] > most)
                    most = garea[g], anchor_group[r] = (short)g;
            continue;
        }
        float l = sqrtf(dot3(face, face));
        if (face_area <= 0 || l <= 0)
            continue;
        for (unsigned g = 0; g < count; g++)
            if (group_reach[g] > 0 && (anchor_group[r] < 0 || group_reach[g] > group_reach[anchor_group[r]]))
                anchor_group[r] = (short)g;
        for (int k = 0; k < 3; k++)
            face[k] /= l, at[k] /= face_area;
        memcpy(root_face[r], face, sizeof face); /* (to its piece once numbered) */
        root_face[r][3] = -dot3(face, at);
        root_has_face[r] = 1;
    }
    /* Join the mounts to their walls' pieces (after every decision: a mount never moves another's anchor). */
    for (unsigned g = 0; g < count; g++) {
        if (!eligible[g])
            continue;
        short r = unit_of[find((short)g)] >= 0 ? find((short)g) : -1;
        if (r >= 0 && anchor_group[r] >= 0) {
            mount_anchor[g] = anchor_group[r];
            mount_joined[g] = anchor_root[r] >= 0;
        }
    }
    for (unsigned r = 0; r < count; r++)
        if (unit_of[r] == (short)r && anchor_root[r] >= 0) {
            short a = find((short)r), b = find(anchor_root[r]);
            if (a != b)
                parent[a > b ? a : b] = a < b ? a : b;
        }
    free(order);
}

static void build_pieces(const void* data, unsigned count, const scene_triangle* tris, int tri_count)
{
    static unsigned char eligible[MAX_GROUPS];
    for (unsigned g = 0; g < count; g++) {
        eligible[g] = (unsigned char)piece_group(data, g);
        parent[g] = (short)g;
    }
    edge_t* edges = (edge_t*)malloc(sizeof(edge_t) * 3 * (size_t)(tri_count > 0 ? tri_count : 1));
    int n = 0;
    for (int t = 0; edges && t < tri_count; t++) {
        const scene_triangle* tri = &tris[t];
        if (tri->group >= count || !eligible[tri->group])
            continue;
        int v[3][3];
        for (int k = 0; k < 3; k++)
            weld(tri->vertex[k].position, v[k]);
        for (int k = 0; k < 3; k++) {
            const int *p = v[k], *q = v[(k + 1) % 3];
            int swap = memcmp(p, q, sizeof v[0]) > 0;
            edge_t* e = &edges[n++];
            memcpy(e->a, swap ? q : p, sizeof e->a);
            memcpy(e->b, swap ? p : q, sizeof e->b);
            e->group = tri->group;
        }
    }
    if (edges)
        qsort(edges, (size_t)n, sizeof *edges, edge_order);
    /* Groups sharing an edge with equal masks: one piece. */
    for (int i = 0; i < n;) {
        int j = i + 1;
        while (j < n && !memcmp(edges[j].a, edges[i].a, sizeof edges[i].a) && !memcmp(edges[j].b, edges[i].b, sizeof edges[i].b))
            j++;
        for (int x = i; x < j; x++)
            for (int y = x + 1; y < j; y++) {
                unsigned gx = edges[x].group, gy = edges[y].group;
                if (gx != gy && (group_flags(data, gx) & 255) == (group_flags(data, gy) & 255)) {
                    short rx = find((short)gx), ry = find((short)gy);
                    if (rx != ry)
                        parent[rx > ry ? rx : ry] = rx < ry ? rx : ry;
                }
            }
        i = j;
    }
    free(edges);
    build_mounts(data, count, tris, tri_count, eligible);
    /* Covers: a piece most of whose area lies flat (faces up or down) is a roof, a ceiling or an overhang over the
     * room, never a wall standing between the camera and Ashley. The game's cameras look down on the room, so a cover
     * hides the floor under it from every one of them, and the game's mask keeps it only from the directions where
     * it hides nothing (a roof: from one of the eight). Kept out of the pieces, it follows the mask in every mode: a
     * roof the original never shows is never drawn (the in-way tests would draw it solid whenever it hides neither
     * Ashley nor enough of the play floor). A wall's own top or ledge shares its wall's piece and goes with it. */
    static float flat[MAX_GROUPS], area[MAX_GROUPS];
    memset(flat, 0, sizeof(float) * count);
    memset(area, 0, sizeof(float) * count);
    for (int t = 0; t < tri_count; t++) {
        const scene_triangle* tri = &tris[t];
        if (tri->group >= count || !eligible[tri->group])
            continue;
        float nrm[3], a = tri_area(tri, nrm);
        short r = find((short)tri->group);
        area[r] += a;
        if (fabsf(nrm[1]) > 0.7f)
            flat[r] += a;
    }
    for (unsigned g = 0; g < count; g++) {
        short r = find((short)g);
        group_cover[g] = (unsigned char)(eligible[g] && area[r] > 0 && flat[r] > 0.5f * area[r]);
        if (group_cover[g])
            eligible[g] = 0;
    }
    built_mount[0] = pc_gameplay_walls_mount_distance;
    built_mount[1] = pc_gameplay_walls_mount_size;
    built_mount[2] = pc_gameplay_walls_mount_gap;
    /* Number the pieces in order of their first group. */
    static short number[MAX_GROUPS];
    for (unsigned g = 0; g < count; g++)
        number[g] = -1;
    piece_total = 0;
    for (unsigned g = 0; g < count; g++) {
        if (!eligible[g]) {
            piece_of[g] = -1;
            continue;
        }
        short r = find((short)g);
        if (number[r] < 0)
            number[r] = (short)piece_total++;
        piece_of[g] = number[r];
    }
    for (unsigned g = count; g < MAX_GROUPS; g++)
        piece_of[g] = -1, mount_anchor[g] = -1, mount_joined[g] = 0, group_cover[g] = 0;
    memset(piece_has_face, 0, sizeof piece_has_face);
    for (unsigned r = 0; r < count; r++)
        if (root_has_face[r] && eligible[r] && piece_of[r] >= 0) {
            memcpy(piece_face[piece_of[r]], root_face[r], sizeof root_face[r]);
            piece_has_face[piece_of[r]] = 1;
        }
    memset(pieces, 0, sizeof pieces);
    for (unsigned p = 0; p < piece_total; p++)
        pieces[p].shown = pieces[p].previous = 1;
    state_fresh = 1;
}

/* The pieces of the room block `data` (the captured scene's); 0 when there are none to decide with. */
static int room_pieces(const void* data, const scene_triangle* tris, int tri_count)
{
    unsigned count = *(const unsigned*)data;
    if (!count || count > MAX_GROUPS)
        return 0;
    unsigned sig = block_signature(data, count);
    int serial = pc_scene_serial();
    int mounts_changed = built_mount[0] != pc_gameplay_walls_mount_distance || built_mount[1] != pc_gameplay_walls_mount_size
        || built_mount[2] != pc_gameplay_walls_mount_gap;
    if (data != piece_data || count != piece_count_groups || sig != piece_signature || serial != piece_serial || mounts_changed) {
        piece_data = data;
        piece_count_groups = count;
        piece_signature = sig;
        piece_serial = serial;
        build_pieces(data, count, tris, tri_count);
    }
    return 1;
}

/* ---- the coarse rasteriser ---- */

typedef struct {
    float x, y, z; /* view space */
} vec3f;

typedef struct {
    float r[3][3], t[3];
    float hx, h, ox, oy; /* projection; screen origin of the grid */
} view_t;

static vec3f to_view(const view_t* v, const float w[3])
{
    vec3f o;
    o.x = v->r[0][0] * w[0] + v->r[0][1] * w[1] + v->r[0][2] * w[2] + v->t[0];
    o.y = v->r[1][0] * w[0] + v->r[1][1] * w[1] + v->r[1][2] * w[2] + v->t[1];
    o.z = v->r[2][0] * w[0] + v->r[2][1] * w[1] + v->r[2][2] * w[2] + v->t[2];
    return o;
}
/* Grid coordinates (cells) and view depth. */
typedef struct {
    float gx, gy, iz; /* 1 / z */
} gvert;
static gvert project(const view_t* v, vec3f p)
{
    gvert g;
    g.gx = (v->hx * p.x / p.z - v->ox) / CELL;
    g.gy = (v->h * p.y / p.z - v->oy) / CELL;
    g.iz = 1.0f / p.z;
    return g;
}

/* A subject's screen region: a capsule a-b (cells) of radius r, its clearance (r_wide for hysteresis), and of
 * radius body, its body alone (body_wide), counted for faces nearer than z. */
typedef struct {
    float ax, ay, bx, by, r, r_wide, body, body_wide, z;
} subject_t;

/* What one rasterised triangle does with each covered cell. */
typedef struct {
    subject_t subjects[MAX_SUBJECTS];
    int count;
    int candidate, masked, play; /* the piece's tests; play: count the play floor it hides */
    float near_z, mid_x, mid_y; /* gameplay_walls_near; the screen's middle (cells) */
    piece_state* p;
    int focus_hit, wide_hit;
} raster_job;

static float segment_distance(float px, float py, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy;
    float t = l > 1e-6f ? ((px - ax) * dx + (py - ay) * dy) / l : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    float qx = ax + dx * t - px, qy = ay + dy * t - py;
    return sqrtf(qx * qx + qy * qy);
}

static void cell(raster_job* j, int x, int y, float z)
{
    float cx = x + 0.5f, cy = y + 0.5f;
    /* The play space: floor near Ashley behind this face (each cell once per piece). */
    int at = y * GRID_W + x;
    if (j->play && play_z[at] > 0 && z < play_z[at] - 8 && play_stamp[at] != play_token) {
        play_stamp[at] = play_token;
        if (j->p->play_cells < 65535)
            j->p->play_cells++;
    }
    for (int s = 0; s < j->count; s++) {
        const subject_t* f = &j->subjects[s];
        float d = segment_distance(cx, cy, f->ax, f->ay, f->bx, f->by);
        /* In the way: a candidate's face nearer than the subject in its region; any wall the mask cuts (one the
         * angle keeps too) that hides the subject's body. */
        if (z < f->z && (j->candidate ? d <= f->r : d <= f->body)) {
            j->focus_hit = 1;
            if (j->p->focus_cells < 65535)
                j->p->focus_cells++;
        }
        if (z < f->z && d <= (j->candidate ? f->r_wide : f->body_wide))
            j->wide_hit = 1;
        /* Near the eye, over the subject or the screen's middle (the region's size about it). */
        if (j->masked && z < j->near_z) {
            float m = hypotf(cx - j->mid_x, cy - j->mid_y);
            if (d <= f->r || m <= f->r) {
                j->focus_hit = 1;
                if (j->p->near_cells < 65535)
                    j->p->near_cells++;
            }
            if (d <= f->r_wide || m <= f->r_wide)
                j->wide_hit = 1;
        }
    }
}

static void raster_triangle(raster_job* j, gvert a, gvert b, gvert c)
{
    float minx = fminf(a.gx, fminf(b.gx, c.gx)), maxx = fmaxf(a.gx, fmaxf(b.gx, c.gx));
    float miny = fminf(a.gy, fminf(b.gy, c.gy)), maxy = fmaxf(a.gy, fmaxf(b.gy, c.gy));
    int x0 = (int)floorf(minx), x1 = (int)ceilf(maxx), y0 = (int)floorf(miny), y1 = (int)ceilf(maxy);
    if (x1 < 0 || y1 < 0 || x0 >= GRID_W || y0 >= GRID_H)
        return;
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > GRID_W - 1 ? GRID_W - 1 : x1, y1 = y1 > GRID_H - 1 ? GRID_H - 1 : y1;
    float area = (b.gx - a.gx) * (c.gy - a.gy) - (c.gx - a.gx) * (b.gy - a.gy);
    if (fabsf(area) < 1e-6f)
        return;
    float inv = 1.0f / area;
    int any = 0;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float w0 = ((b.gx - px) * (c.gy - py) - (c.gx - px) * (b.gy - py)) * inv;
            float w1 = ((c.gx - px) * (a.gy - py) - (a.gx - px) * (c.gy - py)) * inv;
            float w2 = 1 - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0)
                continue;
            any = 1;
            cell(j, x, y, 1.0f / (w0 * a.iz + w1 * b.iz + w2 * c.iz));
        }
    if (!any) {
        /* Thinner than a cell (a far beam, a wall seen edge on): its centre's cell, so it still counts. */
        float cx = (a.gx + b.gx + c.gx) / 3, cy = (a.gy + b.gy + c.gy) / 3;
        int x = (int)floorf(cx), y = (int)floorf(cy);
        if (x >= 0 && y >= 0 && x < GRID_W && y < GRID_H)
            cell(j, x, y, 3.0f / (a.iz + b.iz + c.iz));
    }
}

/* A view-space triangle, clipped at the near plane, rasterised. */
static void raster(raster_job* j, const view_t* v, vec3f p0, vec3f p1, vec3f p2)
{
    vec3f in[3] = { p0, p1, p2 }, out[4];
    int n = 0;
    for (int i = 0; i < 3; i++) {
        vec3f a = in[i], b = in[(i + 1) % 3];
        int ain = a.z >= NEAR_Z, bin = b.z >= NEAR_Z;
        if (ain)
            out[n++] = a;
        if (ain != bin) {
            float t = (NEAR_Z - a.z) / (b.z - a.z);
            vec3f q = { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, NEAR_Z };
            out[n++] = q;
        }
    }
    if (n < 3)
        return;
    gvert g[4];
    for (int i = 0; i < n; i++)
        g[i] = project(v, out[i]);
    raster_triangle(j, g[0], g[1], g[2]);
    if (n == 4)
        raster_triangle(j, g[0], g[2], g[3]);
}

/* The play space: a floor triangle (view space) rasterised into play_z where its point lies within `radius` of
 * (fx, fz) across the ground (world). w: the vertices' world positions. */
static void raster_floor(const view_t* v, const vec3f q[3], const float* w[3], float fx, float fz, float radius)
{
    for (int k = 0; k < 3; k++)
        if (q[k].z < NEAR_Z)
            return; /* under the eye: never in view from above */
    gvert a = project(v, q[0]), b = project(v, q[1]), c = project(v, q[2]);
    float minx = fminf(a.gx, fminf(b.gx, c.gx)), maxx = fmaxf(a.gx, fmaxf(b.gx, c.gx));
    float miny = fminf(a.gy, fminf(b.gy, c.gy)), maxy = fmaxf(a.gy, fmaxf(b.gy, c.gy));
    int x0 = (int)floorf(minx), x1 = (int)ceilf(maxx), y0 = (int)floorf(miny), y1 = (int)ceilf(maxy);
    if (x1 < 0 || y1 < 0 || x0 >= GRID_W || y0 >= GRID_H)
        return;
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > GRID_W - 1 ? GRID_W - 1 : x1, y1 = y1 > GRID_H - 1 ? GRID_H - 1 : y1;
    float area = (b.gx - a.gx) * (c.gy - a.gy) - (c.gx - a.gx) * (b.gy - a.gy);
    if (fabsf(area) < 1e-6f)
        return;
    float inv = 1.0f / area, r2 = radius * radius;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float w0 = ((b.gx - px) * (c.gy - py) - (c.gx - px) * (b.gy - py)) * inv;
            float w1 = ((c.gx - px) * (a.gy - py) - (a.gx - px) * (c.gy - py)) * inv;
            float w2 = 1 - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0)
                continue;
            /* Perspective-correct: the screen weights over depth. */
            float p0 = w0 * a.iz, p1 = w1 * b.iz, p2 = w2 * c.iz, sum = p0 + p1 + p2;
            float wx = (p0 * w[0][0] + p1 * w[1][0] + p2 * w[2][0]) / sum - fx;
            float wz = (p0 * w[0][2] + p1 * w[1][2] + p2 * w[2][2]) / sum - fz;
            if (wx * wx + wz * wz > r2)
                continue;
            float z = 1.0f / sum;
            float* d = &play_z[y * GRID_W + x];
            if (*d <= 0) {
                play_total++;
                *d = z;
            } else if (z < *d)
                *d = z;
        }
}

/* A floor triangle of the play space: a group the mask never cuts (low byte 0xFF), not hidden or black, facing up
 * (within about 45 degrees). */
/* A triangle where this frame has it: a group the room's data moves (scene_triangle.moving: a door, a script's object, a
 * platform under the play floor) where it is now, not where the room was captured (pc_scene_moved_point); any other as
 * captured. Nothing changes while nothing moves. */
static void placed(const scene_triangle* t, float w[3][3])
{
    for (int k = 0; k < 3; k++) {
        if (t->moving)
            pc_scene_moved_point(t->group, t->vertex[k].position, w[k]);
        else
            memcpy(w[k], t->vertex[k].position, sizeof w[k]);
    }
}

static int floor_triangle(const void* data, unsigned count, const scene_triangle* t)
{
    if (t->group >= count || piece_of[t->group] >= 0 || (t->code & 2))
        return 0;
    unsigned flags = group_flags(data, t->group);
    if ((flags & 255) != 255 || flags & (0x1100 | 0x8000))
        return 0;
    if (pc_room_group_black && pc_room_group_black(data, t->group))
        return 0;
    const float *a = t->vertex[0].position, *b = t->vertex[1].position, *c = t->vertex[2].position;
    float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2], vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
    float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    float l = sqrtf(nx * nx + ny * ny + nz * nz);
    return l > 0 && fabsf(ny) > 0.7f * l;
}

/* A polygon of a wall's outside: not a raw texture, every vertex colour channel at most
 * gameplay_walls_outside_shade (native.geom leaves it out of a wall the mask cuts). */
static int outside_polygon(const scene_triangle* t)
{
    if (t->code & 1)
        return 0;
    int shade = pc_gameplay_walls_outside();
    for (int k = 0; k < 3; k++)
        for (int c = 0; c < 3; c++)
            if (t->vertex[k].rgb[c] > shade)
                return 0;
    return 1;
}

/* ---- the frame ---- */

static int game_camera(view_t* v)
{
    const gte_matrix* view = (const gte_matrix*)PC_VIEW_MATRIX;
    for (int a = 0; a < 3; a++) {
        for (int b = 0; b < 3; b++)
            v->r[a][b] = view->m[a][b] / 4096.0f;
        v->t[a] = (float)view->t[a];
    }
    v->h = (float)((unsigned)vs_gte_screen_current().h & 0xffff);
    v->hx = v->h * pc_view_k(pc_view_n());
    /* The grid's origin relative to the projection centre: the game's frames are 320 x 240 around it
     * (widescreen narrows hx instead). */
    v->ox = -160, v->oy = -120;
    return v->h > 0;
}

/* A subject from its feet and head (world): its capsule on the grid, widened by `radius` world units plus a
 * body's half width at its depth. 0 when it is at or behind the eye. */
static int subject_of(const view_t* v, const float feet[3], const float head[3], float radius, subject_t* out)
{
    vec3f vf = to_view(v, feet), vh = to_view(v, head);
    if (vf.z < NEAR_Z || vh.z < NEAR_Z)
        return 0;
    gvert gf = project(v, vf), gh = project(v, vh);
    float z = (vf.z + vh.z) * 0.5f;
    out->ax = gf.gx, out->ay = gf.gy, out->bx = gh.gx, out->by = gh.gy;
    out->r = (v->h * (radius + 32) / z) / CELL; /* body half width 32 */
    out->r_wide = out->r * 1.3f;
    out->body = (v->h * 32 / z) / CELL;
    out->body_wide = out->body * 1.3f;
    out->z = z - 24;
    return 1;
}

int pc_gameplay_walls_mode(const char* word)
{
    for (int k = 0; k < PC_WALLS_MODES; k++)
        if (!strcmp(word, pc_gameplay_walls_names[k]))
            return k;
    if (word[0] >= '0' && word[0] < '0' + PC_WALLS_MODES && !word[1])
        return word[0] - '0';
    if (!strcmp(word, "original"))
        return PC_WALLS_CLASSIC; /* the retired switch: the game's mask */
    if (!strcmp(word, "smart"))
        return PC_WALLS_FADE; /* ...or smart walls, whose players were moved to fading pieces */
    return -1;
}

int pc_gameplay_walls_frame(const void* data, unsigned facing, int yaw)
{
    active_frame = 0;
    /* Pieces decide under the game camera in play (gameplay_walls cut or fade): the yaw the frame's bits came from
     * (none for the free camera, a first-person view or an event script). */
    int pieces_chosen = pc_gameplay_walls == PC_WALLS_CUT || pc_gameplay_walls == PC_WALLS_FADE;
    if (!data || yaw < 0 || pc_gameplay_walls_reference || !pieces_chosen) {
        state_fresh = 1; /* no fades when pieces decide again */
        return 0;
    }
    if (pc_battle_event_running && pc_battle_event_running()) {
        state_fresh = 1;
        return 0;
    }
    struct pc_dev_state s;
    memset(&s, 0, sizeof s);
    if (!pc_dev_state)
        return 0;
    pc_dev_state(&s);
    if (!s.valid || !s.has_player)
        return 0;
    int tri_count;
    const scene_triangle* tris = pc_scene_triangle_data(&tri_count);
    if (!tris || !tri_count || !pc_scene_room_data || pc_scene_room_data() != data)
        return 0;
    if (!room_pieces(data, tris, tri_count))
        return 0;
    view_t v;
    if (!game_camera(&v))
        return 0;
    unsigned count = piece_count_groups;

    /* Which pieces the mask cuts now, and of those which the angle cuts too. */
    for (unsigned p = 0; p < piece_total; p++) {
        pieces[p].candidate = pieces[p].masked = 0;
        pieces[p].focus_cells = pieces[p].near_cells = pieces[p].play_cells = 0;
    }
    for (unsigned g = 0; g < count; g++) {
        if (piece_of[g] < 0 || mount_joined[g])
            continue; /* (a mount follows its wall) */
        unsigned flags = group_flags(data, g);
        piece_state* p = &pieces[piece_of[g]];
        if ((flags ^ 255) & facing & 255) {
            p->masked = 1;
            if (pc_gameplay_walls_angle_cuts(flags, yaw, pc_gameplay_walls_angle))
                p->candidate = 1;
        }
    }

    /* The subjects: Ashley's body (feet to head), the battle camera's target, the enemies near him. */
    raster_job job;
    memset(&job, 0, sizeof job);
    float radius = pc_gameplay_walls_radius > 0 ? pc_gameplay_walls_radius : 0;
    float feet[3] = { (float)s.x, (float)s.y - 8, (float)s.z }, head[3] = { (float)s.x, (float)s.y - 150, (float)s.z };
    if (!subject_of(&v, feet, head, radius, &job.subjects[0]))
        return 0;
    job.count = 1;
    int target[3];
    if (pc_battle_camera_target && pc_battle_camera_target(target)) {
        float t[3] = { (float)target[0], (float)target[1], (float)target[2] };
        if (subject_of(&v, t, t, radius, &job.subjects[job.count]))
            job.count++;
    }
    if (pc_gameplay_walls_see_enemies && pc_occlusion_bodies) {
        pc_occlusion_body bodies[MAX_SUBJECTS];
        int n = pc_occlusion_bodies(bodies, MAX_SUBJECTS, 1);
        for (int i = 0; i < n && job.count < MAX_SUBJECTS; i++) {
            if (bodies[i].slot == 0)
                continue; /* Ashley: his own position, this frame's */
            float f[3] = { bodies[i].center[0], bodies[i].center[1] + bodies[i].height * 0.5f, bodies[i].center[2] };
            float h[3] = { bodies[i].center[0], bodies[i].center[1] - bodies[i].height * 0.45f, bodies[i].center[2] };
            if (subject_of(&v, f, h, radius * bodies[i].scale, &job.subjects[job.count]))
                job.count++;
        }
    }
    job.near_z = pc_gameplay_walls_near > 0 ? pc_gameplay_walls_near : 0;
    job.mid_x = 160.0f / CELL, job.mid_y = 120.0f / CELL; /* the projection centre on the grid */

    /* The play space: the floor within gameplay_walls_play_radius of Ashley's feet (across the ground, a storey
     * up or down at most) as the camera sees it, every layer's nearest. */
    memset(play_z, 0, sizeof play_z);
    play_total = 0;
    float play_radius = pc_gameplay_walls_play_radius > 0 ? pc_gameplay_walls_play_radius : 0;
    if (play_radius > 0)
        for (int t = 0; t < tri_count; t++) {
            const scene_triangle* tri = &tris[t];
            if (!floor_triangle(data, count, tri))
                continue;
            float place[3][3];
            placed(tri, place);
            float y = (place[0][1] + place[1][1] + place[2][1]) / 3;
            if (fabsf(y - (float)s.y) > 384)
                continue;
            vec3f q[3];
            const float* w[3];
            for (int k = 0; k < 3; k++) {
                w[k] = place[k];
                q[k] = to_view(&v, w[k]);
            }
            raster_floor(&v, q, w, (float)s.x, (float)s.z, play_radius);
        }
    int play_on = play_total >= PLAY_MIN_CELLS && pc_gameplay_walls_play_share > 0;

    /* The pieces' faces, piece by piece (a cell of the play space counts once per piece). */
    static int order[65536], start[MAX_GROUPS + 1];
    int ordered = tri_count < 65536 ? tri_count : 65536;
    memset(start, 0, sizeof(int) * (piece_total + 1));
    for (int t = 0; t < ordered; t++)
        if (tris[t].group < count && piece_of[tris[t].group] >= 0)
            start[piece_of[tris[t].group] + 1]++;
    for (unsigned p = 0; p < piece_total; p++)
        start[p + 1] += start[p];
    {
        static int fill[MAX_GROUPS];
        memcpy(fill, start, sizeof(int) * piece_total);
        for (int t = 0; t < ordered; t++)
            if (tris[t].group < count && piece_of[tris[t].group] >= 0)
                order[fill[piece_of[tris[t].group]]++] = t;
    }
    unsigned char hit[MAX_GROUPS];
    memset(hit, 0, piece_total);
    for (int k = 0; k < start[piece_total]; k++) {
        const scene_triangle* tri = &tris[order[k]];
        if (tri->code & 2)
            continue;
        piece_state* p = &pieces[piece_of[tri->group]];
        if (!p->masked)
            continue;
        if (k == start[p - pieces])
            play_token++; /* a new piece */
        if (mount_joined[tri->group])
            continue; /* a mount follows its wall: its faces decide nothing */
        float place[3][3];
        placed(tri, place);
        vec3f q[3];
        for (int k = 0; k < 3; k++)
            q[k] = to_view(&v, place[k]);
        /* Both faces: a wall the mask cuts is drawn with its back faces (RENDER_SEE_SOLID), but never its dark
         * outside (pc_gameplay_walls_outside). */
        if (outside_polygon(tri))
            continue;
        job.p = p;
        job.candidate = p->candidate;
        job.masked = p->masked;
        job.play = play_on;
        job.focus_hit = job.wide_hit = 0;
        raster(&job, &v, q[0], q[1], q[2]);
        hit[p - pieces] |= (unsigned char)(job.focus_hit | job.wide_hit << 1);
    }
    /* Hiding the play space: a piece the mask cuts whose faces, nearer than the floor, cover more than
     * gameplay_walls_play_share of the play floor in view (clear again below 0.7 of it). */
    if (play_on)
        for (unsigned i = 0; i < piece_total; i++) {
            float share = (float)pieces[i].play_cells / (float)play_total;
            if (share > pc_gameplay_walls_play_share)
                hit[i] |= 1;
            if (share > pc_gameplay_walls_play_share * 0.7f)
                hit[i] |= 2;
        }

    /* Mounts on a never-cut wall: gone while the eye is behind the wall's face (the wall is not drawn then). */
    float eye[3];
    {
        const float(*r)[3] = v.r;
        float c00 = r[1][1] * r[2][2] - r[1][2] * r[2][1], c01 = r[1][2] * r[2][0] - r[1][0] * r[2][2],
              c02 = r[1][0] * r[2][1] - r[1][1] * r[2][0], det = r[0][0] * c00 + r[0][1] * c01 + r[0][2] * c02;
        float inv[3][3] = {
            { c00, r[0][2] * r[2][1] - r[0][1] * r[2][2], r[0][1] * r[1][2] - r[0][2] * r[1][1] },
            { c01, r[0][0] * r[2][2] - r[0][2] * r[2][0], r[0][2] * r[1][0] - r[0][0] * r[1][2] },
            { c02, r[0][1] * r[2][0] - r[0][0] * r[2][1], r[0][0] * r[1][1] - r[0][1] * r[1][0] },
        };
        for (int a = 0; a < 3; a++)
            eye[a] = fabsf(det) > 1e-9f ? -(inv[a][0] * v.t[0] + inv[a][1] * v.t[1] + inv[a][2] * v.t[2]) / det : 0;
    }
    for (unsigned i = 0; i < piece_total; i++)
        pieces[i].gone = piece_has_face[i] && dot3(piece_face[i], eye) + piece_face[i][3] < 0;

    /* Decisions, hysteresis and fades (gameplay_walls_clear, _fade_in, _fade_out: at least a frame). */
    unsigned short clear_frames = (unsigned short)(pc_gameplay_walls_clear < 1 ? 1
            : pc_gameplay_walls_clear > 600                                 ? 600
                                                                            : pc_gameplay_walls_clear);
    int in_frames = pc_gameplay_walls_fade_in < 1 ? 1 : pc_gameplay_walls_fade_in;
    int out_frames = pc_gameplay_walls_fade_out < 1 ? 1 : pc_gameplay_walls_fade_out;
    for (unsigned i = 0; i < piece_total; i++) {
        piece_state* p = &pieces[i];
        int now = p->masked && (hit[i] & 1), near_ = p->masked && (hit[i] & 2);
        if (!p->masked) {
            /* The mask keeps it: solid (fading in after a cut). */
            p->occluding = 0;
            p->clear = clear_frames;
        } else if (now) {
            p->occluding = 1;
            p->clear = 0;
        } else if (near_) {
            p->clear = 0;
        } else if (p->clear < clear_frames ? ++p->clear >= clear_frames : p->occluding) {
            p->occluding = 0; /* (or the setting went below its count) */
        } else if (state_fresh) {
            p->occluding = 0;
        }
        float goal = p->occluding || p->gone ? 0.0f : 1.0f;
        p->previous = p->shown;
        if (state_fresh)
            p->shown = p->previous = goal;
        else if (p->shown < goal)
            p->shown = fminf(goal, p->shown + 1.0f / in_frames);
        else
            p->shown = fmaxf(goal, p->shown - 1.0f / out_frames);
    }
    state_fresh = 0;
    active_frame = 1;
    return 1;
}

int pc_gameplay_walls_play_cells(void)
{
    return active_frame ? play_total : 0;
}

int pc_gameplay_walls_outside(void)
{
    int v = pc_gameplay_walls_outside_shade;
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

static int byte_order(const void* x, const void* y)
{
    return *(const unsigned char*)x - *(const unsigned char*)y;
}

/* The shade a face seen from behind is drawn at (render_instance.see_faces bits 16-23): the room's own wall shade,
 * the median of the brightest vertex colour channel over the polygons of the groups the mask can cut (their outsides
 * left out). A room bakes its light into the vertex colours of each face's front: a lamp's or a doorway's pool of
 * light on a reveal or a lintel is its front's, which the game never shows from behind (the mask cuts the group
 * first). Drawn from behind (a wall drawn although the mask cuts it, or see-through), such a face would carry that
 * light on the wrong side: a pale, almost white slab in a dark room. Capped at the room's shade it reads as the
 * unlit inside of the wall; faces darker than that keep theirs. Per room capture (the scene's serial). */
int pc_gameplay_walls_back(void)
{
    static int serial = -2, shade = 255;
    static const void* room;
    const void* data = pc_scene_room_data ? pc_scene_room_data() : NULL;
    int now = pc_scene_serial();
    if (now == serial && data == room)
        return shade;
    serial = now, room = data, shade = 255;
    int count = 0;
    const scene_triangle* tris = pc_scene_triangle_data(&count);
    unsigned groups = data ? *(const unsigned*)data : 0;
    if (!tris || count <= 0 || !groups || groups > MAX_GROUPS)
        return shade;
    unsigned char* v = (unsigned char*)malloc((size_t)count);
    int n = 0;
    for (int t = 0; v && t < count; t++) {
        const scene_triangle* tri = &tris[t];
        if (tri->group >= groups || !piece_group(data, tri->group) || outside_polygon(tri))
            continue;
        int m = 0;
        for (int k = 0; k < 3; k++)
            for (int c = 0; c < 3; c++)
                m = tri->vertex[k].rgb[c] > m ? tri->vertex[k].rgb[c] : m;
        v[n++] = (unsigned char)m;
    }
    if (n) {
        qsort(v, (size_t)n, 1, byte_order);
        shade = v[n / 2];
    }
    free(v);
    return shade;
}

int pc_gameplay_walls_see_frame(int free_camera, int native)
{
    see_frame = pc_gameplay_walls == PC_WALLS_FADE && native && !free_camera && &pc_vk_active && pc_vk_active
        && !(pc_battle_event_running && pc_battle_event_running());
    return see_frame;
}

int pc_gameplay_walls_group(unsigned index, int game_kept, float* cut, float* cut_previous, int* see)
{
    *cut = *cut_previous = 0;
    *see = 0;
    if (!active_frame || index >= piece_count_groups || piece_of[index] < 0)
        return -1;
    const piece_state* p = &pieces[piece_of[index]];
    if (p->shown >= 1 && p->previous >= 1) {
        /* Out of the way: whole and solid; where the mask cuts it, its back see-through (its outside never). */
        *see = !game_kept && see_frame ? 2 : 0;
        return 1;
    }
    *cut = 1 - p->shown;
    *cut_previous = 1 - p->previous;
    if (see_frame && !p->gone) {
        *see = 1; /* RENDER_SEE_BOTH: the region's strength following the fade */
        return 1;
    }
    /* (A mount whose wall is not drawn goes, see-through or not: nothing is left to see it against.) */
    return !(p->shown <= 0 && p->previous <= 0);
}

int pc_gameplay_walls_info(unsigned index, int* piece, float* shown, int* state, int cells[3], int* anchor)
{
    if (index >= piece_count_groups || !piece_data || piece_data != (pc_scene_room_data ? pc_scene_room_data() : NULL))
        return 0;
    *piece = piece_of[index];
    *anchor = mount_anchor[index];
    if (*piece < 0) {
        *state = group_cover[index] ? 32 : 0;
        return active_frame ? 1 : 2;
    }
    const piece_state* p = &pieces[*piece];
    *shown = p->shown;
    *state = (p->candidate ? 1 : 0) | (p->masked ? 2 : 0) | (p->occluding ? 4 : 0) | (mount_joined[index] ? 8 : 0)
        | (p->gone ? 16 : 0);
    cells[0] = p->focus_cells, cells[1] = p->near_cells, cells[2] = p->play_cells;
    return active_frame ? 1 : 2;
}

/* ---- the cutaway angle (gameplay_walls_angle; Native_Rendering.md "Cutaway angle") ----
 *
 * The game's mask in yaw units (4096 to the turn): with u = (0x900 - yaw) & 0xFFF the frame sets the bits
 * of the sectors (512 units, 45 degrees) holding u - 0xC0, u and u + 0xC0 (right, front, left), and a group
 * is cut when one of them is missing from its flags. A run of k cut sectors starting at sector a is so cut
 * for u in [512a - 192, 512(a + k) + 192): an arc about the run's middle c = 256(2a + k), the camera head-on
 * to the wall, of half-width H = 256k + 192. The angle setting N narrows each arc about its middle to
 * [c - H N / 45, c + H N / 45): N = 45 is the game's arc exactly (the same half-open ends), smaller N cuts
 * the wall only while the camera looks nearer head-on, 0 never. Groups the mask cuts from every direction
 * (low byte 0) stay cut, as in the game. */
static int view_yaw = -1;
static unsigned view_bits;

static unsigned yaw_bits(int yaw)
{
    unsigned u = (unsigned)(0x900 - yaw) & 0xFFF;
    return (1u << (((u + 0xC0) & 0xFFF) >> 9)) | (1u << (u >> 9)) | (1u << (((u - 0xC0) & 0xFFF) >> 9));
}

void pc_gameplay_walls_view_yaw(int yaw)
{
    view_yaw = yaw & 0xFFF;
    view_bits = yaw_bits(view_yaw);
}

int pc_gameplay_walls_yaw(unsigned facing)
{
    if (view_yaw < 0 || facing >> 16 || (facing & 255) != view_bits)
        return -1;
    if (pc_battle_event_running && pc_battle_event_running())
        return -1; /* cutscenes keep the game's mask (their shots are framed for it) */
    return view_yaw;
}

int pc_gameplay_walls_angle_cuts(unsigned flags, int yaw, float degrees)
{
    unsigned cut = ~flags & 255;
    if (cut == 255)
        return 1; /* cut from every direction */
    double n = degrees < 0 ? 0 : degrees > 45 ? 45 : degrees;
    int u = (0x900 - yaw) & 0xFFF;
    int start = 0;
    while (cut >> start & 1)
        start++; /* a sector the mask keeps: runs begin after it */
    for (int s = 1; s <= 8;) {
        int a = (start + s) & 7;
        if (!(cut >> a & 1)) {
            s++;
            continue;
        }
        int k = 0;
        while (k < 8 && cut >> ((a + k) & 7) & 1)
            k++;
        s += k;
        int c = 256 * (2 * a + k), h = 256 * k + 192;
        int d = ((u - c) & 0xFFF);
        d = d >= 2048 ? d - 4096 : d; /* [-2048, 2048): h is at most 1984 */
        double reach = h * n, at = 45.0 * d;
        if (-reach <= at && at < reach)
            return 1;
    }
    return 0;
}

int pc_gameplay_walls_angle_keeps(unsigned flags, int yaw)
{
    return yaw >= 0 && !pc_gameplay_walls_angle_cuts(flags, yaw, pc_gameplay_walls_angle);
}
