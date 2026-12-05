#include "generated_mask.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>
#include <system_error>
#include <thread>
#include <tuple>

namespace generated_mask {
namespace {

Vec operator+(Vec a, Vec b) { return {a[0]+b[0], a[1]+b[1], a[2]+b[2]}; }
Vec operator-(Vec a, Vec b) { return {a[0]-b[0], a[1]-b[1], a[2]-b[2]}; }
Vec operator*(Vec a, float k) { return {a[0]*k, a[1]*k, a[2]*k}; }
float dot(Vec a, Vec b) { return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]; }
Vec cross(Vec a, Vec b)
{
    return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
}
Vec unit(Vec v) { return v * (1 / std::sqrt(dot(v, v))); }

struct Box {
    Vec low = {INFINITY, INFINITY, INFINITY}, high = {-INFINITY, -INFINITY, -INFINITY};
    void add(Vec p)
    {
        for (int i = 0; i < 3; ++i) {
            low[i] = std::min(low[i], p[i]);
            high[i] = std::max(high[i], p[i]);
        }
    }
    bool hit(Vec o, Vec d, float limit) const
    {
        float near = 0;
        for (int i = 0; i < 3; ++i) {
            if (d[i] == 0) {
                if (o[i] < low[i] || o[i] > high[i])
                    return false;
                continue;
            }
            float a = (low[i] - o[i]) / d[i], b = (high[i] - o[i]) / d[i];
            near = std::max(near, std::min(a, b));
            limit = std::min(limit, std::max(a, b));
            if (near > limit)
                return false;
        }
        return true;
    }
};

struct Bvh {
    struct Node {
        Box box;
        int begin, end, right = -1;
    };
    const std::vector<Triangle>& triangles;
    std::vector<int> order;
    std::vector<Node> nodes;

    explicit Bvh(const std::vector<Triangle>& mesh) : triangles(mesh), order(mesh.size())
    {
        std::iota(order.begin(), order.end(), 0);
        if (!order.empty())
            build(0, (int)order.size());
    }
    void build(int begin, int end)
    {
        Node node = { {}, begin, end };
        for (int i = begin; i < end; ++i)
            for (Vec p : triangles[order[i]].position)
                node.box.add(p);
        const size_t at = nodes.size();
        nodes.push_back(node);
        if (end - begin <= 4)
            return;
        Vec extent = node.box.high - node.box.low;
        int axis = (int)(std::max_element(extent.begin(), extent.end()) - extent.begin());
        int mid = begin + (end - begin) / 2;
        auto centre = [&](int i) {
            const auto& p = triangles[i].position;
            return p[0][axis] + p[1][axis] + p[2][axis];
        };
        std::nth_element(order.begin() + begin, order.begin() + mid, order.begin() + end,
                         [&](int a, int b) { return centre(a) < centre(b); });
        build(begin, mid);
        nodes[at].right = (int)nodes.size();
        build(mid, end);
    }
    void trace(int at, int source, Vec o, Vec d, float& distance) const
    {
        const Node& node = nodes[at];
        if (!node.box.hit(o, d, distance))
            return;
        if (node.right >= 0) {
            trace(at + 1, source, o, d, distance);
            trace(node.right, source, o, d, distance);
            return;
        }
        for (int i = node.begin; i < node.end; ++i) {
            if (order[i] == source)
                continue;
            const auto& p = triangles[order[i]].position;
            Vec e = p[1] - p[0], f = p[2] - p[0], q = cross(d, f);
            float det = dot(e, q);
            if (std::abs(det) <= 1e-10f)
                continue;
            Vec r = o - p[0], s = cross(r, e);
            float u = dot(r, q) / det, v = dot(d, s) / det;
            float t = dot(f, s) / det;
            if (u >= 0 && v >= 0 && u + v <= 1 && t > 1e-6f)
                distance = std::min(distance, t);
        }
    }
};

std::vector<Vec> hemisphere(Params params)
{
    constexpr float tau = 6.28318530718f, golden = 2.39996322973f;
    std::vector<Vec> rays;
    int rows = (int)std::sqrt(params.rays);
    for (int row = 0, i = 0; row < rows; ++row) {
        int columns = params.rays / rows + (row < params.rays % rows);
        for (int col = 0; col < columns; ++col, ++i) {
            float z = params.spiral ? (i + 0.5f) / params.rays : (row + 0.5f) / rows;
            float phi = params.spiral ? golden * i : tau * (col + 0.5f * (row % 2)) / columns;
            float r = std::sqrt(1 - z*z);
            rays.push_back({r * std::cos(phi), r * std::sin(phi), z});
        }
    }
    return rays;
}

// A seam splits an island even when the model-space edge is shared. An overlap
// alone never joins islands: both position and UV must agree at both endpoints.
std::vector<int> islands(const std::vector<Triangle>& mesh)
{
    using Corner = std::tuple<Vec, std::array<float, 2>>;
    std::map<std::tuple<int, Corner, Corner>, int> edges;
    std::vector<int> parent(mesh.size());
    std::iota(parent.begin(), parent.end(), 0);
    auto root = [&](int i) {
        while (i != parent[i]) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    for (int i = 0; i < (int)mesh.size(); ++i) {
        const Triangle& t = mesh[i];
        if (t.page < 0)
            continue;
        for (int a = 0; a < 3; ++a) {
            int b = (a + 1) % 3;
            Corner p(t.position[a], t.uv[a]), q(t.position[b], t.uv[b]);
            if (p == q)
                continue;
            auto edge = edges.emplace(std::make_tuple(t.page, std::min(p,q), std::max(p,q)), i);
            if (!edge.second)
                parent[root(i)] = root(edge.first->second);
        }
    }
    for (int i = 0; i < (int)mesh.size(); ++i)
        parent[i] = root(i);
    return parent;
}

struct Crease {
    Vec a, b;
    float strength;
};

// Weld by exact bind position. Collect creases on the whole coplanar patch
// so triangulation inside a flat face cannot truncate an edge's influence.
std::vector<std::vector<Crease>> nearby_creases(const std::vector<Triangle>& mesh,
                                               const std::vector<Vec>& normals, float radius)
{
    struct Side {
        int face;
        Vec opposite;
        bool forward;
    };
    std::map<std::pair<Vec, Vec>, std::vector<Side>> edges;
    std::vector<int> parent(mesh.size());
    std::iota(parent.begin(), parent.end(), 0);
    auto root = [&](int i) {
        while (i != parent[i]) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    for (int i = 0; i < (int)mesh.size(); ++i) {
        if (normals[i] == Vec{})
            continue;
        const auto& p = mesh[i].position;
        for (int a = 0; a < 3; ++a) {
            Vec b = p[(a+1)%3];
            edges[{std::min(p[a], b), std::max(p[a], b)}].push_back({i, p[(a+2)%3], p[a] < b});
        }
    }
    std::vector<std::pair<int, Crease>> creases;
    for (const auto& [edge, sides] : edges) {
        // Open and non-manifold edges have no unambiguous signed dihedral.
        if (sides.size() != 2 || sides[0].forward == sides[1].forward)
            continue;
        const auto& [a, b] = edge;
        const Side& left = sides[0];
        const Side& right = sides[1];
        Vec normal = normals[left.face], other = normals[right.face];
        float cosine = std::clamp(dot(normal, other), -1.0f, 1.0f);
        if (cosine >= 1-1e-6f) {
            parent[root(left.face)] = root(right.face);
            continue;
        }
        if (cosine <= -1+1e-6f)
            continue; // Coincident, back-to-back faces.
        constexpr float half_pi = 1.57079632679f;
        float angle = std::min(std::acos(cosine) / half_pi, 1.0f);
        float strength = dot(normal, right.opposite-a) < 0 ? angle : -angle;
        creases.push_back({left.face, {a, b, strength}});
        creases.push_back({right.face, {a, b, strength}});
    }

    std::vector<std::vector<Crease>> patches(mesh.size()), result(mesh.size());
    for (const auto& [face, crease] : creases)
        patches[root(face)].push_back(crease);
    for (int i = 0; i < (int)mesh.size(); ++i) {
        if (mesh[i].page < 0)
            continue;
        Box bounds;
        for (Vec p : mesh[i].position)
            bounds.add(p);
        for (const Crease& crease : patches[root(i)]) {
            bool nearby = true;
            for (int axis = 0; axis < 3; ++axis)
                nearby &= std::max(crease.a[axis], crease.b[axis]) >= bounds.low[axis]-radius &&
                          std::min(crease.a[axis], crease.b[axis]) <= bounds.high[axis]+radius;
            if (nearby)
                result[i].push_back(crease);
        }
    }
    return result;
}

float curvature(Vec point, const std::vector<Crease>& creases, float radius, bool cavity)
{
    float convex = 0, concave = 0;
    for (const Crease& crease : creases) {
        Vec edge = crease.b - crease.a;
        Vec delta = point - crease.a;
        float along = std::clamp(dot(delta, edge) / dot(edge, edge), 0.0f, 1.0f);
        Vec across = delta - edge*along;
        float weight = std::max(0.0f, 1-std::sqrt(dot(across, across))/radius);
        convex = std::max(convex, crease.strength*weight);
        concave = std::max(concave, -crease.strength*weight);
    }
    return cavity ? 1-concave : 0.5f + 0.5f*(convex-concave);
}

// Hash integer lattice positions independently of triangle, UV and worker.
float lattice(int x, int y, int z, uint32_t seed)
{
    uint32_t n = seed ^ uint32_t(x)*0x9e3779b1u ^ uint32_t(y)*0x85ebca6bu ^ uint32_t(z)*0xc2b2ae35u;
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    n *= 0x846ca68bu;
    n ^= n >> 16;
    return (n >> 8) / 16777216.0f;
}

float noise(Vec point, uint32_t seed, bool cells)
{
    int x = (int)std::floor(point[0]), y = (int)std::floor(point[1]), z = (int)std::floor(point[2]);
    Vec f = point - Vec{(float)x, (float)y, (float)z};
    if (cells) {
        float nearest = 1; // Saturate distances at one cell.
        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    Vec site = {dx + lattice(x+dx,y+dy,z+dz,seed),
                                dy + lattice(x+dx,y+dy,z+dz,seed ^ 0xa511e9b3u),
                                dz + lattice(x+dx,y+dy,z+dz,seed ^ 0x63d83595u)};
                    Vec d = site - f;
                    nearest = std::min(nearest, dot(d, d));
                }
        return std::sqrt(nearest);
    }
    for (float& v : f)
        v = v*v*v*(v*(v*6-15)+10);
    float sum = 0;
    for (int dz = 0; dz <= 1; ++dz)
        for (int dy = 0; dy <= 1; ++dy)
            for (int dx = 0; dx <= 1; ++dx)
                sum += lattice(x+dx,y+dy,z+dz,seed) *
                    (dx ? f[0] : 1-f[0]) * (dy ? f[1] : 1-f[1]) * (dz ? f[2] : 1-f[2]);
    return sum;
}

float fractal_noise(Vec point, const Params& params)
{
    point = point * params.noise_scale;
    float sum = 0, total = 0, weight = 1;
    for (int octave = 0; octave < params.octaves; ++octave) {
        sum += weight * noise(point, params.seed + (uint32_t)octave*0x9e3779b9u, params.cells);
        total += weight;
        point = point * 2;
        weight *= 0.5f;
    }
    return std::clamp(sum / total, 0.0f, 1.0f);
}

using Uv = std::array<float, 2>;
float edge(Uv p, Uv q, Uv r)
{
    return (q[0]-p[0])*(r[1]-p[1]) - (q[1]-p[1])*(r[0]-p[0]);
}

struct Face {
    std::array<Uv, 3> uv;
    Vec normal;
    int x0, y0, x1, y1;
};

// The rectangle axes are tested by the raster bounds. The three remaining
// separating axes are the triangle edge normals; the square projects to ±r.
bool overlaps(const Face& face, Uv centre, float area)
{
    for (int a = 0; a < 3; ++a) {
        Uv p = face.uv[a], q = face.uv[(a+1)%3];
        float r = 0.5f * (std::abs(q[0]-p[0]) + std::abs(q[1]-p[1]));
        float side = edge(p, q, centre);
        if (r > 0 && (area == 0 ? std::abs(side) >= r : (area > 0 ? side : -side) <= -r))
            return false;
    }
    return true;
}

Vec project(const Triangle& t, Uv centre, float area)
{
    if (area != 0) {
        float a = edge(t.uv[1], t.uv[2], centre) / area;
        float b = edge(t.uv[2], t.uv[0], centre) / area;
        return t.position[0]*a + t.position[1]*b + t.position[2]*(1-a-b);
    }
    // A collapsed UV line still claims texels. Sample along its longest edge.
    float longest = 0;
    Vec point = (t.position[0] + t.position[1] + t.position[2]) * (1.0f/3);
    for (int a = 0; a < 3; ++a) {
        int b = (a+1)%3;
        float x = t.uv[b][0]-t.uv[a][0], y = t.uv[b][1]-t.uv[a][1];
        float length = x*x + y*y;
        if (length > longest) {
            longest = length;
            float k = ((centre[0]-t.uv[a][0])*x + (centre[1]-t.uv[a][1])*y) / length;
            point = t.position[a] + (t.position[b]-t.position[a])*k;
        }
    }
    return point;
}

} // namespace

Raw bake(std::vector<Triangle> mesh, const Sizes& sizes, Params params, std::atomic<float>& progress)
{
    Raw raw(sizes.size());
    Box bounds;
    for (const Triangle& t : mesh)
        for (Vec p : t.position)
            bounds.add(p);
    Vec extent = bounds.high - bounds.low;
    float size = *std::max_element(extent.begin(), extent.end());
    if (!(size > 0))
        return raw;
    for (auto& t : mesh)
        for (Vec& p : t.position)
            p = (p - bounds.low) * (1 / size);
    const bool thickness = params.kind == Kind::Thickness;
    std::optional<Bvh> bvh;
    std::vector<Vec> rays;
    if (params.kind == Kind::Ao || thickness) {
        bvh.emplace(mesh);
        rays = hemisphere(params);
        if (thickness && rays.size() == 1)
            rays[0] = {0, 0, 1};
    }
    auto island = islands(mesh);
    std::vector<Vec> normals(mesh.size());
    for (size_t i = 0; i < mesh.size(); ++i) {
        const auto& p = mesh[i].position;
        Vec n = cross(p[1]-p[0], p[2]-p[0]);
        if (dot(n,n) > 0)
            normals[i] = unit(n);
    }
    std::vector<std::vector<Crease>> creases;
    const bool cavity = params.kind == Kind::Cavity;
    const bool crease_mask = params.kind == Kind::Curvature || cavity;
    if (crease_mask)
        creases = nearby_creases(mesh, normals, params.radius);
    const Vec direction = dot(params.direction, params.direction) > 0 ? unit(params.direction) : Vec{};

    // A row is the unit of work. All claims in it are accumulated in fixed
    // triangle order independent of scheduling or the chosen worker count.
    struct Row {
        int page, y;
        std::vector<int> faces;
        std::vector<Sample> samples;
    };
    std::vector<Row> rows;
    std::vector<size_t> start;
    for (int p = 0; p < (int)sizes.size(); ++p) {
        start.push_back(rows.size());
        for (int y = 0; y < sizes[p].second; ++y)
            rows.push_back({p, y, {}, {}});
    }
    std::vector<Face> faces(mesh.size());
    for (int i = 0; i < (int)mesh.size(); ++i) {
        const Triangle& t = mesh[i];
        if (t.page < 0 || normals[i] == Vec{})
            continue;
        Face& f = faces[i];
        f.uv = t.uv;
        f.normal = normals[i];
        auto bounds_axis = [&](int a, int limit, int& lo, int& hi) {
            float low = std::min({t.uv[0][a], t.uv[1][a], t.uv[2][a]});
            float high = std::max({t.uv[0][a], t.uv[1][a], t.uv[2][a]});
            lo = std::max(0, (int)std::floor(low));
            hi = std::min(limit, std::max(lo+1, (int)std::ceil(high)));
        };
        bounds_axis(0, sizes[t.page].first, f.x0, f.x1);
        bounds_axis(1, sizes[t.page].second, f.y0, f.y1);
        for (int y = f.y0; y < f.y1; ++y)
            rows[start[t.page]+y].faces.push_back(i);
    }

    std::atomic<size_t> next{0}, done{0};
    auto work = [&] {
        for (size_t at = next++; at < rows.size(); at = next++) {
            Row& row = rows[at];
            const int w = sizes[row.page].first;
            std::map<std::pair<int, int>, Sample> sums;
            for (int i : row.faces) {
                const Triangle& t = mesh[i];
                const Face& f = faces[i];
                Vec n = f.normal;
                Vec ray_normal = thickness ? n*(-1) : n;
                Vec tangent{}, bitangent{};
                if (bvh) {
                    tangent = unit(cross(std::abs(ray_normal[2]) < 0.9f ? Vec{0,0,1} : Vec{1,0,0}, ray_normal));
                    bitangent = cross(ray_normal, tangent);
                }
                float facing = params.kind == Kind::Facing ? std::pow(std::clamp(dot(n, direction), 0.0f, 1.0f), params.falloff) : 0;
                float area = edge(t.uv[0], t.uv[1], t.uv[2]);
                for (int x = f.x0; x < f.x1; ++x) {
                    Uv centre = {x+0.5f, row.y+0.5f};
                    if (!overlaps(f, centre, area))
                        continue;
                    float value = facing;
                    if (params.kind != Kind::Facing) {
                        Vec point = project(t, centre, area);
                        if (bvh) {
                            Vec origin = point + ray_normal*params.offset;
                            float sum = 0;
                            for (Vec r : rays) {
                                float distance = params.distance;
                                bvh->trace(0, i, origin, tangent*r[0] + bitangent*r[1] + ray_normal*r[2], distance);
                                sum += distance / params.distance;
                            }
                            value = sum / params.rays;
                            if (thickness)
                                value = 1-value;
                        } else if (crease_mask) {
                            value = curvature(point, creases[i], params.radius, cavity);
                        } else if (params.kind == Kind::Noise) {
                            value = fractal_noise(point, params);
                        } else {
                            const int axis = params.axis;
                            float fraction = extent[axis] > 0 ?
                                std::clamp(point[axis] / (extent[axis]/size), 0.0f, 1.0f) : 0.5f;
                            value = params.start == params.end ? (fraction >= params.start ? 1.0f : 0.0f) :
                                std::clamp((fraction-params.start)/(params.end-params.start), 0.0f, 1.0f);
                        }
                    }
                    auto& sample = sums[{x, island[i]}];
                    sample.texel = (uint32_t)(row.y*w+x);
                    sample.island = (uint32_t)island[i];
                    sample.count++;
                    sample.openness += value;
                }
            }
            for (auto& [key, sample] : sums) {
                sample.openness /= sample.count;
                row.samples.push_back(sample);
            }
            float fraction = (float)++done / rows.size();
            float previous = progress.load();
            while (previous < fraction && !progress.compare_exchange_weak(previous, fraction)) {}
        }
    };
    std::vector<std::thread> workers;
    try {
        for (int i = 1; i < params.threads; ++i)
            workers.emplace_back(work);
    } catch (const std::system_error&) {
        // The calling worker and any threads already started can finish the job.
    }
    work();
    for (auto& worker : workers)
        worker.join();
    for (auto& row : rows)
        raw[row.page].insert(raw[row.page].end(), row.samples.begin(), row.samples.end());
    return raw;
}

float adjust_value(float v, Adjust a)
{
    if (a.invert)
        v = 1-v;
    v = std::clamp(v*a.intensity, 0.0f, 1.0f);
    v = std::clamp((v-a.position)/a.width + 0.5f, 0.0f, 1.0f);
    v = a.black + v*(a.white-a.black);
    if (a.levels == 1)
        return 0.5f;
    if (a.levels > 1)
        v = std::round(v*(a.levels-1))/(a.levels-1);
    return v;
}

std::vector<mstack::Plane> finish(const Raw& raw, const Sizes& sizes, Adjust a, Stats& stats)
{
    std::vector<mstack::Plane> out;
    double sum = 0;
    stats = {};
    stats.min = 1;
    for (size_t p = 0; p < raw.size(); ++p) {
        auto [w, h] = sizes[p];
        mstack::Plane plane = {w, h, std::vector<uint8_t>((size_t)w*h)};
        std::vector<uint32_t> counts(plane.v.size());
        std::vector<float> values(plane.v.size());
        const auto& samples = raw[p];
        for (const Sample& sample : samples) {
            float value = sample.openness;
            if (a.blur > 0) {
                const int x = sample.texel % w, y = sample.texel / w;
                float total = 0, weight = 0;
                for (int dy = -a.blur; dy <= a.blur; ++dy) {
                    if (y+dy < 0 || y+dy >= h)
                        continue;
                    uint32_t first = (uint32_t)((y+dy)*w + std::max(0,x-a.blur));
                    uint32_t last = (uint32_t)((y+dy)*w + std::min(w-1,x+a.blur));
                    auto it = std::lower_bound(samples.begin(), samples.end(), first,
                                              [](const Sample& s, uint32_t i) { return s.texel < i; });
                    for (; it != samples.end() && it->texel <= last; ++it) {
                        if (it->island != sample.island)
                            continue;
                        int dx = (int)(it->texel % w)-x;
                        float k = std::exp(-2.0f*(dx*dx+dy*dy)/(a.blur*a.blur));
                        total += k*it->openness;
                        weight += k;
                    }
                }
                value = total / weight;
            }
            values[sample.texel] += value*sample.count;
            counts[sample.texel] += sample.count;
        }
        std::vector<int> frontier;
        for (size_t i = 0; i < counts.size(); ++i) {
            if (!counts[i])
                continue;
            float v = adjust_value(values[i]/counts[i], a);
            plane.v[i] = (uint8_t)std::lround(v*255);
            frontier.push_back((int)i);
            stats.covered++;
            sum += v;
            stats.min = std::min(stats.min, (double)v);
            stats.max = std::max(stats.max, (double)v);
        }
        for (int ring = 0; ring < a.bleed && !frontier.empty(); ++ring) {
            std::vector<int> next;
            for (int i : frontier) {
                for (int y = std::max(0,i/w-1); y <= std::min(h-1,i/w+1); ++y)
                    for (int x = std::max(0,i%w-1); x <= std::min(w-1,i%w+1); ++x) {
                        int j = y*w+x;
                        if (counts[j])
                            continue;
                        counts[j] = 1;
                        plane.v[j] = plane.v[i];
                        next.push_back(j);
                    }
            }
            frontier.swap(next);
        }
        out.push_back(std::move(plane));
    }
    if (stats.covered)
        stats.mean = sum / stats.covered;
    else
        stats.min = 0;
    return out;
}

} // namespace generated_mask
