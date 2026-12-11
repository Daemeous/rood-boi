/* Ashley's body-part figure of the battle HUD as his own model (pc/docs/plans/2026-12-10-ashley-status-figure.md).
 *
 * The game draws the figure as five sprites, one for each limb, tinted by the limb's condition (game/battle/vs_battle_drawBattleHud.zig,
 * vs_battle_limbStatusColors). With hud_figure model the Vulkan presenter draws Ashley instead: his model, untextured, lit by a soft key, a cool
 * fill and a rim, each part tinted by its condition. Everything about when it shows, where and in which condition stays the game's (hud_bridge.c
 * pc_hud_figure hands over the five conditions; gpu_hw.c draws the record in place of the sprites' items, so it fades with the screen as they do).
 *
 * The model is built natively once (game thread, pc_hud_figure_prepare), from his shape file and the animation tables on the disc through
 * native_model: bare body, no equipment, the pose of an animation and a frame (settings: his battle stance, 168 frame 1), the polygons turned to
 * the picture's view with their smooth normals. Nothing of the world is touched: no actor, no heap block, no frozen frame. A part is the bone a
 * polygon is skinned to, through the table pc_hud_figure_bones (data: the settings). Each frame the renderer asks for the triangles in a box,
 * lit and tinted for the five conditions: a few hundred triangles on the CPU, drawn as untextured Gouraud triangles in the UI pass.
 * OpenGL keeps the sprites (as the range disk keeps its lines). */
#include "hud_figure.h"
#include "native_model/native_model.h"
#include "render.h"
#include "ui/item_names.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int pc_hud_figure_mode = PC_FIGURE_AUTO;
float pc_hud_figure_pose[2] = { 168.0f, 1.0f };
/* Ashley's skeleton (OBJ/00.SHP, 24 bones): the game's limb each bone moves (the HUD's order: 0 the arm on the viewer's left, 1 the arm on his right, 2 head, 3 body, 4 legs).
 * Bone 0 the root, 1 chest, 2 hips and skirt, 3 / 4 shoulders (the body: an arm starts at its joint), 5 neck, 6 / 7 thighs (under the skirt: the body), 8 / 9 upper arms, 10 head, 11 / 12 shins, 13 / 14 forearms, 15 hair, 16 / 17 lower legs,
 * 18 / 19 hands, 20 / 21 feet; bone 3's chain is the -x side, the viewer's left. */
float pc_hud_figure_bones[PC_FIGURE_BONES] = {
    3, 3, 3, 3, 3, 2, 3, 3, 0, 1, 2, 4, 4, 0, 1, 2,
    4, 4, 0, 1, 4, 4, 4, 4, -1, -1, -1, -1, -1, -1, -1, -1
};
float pc_hud_figure_view[3] = { 0.0f, 0.0f, 0.92f };
float pc_hud_figure_offset[2] = { 0.0f, 0.0f };
float pc_hud_figure_key[3] = { 35.0f, 40.0f, 0.62f };
float pc_hud_figure_fill[3] = { -55.0f, 10.0f, 0.22f };
float pc_hud_figure_fill_color[3] = { 0.75f, 0.85f, 1.0f };
float pc_hud_figure_rim[2] = { 0.22f, 3.0f };
float pc_hud_figure_ambient = 0.30f, pc_hud_figure_wrap = 0.25f;
float pc_hud_figure_saturation = 1.1f, pc_hud_figure_brightness = 1.0f;
float pc_hud_figure_colors[5][3] = { { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 } };
float pc_hud_figure_edge = 1.0f;
float pc_hud_figure_outline = 1.0f;
float pc_hud_figure_outline_color[3] = { 0.0f, 0.0f, 0.0f };
float pc_hud_figure_hem = 0.66f;

extern int pc_vk_active __attribute__((weak));
extern int pc_hw_active __attribute__((weak));
extern int pc_ui_menus __attribute__((weak));

int pc_hud_figure_native(void)
{
    const int model = pc_hud_figure_mode == PC_FIGURE_MODEL || (pc_hud_figure_mode == PC_FIGURE_AUTO && &pc_ui_menus && pc_ui_menus);
    return model && &pc_vk_active && pc_vk_active && &pc_hw_active && pc_hw_active;
}

static unsigned game_colors[5] = { 0x4040e0, 0x2080f0, 0x00d0ff, 0x20e0a0, 0x30d020 }; /* (replaced by the game's table) */
static int game_colors_set;
void pc_hud_figure_game_colors(const unsigned* words, int count)
{
    for (int i = 0; i < 5 && i < count; ++i)
        game_colors[i] = words[i] & 0xffffff;
    game_colors_set = 1;
}

/* The model: triangles with their corners' view-space positions and normals, and a part. */
typedef struct {
    int count;
    float (*pos)[3];   /* count * 3 */
    float (*normal)[3];
    unsigned char* part; /* count */
    float lo[3], hi[3];
    int edges;           /* the outer silhouette's edges (of the faces toward the viewer): the soft edge is drawn along them */
    struct {
        int tri;         /* the triangle they belong to, and the edge's corners in it */
        unsigned char a, b;
        float normal[2]; /* outward, in the view's x, y */
    } * edge;
} figure_mesh;
static figure_mesh meshes[2];
static int active = -1; /* the mesh the renderer draws (flipped when a build is done) */
static struct {
    float pose[2], view[3], bones[PC_FIGURE_BONES], hem;
    int valid;
} built;
static int build_failed;

static int part_of(int bone)
{
    if (bone < 0 || bone >= PC_FIGURE_BONES)
        return 3;
    int p = (int)pc_hud_figure_bones[bone];
    return p >= 0 && p < PC_FIGURE_PARTS ? p : 3;
}

/* A polygon belongs to the part most of its corners are skinned to (the body on a tie), so a polygon spanning two bones lands the same way on both sides of the
 * figure. The skirt is skinned to the hips, the thighs and the shins together: a polygon only of those bones is the body above the hem and the legs below it
 * (hem: a fraction of the model's height from the top, `hud_figure_hem`), a level split on both sides. */
static int polygon_part(const render_polygon* p, int quad, float top, float height)
{
    int votes[PC_FIGURE_PARTS] = { 0 }, skirt = 1;
    float y = 0;
    const int corners = quad ? 4 : 3;
    for (int k = 0; k < corners; ++k) {
        const int b = p->bone[k];
        ++votes[part_of(b)];
        skirt &= b == 2 || b == 6 || b == 7 || b == 11 || b == 12;
        y += p->position[k][1] / (float)corners;
    }
    if (skirt && height > 0)
        return (y - top) / height < pc_hud_figure_hem ? 3 : 4;
    int best = 3;
    for (int i = 0; i < PC_FIGURE_PARTS; ++i)
        if (votes[i] > votes[best])
            best = i;
    return best;
}

static int read_sequence(const unsigned char* overlays, int set, unsigned char** out, unsigned* size)
{
    if (set < 0 || set > 11)
        return 0;
    const unsigned char* record = overlays + 0x70 + 4 * set;
    unsigned bytes = ((overlays[0xA0 + 2 * set] | overlays[0xA1 + 2 * set] << 8) >> 11) << 11;
    if (!bytes || !(record[0] | record[1] | record[2] | record[3]) || !pc_ui_disc_read_record(record, bytes, out))
        return 0;
    *size = bytes;
    return 1;
}

static void free_mesh(figure_mesh* m)
{
    free(m->pos), free(m->normal), free(m->part), free(m->edge);
    memset(m, 0, sizeof *m);
}

static int build(void)
{
    unsigned char *file = NULL, *common_data = NULL, *battle_data = NULL;
    unsigned size = 0, common_size = 0, battle_size = 0;
    char err[160];
    pc_nm_model model;
    render_polygon* polygons = NULL;
    pc_nm_anim* anim = NULL;
    int count = 0, ok = 0;
    memset(&model, 0, sizeof model);
    if (!pc_ui_disc_read("OBJ/00.SHP", &file, &size) || pc_nm_shp_decode(file, size, &model, err, sizeof err)) {
        fprintf(stderr, "[hud_figure] Ashley's shape file: %s\n", file ? err : "unreadable");
        goto done;
    }
    /* his battle sequences: the common set and the unarmed set (animation numbers 100 and over: the weapon-drawn ones) */
    pc_nm_table common, battle;
    memset(&common, 0, sizeof common), memset(&battle, 0, sizeof battle);
    if (read_sequence(model.overlays, 0, &common_data, &common_size))
        pc_nm_table_from_block(common_data, common_size, &common);
    if (read_sequence(model.overlays, 10, &battle_data, &battle_size))
        pc_nm_table_from_block(battle_data, battle_size, &battle);
    pc_nm_table table;
    int index, animation = (int)pc_hud_figure_pose[0], frame = (int)pc_hud_figure_pose[1];
    if (pc_nm_find_animation(&model, common.bytes ? &common : NULL, battle.bytes ? &battle : NULL, animation, &table, &index)
        || !(anim = pc_nm_anim_open(&model, &table, index))) {
        fprintf(stderr, "[hud_figure] no animation %d in Ashley's tables\n", animation);
        goto done;
    }
    pc_nm_pose pose;
    pc_nm_anim_pose(anim, frame < 1 ? 1 : frame, &pose);
    render_transform transforms[RENDER_MAX_BONES];
    if (model.bones > RENDER_MAX_BONES || pc_nm_pose_transforms(&model, &pose, transforms) < 0)
        goto done;
    count = pc_nm_polygons(&model, 0, 0, &polygons);
    if (count <= 0)
        goto done;

    /* the polygons in the view: turned about the vertical, then tilted (y is down, x right; a character faces -z when he faces the viewer) */
    const float yaw = pc_hud_figure_view[0] * 0.01745329252f, tilt = pc_hud_figure_view[1] * 0.01745329252f;
    const float cy = cosf(yaw), sy = sinf(yaw), ct = cosf(tilt), st = sinf(tilt);
    for (int i = 0; i < count; ++i) {
        render_polygon* p = &polygons[i];
        const int corners = p->flags & RENDER_POLY_QUAD ? 4 : 3;
        for (int k = 0; k < corners; ++k) {
            const render_transform* t = &transforms[p->bone[k]];
            float w[3], r[3];
            for (int a = 0; a < 3; ++a)
                w[a] = t->rotation[a][0] * p->position[k][0] + t->rotation[a][1] * p->position[k][1] + t->rotation[a][2] * p->position[k][2] + t->translation[a];
            r[0] = cy * w[0] + sy * w[2], r[1] = w[1], r[2] = -sy * w[0] + cy * w[2];
            p->position[k][0] = r[0];
            p->position[k][1] = ct * r[1] - st * r[2];
            p->position[k][2] = st * r[1] + ct * r[2];
        }
        p->flags |= RENDER_POLY_SMOOTH;
        memset(p->normal, 0, sizeof p->normal);
    }
    render_polygons_smooth(polygons, count, 70.0f);

    figure_mesh* m = &meshes[active == 0 ? 1 : 0];
    free_mesh(m);
    m->pos = calloc((size_t)count * 6, sizeof *m->pos);
    m->normal = calloc((size_t)count * 6, sizeof *m->normal);
    m->part = calloc((size_t)count * 2, 1);
    if (!m->pos || !m->normal || !m->part)
        goto done;
    float centre[3] = { 0, 0, 0 };
    int vertices = 0;
    float box_top = 1e30f, box_bottom = -1e30f;
    for (int i = 0; i < count; ++i)
        for (int k = 0; k < ((polygons[i].flags & RENDER_POLY_QUAD) ? 4 : 3); ++k) {
            box_top = fminf(box_top, polygons[i].position[k][1]);
            box_bottom = fmaxf(box_bottom, polygons[i].position[k][1]);
        }
    const float box_height = box_bottom - box_top;
    for (int i = 0; i < count; ++i) {
        const render_polygon* p = &polygons[i];
        const int quad = (p->flags & RENDER_POLY_QUAD) != 0;
        static const int order[2][3] = { { 0, 1, 2 }, { 1, 3, 2 } };
        for (int t = 0; t < (quad ? 2 : 1); ++t) {
            const int tri = m->count++;
            m->part[tri] = (unsigned char)polygon_part(p, quad, box_top, box_height);
            for (int k = 0; k < 3; ++k) {
                const int c = order[t][k];
                memcpy(m->pos[tri * 3 + k], p->position[c], sizeof m->pos[0]);
                memcpy(m->normal[tri * 3 + k], p->vnormal[c], sizeof m->normal[0]);
                for (int a = 0; a < 3; ++a)
                    centre[a] += p->position[c][a];
                ++vertices;
            }
        }
    }
    for (int a = 0; a < 3; ++a)
        centre[a] /= (float)(vertices ? vertices : 1);
    /* the winding: faces point out of the body whichever way the model's polygons wind */
    float outward = 0;
    for (int tri = 0; tri < m->count; ++tri) {
        const float *a = m->pos[tri * 3], *b = m->pos[tri * 3 + 1], *c = m->pos[tri * 3 + 2];
        const float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
        const float n[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };
        const float mid[3] = { (a[0] + b[0] + c[0]) / 3 - centre[0], (a[1] + b[1] + c[1]) / 3 - centre[1], (a[2] + b[2] + c[2]) / 3 - centre[2] };
        outward += n[0] * mid[0] + n[1] * mid[1] + n[2] * mid[2];
    }
    const float flip = outward < 0 ? -1.0f : 1.0f;
    for (int i = 0; i < m->count * 3; ++i)
        for (int a = 0; a < 3; ++a)
            m->normal[i][a] *= flip;
    /* the faces away from the viewer (he is at -z) are left out: the body is closed, they are never seen */
    {
        int kept = 0;
        for (int tri = 0; tri < m->count; ++tri) {
            const float *a = m->pos[tri * 3], *b = m->pos[tri * 3 + 1], *c = m->pos[tri * 3 + 2];
            const float nz = ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])) * flip;
            if (nz >= 0)
                continue;
            if (kept != tri) {
                memcpy(m->pos[kept * 3], m->pos[tri * 3], 3 * sizeof m->pos[0]);
                memcpy(m->normal[kept * 3], m->normal[tri * 3], 3 * sizeof m->normal[0]);
                m->part[kept] = m->part[tri];
            }
            ++kept;
        }
        m->count = kept;
    }
    /* the box, then the order: far to near by the triangle's depth (z grows away from the viewer), faces away from the viewer left out */
    for (int a = 0; a < 3; ++a)
        m->lo[a] = 1e30f, m->hi[a] = -1e30f;
    for (int i = 0; i < m->count * 3; ++i)
        for (int a = 0; a < 3; ++a) {
            m->lo[a] = fminf(m->lo[a], m->pos[i][a]);
            m->hi[a] = fmaxf(m->hi[a], m->pos[i][a]);
        }
    {
        int* order = malloc((size_t)m->count * sizeof *order);
        float* depth = malloc((size_t)m->count * sizeof *depth);
        if (!order || !depth) {
            free(order), free(depth);
            goto done;
        }
        for (int i = 0; i < m->count; ++i)
            order[i] = i, depth[i] = (m->pos[i * 3][2] + m->pos[i * 3 + 1][2] + m->pos[i * 3 + 2][2]) / 3;
        /* insertion by depth (a few hundred triangles, once) */
        for (int i = 1; i < m->count; ++i) {
            int v = order[i], j = i - 1;
            while (j >= 0 && depth[order[j]] < depth[v])
                order[j + 1] = order[j], --j;
            order[j + 1] = v;
        }
        float(*pos)[3] = malloc((size_t)m->count * 3 * sizeof *pos);
        float(*nor)[3] = malloc((size_t)m->count * 3 * sizeof *nor);
        unsigned char* part = malloc((size_t)m->count);
        if (pos && nor && part) {
            for (int i = 0; i < m->count; ++i) {
                memcpy(pos + i * 3, m->pos + order[i] * 3, 3 * sizeof *pos);
                memcpy(nor + i * 3, m->normal + order[i] * 3, 3 * sizeof *nor);
                part[i] = m->part[order[i]];
            }
            free(m->pos), free(m->normal), free(m->part);
            m->pos = pos, m->normal = nor, m->part = part;
            ok = 1;
        } else
            free(pos), free(nor), free(part);
        free(order), free(depth);
    }
    if (ok) { /* the outer silhouette: an edge no other face shares and no face covers just outside it */
        const int n = m->count;
        const float eps = 0.04f;
        m->edge = calloc((size_t)n * 3, sizeof *m->edge);
        for (int t = 0; m->edge && t < n; ++t)
            for (int e = 0; e < 3; ++e) {
                const int ia = e, ib = (e + 1) % 3, ic = (e + 2) % 3;
                const float *a = m->pos[t * 3 + ia], *b = m->pos[t * 3 + ib], *c = m->pos[t * 3 + ic];
                float dx = b[0] - a[0], dy = b[1] - a[1];
                const float len = sqrtf(dx * dx + dy * dy);
                if (len < 1e-3f)
                    continue;
                float nx = dy / len, ny = -dx / len;
                if (nx * (c[0] - a[0]) + ny * (c[1] - a[1]) > 0)
                    nx = -nx, ny = -ny; /* away from the third corner */
                const float px = (a[0] + b[0]) * 0.5f + nx * eps, py = (a[1] + b[1]) * 0.5f + ny * eps;
                int covered = 0;
                for (int u = 0; u < n && !covered; ++u) {
                    const float *p0 = m->pos[u * 3], *p1 = m->pos[u * 3 + 1], *p2 = m->pos[u * 3 + 2];
                    const float d0 = (p1[0] - p0[0]) * (py - p0[1]) - (p1[1] - p0[1]) * (px - p0[0]);
                    const float d1 = (p2[0] - p1[0]) * (py - p1[1]) - (p2[1] - p1[1]) * (px - p1[0]);
                    const float d2 = (p0[0] - p2[0]) * (py - p2[1]) - (p0[1] - p2[1]) * (px - p2[0]);
                    covered = (d0 >= 0 && d1 >= 0 && d2 >= 0) || (d0 <= 0 && d1 <= 0 && d2 <= 0);
                }
                if (covered)
                    continue;
                m->edge[m->edges].tri = t, m->edge[m->edges].a = (unsigned char)ia, m->edge[m->edges].b = (unsigned char)ib;
                m->edge[m->edges].normal[0] = nx, m->edge[m->edges].normal[1] = ny;
                ++m->edges;
            }
    }
    if (ok && getenv("ROOD_FIGURE_DUMP")) { /* the bones against the model: where each bone's vertices lie (to fill pc_hud_figure_bones from) */
        for (int b = 0; b < model.bones; ++b) {
            float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
            int n = 0;
            for (int i = 0; i < count; ++i) {
                const int corners = polygons[i].flags & RENDER_POLY_QUAD ? 4 : 3;
                for (int k = 0; k < corners; ++k)
                    if (polygons[i].bone[k] == b) {
                        ++n;
                        for (int a = 0; a < 3; ++a)
                            lo[a] = fminf(lo[a], polygons[i].position[k][a]), hi[a] = fmaxf(hi[a], polygons[i].position[k][a]);
                    }
            }
            fprintf(stderr, "[hud_figure] bone %2d parent %2d corners %3d  x %7.0f..%7.0f  y %7.0f..%7.0f  z %7.0f..%7.0f\n", b, model.bone[b].parent, n, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);
        }
        fprintf(stderr, "[hud_figure] %d triangles (%d outer edges), %d bones, winding %s\n", m->count, m->edges, model.bones, flip < 0 ? "flipped" : "kept");
    }
    if (ok)
        active = (int)(m - meshes);
done:
    free(polygons);
    if (anim)
        pc_nm_anim_close(anim);
    pc_nm_free(&model);
    free(file), free(common_data), free(battle_data);
    return ok;
}

void pc_hud_figure_prepare(void)
{
    if (!pc_hud_figure_native())
        return;
    const int same = built.valid && !memcmp(built.pose, pc_hud_figure_pose, sizeof built.pose) && !memcmp(built.view, pc_hud_figure_view, 2 * sizeof(float))
        && !memcmp(built.bones, pc_hud_figure_bones, sizeof built.bones) && built.hem == pc_hud_figure_hem;
    if (same || (build_failed && built.valid == 2 && !memcmp(built.pose, pc_hud_figure_pose, sizeof built.pose)))
        return;
    memcpy(built.pose, pc_hud_figure_pose, sizeof built.pose);
    memcpy(built.view, pc_hud_figure_view, sizeof built.view);
    memcpy(built.bones, pc_hud_figure_bones, sizeof built.bones);
    built.hem = pc_hud_figure_hem;
    build_failed = !build();
    built.valid = build_failed ? 2 : 1;
}

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static void direction(const float key[3], float out[3])
{
    const float az = key[0] * 0.01745329252f, el = key[1] * 0.01745329252f;
    /* toward the light: x right, y down (so up is -y), the viewer at -z */
    out[0] = sinf(az) * cosf(el), out[1] = -sinf(el), out[2] = -cosf(az) * cosf(el);
}

/* The outline: every outer edge of the silhouette swept by a disc of the outline's width (a quad outward and a quarter-disc fan at each end, so the corners are
 * round), opaque in the outline's colour out to that width, then a rim of the soft edge's width fading out. It is drawn first, under the figure, which covers
 * it inside the silhouette, so it only shows outside. The width is in game pixels of the screen's height; x is the view's k wider. */
static int outline_triangles(const figure_mesh* m, pc_figure_tri* out, int n, int max, float k, float soft_x, float soft_y)
{
    enum { SEGMENTS = 3 };
    const float w = pc_hud_figure_outline;
    unsigned char rgb[3];
    for (int c = 0; c < 3; ++c)
        rgb[c] = (unsigned char)(clamp01(pc_hud_figure_outline_color[c]) * 255.0f + 0.5f);
    const int soft = soft_x > 0 && soft_y > 0;
    const int most = 2 + 2 * SEGMENTS + (soft ? 2 + 4 * SEGMENTS : 0);
    const int faces = n;
#define PUSH(P0, P1, P2, C0, C1, C2, S) do { \
        pc_figure_tri* t_ = &out[n++]; \
        memcpy(t_->xy[0], (P0), sizeof t_->xy[0]), memcpy(t_->xy[1], (P1), sizeof t_->xy[1]), memcpy(t_->xy[2], (P2), sizeof t_->xy[2]); \
        for (int i_ = 0; i_ < 3; ++i_) \
            memcpy(t_->rgb[i_], rgb, 3); \
        t_->cover[0] = (C0), t_->cover[1] = (C1), t_->cover[2] = (C2), t_->soft = (S), t_->outline = 1; \
    } while (0)
    for (int e = 0; e < m->edges && n + most <= max; ++e) {
        const pc_figure_tri* f = &out[m->edge[e].tri < faces ? m->edge[e].tri : 0];
        const float* va = f->xy[m->edge[e].a];
        const float* vb = f->xy[m->edge[e].b];
        const float nx = m->edge[e].normal[0], ny = m->edge[e].normal[1];
        float tx = (vb[0] - va[0]) / k, ty = vb[1] - va[1]; /* along the edge, in unnarrowed units */
        const float len = sqrtf(tx * tx + ty * ty);
        if (len < 1e-4f)
            continue;
        tx /= len, ty /= len;
        const float rx[2] = { w * k, w * k + soft_x }, ry[2] = { w, w + soft_y }; /* the two rings' reach */
        /* the quad out from the edge */
        float qa[2] = { va[0] + nx * rx[0], va[1] + ny * ry[0] }, qb[2] = { vb[0] + nx * rx[0], vb[1] + ny * ry[0] };
        PUSH(va, vb, qb, 0, 0, 0, 0);
        PUSH(va, qb, qa, 0, 0, 0, 0);
        if (soft) {
            const float sa[2] = { va[0] + nx * rx[1], va[1] + ny * ry[1] }, sb[2] = { vb[0] + nx * rx[1], vb[1] + ny * ry[1] };
            PUSH(qa, qb, sb, 256, 256, 0, 1);
            PUSH(qa, sb, sa, 256, 0, 0, 1);
        }
        /* a quarter-disc at each end, from the normal round to the edge's own line */
        for (int end = 0; end < 2; ++end) {
            const float* v = end ? vb : va;
            const float sgn = end ? 1.0f : -1.0f;
            float prev[2][2], now[2][2];
            for (int j = 0; j <= SEGMENTS; ++j) {
                const float th = (float)j / SEGMENTS * 1.57079632679f, c = cosf(th), s = sinf(th);
                const float dx = nx * c + sgn * tx * s, dy = ny * c + sgn * ty * s;
                for (int r = 0; r < 2; ++r)
                    now[r][0] = v[0] + dx * rx[r], now[r][1] = v[1] + dy * ry[r];
                if (j) {
                    PUSH(v, prev[0], now[0], 0, 0, 0, 0);
                    if (soft) {
                        PUSH(prev[0], prev[1], now[1], 256, 0, 0, 1);
                        PUSH(prev[0], now[1], now[0], 256, 0, 256, 1);
                    }
                }
                memcpy(prev, now, sizeof prev);
            }
        }
    }
#undef PUSH
    return n;
}

int pc_hud_figure_triangles(const unsigned char status[5], float x, float y, float w, float h, float k, float soft_x, float soft_y, pc_figure_tri* out,
    int max, int* opaque)
{
    const figure_mesh* m = active >= 0 ? &meshes[active] : NULL;
    *opaque = 0;
    if (!m || !m->count || w <= 0 || h <= 0)
        return 0;
    /* the base colour of each part */
    float base[5][3], cap[5][3]; /* (cap: the sprite's own colour, which the lit model does not exceed) */
    for (int p = 0; p < 5; ++p) {
        const int s = status[p] < 5 ? status[p] : 0;
        float c[3];
        if (pc_hud_figure_colors[s][0] >= 0) {
            memcpy(c, pc_hud_figure_colors[s], sizeof c);
        } else { /* the game's colour word, 128 a channel: as the sprite's modulate */
            const unsigned word = game_colors[s];
            c[0] = clamp01((float)(word & 255) / 128.0f), c[1] = clamp01((float)(word >> 8 & 255) / 128.0f), c[2] = clamp01((float)(word >> 16 & 255) / 128.0f);
        }
        for (int a = 0; a < 3; ++a)
            cap[p][a] = fminf(c[a], 0.8118f); /* (the limb sprites are 207 of 255 at their brightest: the model is no lighter than they are) */
        const float luma = 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
        for (int a = 0; a < 3; ++a)
            base[p][a] = clamp01((luma + (c[a] - luma) * pc_hud_figure_saturation) * pc_hud_figure_brightness);
    }
    float key[3], fill[3];
    direction(pc_hud_figure_key, key), direction(pc_hud_figure_fill, fill);
    const float wrap = pc_hud_figure_wrap;
    /* the placement: the model's height is the box's (times the view's size), centred on it, then the offset */
    const float height = m->hi[1] - m->lo[1];
    const float scale = height > 0 ? h * pc_hud_figure_view[2] / height : 0;
    const float cx = (x + w * 0.5f) * k + pc_hud_figure_offset[0] * k, cy = y + h * 0.5f + pc_hud_figure_offset[1];
    const float mx = (m->lo[0] + m->hi[0]) * 0.5f, my = (m->lo[1] + m->hi[1]) * 0.5f;
    int n = 0;
    for (int tri = 0; tri < m->count && n < max; ++tri) {
        pc_figure_tri* t = &out[n++];
        memset(t->cover, 0, sizeof t->cover);
        t->soft = t->outline = 0;
        for (int i = 0; i < 3; ++i) {
            const float* p = m->pos[tri * 3 + i];
            const float* nv = m->normal[tri * 3 + i];
            t->xy[i][0] = cx + (p[0] - mx) * scale * k;
            t->xy[i][1] = cy + (p[1] - my) * scale;
            const float dk = clamp01((nv[0] * key[0] + nv[1] * key[1] + nv[2] * key[2] + wrap) / (1 + wrap));
            const float df = clamp01((nv[0] * fill[0] + nv[1] * fill[1] + nv[2] * fill[2] + wrap) / (1 + wrap));
            const float facing = clamp01(-nv[2]);
            const float rim = pc_hud_figure_rim[0] * powf(1.0f - facing, pc_hud_figure_rim[1]);
            for (int ch = 0; ch < 3; ++ch) {
                const float lit = pc_hud_figure_ambient + pc_hud_figure_key[2] * dk + pc_hud_figure_fill[2] * df * pc_hud_figure_fill_color[ch];
                t->rgb[i][ch] = (unsigned char)(fminf(clamp01(base[m->part[tri]][ch] * lit + rim), cap[m->part[tri]][ch]) * 255.0f + 0.5f);
            }
        }
    }
    *opaque = n;
    if (soft_x > 0 && soft_y > 0)
        for (int e = 0; e < m->edges && n + 2 <= max; ++e) { /* a strip along the edge: opaque on it, clear out at the soft edge's width */
            const int tri = m->edge[e].tri, a = m->edge[e].a, b = m->edge[e].b;
            const pc_figure_tri* f = &out[tri];
            const float ox = m->edge[e].normal[0] * soft_x, oy = m->edge[e].normal[1] * soft_y;
            const float qa[2] = { f->xy[a][0] + ox, f->xy[a][1] + oy }, qb[2] = { f->xy[b][0] + ox, f->xy[b][1] + oy };
            /* the strip carries the triangle's own mean colour, not the edge's: the edge's normals turn away from the light, and a darker rim would draw an outline */
            unsigned char mean[3];
            for (int ch = 0; ch < 3; ++ch)
                mean[ch] = (unsigned char)((f->rgb[0][ch] + f->rgb[1][ch] + f->rgb[2][ch] + 1) / 3);
            pc_figure_tri* t = &out[n++];
            memcpy(t->xy[0], f->xy[a], sizeof t->xy[0]), memcpy(t->xy[1], f->xy[b], sizeof t->xy[1]), memcpy(t->xy[2], qb, sizeof qb);
            for (int i = 0; i < 3; ++i)
                memcpy(t->rgb[i], mean, 3);
            t->cover[0] = 256, t->cover[1] = 256, t->cover[2] = 0, t->soft = 1, t->outline = 0;
            t = &out[n++];
            memcpy(t->xy[0], f->xy[a], sizeof t->xy[0]), memcpy(t->xy[1], qb, sizeof qb), memcpy(t->xy[2], qa, sizeof qa);
            for (int i = 0; i < 3; ++i)
                memcpy(t->rgb[i], mean, 3);
            t->cover[0] = 256, t->cover[1] = 0, t->cover[2] = 0, t->soft = 1, t->outline = 0;
        }
    if (pc_hud_figure_outline > 0)
        n = outline_triangles(m, out, n, max, k, soft_x, soft_y);
    return n;
}
