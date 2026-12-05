#pragma once
#include "generated_mask.h"

namespace studio_mask_bake {

const prefab::Json& schema();
bool resolve(const prefab::Json& recipe, prefab::Json& resolved, std::string& error);
bool resolve_sources(const prefab::Json& source, std::vector<prefab::Json>& recipes, std::string& error);
uint64_t mesh_hash(const std::vector<generated_mask::Triangle>& mesh, const generated_mask::Sizes& sizes);
std::string raw_key(uint64_t mesh, const prefab::Json& recipe);

struct Result {
    std::shared_ptr<const std::vector<mstack::Plane>> planes;
    generated_mask::Stats stats;
    std::string error, warning;
    double ms = 0;
    bool cached = false;
};
Result run(const std::string& cache_file, const std::vector<generated_mask::Triangle>& mesh,
           const generated_mask::Sizes& sizes, const prefab::Json& recipe, std::atomic<float>& progress);

} // namespace studio_mask_bake
