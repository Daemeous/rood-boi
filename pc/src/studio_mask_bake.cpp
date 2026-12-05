#include "studio_mask_bake.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

#include "platform.h"

namespace studio_mask_bake {
using prefab::Json;
using namespace generated_mask;

const Json& schema()
{
    static const Json settings = [] {
        std::ifstream file("pc/assets/materials/mask-sources.json");
        std::ostringstream text;
        text << file.rdbuf();
        Json out;
        prefab::json_parse(text.str().c_str(), out);
        return out;
    }();
    return settings;
}

namespace {

bool resolve_field(const Json& field, const Json* input, const std::string& key, Json& v, std::string& error)
{
    const Json* fallback = field.get("default");
    if (!fallback || (input && input->type != fallback->type))
        return error = "invalid mask source field: " + key, false;
    v = input ? *input : *fallback;
    if (v.type == Json::Number) {
        const Json* lo = field.get("min");
        const Json* hi = field.get("max");
        const Json* step = field.get("step");
        if (!lo || !hi || !step || lo->number > hi->number || step->number <= 0 ||
            !std::isfinite(v.number) || v.number < lo->number - 1e-7 || v.number > hi->number + 1e-7)
            return error = "mask source field outside its range: " + key, false;
        v.number = std::clamp(lo->number + std::round((v.number-lo->number)/step->number)*step->number,
                              lo->number, hi->number);
    } else if (v.type == Json::String) {
        const Json* choices = field.get("choices");
        if (!choices || !choices->get(v.string.c_str()))
            return error = "invalid mask source choice: " + key, false;
    }
    return true;
}

} // namespace

bool resolve(const Json& recipe, Json& out, std::string& error)
{
    const Json* kind = recipe.get("kind");
    const Json* spec = kind && kind->type == Json::String ? schema().get(kind->string.c_str()) : nullptr;
    const Json* entry = schema().get("$entry");
    if (!spec || spec == entry || !entry)
        return error = "mask source kind or mask-sources.json is unavailable", false;
    out = Json::object();
    out.set("kind", *kind);
    for (const char* group : {"params", "adjust"}) {
        const Json* fields = spec->get(group);
        const Json* input = recipe.get(group);
        if (!fields || fields->type != Json::Object || (input && input->type != Json::Object))
            return error = std::string("invalid mask source ") + group, false;
        if (input)
            for (const auto& [key, value] : input->members)
                if (!fields->get(key.c_str()))
                    return error = "unknown mask source field: " + key, false;
        Json resolved = Json::object();
        for (const auto& [key, field] : fields->members) {
            Json value;
            if (!resolve_field(field, input ? input->get(key.c_str()) : nullptr, key, value, error))
                return false;
            resolved.set(key.c_str(), value);
        }
        out.set(group, resolved);
    }
    for (const auto& [key, field] : entry->members) {
        Json v;
        const Json* input = recipe.get(key.c_str());
        if (!resolve_field(field, input, key, v, error))
            return false;
        if (input)
            out.set(key.c_str(), v);
    }
    return true;
}

bool resolve_sources(const Json& source, std::vector<Json>& recipes, std::string& error)
{
    recipes.clear();
    if (source.type == Json::Null)
        return true;
    if (source.type == Json::Array && source.items.empty())
        return error = "mask sources must contain at least one recipe", false;
    const auto append = [&](const Json& input) {
        Json recipe;
        if (!resolve(input, recipe, error))
            return false;
        recipes.push_back(std::move(recipe));
        return true;
    };
    if (source.type != Json::Array)
        return append(source);
    return std::all_of(source.items.begin(), source.items.end(), append);
}

namespace {

uint64_t hash_bytes(uint64_t h, const void* data, size_t size)
{
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i)
        h = (h ^ bytes[i]) * UINT64_C(1099511628211);
    return h;
}

bool load(const std::string& file, const Sizes& sizes, Raw& raw, double& ms)
{
    std::ifstream in(file, std::ios::binary);
    if (!in.read((char*)&ms, sizeof ms) || !std::isfinite(ms) || ms < 0)
        return false;
    std::error_code ec;
    uintmax_t remain = std::filesystem::file_size(file, ec) - sizeof ms;
    if (ec)
        return false;
    Raw read(sizes.size());
    for (size_t p = 0; p < sizes.size(); ++p) {
        uint32_t n;
        if (!in.read((char*)&n, sizeof n) || remain < sizeof n + (uint64_t)n*sizeof(Sample))
            return false;
        remain -= sizeof n + (uint64_t)n*sizeof(Sample);
        auto& page = read[p];
        page.resize(n);
        if (!in.read((char*)page.data(), n*sizeof(Sample)))
            return false;
        uint32_t texel = 0;
        for (const Sample& s : page) {
            if (s.texel < texel || s.texel >= (uint32_t)(sizes[p].first*sizes[p].second) ||
                !s.count || !std::isfinite(s.openness) || s.openness < 0 || s.openness > 1)
                return false;
            texel = s.texel;
        }
    }
    if (remain)
        return false;
    raw = std::move(read);
    return true;
}

bool save(const std::string& file, const Raw& raw, double ms)
{
    auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    std::string temp = file + "." + std::to_string(nonce) + ".tmp";
    std::ofstream out(temp, std::ios::binary);
    out.write((const char*)&ms, sizeof ms);
    for (const auto& page : raw) {
        auto n = (uint32_t)page.size();
        out.write((const char*)&n, sizeof n);
        out.write((const char*)page.data(), n*sizeof(Sample));
    }
    out.close();
    if (out && pc_replace_file(temp.c_str(), file.c_str()) == 0)
        return true;
    std::error_code ec;
    std::filesystem::remove(temp, ec);
    return false;
}

} // namespace

uint64_t mesh_hash(const std::vector<Triangle>& mesh, const Sizes& sizes)
{
    // Keep the landing 1 seed so existing AO cache files remain reusable.
    const char version[] = "rood-mask-ao-1";
    uint64_t h = hash_bytes(UINT64_C(14695981039346656037), version, sizeof version);
    size_t pages = sizes.size();
    h = hash_bytes(h, &pages, sizeof pages);
    for (auto [w, height] : sizes) {
        h = hash_bytes(h, &w, sizeof w);
        h = hash_bytes(h, &height, sizeof height);
    }
    for (const Triangle& t : mesh) {
        h = hash_bytes(h, t.position.data(), sizeof t.position);
        h = hash_bytes(h, t.uv.data(), sizeof t.uv);
        h = hash_bytes(h, &t.page, sizeof t.page);
    }
    return h;
}

std::string raw_key(uint64_t mesh, const Json& recipe)
{
    Json geometry = Json::object();
    for (const auto& [key, value] : recipe.get("params")->members)
        if (key != "height_from")
            geometry.set(key.c_str(), value);
    std::string text = recipe.get("kind")->string + prefab::json_write(geometry);
    std::ostringstream key;
    key << std::hex << std::setw(16) << std::setfill('0') << hash_bytes(mesh, text.data(), text.size());
    return key.str();
}

Result run(const std::string& file, const std::vector<Triangle>& mesh, const Sizes& sizes,
           const Json& recipe, std::atomic<float>& progress)
{
    Result result;
    const Json& p = *recipe.get("params"), &a = *recipe.get("adjust");
    const std::string& kind = recipe.get("kind")->string;
    auto number = [&](const char* key) { return (float)p.get(key)->number; };
    Params params{};
    params.threads = (int)number("threads");
    if (kind == "ao" || kind == "thickness") {
        params.kind = kind == "ao" ? Kind::Ao : Kind::Thickness;
        params.rays = (int)number("rays");
        params.offset = number("offset");
        params.distance = number("distance");
        params.spiral = p.get("distribution")->string == "spiral";
    } else if (kind == "curvature" || kind == "cavity") {
        params.kind = kind == "curvature" ? Kind::Curvature : Kind::Cavity;
        params.radius = number("radius");
    } else if (kind == "facing") {
        params.kind = Kind::Facing;
        params.falloff = number("falloff");
        const auto& direction = p.get("direction")->string;
        if (direction == "custom")
            params.direction = {number("x"), number("y"), number("z")};
        else if (direction == "up" || direction == "down")
            params.direction[1] = direction == "up" ? -1 : 1;
        else
            params.direction[direction[1] == 'x' ? 0 : 2] = direction[0] == '+' ? 1 : -1;
    } else if (kind == "noise") {
        params.kind = Kind::Noise;
        params.noise_scale = number("scale");
        params.seed = (uint32_t)p.get("seed")->number;
        params.octaves = (int)number("octaves");
        params.cells = p.get("variant")->string == "cells";
    } else if (kind == "gradient") {
        params.kind = Kind::Gradient;
        params.axis = p.get("axis")->string[0] - 'x';
        params.start = number("start");
        params.end = number("end");
    } else {
        result.error = "Unsupported generated mask kind";
        return result;
    }
    Adjust adjust = {a.get("invert")->boolean, (float)a.get("intensity")->number, (float)a.get("position")->number,
                     (float)a.get("width")->number, (float)a.get("black")->number, (float)a.get("white")->number,
                     (int)a.get("blur")->number, (int)a.get("bleed")->number, (int)a.get("levels")->number};
    Raw raw;
    result.cached = load(file, sizes, raw, result.ms);
    if (!result.cached) {
        auto start = std::chrono::steady_clock::now();
        raw = bake(mesh, sizes, params, progress);
        result.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now()-start).count();
        if (!save(file, raw, result.ms))
            result.warning = "Could not write the generated mask cache";
    }
    progress = 1;
    result.planes = std::make_shared<const std::vector<mstack::Plane>>(finish(raw, sizes, adjust, result.stats));
    return result;
}

} // namespace studio_mask_bake
