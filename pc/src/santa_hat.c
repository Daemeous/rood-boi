/* Santa hats (setting santa_hats, System > Gameplay; off by default): a hat on every character whose head the game's data names.
 *
 * Drawing only. The hat is a mesh of our own (no texture, no game file) drawn as instances of the character's own draw list
 * (actor_native.c submit), placed by the head bone's matrix: it goes wherever the model goes (interpolation, the pose blend,
 * fades, hidden actors).
 *
 * Which bone: the armature's tag 2 (+8) is the bone the game turns when a character looks at something (30DB0.c
 * vs_actors_startHeadTracking). On most models that is the neck and the head is its one child with a real number of vertices;
 * on the others the bone carries the head itself. Models without the tag, or with nothing on it, go without.
 *
 * In the head bone's space +x is up (a bone's children sit along its length), -y the face, z side to side. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "render.h"
#include "santa_hat.h"
#include "native_model/native_model.h"

#define HEAD_VERTICES 10 /* fewer than this on a bone is a neck or a joint, not a head */
#define SEGMENTS 16

static unsigned word_at(const unsigned char* p)
{
    unsigned v;
    memcpy(&v, p, 4);
    return v;
}

/* Heads the general rule does not fit: beasts whose head bone runs along the snout, and heads whose horns or ears mislead the measure.
 * A model is known by the first eight bytes of its file's header (bones, vertex groups, polygon counts), so a family's recoloured members
 * share an entry. */
typedef struct {
    unsigned char head[8];
    signed char bone; /* -1: the rule's */
    short up;         /* degrees from +x towards +y to the head's up */
    float size, raise, forward; /* the measured size's factor; moves, in hat sizes. size 0: no hat */
} odd_head;
static const odd_head odd_heads[] = {
    { { 24, 20, 245, 0, 64, 0, 9, 0 }, -1, 0, 0.65f, -0.35f, 0.0f }, /* 1C goblins: the ears */
    { { 24, 20, 231, 0, 62, 0, 48, 0 }, -1, 0, 0.65f, -0.35f, 0.0f }, /* 1D goblins: the ears */
    { { 24, 21, 254, 0, 49, 0, 47, 0 }, 11, 90, 1.0f, 0.0f, -0.2f }, /* 1E orcs */
    { { 24, 21, 244, 0, 86, 0, 64, 0 }, 11, 90, 1.0f, 0.0f, -0.2f }, /* 1F orcs */
    { { 26, 23, 32, 1, 81, 0, 59, 0 }, -1, -45, 1.0f, 0.0f, 0.0f }, /* 20 lizardmen */
    { { 28, 25, 246, 0, 64, 0, 24, 0 }, 13, 90, 1.0f, 0.0f, -0.2f }, /* 24 imps */
    { { 28, 25, 248, 0, 63, 0, 24, 0 }, 13, 90, 1.0f, 0.0f, -0.2f }, /* D0 imps */
    { { 31, 25, 220, 1, 73, 0, 42, 0 }, 12, 120, 0.42f, -0.2f, -1.1f }, /* 25 minotaurs: the horns */
    { { 31, 28, 226, 1, 75, 0, 39, 0 }, 12, 120, 0.42f, -0.2f, -1.1f }, /* 35 minotaurs: the horns */
    { { 31, 25, 7, 2, 128, 0, 102, 0 }, 12, 120, 0.42f, -0.2f, -1.1f }, /* 61 minotaurs: the horns */
    { { 30, 27, 78, 1, 44, 0, 29, 0 }, 18, 0, 1.1f, 0.0f, 0.0f }, /* 2F the headdress */
    { { 38, 35, 138, 2, 38, 0, 0, 0 }, 30, 115, 0.65f, 0.0f, -0.9f }, /* 3A dragons */
    { { 38, 35, 138, 2, 2, 0, 0, 0 }, 30, 115, 0.65f, 0.0f, -0.9f }, /* 3B dragons */
    { { 38, 35, 136, 2, 3, 0, 0, 0 }, 30, 115, 0.65f, 0.0f, -0.9f }, /* 6A dragons */
    { { 38, 35, 127, 2, 3, 0, 9, 0 }, 30, 115, 0.65f, 0.0f, -0.9f }, /* 6B dragons */
    { { 27, 24, 45, 1, 35, 0, 38, 0 }, 4, 153, 1.5f, 0.45f, 0.0f }, /* 3C harpies */
    { { 39, 38, 205, 2, 165, 0, 74, 0 }, 27, 110, 0.62f, 0.0f, -0.9f }, /* 3D wyverns, drakes */
    { { 39, 38, 121, 2, 107, 0, 148, 0 }, 27, 110, 0.62f, 0.0f, -0.9f }, /* 3E wyverns, drakes */
    { { 39, 38, 210, 2, 145, 0, 56, 0 }, 27, 110, 0.62f, 0.0f, -0.9f }, /* 3F wyverns, drakes */
    { { 39, 38, 119, 3, 110, 0, 2, 0 }, 27, 110, 0.62f, 0.0f, -0.9f }, /* 41 wyverns, drakes */
    { { 39, 38, 41, 3, 167, 0, 8, 0 }, 27, 110, 0.62f, 0.0f, -0.9f }, /* 42 wyverns, drakes */
    { { 39, 38, 251, 2, 183, 0, 28, 0 }, 27, 110, 0.62f, 0.0f, -0.9f }, /* 43 wyverns, drakes */
    { { 39, 38, 233, 2, 106, 0, 29, 0 }, 27, 110, 0.95f, 0.35f, -0.7f }, /* 40 */
    { { 37, 36, 119, 2, 120, 0, 150, 0 }, 28, 110, 0.8f, 0.0f, -0.6f }, /* 44 */
    { { 30, 26, 87, 1, 114, 0, 110, 0 }, 14, 0, 0.5f, 0.0f, 0.0f }, /* 62 */
    { { 30, 18, 170, 1, 28, 1, 10, 0 }, 8, 40, 0.7f, 0.0f, 0.0f }, /* 64 golems: the shoulders */
    { { 28, 24, 1, 1, 65, 0, 92, 0 }, 8, 0, 1.0f, 0.0f, 0.0f }, /* 03 no look tag: Merlose */
    { { 28, 24, 232, 0, 74, 0, 92, 0 }, 8, 0, 1.0f, 0.0f, 0.0f }, /* 9C no look tag: Merlose */
    { { 23, 20, 215, 0, 87, 0, 39, 0 }, 12, 0, 1.0f, 0.0f, 0.0f }, /* 07 */
    { { 36, 33, 251, 0, 104, 0, 158, 0 }, 12, 0, 1.0f, 0.0f, 0.0f }, /* 9B */
    { { 32, 31, 197, 0, 111, 0, 210, 0 }, 11, 0, 1.0f, 0.0f, 0.0f }, /* 99 */
    { { 25, 21, 218, 0, 92, 0, 139, 0 }, 11, 0, 1.0f, 0.0f, 0.0f }, /* 9A */
    { { 26, 23, 125, 0, 104, 0, 150, 0 }, 11, 0, 1.0f, 0.0f, 0.0f }, /* 9D */
    { { 32, 26, 46, 1, 128, 0, 59, 0 }, 14, 0, 1.0f, 0.0f, 0.0f }, /* 9E */
    { { 32, 27, 106, 1, 86, 0, 122, 0 }, 14, 0, 1.0f, 0.0f, 0.0f }, /* C6 */
    { { 23, 18, 216, 0, 90, 0, 70, 0 }, 10, 0, 1.0f, 0.0f, 0.0f }, /* A0 */
    { { 30, 25, 234, 0, 47, 0, 96, 0 }, 16, 0, 1.0f, 0.0f, 0.0f }, /* 6D */
    { { 24, 21, 14, 1, 68, 0, 86, 0 }, 10, 0, 1.0f, 0.0f, 0.0f }, /* 78 */
    { { 27, 23, 214, 0, 116, 0, 37, 0 }, 10, 0, 1.0f, 0.0f, 0.0f }, /* 7C */
    { { 25, 20, 248, 0, 155, 0, 0, 0 }, 13, 0, 1.0f, 0.0f, 0.0f }, /* 7D */
    { { 24, 19, 193, 0, 43, 0, 35, 0 }, 7, 90, 1.0f, 0.0f, 0.0f }, /* 70 seated */
    { { 29, 18, 192, 0, 28, 0, 71, 0 }, 11, 100, 1.0f, 0.0f, 0.0f }, /* 79 seated */
    { { 31, 27, 200, 0, 41, 0, 158, 0 }, 12, 100, 1.0f, 0.0f, 0.0f }, /* 7A seated */
    { { 38, 29, 248, 0, 62, 0, 132, 0 }, 6, 15, 1.0f, 0.0f, 0.0f }, /* 7B seated */
    { { 20, 19, 253, 0, 49, 0, 6, 0 }, 8, 90, 0.8f, 0.0f, -0.3f }, /* 22 gargoyles */
    { { 20, 19, 250, 0, 55, 0, 3, 0 }, 8, 90, 0.8f, 0.0f, -0.3f }, /* 23 gargoyles */
    { { 30, 19, 186, 1, 252, 0, 30, 0 }, 11, 40, 1.0f, 0.0f, 0.0f }, /* 37 golems */
    { { 30, 19, 162, 1, 30, 1, 9, 0 }, 11, 40, 1.0f, 0.0f, 0.0f }, /* 65 golems */
    { { 26, 25, 65, 1, 101, 0, 29, 0 }, 12, 0, 0.7f, 0.0f, 0.0f }, /* 33 */
    { { 26, 23, 33, 1, 138, 0, 43, 0 }, 12, 0, 0.7f, 0.0f, 0.0f }, /* 5E */
    { { 27, 26, 8, 1, 112, 0, 4, 0 }, 15, 90, 1.0f, 0.0f, -0.5f }, /* 28 hounds */
    { { 27, 25, 39, 1, 52, 0, 45, 0 }, 15, 90, 1.0f, 0.0f, -0.5f }, /* 7E hounds */
    { { 14, 12, 224, 0, 23, 0, 4, 0 }, 8, 30, 0.8f, 0.0f, 0.0f }, /* 47 shades */
    { { 14, 12, 0, 0, 0, 0, 2, 1 }, 8, 30, 0.8f, 0.0f, 0.0f }, /* 48 shades */
    { { 30, 27, 104, 1, 76, 0, 26, 0 }, 18, 6, 1.2f, 0.2f, 0.0f }, /* 5A */
    { { 25, 21, 196, 0, 119, 0, 17, 0 }, 13, -154, 1.0f, 0.0f, 0.0f }, /* 90 crossbowmen */
    { { 25, 20, 216, 0, 123, 0, 4, 0 }, 13, -154, 1.0f, 0.0f, 0.0f }, /* 91 crossbowmen */
    { { 23, 18, 156, 0, 73, 0, 110, 0 }, -1, 0, 1.5f, 0.1f, 0.0f }, /* 15 the hood */
    { { 0 }, -1, 0, 1, 0, 0 },
};

int pc_santa_hat_fit(const void* model_block, const void* header, pc_santa_hat* hat)
{
    const unsigned char* model = model_block;
    const unsigned char* armature = model + 0x40;
    const unsigned char* group = model + word_at(model + 0x34);
    const unsigned char* vertex = model + word_at(model + 0x38);
    const int bones = ((const unsigned char*)header)[0], groups = ((const unsigned char*)header)[1];
    int count[RENDER_MAX_BONES] = { 0 }, under[RENDER_MAX_BONES] = { 0 }, look = -1, head = -1;
    const odd_head* odd = NULL;
    if (bones < 2 || bones > RENDER_MAX_BONES)
        return 0;
    for (unsigned i = 0; i + 1 < sizeof odd_heads / sizeof *odd_heads; i++)
        if (!memcmp(odd_heads[i].head, header, 8))
            odd = &odd_heads[i];
    if (odd && odd->size == 0)
        return 0;
    for (int b = 0; b < bones && look < 0; b++)
        if (armature[16 * b + 8] == 2)
            look = b;
    if (look < 0 && !(odd && odd->bone >= 0))
        return 0;
    unsigned at = 0;
    for (int g = 0; g < groups; g++) {
        unsigned word = word_at(group + 4 * g), end = word >> 16, bone = word & 0xffff;
        if (bone >= (unsigned)bones || end < at || end > 768)
            return 0;
        count[bone] += (int)(end - at);
        at = end;
    }
    if (odd && odd->bone >= 0 && odd->bone < bones)
        head = odd->bone;
    else if (count[look] >= HEAD_VERTICES)
        head = look;
    else
        for (int b = 1; b < bones; b++) {
            int parent = armature[16 * b + 4];
            under[b] = parent == look || (parent < b && under[parent]);
            if (under[b] && count[b] >= HEAD_VERTICES && (head < 0 || count[b] > count[head]))
                head = b;
        }
    if (head < 0)
        return 0;
    /* The head's own axes: up, to the face and to the side (z). */
    float turn = (float)(odd ? odd->up : 0) * 0.017453293f, c = cosf(turn), s = sinf(turn);
    /* The skull: how high its vertices go, and how wide those of its upper part are. */
    float low = 1e9f, top = -1e9f;
    for (int pass = 0; pass < 2; pass++) {
        float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
        float from = low + (top - low) * 0.45f;
        int used = 0;
        at = 0;
        for (int g = 0; g < groups; g++) {
            unsigned word = word_at(group + 4 * g), end = word >> 16;
            for (; at < end; at++) {
                short v[3];
                if ((word & 0xffff) != (unsigned)head)
                    continue;
                memcpy(v, vertex + 8 * at, sizeof v);
                float up = v[0] * c + v[1] * s, across[2] = { v[0] * s - v[1] * c, v[2] };
                if (!pass) {
                    low = fminf(low, up), top = fmaxf(top, up);
                } else if (up >= from) {
                    used++;
                    for (int a = 0; a < 2; a++)
                        lo[a] = fminf(lo[a], across[a]), hi[a] = fmaxf(hi[a], across[a]);
                }
            }
        }
        if (pass && used < 3)
            return 0;
        if (pass) {
            float front = (hi[0] - lo[0]) * 0.5f, side = (hi[1] - lo[1]) * 0.5f;
            /* a crest or a horn along one axis does not make the hat that wide */
            front = fminf(front, side * 1.35f), side = fminf(side, front * 1.35f);
            float more = odd ? odd->size : 1, size = (front + side) * 0.5f * more;
            if (size < 2)
                return 0;
            float height = low + (top - low) * 0.72f + (odd ? odd->raise * size : 0);
            float forward = (hi[0] + lo[0]) * 0.5f + (odd ? odd->forward * size : 0);
            hat->bone = head;
            hat->scale[0] = size;
            hat->scale[1] = front * 1.04f * more, hat->scale[2] = side * 1.04f * more;
            hat->turn[0] = c, hat->turn[1] = s;
            hat->origin[0] = height * c + forward * s;
            hat->origin[1] = height * s - forward * c;
            hat->origin[2] = (hi[1] + lo[1]) * 0.5f;
        }
    }
    return 1;
}

/* A point of the unit hat (up, to the back, to the side) in the head bone's space. */
void pc_santa_hat_point(const pc_santa_hat* hat, const float p[3], float out[3])
{
    float up = p[0] * hat->scale[0], back = p[1] * hat->scale[1];
    out[0] = hat->origin[0] + up * hat->turn[0] - back * hat->turn[1];
    out[1] = hat->origin[1] + up * hat->turn[1] + back * hat->turn[0];
    out[2] = hat->origin[2] + p[2] * hat->scale[2];
}

/* ---- the mesh: the unit hat (the brim's radius 1, its middle at the origin), in the head bone's axes ----
 *
 * The vertices carry a painted shading (a light from above and in front, creases, the dark under the folds); the instance tints it with the
 * model's light, and the renderer adds the cloth's grain in the texels of the UVs (RENDER_OVERRIDE_TINT). */

typedef struct {
    render_polygon polygon[PC_SANTA_HAT_PARTS][PC_SANTA_HAT_POLYGONS];
    int count[PC_SANTA_HAT_PARTS];
} builder;
typedef struct {
    float at[3], out[3]; /* the place and the way out of the cloth there */
    float u, v, shade;   /* texels; the painted dark (1: none) */
} corner;
static pc_santa_hat_part parts[2][PC_SANTA_HAT_PARTS];
static int built;
enum { FELT, FUR };
#define TEXELS 15.0f /* a hat size, in texels: about the size of those on the faces */

/* The finished hat's corners: built leaning along -y, then turned about the head's axis so the tip hangs to the side and a little
 * back, and the brim tipped up over the face. */
static void lean(float p[3])
{
    static const float c = -0.34f, s = 0.94f; /* -y goes to (0.34, 0.94) in y, z */
    float y = p[1] * c + p[2] * s, z = p[2] * c - p[1] * s;
    p[0] -= 0.24f * y;
    p[1] = y, p[2] = z;
}

static void paint(int part, const corner* c, unsigned char rgb[3])
{
    static const float light[3] = { 0.72f, -0.46f, 0.52f };
    static const float ramp[PC_SANTA_HAT_PARTS][3][3] = {
        { { 34, 3, 12 }, { 120, 9, 18 }, { 186, 32, 28 } },
        { { 70, 68, 90 }, { 158, 153, 156 }, { 222, 217, 208 } },
    };
    float out[3] = { c->out[0], c->out[1], c->out[2] }, length, lit = 0;
    lean(out);
    length = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
    for (int i = 0; i < 3 && length > 1e-6f; i++)
        lit += out[i] / length * light[i];
    lit = (0.5f + 0.5f * lit) * c->shade;
    lit = lit < 0 ? 0 : lit > 1 ? 1 : lit;
    int half = lit >= 0.5f;
    float t = (lit - 0.5f * (float)half) * 2;
    for (int i = 0; i < 3; i++)
        rgb[i] = (unsigned char)(ramp[part][half][i] + (ramp[part][half + 1][i] - ramp[part][half][i]) * t);
}

/* A quad of corners a, b (one ring) and c, d (the next). */
static void quad(builder* out, int part, const corner* a, const corner* b, const corner* c, const corner* d)
{
    if (out->count[part] >= PC_SANTA_HAT_POLYGONS)
        return;
    render_polygon* p = &out->polygon[part][out->count[part]++];
    memset(p, 0, sizeof *p);
    /* The front face is the one whose (1 - 0) x (2 - 0) points away from the viewer (NCLIP > 0 with y down). The corners 0, 1, 2, 3
     * draw as 0 1 2 and 1 3 2. */
    float e[3], f[3], x[3], dot = 0;
    for (int i = 0; i < 3; i++)
        e[i] = b->at[i] - a->at[i], f[i] = c->at[i] - a->at[i];
    x[0] = e[1] * f[2] - e[2] * f[1], x[1] = e[2] * f[0] - e[0] * f[2], x[2] = e[0] * f[1] - e[1] * f[0];
    if (x[0] * x[0] + x[1] * x[1] + x[2] * x[2] < 1e-10f) { /* a pole: the other half's */
        for (int i = 0; i < 3; i++)
            e[i] = d->at[i] - b->at[i], f[i] = c->at[i] - b->at[i];
        x[0] = e[1] * f[2] - e[2] * f[1], x[1] = e[2] * f[0] - e[0] * f[2], x[2] = e[0] * f[1] - e[1] * f[0];
    }
    for (int i = 0; i < 3; i++)
        dot += x[i] * (a->out[i] + b->out[i] + c->out[i] + d->out[i]);
    const corner* at[4] = { a, b, c, d };
    if (dot > 0)
        at[0] = b, at[1] = a, at[2] = d, at[3] = c;
    for (int k = 0; k < 4; k++) {
        memcpy(p->position[k], at[k]->at, sizeof p->position[k]);
        lean(p->position[k]);
        paint(part, at[k], p->rgb[k]);
        p->uv[k][0] = (uint8_t)(at[k]->u + 0.5f), p->uv[k][1] = (uint8_t)(at[k]->v + 0.5f);
    }
    p->flags = RENDER_POLY_QUAD;
    p->code = 0x38;
}

static void strip(builder* out, int part, corner (*rings)[SEGMENTS + 1], int count)
{
    for (int r = 0; r + 1 < count; r++)
        for (int s = 0; s < SEGMENTS; s++)
            quad(out, part, &rings[r][s], &rings[r][s + 1], &rings[r + 1][s], &rings[r + 1][s + 1]);
}

static void build(void)
{
    static builder work;
    enum { POINTS = 6, RINGS = 11, TUBE = 8, BALL = 7 };
    /* up, to the side, radius: the cone leans over and its tip hangs (then turned: lean) */
    static const float path[POINTS][3] = { { 0.02f, 0, 0.98f }, { 0.55f, -0.04f, 0.80f }, { 1.02f, -0.17f, 0.57f },
        { 1.34f, -0.43f, 0.37f }, { 1.38f, -0.78f, 0.23f }, { 1.16f, -1.07f, 0.12f } };
    static corner rings[RINGS > TUBE + 1 ? RINGS : TUBE + 1][SEGMENTS + 1];
    float place[RINGS][3], run = 0;
    memset(&work, 0, sizeof work);
    for (int r = 0; r < RINGS; r++) { /* a smooth curve through the points */
        float at = (float)r * (POINTS - 1) / (RINGS - 1);
        int i = (int)at < POINTS - 1 ? (int)at : POINTS - 2;
        float t = at - (float)i;
        for (int k = 0; k < 3; k++) {
            float b = path[i][k], c = path[i + 1][k], a = i ? path[i - 1][k] : 2 * b - c, d = i + 2 < POINTS ? path[i + 2][k] : 2 * c - b;
            place[r][k] = b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
        }
    }
    for (int r = 0; r < RINGS; r++) {
        const float *was = place[r ? r - 1 : 0], *next = place[r < RINGS - 1 ? r + 1 : r];
        float along[2] = { next[0] - was[0], next[1] - was[1] };
        if (!r)
            along[0] = 1, along[1] = 0;
        float l = sqrtf(along[0] * along[0] + along[1] * along[1]), taper = (was[2] - next[2]) / l, down = (float)r / (RINGS - 1);
        along[0] /= l, along[1] /= l;
        if (r)
            run += sqrtf((place[r][0] - place[r - 1][0]) * (place[r][0] - place[r - 1][0]) + (place[r][1] - place[r - 1][1]) * (place[r][1] - place[r - 1][1]));
        for (int s = 0; s <= SEGMENTS; s++) {
            float angle = (float)(s % SEGMENTS) * 6.2831853f / SEGMENTS, c = cosf(angle), z = sinf(angle);
            /* creases: long soft folds that turn with the bend, and the pinch on the inside of it */
            float fold = sinf(3 * angle + 5.5f * down) * 0.6f + sinf(5 * angle - 9 * down + 1.3f) * 0.4f;
            float depth = r ? 0.045f + 0.05f * down : 0, pinch = c > 0 ? 0 : -c * sinf(3.1415927f * down);
            float radius = place[r][2] * (1 + fold * depth);
            corner* k = &rings[r][s];
            k->at[0] = place[r][0] - c * radius * along[1];
            k->at[1] = place[r][1] + c * radius * along[0];
            k->at[2] = z * radius;
            k->out[0] = -c * along[1] + taper * along[0], k->out[1] = c * along[0] + taper * along[1], k->out[2] = z;
            k->shade = 1 + fold * (r ? 0.36f : 0.1f) - pinch * 0.4f;
            k->shade *= r ? r == 1 ? 0.92f : 1 : 0.5f; /* the dark where the fur lies on it */
            k->u = (float)s * 6.2831853f * TEXELS / SEGMENTS, k->v = run * TEXELS;
        }
    }
    strip(&work, FELT, rings, RINGS);
    /* the brim: a thick fur tube around the cone's foot, not quite even */
    for (int t = 0; t <= TUBE; t++)
        for (int s = 0; s <= SEGMENTS; s++) {
            float turn = (float)(s % SEGMENTS) * 6.2831853f / SEGMENTS, bend = (float)(t % TUBE) * 6.2831853f / TUBE;
            float lump = 1 + 0.07f * sinf(5 * turn + 0.7f) + 0.05f * sinf(3 * bend + 4 * turn), radius = 1 + 0.18f * lump * cosf(bend);
            corner* k = &rings[t][s];
            k->at[0] = 0.23f * lump * sinf(bend), k->at[1] = cosf(turn) * radius, k->at[2] = sinf(turn) * radius;
            k->out[0] = sinf(bend), k->out[1] = cosf(turn) * cosf(bend), k->out[2] = sinf(turn) * cosf(bend);
            k->shade = (sinf(bend) < -0.3f ? 0.8f : 1.06f) * (0.86f + lump * 0.14f);
            k->u = (float)s * 6.2831853f * TEXELS / SEGMENTS, k->v = 130 + (float)t * 20 / TUBE;
        }
    strip(&work, FUR, rings, TUBE + 1);
    /* the bobble */
    for (int r = 0; r <= BALL; r++)
        for (int s = 0; s <= SEGMENTS; s++) {
            float a = (float)r * 3.1415927f / BALL, angle = (float)(s % SEGMENTS) * 6.2831853f / SEGMENTS;
            float lump = 0.28f * (1 + 0.06f * sinf(4 * angle + 3 * a) * sinf(a));
            corner* k = &rings[r][s];
            k->out[0] = -cosf(a), k->out[1] = cosf(angle) * sinf(a), k->out[2] = sinf(angle) * sinf(a);
            for (int i = 0; i < 3; i++)
                k->at[i] = k->out[i] * lump + (i < 2 ? path[POINTS - 1][i] - (i ? 0.10f : 0.12f) : 0);
            k->shade = 1.04f;
            k->u = (float)s * 6.2831853f * 0.28f * TEXELS / SEGMENTS, k->v = 160 + (float)r * 14 / BALL;
        }
    strip(&work, FUR, rings, BALL + 1);

    for (int semi = 0; semi < 2; semi++)
        for (int i = 0; i < PC_SANTA_HAT_PARTS; i++) {
            pc_santa_hat_part* part = &parts[semi][i];
            for (int p = 0; p < work.count[i]; p++) {
                work.polygon[i][p].code = semi ? 0x3a : 0x38;
                for (int k = 0; k < 4; k++)
                    memcpy(part->corner[p][k], work.polygon[i][p].position[k], sizeof part->corner[p][k]);
            }
            part->mesh = render_mesh_create(work.polygon[i], work.count[i]);
            part->polygons = part->mesh ? work.count[i] : 0;
        }
}

const pc_santa_hat_part* pc_santa_hat_parts(int semi)
{
    if (!built)
        build(), built = 1;
    return parts[semi != 0];
}

void pc_santa_hat_place(const pc_santa_hat* hat, const render_transform* head, render_transform* out)
{
    static const float unit[4][3] = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    float at[4][3];
    for (int i = 0; i < 4; i++) {
        float p[3];
        pc_santa_hat_point(hat, unit[i], p);
        for (int a = 0; a < 3; a++)
            at[i][a] = head->rotation[a][0] * p[0] + head->rotation[a][1] * p[1] + head->rotation[a][2] * p[2];
    }
    for (int a = 0; a < 3; a++) {
        out->translation[a] = head->translation[a] + at[0][a];
        for (int k = 0; k < 3; k++)
            out->rotation[a][k] = at[k + 1][a] - at[0][a];
    }
}

/* The model viewer's (rood_studio.c): the hat of a decoded model in its own list, the parts depth-tested. */
void pc_santa_hat_add(uint32_t list, const pc_nm_model* model, const render_transform* palette, unsigned colour)
{
    unsigned char head[16 * RENDER_MAX_BONES + 0x40];
    static unsigned char block[sizeof head + 4 * 256 + 8 * 768];
    pc_santa_hat hat;
    if (!model->bone || model->wep || model->bones > RENDER_MAX_BONES || model->groups > 256 || model->vertices > 768)
        return;
    unsigned groups = 0x40 + 16 * RENDER_MAX_BONES, vertices = groups + 4 * 256;
    memset(head, 0, sizeof head);
    memcpy(head + 0x34, &groups, 4), memcpy(head + 0x38, &vertices, 4);
    for (int b = 0; b < model->bones; b++)
        memcpy(head + 0x40 + 16 * b, model->bone[b].raw, 16);
    memcpy(block, head, sizeof head);
    memcpy(block + groups, model->group_words, 4 * (size_t)model->groups);
    memcpy(block + vertices, model->vertex, 8 * (size_t)model->vertices);
    int fits = pc_santa_hat_fit(block, model->object_head, &hat);
    static int told;
    if (!told && getenv("ROOD_STUDIO_HATS")) { /* for the table above: which way each bone's up is in this pose */
        told = 1;
        fprintf(stderr, "[hat] head");
        for (int i = 0; i < 8; i++)
            fprintf(stderr, " %d", model->object_head[i]);
        fprintf(stderr, " bone %d\n", fits ? hat.bone : -1);
        for (int b = 0; b < model->bones; b++) {
            int vertices_of = 0;
            for (int v = 0; v < model->vertices; v++)
                vertices_of += model->bone_of[v] == b;
            fprintf(stderr, "[hat] bone %d parent %d tag %d vertices %d up %.0f height %.0f\n", b, model->bone[b].parent, model->bone[b].kind, vertices_of,
                atan2f(-palette[b].rotation[1][1], -palette[b].rotation[1][0]) * 57.29578f, -palette[b].translation[1]);
        }
    }
    if (!fits)
        return;
    render_transform at;
    pc_santa_hat_place(&hat, &palette[hat.bone], &at);
    const pc_santa_hat_part* part = pc_santa_hat_parts(0);
    for (int i = 0; i < PC_SANTA_HAT_PARTS; i++, part++) {
        render_instance instance;
        memset(&instance, 0, sizeof instance);
        instance.mesh = part->mesh;
        instance.palette = &at;
        instance.bones = 1;
        instance.override = RENDER_OVERRIDE_TINT;
        for (int k = 0; k < 3; k++)
            instance.color[k] = (unsigned char)(colour >> (8 * k));
        render_list_add(list, &instance);
    }
}
