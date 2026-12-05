// CPU geometry masks. UV positions are in texels, position is in the model's bind frame.
#pragma once
#include "material_stack.h"

#include <array>
#include <atomic>
#include <utility>

namespace generated_mask {

using Vec = std::array<float, 3>;
struct Triangle {
    std::array<Vec, 3> position;
    std::array<std::array<float, 2>, 3> uv;
    int page; // -1: occluder only
};
enum class Kind { Ao, Curvature, Thickness, Facing, Gradient, Noise, Cavity };

struct Params {
    int rays, threads;
    float offset, distance;
    bool spiral;
    Kind kind = Kind::Ao;
    float radius = 0;
    Vec direction = {};
    float falloff = 1;
    int axis = 0;
    float start = 0, end = 1;
    float noise_scale = 1;
    uint32_t seed = 0;
    int octaves = 1;
    bool cells = false;
};
struct Adjust {
    bool invert;
    float intensity, position, width, black, white;
    int blur, bleed;
    int levels = 0;
};
struct Sample {
    uint32_t texel, island, count;
    float openness;
};
using Sizes = std::vector<std::pair<int, int>>;
using Raw = std::vector<std::vector<Sample>>;
struct Stats {
    size_t covered = 0;
    double mean = 0, min = 0, max = 0;
};
Raw bake(std::vector<Triangle> triangles, const Sizes& sizes, Params params, std::atomic<float>& progress);
float adjust_value(float openness, Adjust adjust);
std::vector<mstack::Plane> finish(const Raw& raw, const Sizes& sizes, Adjust adjust, Stats& stats);

} // namespace generated_mask
