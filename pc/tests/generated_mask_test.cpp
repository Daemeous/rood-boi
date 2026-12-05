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

    adjusted = {true, 1.25f, 0.5f, 0.4f, 0.1f, 0.9f, 0, 0};
    // 1 - .52 = .48; .48 * 1.25 = .6; ramp = .75; levels = .7.
    assert(std::abs(adjust_value(0.52f, adjusted) - 0.7f) < 1e-6f);
    assert(std::abs(adjust_value(0.0f, adjusted) - 0.9f) < 1e-6f);
    assert(std::abs(adjust_value(1.0f, adjusted) - 0.1f) < 1e-6f);
    std::puts("adjust: inversion, intensity, contrast window and levels");
}
