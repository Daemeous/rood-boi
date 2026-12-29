/* Where the camera stands so that everyone an action concerns is whole in the picture (camera_stick.c "the action camera"): the
 * arithmetic alone, no game state (camera_stick_probe tests it). The view keeps its yaw, its pitch and its lens; only its look-at and
 * its distance may change.
 *
 * In the view's axes about the look-at the camera has now (x right, y down, z away from the eye), with the eye D behind the look-at, a
 * point is inside the picture when kx * |x - sx| <= z + D and ky * |y - sy| <= z + D: sx, sy the look-at's shift, kx and ky the lens
 * over the picture's usable half. So each edge is a plane, the furthest point against each is all that counts, and the least distance and
 * the allowed shifts are read off directly. */
#pragma once
#include <math.h>
#include <string.h>

#define ACTION_FRAME_BODIES 16
typedef struct {
    float lo[3], hi[3]; /* a body's box, world units (y down), feet to head */
} action_frame_box;
typedef struct {
    float look[3], distance;
    int framed; /* how many of the bodies, from the first, are whole in it */
    float fit; /* the least distance that fits those */
} action_frame_view;
typedef struct {
    float right[3], down[3], away[3]; /* the view's axes */
    float kx, ky; /* the lens over the picture's half width and half height */
} action_frame_lens;

/* yaw, pitch (radians): where the eye is from the look-at, as the game's spherical camera has them (pitch below 0: above). */
static inline action_frame_lens action_frame_axes(float yaw, float pitch, float h, float half_width, float half_height, float margin)
{
    action_frame_lens l;
    float cp = cosf(pitch), sp = sinf(pitch), cy = cosf(yaw), sy = sinf(yaw), usable = 1 - margin;
    l.away[0] = -sy * cp, l.away[1] = -sp, l.away[2] = -cy * cp;
    l.right[0] = cy, l.right[1] = 0, l.right[2] = -sy;
    l.down[0] = -sy * sp, l.down[1] = cp, l.down[2] = -cy * sp;
    l.kx = h * (4608.0f / 4096) / (half_width * usable); /* (the view matrix stretches across) */
    l.ky = h / (half_height * usable);
    return l;
}

typedef struct {
    float edge[4]; /* right, left, bottom, top: the furthest corner past each edge's plane through the look-at */
} action_frame_reach;

static inline void action_frame_add(action_frame_reach* r, const action_frame_lens* l, const float look[3], const float p[3])
{
    float x = 0, y = 0, z = 0;
    for (int k = 0; k < 3; k++) {
        float d = p[k] - look[k];
        x += d * l->right[k], y += d * l->down[k], z += d * l->away[k];
    }
    r->edge[0] = fmaxf(r->edge[0], l->kx * x - z), r->edge[1] = fmaxf(r->edge[1], -l->kx * x - z);
    r->edge[2] = fmaxf(r->edge[2], l->ky * y - z), r->edge[3] = fmaxf(r->edge[3], -l->ky * y - z);
}
static inline action_frame_reach action_frame_none(void)
{
    action_frame_reach r = { { -1e9f, -1e9f, -1e9f, -1e9f } };
    return r;
}
static inline void action_frame_add_box(action_frame_reach* r, const action_frame_lens* l, const float look[3], const action_frame_box* b)
{
    for (int i = 0; i < 8; i++) {
        float p[3] = { i & 1 ? b->hi[0] : b->lo[0], i & 2 ? b->hi[1] : b->lo[1], i & 4 ? b->hi[2] : b->lo[2] };
        action_frame_add(r, l, look, p);
    }
}
/* The least distance that holds what was added when the look-at may shift, and when it may not. */
static inline float action_frame_fit(const action_frame_reach* r)
{
    return fmaxf((r->edge[0] + r->edge[1]) / 2, (r->edge[2] + r->edge[3]) / 2);
}
static inline float action_frame_need(const action_frame_reach* r)
{
    return fmaxf(fmaxf(r->edge[0], r->edge[1]), fmaxf(r->edge[2], r->edge[3]));
}
/* The shift nearest `want` that keeps both edges' points in at distance d (their middle when they cannot both be). */
static inline float action_frame_shift(float high, float low, float k, float d, float want)
{
    float from = (high - d) / k, to = (d - low) / k;
    return from > to ? (from + to) / 2 : want < from ? from : want > to ? to : want;
}

/* The nearest view to (look, distance) that frames the bodies: the distance kept unless they do not fit (then the least that fits) or it
 * is past `far` (a standing body too small: then in to it, as near as they still fit); at that distance the smallest shift. Never past
 * `most` (a wall's, or `range`, the furthest the view ever goes): where they do not all fit within it, the first two (the one that
 * matters most, then the main other), else the first alone, and the others as far as that lets them: back to the wall when only the wall
 * keeps them out, no further than the first ones need when no view would hold them all. */
static inline action_frame_view action_frame_solve(const action_frame_lens* l, const float look[3], float distance, float far,
    float most, float range, const action_frame_box* bodies, int count)
{
    action_frame_view v;
    memcpy(v.look, look, sizeof v.look);
    v.distance = distance, v.framed = 0, v.fit = 0;
    if (count < 1)
        return v;
    action_frame_reach all = action_frame_none(), held = all;
    for (int i = 0; i < count; i++)
        action_frame_add_box(&all, l, look, &bodies[i]);
    int n = count;
    for (;;) {
        held = action_frame_none();
        for (int i = 0; i < n; i++)
            action_frame_add_box(&held, l, look, &bodies[i]);
        v.fit = action_frame_fit(&held);
        if (v.fit <= most || n == 1)
            break;
        n = n > 2 ? 2 : 1;
    }
    v.framed = v.fit <= most ? n : 0;
    v.distance = fminf(fmaxf(fminf(distance, far), v.fit), most);
    if (n < count && action_frame_fit(&all) <= range)
        v.distance = most;
    float want[2] = { 0, 0 };
    if (n < count) {
        want[0] = action_frame_shift(all.edge[0], all.edge[1], l->kx, v.distance, 0);
        want[1] = action_frame_shift(all.edge[2], all.edge[3], l->ky, v.distance, 0);
    }
    float x = action_frame_shift(held.edge[0], held.edge[1], l->kx, v.distance, want[0]);
    float y = action_frame_shift(held.edge[2], held.edge[3], l->ky, v.distance, want[1]);
    for (int k = 0; k < 3; k++)
        v.look[k] += x * l->right[k] + y * l->down[k];
    return v;
}
