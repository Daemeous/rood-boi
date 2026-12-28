/* The font's letters as curves and their exact distances (ui_traced.c): a shape of cubic Béziers (a glyph's outline,
 * its quadratics raised to cubics), flattened finely (a sixteenth of a texel), and the exact distance to it at each atlas
 * texel within a band, its sign by the non-zero rule along each row: analytic edges at any resolution. Written for
 * rood-boi; no outside code. */
#ifndef ROOD_UI_TRACED_CURVES_H
#define ROOD_UI_TRACED_CURVES_H
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    float x, y;
} tc_pt;
typedef struct {
    tc_pt p[4];
} tc_cubic;
typedef struct {
    tc_cubic* c;
    int n, cap;
    int* ends; /* loop k's curves end before ends[k] */
    int loops, loop_cap;
    int lines; /* (how many curves are straight lines) */
} tc_shape;

#define TC_GROW(arr, n, cap)                                                                                           \
    do {                                                                                                               \
        if ((n) >= (cap)) {                                                                                            \
            (cap) = (cap) ? (cap) * 2 : 64;                                                                            \
            (arr) = realloc((arr), sizeof *(arr) * (size_t)(cap));                                                     \
        }                                                                                                              \
    } while (0)

static inline tc_pt tc_add(tc_pt a, tc_pt b) { return (tc_pt){ a.x + b.x, a.y + b.y }; }
static inline tc_pt tc_sub(tc_pt a, tc_pt b) { return (tc_pt){ a.x - b.x, a.y - b.y }; }
static inline tc_pt tc_mul(tc_pt a, float k) { return (tc_pt){ a.x * k, a.y * k }; }
static inline float tc_dot(tc_pt a, tc_pt b) { return a.x * b.x + a.y * b.y; }
static inline float tc_cross(tc_pt a, tc_pt b) { return a.x * b.y - a.y * b.x; }
static inline float tc_len(tc_pt a) { return sqrtf(a.x * a.x + a.y * a.y); }
static inline tc_pt tc_norm(tc_pt a)
{
    float l = tc_len(a);
    return l > 1e-9f ? tc_mul(a, 1.0f / l) : (tc_pt){ 0, 0 };
}

static void tc_shape_free(tc_shape* s)
{
    free(s->c), free(s->ends);
    memset(s, 0, sizeof *s);
}
static void tc_push_cubic(tc_shape* s, tc_pt a, tc_pt b, tc_pt c, tc_pt d)
{
    TC_GROW(s->c, s->n, s->cap);
    s->c[s->n++] = (tc_cubic){ { a, b, c, d } };
}


static tc_pt tc_bez(const tc_pt* c, int degree, float t)
{
    tc_pt tmp[4];
    for (int i = 0; i <= degree; i++)
        tmp[i] = c[i];
    for (int i = 1; i <= degree; i++)
        for (int j = 0; j <= degree - i; j++)
            tmp[j] = tc_add(tc_mul(tmp[j], 1.0f - t), tc_mul(tmp[j + 1], t));
    return tmp[0];
}

/* ---- distances ---- */

typedef struct {
    float x0, y0, x1, y1;
} tc_seg;
static int tc_flatten(const tc_shape* s, float step, tc_seg** out)
{
    int n = 0, cap = 0;
    *out = NULL;
    for (int i = 0; i < s->n; i++) {
        const tc_pt* c = s->c[i].p;
        float l = tc_len(tc_sub(c[1], c[0])) + tc_len(tc_sub(c[2], c[1])) + tc_len(tc_sub(c[3], c[2]));
        const tc_pt chord = tc_sub(c[3], c[0]);
        const float cl = tc_len(chord), bend = 1e-4f * (cl > 1e-6f ? cl : 1.0f);
        const int straight = cl > 1e-6f && fabsf(tc_cross(chord, tc_sub(c[1], c[0]))) / cl <= bend
                          && fabsf(tc_cross(chord, tc_sub(c[2], c[0]))) / cl <= bend;
        int m = straight ? 1 : (int)ceilf(l / step); /* (a line: one segment, its distance the same) */
        m = m < 1 ? 1 : m > 1024 ? 1024 : m;
        tc_pt a = c[0];
        for (int j = 1; j <= m; j++) {
            tc_pt b = j == m ? c[3] : tc_bez(c, 3, (float)j / (float)m);
            TC_GROW(*out, n, cap);
            (*out)[n++] = (tc_seg){ a.x, a.y, b.x, b.y };
            a = b;
        }
    }
    return n;
}
/* The signed distance (texels, positive inside, within +-band) at the centre of each cell of a W x H grid, F cells a
 * texel, to the shape's outlines. */
/* The winding number of the segments round point (x, y) (a ray to +x). */
static int tc_winding(const tc_seg* seg, int ns, float x, float y)
{
    int w = 0;
    for (int k = 0; k < ns; k++) {
        const tc_seg g = seg[k];
        if ((g.y0 <= y) == (g.y1 <= y))
            continue;
        if (g.x0 + (y - g.y0) / (g.y1 - g.y0) * (g.x1 - g.x0) > x)
            w += g.y1 > g.y0 ? 1 : -1;
    }
    return w;
}
/* Segment a's parameters where it crosses the other segments (strictly inside both), sorted, into t (at most max). */
static int tc_crossings(const tc_seg* seg, int ns, int a, float* t, int max)
{
    const tc_seg g = seg[a];
    const float gx0 = fminf(g.x0, g.x1), gx1 = fmaxf(g.x0, g.x1), gy0 = fminf(g.y0, g.y1), gy1 = fmaxf(g.y0, g.y1);
    const tc_pt p = { g.x0, g.y0 }, r = { g.x1 - g.x0, g.y1 - g.y0 };
    int n = 0;
    for (int k = 0; k < ns && n < max; k++) {
        const tc_seg h = seg[k];
        if (k == a || fmaxf(h.x0, h.x1) < gx0 || fminf(h.x0, h.x1) > gx1 || fmaxf(h.y0, h.y1) < gy0 || fminf(h.y0, h.y1) > gy1)
            continue;
        const tc_pt q = { h.x0, h.y0 }, e = { h.x1 - h.x0, h.y1 - h.y0 };
        const float den = tc_cross(r, e);
        if (fabsf(den) < 1e-12f)
            continue; /* (parallel: a shared edge is classified whole) */
        const float u = tc_cross(tc_sub(q, p), r) / den, v = tc_cross(tc_sub(q, p), e) / den;
        if (v > 1e-5f && v < 1.0f - 1e-5f && u >= 0.0f && u <= 1.0f)
            t[n++] = v;
    }
    for (int i = 1; i < n; i++) /* (insertion sort: few) */
        for (int j = i; j > 0 && t[j - 1] > t[j]; j--) {
            const float x = t[j];
            t[j] = t[j - 1], t[j - 1] = x;
        }
    return n;
}
static void tc_distance(const tc_shape* s, int W, int H, int F, float band, float* d)
{
    tc_seg* seg;
    int ns = tc_flatten(s, 1.0f / 16.0f, &seg);
    /* the union's edge only: overlapping contours (a stroke's end under another, a spur's root) cut each other's segments
     * where they cross, and a piece with ink on both sides is no edge (its distance would draw a seam inside the letter) */
    tc_seg* piece = NULL;
    int np = 0, piece_cap = 0;
    for (int k = 0; k < ns; k++) {
        float t[64];
        const int n = tc_crossings(seg, ns, k, t, 64);
        const tc_seg g = seg[k];
        float t0 = 0.0f;
        for (int i = 0; i <= n; i++) {
            const float t1 = i < n ? t[i] : 1.0f;
            if (t1 > t0) {
                TC_GROW(piece, np, piece_cap);
                piece[np++] = (tc_seg){ g.x0 + (g.x1 - g.x0) * t0, g.y0 + (g.y1 - g.y0) * t0, g.x0 + (g.x1 - g.x0) * t1,
                    g.y0 + (g.y1 - g.y0) * t1 };
            }
            t0 = t1;
        }
    }
    tc_seg* edge = malloc(sizeof *edge * (size_t)(np ? np : 1));
    int ne = 0;
    for (int k = 0; k < np; k++) {
        const tc_seg g = piece[k];
        float ex = g.x1 - g.x0, ey = g.y1 - g.y0, l = sqrtf(ex * ex + ey * ey);
        if (l <= 0)
            continue;
        const float eps = 0.004f, mx = 0.5f * (g.x0 + g.x1), my = 0.5f * (g.y0 + g.y1), nx = -ey / l * eps, ny = ex / l * eps;
        if (tc_winding(seg, ns, mx + nx, my + ny) && tc_winding(seg, ns, mx - nx, my - ny))
            continue;
        edge[ne++] = g;
    }
    for (int i = 0; i < W * H; i++)
        d[i] = band * band;
    const float inv = 1.0f / (float)F;
    for (int k = 0; k < ne; k++) {
        const tc_seg g = edge[k];
        float bx0 = fminf(g.x0, g.x1) - band, bx1 = fmaxf(g.x0, g.x1) + band;
        float by0 = fminf(g.y0, g.y1) - band, by1 = fmaxf(g.y0, g.y1) + band;
        int X0 = (int)floorf(bx0 * F), X1 = (int)ceilf(bx1 * F), Y0 = (int)floorf(by0 * F), Y1 = (int)ceilf(by1 * F);
        X0 = X0 < 0 ? 0 : X0, Y0 = Y0 < 0 ? 0 : Y0, X1 = X1 > W - 1 ? W - 1 : X1, Y1 = Y1 > H - 1 ? H - 1 : Y1;
        float ex = g.x1 - g.x0, ey = g.y1 - g.y0, ll = ex * ex + ey * ey;
        for (int Y = Y0; Y <= Y1; Y++) {
            float py = ((float)Y + 0.5f) * inv - g.y0;
            for (int X = X0; X <= X1; X++) {
                float px = ((float)X + 0.5f) * inv - g.x0;
                float t = ll > 0 ? (px * ex + py * ey) / ll : 0;
                t = t < 0 ? 0 : t > 1 ? 1 : t;
                float dx = px - t * ex, dy = py - t * ey, dd = dx * dx + dy * dy;
                if (dd < d[(size_t)Y * W + X])
                    d[(size_t)Y * W + X] = dd;
            }
        }
    }
    /* inside by the non-zero rule along each row of cell centres (overlapping contours, a font's strokes, are one) */
    float* xs = malloc(sizeof *xs * (size_t)(ns + 1));
    int* ws = malloc(sizeof *ws * (size_t)(ns + 1));
    for (int Y = 0; Y < H; Y++) {
        float py = ((float)Y + 0.5f) * inv;
        int nx = 0;
        for (int k = 0; k < ns; k++) {
            const tc_seg g = seg[k];
            if ((g.y0 <= py) == (g.y1 <= py))
                continue;
            ws[nx] = g.y1 > g.y0 ? 1 : -1;
            xs[nx++] = g.x0 + (py - g.y0) / (g.y1 - g.y0) * (g.x1 - g.x0);
        }
        for (int a = 1; a < nx; a++) /* (insertion sort: a row crosses few edges) */
            for (int b = a; b > 0 && xs[b - 1] > xs[b]; b--) {
                float t = xs[b];
                int tw = ws[b];
                xs[b] = xs[b - 1], xs[b - 1] = t, ws[b] = ws[b - 1], ws[b - 1] = tw;
            }
        int c = 0, wind = 0;
        for (int X = 0; X < W; X++) {
            float px = ((float)X + 0.5f) * inv;
            while (c < nx && xs[c] <= px)
                wind += ws[c++];
            float dd = sqrtf(d[(size_t)Y * W + X]);
            d[(size_t)Y * W + X] = wind ? dd : -dd;
        }
    }
    free(xs), free(ws), free(seg), free(piece), free(edge);
}

#endif
