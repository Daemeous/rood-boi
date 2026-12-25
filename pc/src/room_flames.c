/* Candle and torch flames on their wicks (room_flames.h). */
#define _POSIX_C_SOURCE 200809L
#include "room_flames.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dev_state.h"
#include "scene_capture.h" /* pc_room_group_geometry */
#include "tex_provider.h"

extern pc_tex_view pc_renderer_tex_view(int renderer_side); /* (boot_runtime.c) */
extern int pc_room_loaded(void) __attribute__((weak)); /* (dev_state.c: the game's loaded room block) */
extern const unsigned char* pc_room_geometry(unsigned* length) __attribute__((weak));

/* The fixture scan's attachment (pc/tools/fixture_lib.py clusters): a fixture's body is the small connected objects (at
 * most MAX_POLYS polygons, MAX_DIAG units across) near its emitter. */
#define MAX_POLYS 80
#define MAX_DIAG 320.0f
#define ATTACH 48.0f /* from the flame's position: the quad's half height (about 24) and the scan's 24 */
#define WICK_RADIUS 8.0f /* how far beside the flame's position the wick may be (across, world units) */
#define WICK_BELOW 48.0f /* how far below it (the data puts it 22-25 above the wick) */
#define WICK_ABOVE 4.0f
#define THIN_SPAN 16.0f /* how wide a polygon of a wick's top may be (world units across, at its height): a candle's cap is, a floor's is not */
#define THIN_REACH 24.0f /* and all of them (a sconce's cap and its arm to the wall) */
#define COLUMN_DEPTH 16.0f /* a wick tops a column: its object within this far below the top... */
#define COLUMN_RADIUS 8.0f /* ...stays this narrow around it (a candle; a pyramid bracket's sides spread 10 out 12 down) */
#define ENCLOSE_RADIUS 40.0f /* a flame enclosed by its wick's object: that object above the flame within this far across... */
#define ENCLOSE_SECTORS 3 /* ...on this many of the eight sides (a lantern's or a cage's roof; a sconce's backplate is on one) */
#define MAX_FLAMES 512
#define MAX_GROUPS 4096

enum { SOURCE_NONE, SOURCE_FOUND, SOURCE_OVERRIDE, SOURCE_KEEP };
static const char* const source_names[] = { "none", "found", "override", "keep" };

typedef struct {
    unsigned index;
    float pivot[3]; /* the group's position (exact) */
    float wick[3]; /* (world, at load or from a correction) */
    int wick_group; /* the group its found wick lies on (-1 none): the wick moves with it */
    float wick_local[3]; /* the found wick in that group's frame */
    int source;
    float found[3]; /* the search's wick (also when a correction replaces it) */
    int found_ok;
    /* The quad (its first textured polygon): vertices (group-local), UVs, page and palette. */
    float vertex[4][3];
    int uv[4][2], quad;
    unsigned texture[2]; /* the polygon's words that name its texture (poly[6], poly[7]) */
    float bright[3]; /* the picture's bright centre on the quad (group-local) */
    int bright_ok; /* 1 found from the texels, 2 the picture's middle (no picture in them) */
    int reach[2][4]; /* what its picture reads of the texture memory (pc_tex_reach: its texels, its palette's row) */
    int reaches;
    int content[2]; /* where its picture's texels came from (a copy's source; else its own place) */
    int pending; /* written since its bright centre was found */
    int source_written; /* its copy's source written since the copy: what is read of the picture is not the source's now */
    float drawn[3]; /* where the bright centre was drawn last (world) */
    int drawn_ok;
} flame;

static struct {
    const void* data;
    unsigned length; /* the block's bytes */
    unsigned signature;
    int zone, room;
    int count;
    flame flames[MAX_FLAMES];
    short of_group[MAX_GROUPS]; /* group index -> flame + 1 */
    int written; /* the texture memory under a flame's picture was written since its bright centres were read */
    int loads; /* rooms loaded (RPC flames: a swinging part does not load the room again) */
    int reads; /* texture memory reads for the bright centres (RPC flames: only after writes under the pictures) */
    float camera[3][3], camera_t[3], inverse[3][3];
    int camera_ok;
} cur;

/* ---- corrections file ---- */

typedef struct {
    int zone, room, index, keep;
    float wick[3];
} anchor;
static anchor* anchors;
static int anchor_count, anchor_cap, anchors_loaded;

static const char* anchors_path(void)
{
    const char* env = getenv("ROOD_FLAME_ANCHORS");
    return env && *env ? env : "pc/assets/fixtures/flame_anchors.txt";
}
static void anchors_load(void)
{
    anchors_loaded = 1;
    anchor_count = 0;
    FILE* f = fopen(anchors_path(), "r");
    if (!f)
        return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        anchor a;
        memset(&a, 0, sizeof a);
        char kind[16];
        int n = sscanf(line, "%d %d %d %15s %f %f %f", &a.zone, &a.room, &a.index, kind, &a.wick[0], &a.wick[1], &a.wick[2]);
        if (n < 4 || line[0] == '#')
            continue;
        if (!strcmp(kind, "keep"))
            a.keep = 1;
        else if (strcmp(kind, "wick") || n != 7)
            continue;
        if (anchor_count == anchor_cap) {
            anchor_cap = anchor_cap ? anchor_cap * 2 : 32;
            anchors = realloc(anchors, (size_t)anchor_cap * sizeof *anchors);
        }
        anchors[anchor_count++] = a;
    }
    fclose(f);
}
static anchor* anchor_of(int zone, int room, unsigned index)
{
    if (!anchors_loaded)
        anchors_load();
    for (int i = 0; i < anchor_count; i++)
        if (anchors[i].zone == zone && anchors[i].room == room && anchors[i].index == (int)index)
            return &anchors[i];
    return NULL;
}
static void apply_anchor(flame* f)
{
    anchor* a = anchor_of(cur.zone, cur.room, f->index);
    if (a && a->keep)
        f->source = SOURCE_KEEP;
    else if (a)
        f->source = SOURCE_OVERRIDE, memcpy(f->wick, a->wick, sizeof f->wick);
    else if (f->found_ok)
        f->source = SOURCE_FOUND, memcpy(f->wick, f->found, sizeof f->wick);
    else
        f->source = SOURCE_NONE;
}

/* ---- the room's geometry, world space ---- */

static void rotation_yxz(const short angles[3], float r[3][3])
{
    double a[3];
    for (int k = 0; k < 3; k++)
        a[k] = angles[k] * (2 * 3.14159265358979323846 / 4096);
    double sx = sin(a[0]), cx = cos(a[0]), sy = sin(a[1]), cy = cos(a[1]), sz = sin(a[2]), cz = cos(a[2]);
    double rx[3][3] = { { 1, 0, 0 }, { 0, cx, -sx }, { 0, sx, cx } };
    double ry[3][3] = { { cy, 0, sy }, { 0, 1, 0 }, { -sy, 0, cy } };
    double rz[3][3] = { { cz, -sz, 0 }, { sz, cz, 0 }, { 0, 0, 1 } };
    double t[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            t[i][j] = 0;
            for (int k = 0; k < 3; k++)
                t[i][j] += ry[i][k] * rx[k][j];
        }
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            double s = 0;
            for (int k = 0; k < 3; k++)
                s += t[i][k] * rz[k][j];
            r[i][j] = (float)s;
        }
}
/* A polygon's vertices (group-local) as the game decodes them (room_geometry.c decode_vertices). */
static int decode(const unsigned* poly, unsigned shift, int quad, int v[4][3])
{
    const int base[3] = { (short)poly[0], (short)(poly[0] >> 16), (short)poly[1] };
    const signed char* d = (const signed char*)poly + 6;
    for (int c = 0; c < 3; c++)
        v[0][c] = base[c];
    for (int k = 1; k < 3; k++, d += 3)
        for (int c = 0; c < 3; c++)
            v[k][c] = (short)(base[c] + (int)((unsigned)(int)d[c] << shift));
    if (quad) {
        d = (const signed char*)(poly + 8);
        for (int c = 0; c < 3; c++)
            v[3][c] = (short)(base[c] + (int)((unsigned)(int)d[c] << shift));
    }
    return quad ? 4 : 3;
}

typedef struct {
    float p[3];
    int poly, group;
} wvert;
static int* parent;
static int find(int a)
{
    while (parent[a] != a)
        a = parent[a] = parent[parent[a]];
    return a;
}
static void unite(int a, int b)
{
    a = find(a), b = find(b);
    if (a != b)
        parent[a] = b;
}

/* Group g's place now: world = r * local + t. */
static void group_frame(const unsigned char* data, unsigned g, float r[3][3], float t[3])
{
    const unsigned char* group = data + 4 + g * 0x40;
    const short* position = (const short*)(group + 4);
    const short* angle_words = (const short*)(group + 0x10);
    const short angles[3] = { angle_words[0], angle_words[2], angle_words[4] };
    rotation_yxz(angles, r);
    t[0] = position[0], t[1] = position[2], t[2] = position[4];
}

/* The wick under each of `points` positions (world): found[i] and the group it lies on (group[i]) when found_ok[i]. */
static void wick_search(const unsigned char* data, unsigned length, const float (*point)[3], int points, float (*found)[3], int* group_of,
    int* found_ok)
{
    const unsigned count = *(const unsigned*)data;
    /* Every drawn polygon of the room but the flames (flag 0x400) and disabled groups (0x100), in world space; the black
     * outsides of walls (every vertex colour 0) are not objects. */
    int poly_cap = 4096, vert_cap = 16384, polys = 0, verts = 0;
    wvert* vert = malloc((size_t)vert_cap * sizeof *vert);
    parent = malloc((size_t)poly_cap * sizeof *parent);
    int* first = malloc((size_t)(poly_cap + 1) * sizeof *first); /* polygon -> its first vertex (each one's are in a row) */
    for (unsigned g = 0; g < count && g < MAX_GROUPS; g++) {
        const unsigned char* group = data + 4 + g * 0x40;
        unsigned flags = *(const unsigned*)group;
        if (flags & 0x500)
            continue;
        const short* position = (const short*)(group + 4);
        const short* angle_words = (const short*)(group + 0x10);
        const short angles[3] = { angle_words[0], angle_words[2], angle_words[4] };
        float r[3][3];
        int rotated = angles[0] | angles[1] | angles[2];
        if (rotated)
            rotation_yxz(angles, r);
        unsigned tris, quads;
        const unsigned* geometry = pc_room_group_geometry(data, length, g, &tris, &quads);
        if (!geometry || tris > 4096 || quads > 4096)
            continue;
        unsigned shift = flags & 0x800 ? 0 : 3;
        const unsigned* poly = geometry + 2;
        for (unsigned i = 0; i < tris + quads; i++) {
            int quad = i >= tris;
            unsigned colors = (poly[3] | poly[4] | poly[5] | (quad ? poly[9] : 0)) & 0xffffff;
            int v[4][3];
            int n = decode(poly, shift, quad, v);
            poly += quad ? 10 : 8;
            if (!colors)
                continue;
            if (polys == poly_cap) {
                parent = realloc(parent, (size_t)(poly_cap *= 2) * sizeof *parent);
                first = realloc(first, (size_t)(poly_cap + 1) * sizeof *first);
            }
            first[polys] = verts;
            if (verts + 4 > vert_cap)
                vert = realloc(vert, (size_t)(vert_cap *= 2) * sizeof *vert);
            parent[polys] = polys;
            for (int k = 0; k < n; k++) {
                wvert* w = &vert[verts++];
                for (int a = 0; a < 3; a++)
                    w->p[a] = rotated ? r[a][0] * v[k][0] + r[a][1] * v[k][1] + r[a][2] * v[k][2] : (float)v[k][a];
                w->p[0] += position[0], w->p[1] += position[2], w->p[2] += position[4];
                w->poly = polys, w->group = (int)g;
            }
            polys++;
        }
    }
    first[polys] = verts;
    /* Connected objects: polygons sharing a vertex (rounded to a unit). */
    unsigned slots = 1;
    while (slots < (unsigned)verts * 2)
        slots <<= 1;
    int* table = malloc(slots * sizeof *table);
    for (unsigned i = 0; i < slots; i++)
        table[i] = -1;
    for (int i = 0; i < verts; i++) {
        int key[3] = { (int)lroundf(vert[i].p[0]), (int)lroundf(vert[i].p[1]), (int)lroundf(vert[i].p[2]) };
        unsigned h = ((unsigned)key[0] * 73856093u ^ (unsigned)key[1] * 19349663u ^ (unsigned)key[2] * 83492791u) & (slots - 1);
        for (;; h = (h + 1) & (slots - 1)) {
            int j = table[h];
            if (j < 0) {
                table[h] = i;
                break;
            }
            if ((int)lroundf(vert[j].p[0]) == key[0] && (int)lroundf(vert[j].p[1]) == key[1] && (int)lroundf(vert[j].p[2]) == key[2]) {
                unite(vert[i].poly, vert[j].poly);
                break;
            }
        }
    }
    free(table);
    /* Each object's size: polygons and the diagonal of its box. */
    int* size = calloc((size_t)polys, sizeof *size);
    float(*lo)[3] = malloc((size_t)polys * sizeof *lo);
    float(*hi)[3] = malloc((size_t)polys * sizeof *hi);
    for (int i = 0; i < polys; i++)
        for (int a = 0; a < 3; a++)
            lo[i][a] = 1e30f, hi[i][a] = -1e30f;
    for (int i = 0; i < polys; i++)
        size[find(i)]++;
    for (int i = 0; i < verts; i++) {
        int c = find(vert[i].poly);
        for (int a = 0; a < 3; a++) {
            if (vert[i].p[a] < lo[c][a])
                lo[c][a] = vert[i].p[a];
            if (vert[i].p[a] > hi[c][a])
                hi[c][a] = vert[i].p[a];
        }
    }
    /* Each point (a flame's position): the topmost vertex under it, and its object's vertices at that height there (the
     * candle's top ring, or its tip). The object is the candle when it is small (the fixture scan's body: at most
     * MAX_POLYS polygons, MAX_DIAG across) and reaches the flame, or when it is a larger object (a candle sharing vertices
     * with its floor or stand). Either way it must be thin there: nothing of it at that height just beyond the wick
     * (WICK_RADIUS to twice that: a bonfire's logs), each polygon at the top beside the flame at most THIN_SPAN across at
     * that height and all of them at most THIN_REACH (a candle's cap, a sconce's cap and its arm to the wall; a floor, a
     * table top or a ledge, whose corner may lie beside a flame with nothing else near, is wider, and is not a wick). */
    for (int pi = 0; pi < points; pi++) {
        const float* at = point[pi];
        found_ok[pi] = 0;
        float best = 1e30f;
        int best_object = -1, best_group = -1;
        for (int i = 0; i < verts; i++) {
            const float* p = vert[i].p;
            float dx = p[0] - at[0], dz = p[2] - at[2], dy = p[1] - at[1];
            if (dx * dx + dz * dz > WICK_RADIUS * WICK_RADIUS || dy < -WICK_ABOVE || dy > WICK_BELOW)
                continue;
            if (p[1] < best)
                best = p[1], best_object = find(vert[i].poly), best_group = vert[i].group;
        }
        if (best_object < 0)
            continue;
        const int c = best_object;
        float d[3] = { hi[c][0] - lo[c][0], hi[c][1] - lo[c][1], hi[c][2] - lo[c][2] };
        int small = size[c] <= MAX_POLYS && d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= MAX_DIAG * MAX_DIAG;
        double sum[3] = { 0, 0, 0 };
        int n = 0, thin = 1;
        float all_lo[2] = { 1e30f, 1e30f }, all_hi[2] = { -1e30f, -1e30f }; /* (x, z) of the top polygons at that height */
        for (int i = 0; i < verts; i++) {
            const float* p = vert[i].p;
            if (find(vert[i].poly) != c || fabsf(p[1] - best) > 1)
                continue; /* (its vertices at the top's height: a lantern's roof or a sconce's backplate above is not the top) */
            float dx = p[0] - at[0], dz = p[2] - at[2], r2 = dx * dx + dz * dz;
            if (r2 > WICK_RADIUS * WICK_RADIUS) {
                if (r2 <= 4 * WICK_RADIUS * WICK_RADIUS)
                    thin = 0; /* (more of it at that height just beyond: a pile, a bonfire's logs) */
                continue;
            }
            for (int a = 0; a < 3; a++)
                sum[a] += p[a];
            n++;
            float lo2[2] = { 1e30f, 1e30f }, hi2[2] = { -1e30f, -1e30f };
            for (int k = first[vert[i].poly]; k < first[vert[i].poly + 1]; k++) {
                const float* q = vert[k].p;
                if (fabsf(q[1] - best) > 1)
                    continue; /* (its vertices at the top's height: a bowl's higher rim is not the top) */
                lo2[0] = fminf(lo2[0], q[0]), hi2[0] = fmaxf(hi2[0], q[0]);
                lo2[1] = fminf(lo2[1], q[2]), hi2[1] = fmaxf(hi2[1], q[2]);
            }
            if (hi2[0] - lo2[0] > THIN_SPAN || hi2[1] - lo2[1] > THIN_SPAN)
                thin = 0;
            for (int a = 0; a < 2; a++)
                all_lo[a] = fminf(all_lo[a], lo2[a]), all_hi[a] = fmaxf(all_hi[a], hi2[a]);
        }
        if (all_hi[0] - all_lo[0] > THIN_REACH || all_hi[1] - all_lo[1] > THIN_REACH)
            thin = 0;
        /* A candle's top: the column under it narrow (a candle, not the tip of a pyramid bracket), and the flame in the
         * open above it (not inside a lantern or a cage of the same object, whose bottom tip lies under its flame). */
        int column = 1, sectors = 0;
        if (n) {
            const float wx = (float)(sum[0] / n), wz = (float)(sum[2] / n);
            for (int i = 0; i < verts; i++) {
                const float* p = vert[i].p;
                if (find(vert[i].poly) != c)
                    continue;
                float dx = p[0] - wx, dz = p[2] - wz, r2 = dx * dx + dz * dz;
                if (p[1] > best + 1 && p[1] <= best + COLUMN_DEPTH && r2 <= 9 * COLUMN_RADIUS * COLUMN_RADIUS
                    && r2 > COLUMN_RADIUS * COLUMN_RADIUS)
                    column = 0;
                float ex = p[0] - at[0], ez = p[2] - at[2], e2 = ex * ex + ez * ez;
                if (p[1] < at[1] - 1 && e2 <= ENCLOSE_RADIUS * ENCLOSE_RADIUS && e2 > 4) {
                    int sector = (int)floorf((atan2f(ez, ex) + 3.14159265f) * (4 / 3.14159265f));
                    sectors |= 1 << (sector & 7);
                }
            }
        }
        int sides = 0;
        for (int k = 0; k < 8; k++)
            sides += sectors >> k & 1;
        if (!column || sides >= ENCLOSE_SECTORS)
            thin = 0;
        /* (attached: the object reaches the flame, as the scan attaches a body to its emitter) */
        float ax = fmaxf(lo[c][0] - at[0], at[0] - hi[c][0]);
        float ay = fmaxf(lo[c][1] - at[1], at[1] - hi[c][1]);
        float az = fmaxf(lo[c][2] - at[2], at[2] - hi[c][2]);
        if (n && thin && (!small || fmaxf(ax, fmaxf(ay, az)) <= ATTACH)) {
            for (int a = 0; a < 3; a++)
                found[pi][a] = (float)(sum[a] / n);
            group_of[pi] = best_group;
            found_ok[pi] = 1;
        }
    }
    free(size);
    free(lo);
    free(hi);
    free(vert);
    free(first);
    free(parent);
    parent = NULL;
}

/* ---- the pictures' bright centres ---- */

/* The bright centre of the texels a quad shows (UV box [u0, u1) x [v0, v1)), relative to the box: 1 when the texture
 * memory holds a picture there. */
static int bright_texels(const unsigned texture[2], int u0, int v0, int u1, int v1, float* cu, float* cv)
{
    if (u1 <= u0 || v1 <= v0 || u1 - u0 > 64 || v1 - v0 > 64)
        return 0;
    const pc_tex_view view = pc_renderer_tex_view(0);
    if (!pc_tex_view_valid(view))
        return 0;
    /* (the provider reads the words the polygon carries: its page in the second word's top half, its palette in the first's) */
    const int box[4] = { u0, v0, u1 - 1, v1 - 1 };
    const pc_tex_sampling sampling = pc_tex_describe(view.versions, texture[1] >> 16, texture[0] >> 16, 0, box);
    const int w = u1 - u0, h = v1 - v0, indexed = sampling.mode != PC_TEX_DIRECT16;
    uint16_t texels[64 * 64], colours[256];
    if (pc_tex_box_indices(view, &sampling, texels, 64 * 64) != (size_t)(w * h))
        return 0;
    const size_t entries = indexed ? pc_tex_palette_colours(view, &sampling, colours, 256) : 0;
    float lum[64][64], top = 0;
    for (int v = 0; v < h; v++)
        for (int u = 0; u < w; u++) {
            const unsigned texel = texels[v * w + u];
            const unsigned c = indexed ? (texel < entries ? colours[texel] : 0) : texel;
            float l = c ? 0.299f * (c & 31) + 0.587f * ((c >> 5) & 31) + 0.114f * ((c >> 10) & 31) : 0;
            lum[v][u] = l;
            if (l > top)
                top = l;
        }
    if (top < 4)
        return 0; /* (not loaded yet) */
    double sw = 0, su = 0, sv = 0;
    for (int v = v0; v < v1; v++)
        for (int u = u0; u < u1; u++) {
            float l = lum[v - v0][u - u0];
            if (l < top * 0.5f)
                continue;
            sw += (double)l * l, su += (double)l * l * (u - u0 + 0.5), sv += (double)l * l * (v - v0 + 0.5);
        }
    *cu = (float)(su / sw), *cv = (float)(sv / sw);
    return 1;
}
/* The quad's point at texel position (u, v): the affine map of its first three vertices. */
static int quad_point(const flame* f, float u, float v, float out[3])
{
    static const int pick[2][3] = { { 0, 1, 2 }, { 0, 1, 3 } };
    for (int k = 0; k < (f->quad ? 2 : 1); k++) {
        const int a = pick[k][0], b = pick[k][1], c = pick[k][2];
        float du1 = (float)(f->uv[b][0] - f->uv[a][0]), dv1 = (float)(f->uv[b][1] - f->uv[a][1]);
        float du2 = (float)(f->uv[c][0] - f->uv[a][0]), dv2 = (float)(f->uv[c][1] - f->uv[a][1]);
        float det = du1 * dv2 - du2 * dv1;
        if (fabsf(det) < 1e-6f)
            continue;
        float pu = u - (float)f->uv[a][0], pv = v - (float)f->uv[a][1];
        float s = (pu * dv2 - pv * du2) / det, t = (du1 * pv - dv1 * pu) / det;
        for (int i = 0; i < 3; i++)
            out[i] = f->vertex[a][i] + s * (f->vertex[b][i] - f->vertex[a][i]) + t * (f->vertex[c][i] - f->vertex[a][i]);
        return 1;
    }
    return 0;
}
/* The bright centres follow the pictures in the texture memory, by the game's writes (never by a time): a flame's
 * picture is replaced by a copy of one of its frames every few game frames, uploaded while the room loads, and put back
 * whole by a save state or a rewind. A picture copied from a place read before takes that reading; otherwise the
 * picture is read (each frame's place once a room). So the placement is the picture's: a rewind places it the same. */
#define SEEN_MAX 128
static struct {
    int count;
    struct {
        int at[2], size[2]; /* the picture's place (VRAM halfwords) and size */
        unsigned texture[2];
        int uv[4][2];
        float texel[2];
        int ok;
    } e[SEEN_MAX];
} seen; /* the pictures read in this room, by place */
static int seen_overlaps(int i, int x0, int y0, int x1, int y1)
{
    return x0 < seen.e[i].at[0] + seen.e[i].size[0] && seen.e[i].at[0] <= x1 && y0 < seen.e[i].at[1] + seen.e[i].size[1]
        && seen.e[i].at[1] <= y1;
}
static void find_brights(void)
{
    if (!cur.written)
        return;
    cur.written = 0;
    for (int fi = 0; fi < cur.count; fi++) {
        flame* f = &cur.flames[fi];
        if (!f->pending)
            continue;
        f->pending = 0;
        int u0 = 255, v0 = 255, u1 = 0, v1 = 0;
        for (int k = 0; k < (f->quad ? 4 : 3); k++) {
            u0 = f->uv[k][0] < u0 ? f->uv[k][0] : u0, u1 = f->uv[k][0] > u1 ? f->uv[k][0] : u1;
            v0 = f->uv[k][1] < v0 ? f->uv[k][1] : v0, v1 = f->uv[k][1] > v1 ? f->uv[k][1] : v1;
        }
        const int size[2] = { f->reach[0][2] - f->reach[0][0] + 1, f->reach[0][3] - f->reach[0][1] + 1 };
        int hit = -1;
        for (int i = 0; i < seen.count && hit < 0; i++)
            if (!memcmp(seen.e[i].at, f->content, sizeof f->content) && !memcmp(seen.e[i].size, size, sizeof size)
                && !memcmp(seen.e[i].texture, f->texture, sizeof f->texture) && !memcmp(seen.e[i].uv, f->uv, sizeof f->uv))
                hit = i;
        float cu = 0, cv = 0;
        int ok;
        if (hit >= 0) {
            cu = seen.e[hit].texel[0], cv = seen.e[hit].texel[1], ok = seen.e[hit].ok;
        } else {
            cur.reads++;
            ok = bright_texels(f->texture, u0, v0, u1, v1, &cu, &cv);
            /* (kept by the copy's source only while the source still holds what was copied) */
            if (seen.count < SEEN_MAX && !f->source_written) {
                int i = seen.count++;
                memcpy(seen.e[i].at, f->content, sizeof f->content), memcpy(seen.e[i].size, size, sizeof size);
                memcpy(seen.e[i].texture, f->texture, sizeof f->texture), memcpy(seen.e[i].uv, f->uv, sizeof f->uv);
                seen.e[i].texel[0] = cu, seen.e[i].texel[1] = cv, seen.e[i].ok = ok;
            }
        }
        f->bright_ok = 0;
        if (ok && quad_point(f, (float)u0 + cu, (float)v0 + cv, f->bright)) {
            f->bright_ok = 1;
        } else if (quad_point(f, (u0 + u1) * 0.5f, (v0 + v1) * 0.5f, f->bright)) {
            f->bright_ok = 2; /* (no picture there yet: its middle, until one is written) */
        }
    }
}
/* hw_cmd.c, as the game writes the texture memory: the rectangle (inclusive), and for a copy where it came from (else
 * -1). */
void pc_room_flames_texture_written(int x0, int y0, int x1, int y1, int from_x, int from_y)
{
    /* (what was read of the written place is gone; the place a picture lies at holds what was written there) */
    for (int i = 0; i < seen.count;)
        if (seen_overlaps(i, x0, y0, x1, y1))
            seen.e[i] = seen.e[--seen.count];
        else
            i++;
    for (int fi = 0; fi < cur.count; fi++) {
        flame* f = &cur.flames[fi];
        const int* c = f->content;
        const int w = f->reach[0][2] - f->reach[0][0], h = f->reach[0][3] - f->reach[0][1];
        if (f->pending && (c[0] != f->reach[0][0] || c[1] != f->reach[0][1]) && x0 <= c[0] + w && c[0] <= x1 && y0 <= c[1] + h
            && c[1] <= y1)
            f->source_written = 1; /* (the copy's source changed before its picture was read) */
        for (int r = 0; r < f->reaches; r++) {
            const int* b = f->reach[r];
            if (!(x0 <= b[2] && b[0] <= x1 && y0 <= b[3] && b[1] <= y1))
                continue;
            cur.written = f->pending = 1;
            if (r == 0 && from_x >= 0 && x0 <= b[0] && b[2] <= x1 && y0 <= b[1] && b[3] <= y1)
                f->content[0] = from_x + b[0] - x0, f->content[1] = from_y + b[1] - y0; /* a copy of the frame there */
            else
                f->content[0] = f->reach[0][0], f->content[1] = f->reach[0][1]; /* what lies there now */
            f->source_written = 0;
            if (r == 1)
                seen.count = 0; /* (its palette: every reading with it) */
        }
    }
}

/* ---- per frame ---- */

static unsigned room_signature(const unsigned char* data, unsigned count)
{
    /* The groups' geometry offsets (as scene_capture.c's signature) and which are flames and shown (0x400, 0x100): what
     * is searched. Not their places and angles: the game moves those while the room is up (a chest lid's swing writes
     * its group's angles every frame), and flames follow them as they are drawn. An event script showing a candle or a
     * flame searches again, so the wicks are the shown room's, whatever was shown when it loaded. */
    unsigned hash = count * 2654435761u;
    for (unsigned g = 0; g < count && g < MAX_GROUPS; g++) {
        const unsigned char* group = data + 4 + g * 0x40;
        hash = (hash ^ *(const unsigned*)(group + 0x1c)) * 16777619u;
        hash = (hash ^ (*(const unsigned*)group & 0x500)) * 16777619u;
    }
    return hash;
}
static void load_room(const unsigned char* data, unsigned count)
{
    struct pc_dev_state s;
    memset(&s, 0, sizeof s);
    if (pc_dev_state)
        pc_dev_state(&s);
    cur.zone = s.zone, cur.room = s.room;
    cur.count = 0;
    cur.written = 1;
    seen.count = 0;
    cur.loads++;
    memset(cur.of_group, 0, sizeof cur.of_group);
    for (unsigned g = 0; g < count && g < MAX_GROUPS && cur.count < MAX_FLAMES; g++) {
        const unsigned char* group = data + 4 + g * 0x40;
        unsigned flags = *(const unsigned*)group;
        if (!(flags & 0x400) || (flags & 0x100))
            continue;
        unsigned tris, quads;
        const unsigned* geometry = pc_room_group_geometry(data, cur.length, g, &tris, &quads);
        if (!geometry || (!tris && !quads) || tris > 64 || quads > 64)
            continue;
        flame* f = &cur.flames[cur.count];
        memset(f, 0, sizeof *f);
        f->index = g;
        f->wick_group = -1;
        const short* position = (const short*)(group + 4);
        f->pivot[0] = position[0], f->pivot[1] = position[2], f->pivot[2] = position[4];
        /* its picture: the first polygon (a flame is one quad) */
        const unsigned* poly = geometry + 2;
        f->quad = tris == 0;
        int v[4][3];
        int n = decode(poly, flags & 0x800 ? 0 : 3, f->quad, v);
        for (int k = 0; k < n; k++)
            for (int a = 0; a < 3; a++)
                f->vertex[k][a] = (float)v[k][a];
        unsigned uv[4] = { poly[6], poly[7], (poly[4] >> 24) | ((poly[5] >> 24) << 8),
            f->quad ? (poly[8] >> 24) | ((poly[9] >> 24) << 8) : 0 };
        for (int k = 0; k < 4; k++)
            f->uv[k][0] = uv[k] & 0xff, f->uv[k][1] = (uv[k] >> 8) & 0xff;
        f->texture[0] = poly[6], f->texture[1] = poly[7];
        {
            int u0 = 255, v0 = 255, u1 = 0, v1 = 0;
            for (int k = 0; k < (f->quad ? 4 : 3); k++) {
                u0 = f->uv[k][0] < u0 ? f->uv[k][0] : u0, u1 = f->uv[k][0] > u1 ? f->uv[k][0] : u1;
                v0 = f->uv[k][1] < v0 ? f->uv[k][1] : v0, v1 = f->uv[k][1] > v1 ? f->uv[k][1] : v1;
            }
            const int box[4] = { u0, v0, u1 > u0 ? u1 - 1 : u0, v1 > v0 ? v1 - 1 : v0 };
            const pc_tex_sampling sampling = pc_tex_describe(NULL, f->texture[1] >> 16, f->texture[0] >> 16, 0, box);
            f->reaches = pc_tex_reach(&sampling, f->reach);
            f->content[0] = f->reach[0][0], f->content[1] = f->reach[0][1];
            f->pending = 1;
        }
        cur.of_group[g] = (short)(cur.count + 1);
        cur.count++;
    }
    if (cur.count) {
        static float point[MAX_FLAMES][3], found[MAX_FLAMES][3];
        static int found_ok[MAX_FLAMES], group_of[MAX_FLAMES];
        for (int i = 0; i < cur.count; i++)
            memcpy(point[i], cur.flames[i].pivot, sizeof point[i]);
        wick_search(data, cur.length, (const float (*)[3])point, cur.count, found, group_of, found_ok);
        for (int i = 0; i < cur.count; i++) {
            flame* f = &cur.flames[i];
            f->found_ok = found_ok[i];
            if (!f->found_ok)
                continue;
            memcpy(f->found, found[i], sizeof found[i]);
            /* (kept in its group's frame: a candle the game moves keeps its flame) */
            float r[3][3], t[3];
            group_frame(data, (unsigned)group_of[i], r, t);
            f->wick_group = group_of[i];
            for (int a = 0; a < 3; a++)
                f->wick_local[a] = r[0][a] * (found[i][0] - t[0]) + r[1][a] * (found[i][1] - t[1]) + r[2][a] * (found[i][2] - t[2]);
        }
    }
    for (int i = 0; i < cur.count; i++)
        apply_anchor(&cur.flames[i]);
    int found = 0;
    for (int i = 0; i < cur.count; i++)
        found += cur.flames[i].source == SOURCE_FOUND || cur.flames[i].source == SOURCE_OVERRIDE;
    if (cur.count)
        fprintf(stderr, "[render] room flames: %d, %d on their wicks\n", cur.count, found);
}

static void invert(const float m[3][3], float out[3][3])
{
    double c[3][3] = {
        { m[1][1] * m[2][2] - m[1][2] * m[2][1], m[0][2] * m[2][1] - m[0][1] * m[2][2], m[0][1] * m[1][2] - m[0][2] * m[1][1] },
        { m[1][2] * m[2][0] - m[1][0] * m[2][2], m[0][0] * m[2][2] - m[0][2] * m[2][0], m[0][2] * m[1][0] - m[0][0] * m[1][2] },
        { m[1][0] * m[2][1] - m[1][1] * m[2][0], m[0][1] * m[2][0] - m[0][0] * m[2][1], m[0][0] * m[1][1] - m[0][1] * m[1][0] },
    };
    double det = m[0][0] * c[0][0] + m[0][1] * c[1][0] + m[0][2] * c[2][0];
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++)
            out[a][b] = det != 0 ? (float)(c[a][b] / det) : (a == b);
}

void pc_room_flames_frame(const void* data, const float camera[3][3], const float translation[3])
{
    if (!data)
        return;
    unsigned length = 0;
    if (!pc_room_geometry || pc_room_geometry(&length) != data || length < 4)
        return; /* (only the game's loaded room block, whose length is known) */
    unsigned count = *(const unsigned*)data;
    if (count > MAX_GROUPS || 4 + count * 0x40 > length)
        return;
    unsigned signature = room_signature(data, count);
    if (data != cur.data || length != cur.length || signature != cur.signature) {
        cur.data = data, cur.length = length, cur.signature = signature;
        load_room(data, count);
    }
    memcpy(cur.camera, camera, sizeof cur.camera);
    memcpy(cur.camera_t, translation, sizeof cur.camera_t);
    invert(cur.camera, cur.inverse);
    cur.camera_ok = 1;
    if (cur.count)
        find_brights();
}

typedef struct {
    short m[3][3];
    short pad;
    int t[3];
} gte_matrix; /* libgte MATRIX */

/* The flame's wick now (world): a found one where its group is now, a correction where it was put. */
static void live_wick(const flame* f, float out[3])
{
    if (f->source != SOURCE_FOUND || f->wick_group < 0) {
        memcpy(out, f->wick, 3 * sizeof *out);
        return;
    }
    float r[3][3], t[3];
    group_frame(cur.data, (unsigned)f->wick_group, r, t);
    for (int a = 0; a < 3; a++)
        out[a] = r[a][0] * f->wick_local[0] + r[a][1] * f->wick_local[1] + r[a][2] * f->wick_local[2] + t[a];
}
/* The room the flames were found in is the one loaded now (RPC: never a block the game has let go). */
static int room_current(void)
{
    unsigned length = 0;
    return cur.data && pc_room_loaded && pc_room_loaded() && pc_room_geometry && pc_room_geometry(&length) == cur.data
        && length == cur.length;
}

int pc_room_flame_transform(const void* data, unsigned index, const void* view, float rotation[3][3], float translation[3])
{
    if (!cur.camera_ok || data != cur.data || index >= MAX_GROUPS || !cur.of_group[index])
        return 0;
    flame* f = &cur.flames[cur.of_group[index] - 1];
    const gte_matrix* mv = view;
    float m[3][3];
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++)
            m[a][b] = mv->m[a][b] / 4096.0f;
    /* Facing the render camera: the game's matrix holds the quad in its view's plane (its roll and scale); world = the
     * render camera's inverse times it. */
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++)
            rotation[a][b] = cur.inverse[a][0] * m[0][b] + cur.inverse[a][1] * m[1][b] + cur.inverse[a][2] * m[2][b];
    /* (the game's place now: a group the game moves is drawn where it moved) */
    const short* position = (const short*)((const unsigned char*)data + 4 + index * 0x40 + 4);
    translation[0] = position[0], translation[1] = position[2], translation[2] = position[4];
    if ((f->source == SOURCE_FOUND || f->source == SOURCE_OVERRIDE) && f->bright_ok) {
        /* The bright centre over the wick on the screen: the position moved onto the wick's vertical line (its height
         * kept), then the quad moved across the view (which keeps its depth) until the centre is on the wick's line of
         * sight. */
        float wick[3];
        live_wick(f, wick);
        translation[0] = wick[0], translation[2] = wick[2];
        float b[3], vb[3], vw[3];
        for (int a = 0; a < 3; a++)
            b[a] = rotation[a][0] * f->bright[0] + rotation[a][1] * f->bright[1] + rotation[a][2] * f->bright[2] + translation[a];
        for (int a = 0; a < 3; a++) {
            vb[a] = cur.camera[a][0] * b[0] + cur.camera[a][1] * b[1] + cur.camera[a][2] * b[2] + cur.camera_t[a];
            vw[a] = cur.camera[a][0] * wick[0] + cur.camera[a][1] * wick[1] + cur.camera[a][2] * wick[2] + cur.camera_t[a];
        }
        if (vw[2] > 1 && vb[2] > 1) {
            float shift = vw[0] * vb[2] / vw[2] - vb[0];
            for (int a = 0; a < 3; a++)
                translation[a] += cur.inverse[a][0] * shift;
        }
    }
    if (f->bright_ok) {
        for (int a = 0; a < 3; a++)
            f->drawn[a] = rotation[a][0] * f->bright[0] + rotation[a][1] * f->bright[1] + rotation[a][2] * f->bright[2] + translation[a];
        f->drawn_ok = 1;
    }
    return 1;
}

/* ---- RPC ---- */

static int put_vec(char* out, int size, int used, const char* name, const float* v, int ok)
{
    if (used < 0 || used >= size)
        return -1;
    int n = ok ? snprintf(out + used, (size_t)(size - used), ",\"%s\":[%.3f,%.3f,%.3f]", name, v[0], v[1], v[2])
               : snprintf(out + used, (size_t)(size - used), ",\"%s\":null", name);
    return n < 0 || used + n >= size ? -1 : used + n;
}
int pc_room_flames_search(const float at[3], float wick[3])
{
    if (!room_current())
        return -1;
    int ok = 0, group = -1;
    wick_search(cur.data, cur.length, (const float (*)[3])at, 1, (float (*)[3])wick, &group, &ok);
    return ok;
}
int pc_room_flames_json(char* out, int size)
{
    const int current = room_current();
    int used = snprintf(out, (size_t)size, "{\"zone\":%d,\"room\":%d,\"count\":%d,\"loads\":%d,\"reads\":%d,\"file\":\"%s\",\"camera\":{\"rotation\":[",
        cur.zone, cur.room, current ? cur.count : 0, cur.loads, cur.reads, anchors_path());
    for (int a = 0; a < 3 && used < size; a++)
        used += snprintf(out + used, (size_t)(size - used), "%s[%.6f,%.6f,%.6f]", a ? "," : "", cur.camera[a][0], cur.camera[a][1], cur.camera[a][2]);
    if (used < size)
        used += snprintf(out + used, (size_t)(size - used), "],\"translation\":[%.3f,%.3f,%.3f]},\"flames\":[", cur.camera_t[0], cur.camera_t[1], cur.camera_t[2]);
    for (int i = 0; current && i < cur.count && used >= 0 && used < size; i++) {
        const flame* f = &cur.flames[i];
        used += snprintf(out + used, (size_t)(size - used), "%s{\"index\":%u,\"source\":\"%s\",\"bright_from\":\"%s\",\"wick_group\":%d", i ? "," : "",
            f->index, source_names[f->source], f->bright_ok == 1 ? "texels" : f->bright_ok == 2 ? "middle" : "none", f->wick_group);
        used = put_vec(out, size, used, "pivot", f->pivot, 1);
        int on_wick = f->source == SOURCE_FOUND || f->source == SOURCE_OVERRIDE;
        float wick[3];
        live_wick(f, wick);
        used = put_vec(out, size, used, "wick", wick, on_wick);
        used = put_vec(out, size, used, "found", f->found, f->found_ok);
        used = put_vec(out, size, used, "bright", f->bright, f->bright_ok);
        used = put_vec(out, size, used, "drawn", f->drawn, f->drawn_ok);
        float vd[3], vw[3];
        for (int a = 0; a < 3; a++) {
            vd[a] = cur.camera[a][0] * f->drawn[0] + cur.camera[a][1] * f->drawn[1] + cur.camera[a][2] * f->drawn[2] + cur.camera_t[a];
            vw[a] = cur.camera[a][0] * wick[0] + cur.camera[a][1] * wick[1] + cur.camera[a][2] * wick[2] + cur.camera_t[a];
        }
        for (int k = 0; k < (f->quad ? 4 : 3) && used >= 0 && used < size; k++)
            used += snprintf(out + used, (size_t)(size - used), "%s[%g,%g,%g,%d,%d]%s", k ? "," : ",\"quad\":[", f->vertex[k][0],
                f->vertex[k][1], f->vertex[k][2], f->uv[k][0], f->uv[k][1], k == (f->quad ? 3 : 2) ? "]" : "");
        used = put_vec(out, size, used, "view_drawn", vd, f->drawn_ok);
        used = put_vec(out, size, used, "view_wick", vw, on_wick);
        if (used >= 0 && used < size)
            used += snprintf(out + used, (size_t)(size - used), "}");
    }
    if (used < 0 || used + 3 > size)
        return -1;
    used += snprintf(out + used, (size_t)(size - used), "]}");
    return used;
}
int pc_room_flames_set(int index, const float* wick, int keep)
{
    if (!room_current() || index < 0 || index >= MAX_GROUPS || !cur.of_group[index])
        return 0;
    anchor* a = anchor_of(cur.zone, cur.room, (unsigned)index);
    if (keep < 0) {
        if (a)
            *a = anchors[--anchor_count];
    } else {
        if (!a) {
            if (anchor_count == anchor_cap) {
                anchor_cap = anchor_cap ? anchor_cap * 2 : 32;
                anchors = realloc(anchors, (size_t)anchor_cap * sizeof *anchors);
            }
            a = &anchors[anchor_count++];
            memset(a, 0, sizeof *a);
            a->zone = cur.zone, a->room = cur.room, a->index = index;
        }
        a->keep = keep > 0;
        if (!a->keep && wick)
            memcpy(a->wick, wick, sizeof a->wick);
    }
    apply_anchor(&cur.flames[cur.of_group[index] - 1]);
    return 1;
}
static int anchor_order(const void* pa, const void* pb)
{
    const anchor *a = pa, *b = pb;
    return a->zone != b->zone ? a->zone - b->zone : a->room != b->room ? a->room - b->room : a->index - b->index;
}
int pc_room_flames_save(char* message, int size)
{
    if (!anchors_loaded)
        anchors_load();
    FILE* f = fopen(anchors_path(), "w");
    if (!f) {
        snprintf(message, (size_t)size, "cannot write %s", anchors_path());
        return 0;
    }
    qsort(anchors, (size_t)anchor_count, sizeof *anchors, anchor_order);
    fprintf(f, "# Flames whose wick the room search gets wrong (pc/src/room_flames.h): <zone> <room> <group> wick <x> <y> <z> | keep\n");
    for (int i = 0; i < anchor_count; i++) {
        if (anchors[i].keep)
            fprintf(f, "%d %d %d keep\n", anchors[i].zone, anchors[i].room, anchors[i].index);
        else
            fprintf(f, "%d %d %d wick %g %g %g\n", anchors[i].zone, anchors[i].room, anchors[i].index, anchors[i].wick[0], anchors[i].wick[1],
                anchors[i].wick[2]);
    }
    fclose(f);
    snprintf(message, (size_t)size, "%d corrections written to %s", anchor_count, anchors_path());
    return 1;
}
