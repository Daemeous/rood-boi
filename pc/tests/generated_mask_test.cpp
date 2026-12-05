// Synthetic geometry only.
#include "generated_mask.h"

#include <cassert>
#include <cmath>
#include <cstdio>

using namespace generated_mask;

namespace {

void quad(std::vector<Triangle>& mesh, int page, int x, int y, Vec a, Vec b, Vec c, Vec d)
{
    std::array<float, 2> p{(float)x, (float)y}, q{(float)x+8, (float)y};
    std::array<float, 2> r{(float)x, (float)y+8}, s{(float)x+8, (float)y+8};
    mesh.push_back({{a,b,c}, {p,q,r}, page});
    mesh.push_back({{b,d,c}, {q,s,r}, page});
}

std::vector<Triangle> block(float depth)
{
    std::vector<Triangle> mesh;
    quad(mesh, 0, 2, 2, {0,0,0}, {1,0,0}, {0,1,0}, {1,1,0});
    quad(mesh, -1, 0, 0, {0,1,-depth}, {1,1,-depth}, {0,0,-depth}, {1,0,-depth});
    quad(mesh, -1, 0, 0, {0,0,0}, {0,1,0}, {0,0,-depth}, {0,1,-depth});
    quad(mesh, -1, 0, 0, {1,1,0}, {1,0,0}, {1,1,-depth}, {1,0,-depth});
    quad(mesh, -1, 0, 0, {1,0,0}, {0,0,0}, {1,0,-depth}, {0,0,-depth});
    quad(mesh, -1, 0, 0, {0,1,0}, {1,1,0}, {0,1,-depth}, {1,1,-depth});
    return mesh;
}

std::vector<Triangle> sphere()
{
    constexpr float pi = 3.14159265359f;
    auto point = [&](int latitude, int longitude) -> Vec {
        if (latitude == 0 || latitude == 8)
            return {0, latitude == 0 ? -1.0f : 1.0f, 0};
        float a = latitude*pi/8, b = (longitude%16)*pi/8;
        return {std::sin(a)*std::cos(b), -std::cos(a), std::sin(a)*std::sin(b)};
    };
    std::vector<Triangle> mesh;
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 16; ++j)
            quad(mesh, 0, i*8, j*8, point(i,j), point(i+1,j), point(i,j+1), point(i+1,j+1));
    return mesh;
}

} // namespace

int main()
{
    constexpr Params params = {32, 3, 0.025f, 1, true};
    constexpr Adjust identity = {false, 1, 0.5f, 1, 0, 1, 0, 0};
    const Sizes sizes{{32, 16}};
    std::atomic<float> progress{0};
    Stats stats;
    std::vector<Triangle> mesh;
    quad(mesh, 0, 2, 2, {0,0,0}, {1,0,0}, {0,1,0}, {1,1,0});
    auto plane = finish(bake(mesh, sizes, params, progress), sizes, identity, stats)[0];
    assert(stats.covered == 64 && stats.min == 1 && stats.max == 1);
    auto other = params;
    other.spiral = false;
    other.threads = 1;
    assert(finish(bake(mesh, sizes, other, progress), sizes, identity, stats)[0].v == plane.v);
    std::puts("flat plane: both hemisphere distributions are uniform");

    // An open box floor with four inward-facing walls, plus the outside of
    // the floor on a separate UV island. Wall UVs do not claim any texels.
    quad(mesh, -1, 0, 0, {0,0,0}, {0,1,0}, {0,0,1}, {0,1,1});
    quad(mesh, -1, 0, 0, {1,1,0}, {1,0,0}, {1,1,1}, {1,0,1});
    quad(mesh, -1, 0, 0, {1,0,0}, {0,0,0}, {1,0,1}, {0,0,1});
    quad(mesh, -1, 0, 0, {0,1,0}, {1,1,0}, {0,1,1}, {1,1,1});
    quad(mesh, 0, 16, 2, {0,1,0}, {1,1,0}, {0,0,0}, {1,0,0});
    Raw raw = bake(mesh, sizes, params, progress);
    auto box = finish(raw, sizes, identity, stats)[0];
    assert(box.v[2*32+2] < box.v[2*32+16] && box.v[2*32+16] == 255);
    assert(box.v[2*32+2] < box.v[6*32+6]);
    std::printf("open box: corner %d, centre %d, outside %d\n", box.v[2*32+2], box.v[6*32+6], box.v[2*32+16]);

    for (int i : {10, 11})
        for (auto& uv : mesh[i].uv)
            uv[0] -= 14;
    auto mirrored = finish(bake(mesh, sizes, params, progress), sizes, identity, stats)[0];
    for (int y = 2; y < 10; ++y)
        for (int x = 2; x < 10; ++x)
            assert(std::abs(mirrored.v[y*32+x] - (box.v[y*32+x]+255)/2.0f) <= 1);
    std::puts("overlapping UVs: both sides contribute equally");

    auto adjusted = identity;
    for (int rings : {0, 1, 2}) {
        adjusted.bleed = rings;
        auto padded = finish(raw, sizes, adjusted, stats)[0];
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 32; ++x) {
                bool inside_y = y >= 2-rings && y < 10+rings;
                bool inside_x = (x >= 2-rings && x < 10+rings) || (x >= 16-rings && x < 24+rings);
                assert((padded.v[y*32+x] != 0) == (inside_y && inside_x));
            }
        assert(stats.covered == 128);
    }
    std::puts("bleed: exact coverage for zero, one and two rings");

    Triangle sliver = {{{{0,0,0},{1,0,0},{0,1,0}}}, {{{2,2},{4,2},{2,3}}}, 0};
    auto thin = finish(bake({sliver}, sizes, params, progress), sizes, identity, stats)[0];
    assert(thin.v[2*32+3] == 255); // The centre is outside, the square overlaps.
    const Raw islands{{{0,0,1,0.25f},{1,1,1,0.75f},{2,1,1,1.0f}}};
    adjusted = identity;
    adjusted.blur = 2;
    auto blurred = finish(islands, {{3,1}}, adjusted, stats)[0];
    assert(blurred.v[0] == 64 && blurred.v[1] > 191 && blurred.v[2] < 255);
    std::puts("conservative raster and island-limited blur");

    auto kind = params;
    auto render = [&](const std::vector<Triangle>& model, const Sizes& pages) {
        return finish(bake(model, pages, kind, progress), pages, identity, stats)[0].v;
    };
    auto cube = block(1);
    kind.kind = Kind::Curvature;
    kind.radius = 0.25f;
    auto convex = render(cube, sizes);
    assert(convex[2*32+2] > 210 && convex[5*32+5] == 128);
    assert(convex[2*32+9] > 210 && convex[5*32+8] < convex[5*32+9]);
    auto concave_cube = cube;
    for (auto& t : concave_cube) {
        std::swap(t.position[0], t.position[1]);
        std::swap(t.uv[0], t.uv[1]);
    }
    auto concave = render(concave_cube, sizes);
    assert(concave[2*32+2] < 45 && concave[5*32+5] == 128);
    kind.radius = 0.1f;
    assert(render(cube, sizes)[5*32+8] == 128);

    // Separate UV islands share the same model-space edge. The seam has
    // zero dihedral angle, and an open boundary contributes no curvature.
    std::vector<Triangle> seam;
    quad(seam, 0, 2, 2, {0,0,0}, {1,0,0}, {0,1,0}, {1,1,0});
    quad(seam, 0, 16, 2, {1,0,0}, {2,0,0}, {1,1,0}, {2,1,0});
    render(seam, sizes);
    assert(stats.covered == 128 && stats.min == 0.5 && stats.max == 0.5);
    std::puts("curvature: convex and concave cube edges, radius, flat UV seam");

    kind.kind = Kind::Thickness;
    kind.offset = 0.001f;
    for (bool spiral : {false, true}) {
        kind.spiral = spiral;
        auto slab = render(block(0.05f), sizes);
        auto thick = render(cube, sizes);
        assert(slab[5*32+5] > thick[5*32+5] + 60);
    }
    kind.rays = 1;
    assert(render(block(0.05f), sizes)[5*32+5] > 235);
    assert(render(cube, sizes)[5*32+5] <= 1);
    cube.resize(2);
    assert(render(cube, sizes)[5*32+5] == 0); // An open surface misses.
    std::puts("thickness: slab brighter than block, one axial ray, open surface dark");

    kind.kind = Kind::Facing;
    kind.direction = {0,-2,0};
    auto globe = sphere();
    auto lit = render(globe, {{64,128}});
    assert(lit[4*64+4] > 240 && lit[4*64+28] > 0 && lit[4*64+60] == 0);
    kind.falloff = 2;
    auto narrow = render(globe, {{64,128}});
    assert(narrow[4*64+28] < lit[4*64+28]);
    std::puts("facing: sphere's upper pole is bright, falloff narrows the mask");

    kind.kind = Kind::Gradient;
    kind.axis = 0;
    kind.start = 0.25f;
    kind.end = 0.75f;
    auto ramp = render(seam, sizes);
    const int row = 5*32;
    assert(ramp[row+2] == 0 && ramp[row+23] == 255);
    for (int x : {3,4,5,6,7,8,9,17,18,19,20,21,22,23})
        assert(ramp[row+x] >= ramp[row+x-1]);
    assert(ramp[row+9] < ramp[row+16]);
    std::swap(kind.start, kind.end);
    auto reverse = render(seam, sizes);
    assert(reverse[row+2] == 255 && reverse[row+23] == 0);
    kind.axis = 2;
    render(seam, sizes);
    assert(stats.min == 0.5 && stats.max == 0.5);
    std::puts("gradient: model bounds, monotonic ramp, reversed endpoints, flat axis");

    adjusted = {true, 1.25f, 0.5f, 0.4f, 0.1f, 0.9f, 0, 0};
    // 1 - .52 = .48; .48 * 1.25 = .6; ramp = .75; levels = .7.
    assert(std::abs(adjust_value(0.52f, adjusted) - 0.7f) < 1e-6f);
    assert(std::abs(adjust_value(0.0f, adjusted) - 0.9f) < 1e-6f);
    assert(std::abs(adjust_value(1.0f, adjusted) - 0.1f) < 1e-6f);
    std::puts("adjust: inversion, intensity, contrast window and levels");
}
