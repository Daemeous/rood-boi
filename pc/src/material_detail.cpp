// Material detail's data and its GPU tables (material_detail.h).
#include "material_detail.h"
#include "present_guard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <algorithm>
#include <filesystem>
#include <map>
#include <memory>

#include "light_prefabs.h"
#include "materials.h"
#include "pc_paths.h"
#include "png_io.h"
#include "files_due.h"
#include "frame_cost.h"
#include "render_thread.h"

using prefab::Json;
namespace fs = std::filesystem;

int pc_material_detail = -1;
float pc_material_detail_strength = -1, pc_material_detail_roughness = -1, pc_material_detail_fade_start = -1,
      pc_material_detail_fade_end = -1, pc_material_detail_distance_near = -1, pc_material_detail_distance_far = -1;

namespace {
constexpr int TILE = 256;
struct Tile {
    std::vector<uint8_t> rgba; /* TILE x TILE */
    float slope_scale = 0, roughness_scale = 0, slope_rms = 0, roughness_std = 0;
};
struct State {
    bool loaded = false;
    int tile_version = 1;
    std::vector<detail::Binding> bindings;
    struct Defaults {
        bool enabled = true;
        float fade_start = 0.5f, fade_end = 1.0f, near = 0, far = 0, strength = 1, roughness = 1;
    } defaults;
    std::map<int, Tile> tiles;      /* by set */
    std::vector<float> table;       /* 8 floats an entry */
    std::vector<uint8_t> atlas;
    int atlas_rows = 0;
    bool atlas_dirty = false;
    float built_for[3] = { -2, -2, -2 }; /* the multipliers the table was built with, and the enabled switch */
    long long stamp = 0;
    long long looked_at = -1; /* when the files were last looked at (pc_files_due) */
    int missing = 0;
    std::string status;
} S;
unsigned atlas_version, table_version;
struct DetailDraw {
    bool active;
    float uniforms[8];
    std::vector<detail::Binding> bindings;
    std::vector<float> table;
    std::shared_ptr<const std::vector<uint8_t>> atlas;
    int rows;
    unsigned atlas_version;
};
std::unique_ptr<DetailDraw> renderer_detail;
unsigned uploaded_atlas;
void adopt_detail(void* arg)
{
    DetailDraw* snapshot;
    memcpy(&snapshot, arg, sizeof snapshot);
    renderer_detail.reset(snapshot);
}
const std::vector<detail::Binding>& draw_bindings()
{
    static const std::vector<detail::Binding> empty;
    return renderer_detail ? renderer_detail->bindings : empty;
}

bool read_file(const std::string& path, std::string* out)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    char buf[8192];
    size_t n;
    out->clear();
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        out->append(buf, n);
    fclose(f);
    return true;
}
bool read_json(const std::string& path, Json* out)
{
    std::string text;
    return read_file(path, &text) && prefab::json_parse(text.c_str(), *out) && out->type == Json::Object;
}
double number(const Json& j, const char* key, double fallback)
{
    const Json* v = j.get(key);
    return v && v->type == Json::Number ? v->number : fallback;
}
long long file_stamp(const std::string& path)
{
    pc_cost_count(PC_COUNT_FILE_STATS, 1);
    struct stat st;
    return stat(path.c_str(), &st) == 0 ? (long long)st.st_mtime * 1000003LL + (long long)st.st_size : 0;
}
std::string shipped_file() { return materials::shipped_dir() + "/material-detail.json"; }
std::string user_file()
{
    const char* e = getenv("ROOD_MATERIAL_DETAIL_USER");
    return e && *e ? e : pc_path_join("ROOD_LIGHTS", "pc/user/lighting", "material-detail.json");
}

/* The set's tile: <cache>/<id>/<resolution>/<payload>/derived/detail-v<N>/{tile.png, tile.json}; the first one found. */
bool load_tile(int set, int version, Tile* out)
{
    std::error_code ec;
    fs::path base = fs::path(detail::cache_root()) / std::to_string(set);
    if (!fs::is_directory(base, ec))
        return false;
    std::vector<fs::path> found;
    for (const fs::directory_entry& res : fs::directory_iterator(base, ec))
        if (res.is_directory(ec))
            for (const fs::directory_entry& payload : fs::directory_iterator(res.path(), ec)) {
                fs::path dir = payload.path() / "derived" / ("detail-v" + std::to_string(version));
                if (fs::exists(dir / "tile.png", ec) && fs::exists(dir / "tile.json", ec))
                    found.push_back(dir);
            }
    if (found.empty())
        return false;
    std::sort(found.begin(), found.end());
    Json info;
    if (!read_json((found[0] / "tile.json").string(), &info))
        return false;
    std::string file;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    std::string error;
    if (!read_file((found[0] / "tile.png").string(), &file) || !pngio::decode_rgba(file, &w, &h, &rgba, &error) || w != TILE || h != TILE) {
        fprintf(stderr, "[material_detail] set %d: tile.png unreadable or not %dx%d\n", set, TILE, TILE);
        return false;
    }
    out->rgba = std::move(rgba);
    for (size_t i = 3; i < out->rgba.size(); i += 4)
        out->rgba[i] = 255;
    out->slope_scale = (float)number(info, "slope_scale", 0), out->roughness_scale = (float)number(info, "roughness_scale", 0);
    out->slope_rms = (float)number(info, "slope_rms", 0), out->roughness_std = (float)number(info, "roughness_modulation_std", 0);
    return true;
}

void read_bindings(const Json& j, std::vector<detail::Binding>& out)
{
    const Json* list = j.get("bindings");
    if (!list || list->type != Json::Array)
        return;
    for (const Json& e : list->items) {
        int id = (int)number(e, "id", 0);
        const Json* name = e.get("name");
        if (id < 1 || id > 255 || !name || name->type != Json::String)
            continue;
        out.erase(std::remove_if(out.begin(), out.end(), [&](const detail::Binding& b) { return b.id == id; }), out.end());
        const Json* off = e.get("disabled");
        if (off && off->type == Json::Bool && off->boolean)
            continue;
        detail::Binding b;
        b.id = id, b.name = name->string, b.set = (int)number(e, "set", 0);
        b.slope_rms = std::max(0.0f, (float)number(e, "slope_rms", 0)), b.roughness_std = std::max(0.0f, (float)number(e, "roughness_std", 0));
        b.max_gain = std::max(0.0f, (float)number(e, "max_gain", 100));
        b.roughness_min = std::clamp((float)number(e, "roughness_min", 0), 0.0f, 1.0f);
        b.roughness_max = std::clamp((float)number(e, "roughness_max", 1), b.roughness_min, 1.0f);
        b.tile_units = std::max(1.0f, (float)number(e, "tile_units", 128));
        const Json* along = e.get("along");
        b.along = along && along->type == Json::String && along->string == "x" ? 0 : along && along->type == Json::String && along->string == "z" ? 2 : 1;
        out.push_back(b);
    }
}

void load()
{
    S = State();
    ++atlas_version;
    S.loaded = true;
    Json j;
    if (read_json(shipped_file(), &j)) {
        S.tile_version = (int)number(j, "tile_version", 1);
        if (const Json* d = j.get("defaults"); d && d->type == Json::Object) {
            const Json* en = d->get("enabled");
            if (en && en->type == Json::Bool)
                S.defaults.enabled = en->boolean;
            S.defaults.fade_start = (float)number(*d, "fade_start", S.defaults.fade_start);
            S.defaults.fade_end = (float)number(*d, "fade_end", S.defaults.fade_end);
            S.defaults.near = (float)number(*d, "distance_near", 0), S.defaults.far = (float)number(*d, "distance_far", 0);
            S.defaults.strength = (float)number(*d, "strength", 1), S.defaults.roughness = (float)number(*d, "roughness", 1);
        }
        read_bindings(j, S.bindings);
    }
    Json user;
    if (read_json(user_file(), &user))
        read_bindings(user, S.bindings);
    std::sort(S.bindings.begin(), S.bindings.end(), [](const detail::Binding& a, const detail::Binding& b) { return a.id < b.id; });
    for (detail::Binding& b : S.bindings) {
        if (!S.tiles.count(b.set)) {
            Tile t;
            if (load_tile(b.set, S.tile_version, &t))
                S.tiles[b.set] = std::move(t);
        }
        b.has_tile = S.tiles.count(b.set) != 0;
        S.missing += !b.has_tile;
    }
    /* the atlas: a tile's rows per set, in set order */
    S.atlas.clear();
    int rows = 0;
    std::map<int, int> row_of;
    for (auto& kv : S.tiles) {
        row_of[kv.first] = rows;
        S.atlas.insert(S.atlas.end(), kv.second.rgba.begin(), kv.second.rgba.end());
        rows += TILE;
    }
    S.atlas_rows = rows, S.atlas_dirty = rows > 0;
    S.built_for[0] = S.built_for[1] = S.built_for[2] = -2;
    S.stamp = file_stamp(shipped_file()) ^ file_stamp(user_file()) << 1;
    char text[256];
    snprintf(text, sizeof text, "{\"bindings\":%d,\"with_tile\":%d,\"without_tile\":%d,\"sets\":%d}", (int)S.bindings.size(),
        (int)S.bindings.size() - S.missing, S.missing, (int)S.tiles.size());
    S.status = text;
    if (!S.bindings.empty())
        fprintf(stderr, "[material_detail] %d bindings, %d with their tile in the cache, %d without\n", (int)S.bindings.size(),
            (int)S.bindings.size() - S.missing, S.missing);
}

void ensure()
{
    if (!S.loaded)
        load();
}
/* A setting still "the data's" takes the data's value, so the key reads as what the draw uses. */
void resolve_settings()
{
    if (pc_material_detail < 0) pc_material_detail = S.defaults.enabled;
    if (pc_material_detail_strength < 0) pc_material_detail_strength = S.defaults.strength;
    if (pc_material_detail_roughness < 0) pc_material_detail_roughness = S.defaults.roughness;
    if (pc_material_detail_fade_start < 0) pc_material_detail_fade_start = S.defaults.fade_start;
    if (pc_material_detail_fade_end < 0) pc_material_detail_fade_end = S.defaults.fade_end;
    if (pc_material_detail_distance_near < 0) pc_material_detail_distance_near = S.defaults.near;
    if (pc_material_detail_distance_far < 0) pc_material_detail_distance_far = S.defaults.far;
}
void build_table()
{
    int top = 0;
    for (const detail::Binding& b : S.bindings)
        top = std::max(top, b.id);
    S.table.assign((size_t)(top + 1) * 8, 0.0f);
    std::map<int, int> row_of;
    int rows = 0;
    for (auto& kv : S.tiles)
        row_of[kv.first] = rows, rows += TILE;
    for (const detail::Binding& b : S.bindings) {
        if (!b.has_tile)
            continue;
        const Tile& t = S.tiles[b.set];
        /* The target is the rms the detail has at full coverage; the gain that gets there from the tile's own, capped (a set with no
         * variation must not become amplified noise). Zero targets: an entry of zeros, which the draw skips. */
        float slope_target = b.slope_rms * pc_material_detail_strength, rough_target = b.roughness_std * pc_material_detail_roughness;
        float sg = t.slope_rms > 1e-9f ? std::min(slope_target / t.slope_rms, b.max_gain) * t.slope_scale : 0.0f;
        float rg = t.roughness_std > 1e-9f ? std::min(rough_target / t.roughness_std, b.max_gain) * t.roughness_scale : 0.0f;
        if (sg <= 0 && rg <= 0)
            continue;
        float* e = &S.table[(size_t)b.id * 8];
        e[0] = sg, e[1] = rg, e[2] = b.roughness_min, e[3] = b.roughness_max;
        e[4] = (float)row_of[b.set], e[5] = 1.0f / b.tile_units, e[6] = (float)b.along, e[7] = 1;
    }
}
void refresh()
{
    ensure();
    /* Every draw list asks: the files are looked at four times a second (a stat is slow on Windows). */
    if (pc_files_due(&S.looked_at)) {
        long long stamp = file_stamp(shipped_file()) ^ file_stamp(user_file()) << 1;
        if (stamp != S.stamp)
            load();
    }
    resolve_settings();
    float now[3] = { (float)pc_material_detail, pc_material_detail_strength, pc_material_detail_roughness };
    if (memcmp(now, S.built_for, sizeof now) != 0) {
        build_table();
        ++table_version;
        memcpy(S.built_for, now, sizeof now);
    }
}
} // namespace

namespace detail {
std::string cache_root()
{
    const char* e = getenv("ROOD_TEXTURECAN_CACHE");
    if (e && *e)
        return e;
    const char* xdg = getenv("XDG_CACHE_HOME");
    if (xdg && *xdg)
        return std::string(xdg) + "/rood-boi/texturecan";
    const char* home = getenv("HOME");
    if (!home || !*home)
        home = getenv("USERPROFILE");
    return std::string(home && *home ? home : ".") + "/.cache/rood-boi/texturecan";
}
const std::vector<Binding>& bindings()
{
    ensure();
    return S.bindings;
}
int binding_id(const std::string& name)
{
    if (!pc_rt_on_thread())
        ensure();
    const auto& bindings = pc_rt_on_thread() ? draw_bindings() : S.bindings;
    for (const Binding& b : bindings)
        if (b.name == name)
            return b.id;
    return 0;
}
const Binding* binding_by_id(int id)
{
    if (!pc_rt_on_thread())
        ensure();
    const auto& bindings = pc_rt_on_thread() ? draw_bindings() : S.bindings;
    for (const Binding& b : bindings)
        if (b.id == id)
            return &b;
    return nullptr;
}
void reload() { load(); }
} // namespace detail

extern "C" {
int pc_material_detail_active(void)
{
    if (pc_rt_on_thread())
        return renderer_detail && renderer_detail->active;
    refresh();
    if (!pc_material_detail)
        return 0;
    for (size_t i = 0; i + 7 < S.table.size(); i += 8)
        if (S.table[i + 7] != 0)
            return 1;
    return 0;
}
void pc_material_detail_uniforms(float out[8])
{
    if (pc_rt_on_thread() && renderer_detail) {
        memcpy(out, renderer_detail->uniforms, sizeof renderer_detail->uniforms);
        return;
    }
    memset(out, 0, 8 * sizeof(float));
    if (pc_rt_on_thread())
        return;
    out[0] = 1;
    out[1] = std::max(pc_material_detail_fade_start, 0.0f);
    out[2] = std::max(pc_material_detail_fade_end, out[1] + 1e-4f);
    out[4] = std::max(pc_material_detail_distance_near, 0.0f);
    out[5] = std::max(pc_material_detail_distance_far, 0.0f);
}
const float* pc_material_detail_table(int* count)
{
    if (pc_rt_on_thread()) {
        *count = renderer_detail ? (int)(renderer_detail->table.size() / 8) : 0;
        return renderer_detail ? renderer_detail->table.data() : nullptr;
    }
    refresh();
    *count = (int)(S.table.size() / 8);
    return S.table.data();
}
int pc_material_detail_tiles(const uint8_t** rgba, int* rows)
{
    if (pc_rt_on_thread()) {
        if (!renderer_detail || renderer_detail->atlas_version == uploaded_atlas || renderer_detail->rows <= 0)
            return 0;
        uploaded_atlas = renderer_detail->atlas_version;
        *rgba = renderer_detail->atlas->data();
        *rows = renderer_detail->rows;
        return 1;
    }
    refresh();
    if (!S.atlas_dirty || S.atlas_rows <= 0)
        return 0;
    S.atlas_dirty = false;
    *rgba = S.atlas.data(), *rows = S.atlas_rows;
    return 1;
}
void pc_material_detail_publish(void)
{
    if (pc_rt_on_thread()) {
        pc_render_guard_refuse("[material detail] error: publication called from the renderer thread (refused)\n");
        return;
    }
    refresh();
    static unsigned sent_atlas, sent_table;
    static float sent_uniforms[8];
    static std::shared_ptr<const std::vector<uint8_t>> published_atlas;
    float uniforms[8];
    pc_material_detail_uniforms(uniforms);
    if (sent_atlas == atlas_version && sent_table == table_version
        && memcmp(uniforms, sent_uniforms, sizeof uniforms) == 0)
        return;
    if (sent_atlas != atlas_version)
        published_atlas = std::make_shared<const std::vector<uint8_t>>(S.atlas);
    auto* snapshot = new DetailDraw{};
    snapshot->active = pc_material_detail_active();
    memcpy(snapshot->uniforms, uniforms, sizeof uniforms);
    snapshot->bindings = S.bindings;
    snapshot->table = S.table;
    snapshot->atlas = published_atlas;
    snapshot->rows = S.atlas_rows;
    snapshot->atlas_version = atlas_version;
    sent_atlas = atlas_version;
    sent_table = table_version;
    memcpy(sent_uniforms, uniforms, sizeof uniforms);
    pc_rt_post(adopt_detail, &snapshot, sizeof snapshot);
}
const char* pc_material_detail_status(void)
{
    refresh();
    return S.status.c_str();
}
}
