// The studio's brushes in texel space (studio_brush.h).
#include "studio_brush.h"

#include <math.h>
#include <algorithm>
#include <map>
#include <numeric>

namespace studio_brush {
namespace {

const int PAGE = 256;

float edge(const float a[2], const float b[2], float px, float py) { return (b[0] - a[0]) * (py - a[1]) - (b[1] - a[1]) * (px - a[0]); }

/* Distance from the point to the triangle outside it (<= 0 inside or on an edge). */
float outside(const UvTri& t, float px, float py)
{
    float c[3][2];
    for (int k = 0; k < 3; k++)
        c[k][0] = t.uv[k][0], c[k][1] = t.uv[k][1];
    float area = edge(c[0], c[1], c[2][0], c[2][1]);
    if (fabsf(area) < 1e-6f) /* a sliver with no area covers no texel centre */
        return 1e9f;
    float sign = area > 0 ? 1.0f : -1.0f, worst = -1e9f;
    for (int k = 0; k < 3; k++) {
        const float *a = c[k], *b = c[(k + 1) % 3];
        float len = hypotf(b[0] - a[0], b[1] - a[1]);
        if (len < 1e-6f)
            return 1e9f;
        worst = std::max(worst, -sign * edge(a, b, px, py) / len);
    }
    return worst;
}

} // namespace

std::vector<Texel> dab_2d(float u, float v, float size, float hardness, float flow)
{
    std::vector<Texel> out;
    size = std::max(size, 0.0f);
    hardness = std::min(std::max(hardness, 0.0f), 1.0f);
    flow = std::min(std::max(flow, 0.0f), 1.0f);
    float radius = std::max(size * 0.5f, 0.0001f);
    int cx = (int)floorf(u), cy = (int)floorf(v);
    int x0 = (int)floorf(u - radius) - 1, x1 = (int)ceilf(u + radius) + 1, y0 = (int)floorf(v - radius) - 1, y1 = (int)ceilf(v + radius) + 1;
    for (int y = std::max(y0, 0); y <= std::min(y1, PAGE - 1); y++)
        for (int x = std::max(x0, 0); x <= std::min(x1, PAGE - 1); x++) {
            float d = hypotf(x + 0.5f - u, y + 0.5f - v) / radius;
            bool centre = x == cx && y == cy;
            if (d > 1 && !centre)
                continue;
            d = std::min(d, 1.0f);
            float fall = 1;
            if (d > hardness && hardness < 1) {
                float t = (d - hardness) / (1 - hardness);
                fall = 1 - t * t * (3 - 2 * t); /* smoothstep from 1 at the hard core to 0 at the rim */
            }
            if (centre && size <= 1.0f)
                fall = 1; /* a brush of one texel is one texel at full strength, wherever in the texel it lands */
            int cover = (int)lroundf(255 * flow * fall);
            if (centre && cover == 0 && flow > 0)
                cover = 1;
            if (cover > 0)
                out.push_back({ x, y, cover });
        }
    return out;
}

std::vector<std::pair<int, int>> island(const std::vector<UvTri>& tris, int x, int y)
{
    std::vector<std::pair<int, int>> out;
    if (x < 0 || y < 0 || x >= PAGE || y >= PAGE || tris.empty())
        return out;
    const int n = (int)tris.size();
    /* union-find over the triangles; two triangles are joined when they have two corners in common */
    std::vector<int> root(n);
    std::iota(root.begin(), root.end(), 0);
    auto find = [&](int i) {
        while (root[i] != i)
            root[i] = root[root[i]], i = root[i];
        return i;
    };
    std::map<std::pair<int, int>, int> edges; /* an edge (its two corners, ordered) -> a triangle that has it */
    for (int i = 0; i < n; i++)
        for (int k = 0; k < 3; k++) {
            int a = tris[i].uv[k][0] << 8 | tris[i].uv[k][1], b = tris[i].uv[(k + 1) % 3][0] << 8 | tris[i].uv[(k + 1) % 3][1];
            if (a == b)
                continue;
            auto key = std::make_pair(std::min(a, b), std::max(a, b));
            auto found = edges.find(key);
            if (found == edges.end())
                edges.emplace(key, i);
            else
                root[find(i)] = find(found->second);
        }
    /* the triangles under the texel's centre; failing that the nearest one within a texel (a sliver of a strap) */
    const float px = x + 0.5f, py = y + 0.5f;
    std::vector<int> seeds;
    int nearest = -1;
    float best = 1e9f;
    for (int i = 0; i < n; i++) {
        float d = outside(tris[i], px, py);
        if (d <= 1e-4f)
            seeds.push_back(i);
        else if (d < best)
            best = d, nearest = i;
    }
    if (seeds.empty() && nearest >= 0 && best <= 1.0f)
        seeds.push_back(nearest);
    if (seeds.empty())
        return out;
    std::vector<bool> member(n, false);
    for (int i = 0; i < n; i++)
        for (int s : seeds)
            if (find(i) == find(s))
                member[i] = true;
    std::vector<bool> mark((size_t)PAGE * PAGE, false);
    mark[(size_t)y * PAGE + x] = true;
    for (int i = 0; i < n; i++) {
        if (!member[i])
            continue;
        int u0 = std::min({ tris[i].uv[0][0], tris[i].uv[1][0], tris[i].uv[2][0] }), u1 = std::max({ tris[i].uv[0][0], tris[i].uv[1][0], tris[i].uv[2][0] });
        int v0 = std::min({ tris[i].uv[0][1], tris[i].uv[1][1], tris[i].uv[2][1] }), v1 = std::max({ tris[i].uv[0][1], tris[i].uv[1][1], tris[i].uv[2][1] });
        for (int ty = v0; ty <= std::min(v1, PAGE - 1); ty++)
            for (int tx = u0; tx <= std::min(u1, PAGE - 1); tx++)
                if (outside(tris[i], tx + 0.5f, ty + 0.5f) <= 1e-4f)
                    mark[(size_t)ty * PAGE + tx] = true;
    }
    for (int ty = 0; ty < PAGE; ty++)
        for (int tx = 0; tx < PAGE; tx++)
            if (mark[(size_t)ty * PAGE + tx])
                out.push_back({ tx, ty });
    return out;
}

std::vector<uint8_t> covered(const std::vector<UvTri>& tris)
{
    std::vector<uint8_t> mark((size_t)PAGE * PAGE, 0);
    for (const UvTri& t : tris) {
        int u0 = std::min({ t.uv[0][0], t.uv[1][0], t.uv[2][0] }), u1 = std::max({ t.uv[0][0], t.uv[1][0], t.uv[2][0] });
        int v0 = std::min({ t.uv[0][1], t.uv[1][1], t.uv[2][1] }), v1 = std::max({ t.uv[0][1], t.uv[1][1], t.uv[2][1] });
        for (int ty = v0; ty <= std::min(v1, PAGE - 1); ty++)
            for (int tx = u0; tx <= std::min(u1, PAGE - 1); tx++)
                if (outside(t, tx + 0.5f, ty + 0.5f) <= 1e-4f)
                    mark[(size_t)ty * PAGE + tx] = 1;
    }
    return mark;
}

std::vector<int> polygon_tris(const std::vector<UvTri>& tris, int x, int y)
{
    std::vector<int> out;
    if (x < 0 || y < 0 || x >= PAGE || y >= PAGE)
        return out;
    const float px = x + 0.5f, py = y + 0.5f;
    int seed = -1, nearest = -1;
    float best = 1e9f;
    for (int i = 0; i < (int)tris.size() && seed < 0; i++) {
        float d = outside(tris[i], px, py);
        if (d <= 1e-4f)
            seed = i;
        else if (d < best)
            best = d, nearest = i;
    }
    if (seed < 0 && nearest >= 0 && best <= 1.0f)
        seed = nearest;
    if (seed < 0)
        return out;
    out.push_back(seed);
    if (tris[seed].polygon >= 0)
        for (int i = 0; i < (int)tris.size(); i++)
            if (i != seed && tris[i].polygon == tris[seed].polygon)
                out.push_back(i);
    return out;
}

std::vector<std::pair<int, int>> raster_tris(const std::vector<UvTri>& tris, const std::vector<int>& which)
{
    std::vector<UvTri> picked;
    for (int i : which)
        if (i >= 0 && i < (int)tris.size())
            picked.push_back(tris[i]);
    const std::vector<uint8_t> mark = covered(picked);
    std::vector<std::pair<int, int>> out;
    for (int ty = 0; ty < PAGE; ty++)
        for (int tx = 0; tx < PAGE; tx++)
            if (mark[(size_t)ty * PAGE + tx])
                out.push_back({ tx, ty });
    return out;
}

} // namespace studio_brush
