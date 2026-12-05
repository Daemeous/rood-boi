// The model studio, the host side (studio.h; pc/docs/plans/2026-11-22-model-studio-and-paint-channels-design.md, P2):
// a neutral workshop in which any model can be summoned and looked at from every side.
//
// It is a client of the photo mode (photo.h): entering holds the game at a vsync boundary M ("studio" owns the pause, the
// camera session and the hidden HUD), and every picture is a photo mode render. A render starts at M and runs the game a few
// frames from it, then rewinds to M with the picture kept. studio_render (the photo Part's `render` callback) is called as a
// render begins, with the game at M and about to run: it hands studio.c (the game side) the stage and the model to build, and
// everything built there is gone again when the render ends. So the studio changes nothing of the game it holds, and leaving
// it (releasing the pause) goes on from M exactly.
//
// Everything that is a look or a feel is data: pc/assets/studio/studio.json (the stage, the camera, the looks, the catalog's
// paths), with the user's overlay (pc/user/studio/studio.json, ROOD_STUDIO) deep-merged over it; RPC `studio` reads and sets
// any member by its path.
#include "photo.h"
#include "photo_internal.h"
#include "studio.h"
#include "studio_stage.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
extern char** environ;

#include "atmosphere.h"
#include "occlusion.h"
#include "editor_shell.h"
#include "imgui.h"
#include "cutscene_sequencer.h"
#include "light_prefabs.h"
#include "platform.h"
#include "ui/item_names.h"
#include "ui/mon_parse.h"
#include "ui_text.h"
#include "editor_overlays.h"
#include "emissive_internal.h"
#include "render.h"
#include "studio_layers.h"
#include "studio_locate.h"
#include "model_key.h"
#include "native_model/native_model.h"

extern "C" {
extern int pc_hw_interpolate __attribute__((weak));
extern int pc_interp_holds __attribute__((weak)); /* actor_native.c: a held pose's next change is spread over the hold */
int pc_studio_hide_bodies;
void pc_hw_detail_view(int on) __attribute__((weak));
void pc_settings_env_override(const char* key) __attribute__((weak));
extern float pc_gi_resolution __attribute__((weak));
extern int pc_gte_widescreen __attribute__((weak));
extern int pc_shadow_samples __attribute__((weak));
extern float pc_stage_crease;
extern "C" int pc_studio_edges; // gl_present.c
int pc_post_override_set(const char* owner, const char* key, const char* value, char* why, int size) __attribute__((weak));
void pc_post_override_clear(const char* owner, const char* key) __attribute__((weak));
extern int pc_gi_progressive __attribute__((weak)), pc_gi_rays __attribute__((weak)), pc_gi_progress_count __attribute__((weak)), pc_gi_progress_target __attribute__((weak));
int pc_aa_parse(const char* text) __attribute__((weak));
const char* pc_aa_string(void) __attribute__((weak));
int pc_env_studio(const char* json);
void pc_glows_keep(void);
void pc_glows_give_back(void);
void pc_editor_photo_set(const float eye[3], float yaw, float pitch, float roll, float fov) __attribute__((weak));
int pc_studio_scene(const pc_studio_scene_cfg* cfg, pc_studio_scene_out* out) __attribute__((weak));
void pc_studio_bounds_reset(void) __attribute__((weak));
void pc_studio_bounds_stop(void) __attribute__((weak));
int pc_studio_bounds_get(float lo[3], float hi[3]) __attribute__((weak));
int pc_studio_meshes(unsigned* mesh, unsigned long long* key, int max) __attribute__((weak));
void pc_studio_bounds_set(const float lo[3], const float hi[3], const unsigned* meshes, const unsigned long long* keys, int count) __attribute__((weak));
int pc_lights_tools_view(pc_overlay_view* out, pc_overlay_pick* pick) __attribute__((weak));
int render_mesh_bind_triangles(render_mesh mesh, render_posed_triangle* out, int max) __attribute__((weak));
int render_mesh_posed(render_mesh mesh, render_posed_triangle* out, int max) __attribute__((weak));
int render_mesh_reference(render_mesh mesh, const char* path) __attribute__((weak));
extern "C" int pc_actor_native_pose_dump(unsigned mesh, const char* path); /* actor_native.c: the pose state of a mesh's newest draw */
}

namespace {
using prefab::Json;
constexpr const char* OWNER = "studio";
constexpr float PI_F = 3.14159265f;

// ---------------------------------------------------------------- the data

Json config;      // studio.json with the user's overlay merged over it
bool config_loaded;
Json catalog;     // catalog.json
bool catalog_loaded;
std::string load_error;

std::string read_text(const std::string& path)
{
    std::string text;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return text;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        text.append(buf, n);
    fclose(f);
    return text;
}
const char* env_or(const char* name, const char* fallback)
{
    const char* e = getenv(name);
    return e && *e ? e : fallback;
}
std::string shipped_path() { return env_or("ROOD_STUDIO_SHIPPED", "pc/assets/studio/studio.json"); }
std::string user_path() { return env_or("ROOD_STUDIO", "pc/user/studio/studio.json"); }
std::string catalog_path() { return env_or("ROOD_STUDIO_CATALOG", "pc/assets/studio/catalog.json"); }

void merge(Json& into, const Json& over)
{
    if (into.type != Json::Object || over.type != Json::Object) {
        into = over;
        return;
    }
    for (const auto& m : over.members) {
        Json* mine = into.get(m.first.c_str());
        if (mine && mine->type == Json::Object && m.second.type == Json::Object)
            merge(*mine, m.second);
        else
            into.set(m.first.c_str(), m.second);
    }
}
bool parse_file(const std::string& path, Json& out, bool required)
{
    std::string text = read_text(path);
    if (text.empty()) {
        if (required)
            load_error = path + ": cannot read";
        return !required;
    }
    std::string error;
    if (!prefab::json_parse(text.c_str(), out, &error) || out.type != Json::Object) {
        load_error = path + ": " + (error.empty() ? "not an object" : error);
        return false;
    }
    return true;
}
void load_config()
{
    config_loaded = true;
    load_error.clear();
    Json base = Json::object(), user = Json::object();
    if (!parse_file(shipped_path(), base, true))
        return;
    if (!parse_file(user_path(), user, false))
        user = Json::object();
    merge(base, user);
    config = base;
}
Json& cfg()
{
    if (!config_loaded)
        load_config();
    return config;
}
// A member by its dotted path ("looks.neutral.sun.intensity"); null when absent.
const Json* at(const std::string& path)
{
    const Json* j = &cfg();
    size_t from = 0;
    while (j && from <= path.size()) {
        size_t dot = path.find('.', from);
        std::string key = path.substr(from, dot == std::string::npos ? std::string::npos : dot - from);
        j = j->type == Json::Object ? j->get(key.c_str()) : nullptr;
        if (dot == std::string::npos)
            break;
        from = dot + 1;
    }
    return j;
}
float num(const std::string& path, float fallback)
{
    const Json* j = at(path);
    return j && j->type == Json::Number ? (float)j->number : fallback;
}
bool flag(const std::string& path)
{
    const Json* j = at(path);
    return j && (j->type == Json::Bool ? j->boolean : j->type == Json::Number && j->number != 0);
}
// stage.shape: "plane" (the default: a flat floor out to the horizon) or "cyclorama" (floor, fillet and wall)
bool stage_is_plane()
{
    const Json* j = at("stage.shape");
    return !(j && j->type == Json::String && j->string == "cyclorama");
}
// Sets the member at a dotted path of `root` (made on the way).
bool set_in(Json& root, const std::string& path, const Json& value)
{
    Json* j = &root;
    size_t from = 0;
    for (;;) {
        size_t dot = path.find('.', from);
        std::string key = path.substr(from, dot == std::string::npos ? std::string::npos : dot - from);
        if (j->type != Json::Object)
            return false;
        if (dot == std::string::npos) {
            j->set(key.c_str(), value);
            return true;
        }
        Json* next = j->get(key.c_str());
        if (!next) {
            j->set(key.c_str(), Json::object());
            next = j->get(key.c_str());
        }
        j = next;
        from = dot + 1;
    }
}
bool set_at(const std::string& path, const Json& value) { return set_in(cfg(), path, value); }
bool write_user(const Json& what, std::string* error)
{
    std::string text = prefab::json_write(what) + "\n", path = user_path(), temp = path + ".tmp";
    for (size_t i = 1; i < path.size(); i++)
        if (path[i] == '/')
            pc_mkdir(path.substr(0, i).c_str());
    FILE* f = fopen(temp.c_str(), "wb");
    bool ok = f && fwrite(text.data(), 1, text.size(), f) == text.size();
    if (f)
        fclose(f);
    if (!ok || pc_replace_file(temp.c_str(), path.c_str())) {
        if (error)
            *error = "cannot write " + path;
        return false;
    }
    return true;
}
bool save_config(std::string* error) { return write_user(cfg(), error); }
// One remembered value of this user: put in the running config and in the user's overlay file (its other members kept as they are).
bool save_user_value(const std::string& path, const Json& value)
{
    set_at(path, value);
    Json user = Json::object();
    if (!parse_file(user_path(), user, false))
        user = Json::object();
    set_in(user, path, value);
    return write_user(user, nullptr);
}
void load_catalog()
{
    catalog_loaded = true;
    catalog = Json::object();
    std::string text = read_text(catalog_path()), error;
    if (text.empty() || !prefab::json_parse(text.c_str(), catalog, &error) || catalog.type != Json::Object) {
        load_error = catalog_path() + ": " + (error.empty() ? "cannot read" : error);
        catalog = Json::object();
    }
}

// ---------------------------------------------------------------- the catalog

struct Item {
    std::string kind; // "character", "enemy", "weapon"
    int id = -1;      // SHP / WEP model number, or the Bestiary's ZUD number
    std::string file; // the file's name on the disc ("OBJ/00.SHP", "MAP/Z003U00.ZUD")
    std::string name;
    std::string category; // the list's group ("Character", "Enemy", "Weapon", "Prop", or whatever names.json says)
    bool hidden = false;  // left out of the list unless all=true (still summonable)
    // What the player's disc gives it when names.json has no entry (the catalog's own words), kept so a reload of the data re-derives from them.
    std::string derived_name, derived_category;
    bool derived_hidden = false;
    std::string group; // a weapon file's sub-kind from the table that named it: "blade" (BLADE.SYD), "shield" (SHIELD.SYD), else ""
    uint64_t key = 0; // the model's content key (0: the file does not decode)
};
std::vector<Item> items;
bool items_built;
std::vector<const Item*> sorted_items; // items in the list's order (category, then name)
std::vector<std::string> names_problems; // what the last read of names.json found wrong

std::string hex2(int n)
{
    char b[8];
    snprintf(b, sizeof b, "%02X", n);
    return b;
}
// The Bestiary's names (SMALL/MON.BIN, as the Score screen reads them): zud number -> name.
std::string enemy_name(int zud)
{
    static bool read;
    static std::vector<std::pair<int, std::string>> names;
    if (!read) {
        read = true;
        unsigned char* data = nullptr;
        unsigned size = 0;
        if (pc_ui_disc_read("SMALL/MON.BIN", &data, &size)) {
            static const int all[PC_MON_FLAG_WORDS] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
                -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
            static pc_mon_file parsed;
            pc_mon_parse(data, size, all, &parsed);
            for (int i = 0; parsed.ok && i < PC_MON_ENEMIES; i++) {
                char text[96];
                int at = parsed.e[i].name_at, len = parsed.e[i].name_len;
                if (at >= 0 && at + len <= (int)size && len > 0 && pc_ui_text_decode(data + at, len, text, sizeof text) > 0)
                    names.emplace_back(parsed.e[i].zud, text);
            }
            free(data);
        }
    }
    for (const auto& n : names)
        if (n.first == zud)
            return n.second;
    return "";
}
// ---------------------------------------------------------------- names: data first, then what the disc says
// pc/assets/studio/names.json (shipped) and the user's overlay (ROOD_STUDIO_NAMES, default pc/user/studio/names.json), merged by id (the file as the catalog
// names it: "OBJ/00.SHP"); an entry has "id", "name", "category" and optionally "hidden". A malformed file or entry is reported (names_problems, the
// log, the reply's message) and the rest is kept. What an id has no entry for comes from the disc (derive_names).
struct NameEntry {
    std::string name, category;
    bool has_name = false, has_category = false, has_hidden = false, hidden = false;
};
std::string names_shipped_path() { return env_or("ROOD_STUDIO_NAMES_SHIPPED", "pc/assets/studio/names.json"); }
std::string names_user_path() { return env_or("ROOD_STUDIO_NAMES", "pc/user/studio/names.json"); }

void read_names_file(const std::string& path, bool required, std::map<std::string, NameEntry>& into)
{
    std::string text = read_text(path);
    if (text.empty()) {
        if (required)
            names_problems.push_back(path + ": cannot read");
        return;
    }
    Json doc;
    std::string error;
    if (!prefab::json_parse(text.c_str(), doc, &error)) {
        names_problems.push_back(path + ": " + (error.empty() ? "not JSON" : error));
        return;
    }
    const Json* list = doc.type == Json::Array ? &doc : doc.type == Json::Object ? doc.get("names") : nullptr;
    if (!list || list->type != Json::Array) {
        names_problems.push_back(path + ": expected {\"names\": [...]}");
        return;
    }
    int n = 0;
    for (const Json& e : list->items) {
        n++;
        std::string where = path + ": entry " + std::to_string(n);
        const Json* id = e.type == Json::Object ? e.get("id") : nullptr;
        if (!id || id->type != Json::String || id->string.empty()) {
            names_problems.push_back(where + " has no id (a file such as \"OBJ/00.SHP\")");
            continue;
        }
        const Json* name = e.get("name");
        const Json* category = e.get("category");
        const Json* hidden = e.get("hidden");
        if ((name && (name->type != Json::String || name->string.empty())) || (category && (category->type != Json::String || category->string.empty()))
            || (hidden && hidden->type != Json::Bool) || (!name && !category && !hidden)) {
            names_problems.push_back(where + " (" + id->string + ") is malformed: name and category are text, hidden is true or false, one at least is needed");
            continue;
        }
        NameEntry& entry = into[id->string]; // (the user's entry replaces the shipped one field by field: user wins)
        if (name)
            entry.name = name->string, entry.has_name = true;
        if (category)
            entry.category = category->string, entry.has_category = true;
        if (hidden)
            entry.hidden = hidden->boolean, entry.has_hidden = true;
    }
}

// The blades' and shields' names by the WEP file their model is: MENU/BLADE.SYD's init records (16 bytes, indexed by the blade's id: byte 1 the
// weapon model number, as _combineBlades copies it to the inventory's wepId) and MENU/SHIELD.SYD's (8 bytes from the table whose offset is the header's third
// word; the shield's name is item 126 + its record), the names ITEMNAME.BIN's, as the menus read them.
bool read_disc(const std::string& path, std::vector<unsigned char>& out);
std::map<int, std::vector<std::string>> blade_names_by_wep(std::map<int, std::string>* groups)
{
    std::map<int, std::vector<std::string>> out;
    auto word = [](const std::vector<unsigned char>& d, size_t at) -> size_t {
        return at + 4 <= d.size() ? (size_t)(d[at] | d[at + 1] << 8 | d[at + 2] << 16 | (unsigned)d[at + 3] << 24) : (size_t)-1;
    };
    struct Table {
        const char* file;
        size_t record;
        int name_base;
    };
    for (const Table& t : { Table { "MENU/BLADE.SYD", 16, 0 }, Table { "MENU/SHIELD.SYD", 8, 126 } }) {
        std::vector<unsigned char> d;
        if (!read_disc(t.file, d) || d.size() < 12)
            continue;
        size_t init = word(d, 8);
        if (init >= d.size())
            continue;
        for (size_t k = 1; init + (k + 1) * t.record <= d.size(); k++) {
            int wep = d[init + k * t.record + 1];
            const char* name = pc_ui_item_name(t.name_base + (int)k);
            if (wep > 0 && name && *name) {
                out[wep].push_back(name);
                if (groups && !groups->count(wep))
                    (*groups)[wep] = t.name_base ? "shield" : "blade"; // (a file both tables name: the first, the blades')
            }
        }
    }
    return out;
}

void derive_names()
{
    std::map<int, std::string> groups;
    std::map<int, std::vector<std::string>> blades = blade_names_by_wep(&groups);
    std::map<uint64_t, const Item*> enemy_of; // content key -> the first enemy (catalog order) with that model
    for (Item& i : items) {
        i.hidden = false;
        if (i.kind == "character")
            i.derived_name = "Character " + hex2(i.id), i.derived_category = "Character";
        else if (i.kind == "enemy") {
            std::string name = enemy_name(i.id);
            i.derived_name = name.empty() ? "Enemy " + std::to_string(i.id) : name, i.derived_category = "Enemy";
            if (i.key && !enemy_of.count(i.key))
                enemy_of[i.key] = &i;
        } else {
            i.derived_name = "Weapon " + hex2(i.id), i.derived_category = "Weapon";
            auto b = blades.find(i.id);
            if (groups.count(i.id))
                i.group = groups[i.id];
            if (b != blades.end()) {
                const std::vector<std::string>& n = b->second;
                i.derived_name = n[0];
                if (n.size() > 1)
                    i.derived_name += " / " + n[1];
                if (n.size() > 2)
                    i.derived_name += " +" + std::to_string(n.size() - 2);
            }
        }
        i.derived_hidden = false;
    }
    for (Item& i : items) // a character file whose model is an enemy's: that enemy's name, listed once (by the ZUD, which carries weapon and shield)
        if (i.kind == "character" && i.key) {
            auto e = enemy_of.find(i.key);
            if (e != enemy_of.end())
                i.derived_name = e->second->derived_name, i.derived_category = "Enemy", i.derived_hidden = true;
        }
}

// Natural order, case-blind: digit runs by value ("Character 2" before "Character 10").
bool natural_less(const std::string& a, const std::string& b)
{
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (isdigit((unsigned char)a[i]) && isdigit((unsigned char)b[j])) {
            size_t i2 = i, j2 = j;
            while (i2 < a.size() && a[i2] == '0')
                i2++;
            while (j2 < b.size() && b[j2] == '0')
                j2++;
            size_t ie = i2, je = j2;
            while (ie < a.size() && isdigit((unsigned char)a[ie]))
                ie++;
            while (je < b.size() && isdigit((unsigned char)b[je]))
                je++;
            if (ie - i2 != je - j2)
                return ie - i2 < je - j2;
            int c = a.compare(i2, ie - i2, b, j2, je - j2);
            if (c)
                return c < 0;
            i = ie, j = je;
            continue;
        }
        int x = tolower((unsigned char)a[i]), y = tolower((unsigned char)b[j]);
        if (x != y)
            return x < y;
        i++, j++;
    }
    return a.size() - i < b.size() - j;
}
int category_rank(const std::string& c)
{
    static const char* const first[] = { "Character", "Enemy", "Weapon", "Prop" };
    for (int k = 0; k < 4; k++)
        if (c == first[k])
            return k;
    return 4;
}
bool item_less(const Item* a, const Item* b)
{
    int ra = category_rank(a->category), rb = category_rank(b->category);
    if (ra != rb)
        return ra < rb;
    if (a->category != b->category)
        return natural_less(a->category, b->category);
    if (a->name != b->name)
        return natural_less(a->name, b->name);
    return a->file < b->file;
}

// (Re)reads names.json and the user's overlay and sets every item's name, category and hidden: the data's entry for its file, else what the disc gave.
void apply_names()
{
    names_problems.clear();
    std::map<std::string, NameEntry> data;
    read_names_file(names_shipped_path(), true, data);
    read_names_file(names_user_path(), false, data);
    for (Item& i : items) {
        i.name = i.derived_name, i.category = i.derived_category, i.hidden = i.derived_hidden;
        auto e = data.find(i.file);
        if (e == data.end())
            continue;
        if (e->second.has_name)
            i.name = e->second.name;
        if (e->second.has_category)
            i.category = e->second.category;
        if (e->second.has_hidden)
            i.hidden = e->second.hidden;
        else if (e->second.has_name || e->second.has_category)
            i.hidden = false; // (the data names it itself: it is not the enemy's twin to hide)
    }
    sorted_items.clear();
    for (const Item& i : items)
        sorted_items.push_back(&i);
    std::stable_sort(sorted_items.begin(), sorted_items.end(), item_less);
    for (const std::string& p : names_problems)
        fprintf(stderr, "studio names: %s\n", p.c_str());
}
uint64_t key_of_file(const Item& item, const std::vector<unsigned char>& data);
bool read_disc(const std::string& path, std::vector<unsigned char>& out);
void build_items()
{
    if (items_built)
        return;
    items_built = true;
    if (!catalog_loaded)
        load_catalog();
    if (const Json* a = catalog.get("characters"))
        for (const Json& e : a->items) {
            int id = (int)e.number;
            items.push_back({ "character", id, "OBJ/" + hex2(id) + ".SHP" });
        }
    if (const Json* a = catalog.get("enemies"))
        for (const Json& e : a->items) {
            const Json* id = e.get("id");
            const Json* file = e.get("file");
            if (!id || !file)
                continue;
            items.push_back({ "enemy", (int)id->number, "MAP/" + file->string + ".ZUD" });
        }
    if (const Json* a = catalog.get("weapons"))
        for (const Json& e : a->items) {
            int id = (int)e.number;
            items.push_back({ "weapon", id, "OBJ/" + hex2(id) + ".WEP" });
        }
    for (Item& i : items) { // the model's content key: what a model picked in the game names itself by, and what two files of one model share
        std::vector<unsigned char> data;
        if (read_disc(i.file, data))
            i.key = key_of_file(i, data);
    }
    derive_names();
    apply_names();
}
// RPC names reload / the button: the files again; the items stay where they are (the summoned one is a pointer into them).
std::string reload_names()
{
    build_items();
    apply_names();
    std::string all;
    for (const std::string& p : names_problems)
        all += (all.empty() ? "" : "; ") + p;
    return all;
}
const Item* find_item(const std::string& kind, int id)
{
    build_items();
    for (const Item& i : items)
        if (i.kind == kind && i.id == id)
            return &i;
    return nullptr;
}

// ---------------------------------------------------------------- the state

struct Camera {
    float yaw = 200, elevation = 12; // degrees; elevation above the horizon
    float zoom = 1;                  // times the fitting distance
    float fov = 40;
    float target[3] = { 0, 0, 0 };   // world
    float distance = 600;            // the fitting distance, world units (from the model's box)
};
// The sequence shown (rood-studio): -1 the game's own choice (the weapon-drawn idle, else the model's own), else an animation number; the time in frames.
struct AnimationState {
    int id = -1;
    float time = 1, speed = 1;
    bool playing = true;
    std::vector<int> ids; // the model's animations (the app reports them)
    int frames = 1, shown = 0;
    double last = 0;
} animation;
bool app_ui = true;            // rood-studio's own screen (the panels) is drawn
bool app_mode;                 // rood-studio (rood_studio.c): no game, no photo hold; the app draws and asks pc_studio_app_frame each frame
pc_studio_scene_cfg app_scene; // the scene as studio_render built it, for the app
int app_serial;                // grows with every change of model
bool dirty; // a change asked for while a render was running (photo.cpp drops such a request): asked again when it lands
void request()
{
    dirty = true;
    if (!app_mode)
        ::pc_photo_redraw();
}
float model_angle, light_angle; // the turntable's, degrees in [0, 360)
bool turn_was_running;
double turn_last, landed_at;
bool entered;
bool leaving;        // left, and waiting for the render that shows the game as it is (the stage was the last picture)
bool glows_kept;     // the room's glow tracks are saved for this visit
bool clean_seen;     // that render has begun
std::string look_name = "neutral";
// The plane's background (0xBBGGRR), the colour the lit floor has far away: the look's `horizon` (r, g, b 0..255), else its `horizon_gain` times the stage's grey (the
// light's gain on the floor: 1 for ambient light only), else stage.plane.horizon_gain.
// The stage's grey (0..255): the look's own `stage_grey` (a dark floor for the strips), else stage.grey.
float stage_grey()
{
    const Json* g = at("looks." + look_name + ".stage_grey");
    return g && g->type == Json::Number ? (float)g->number : num("stage.grey", 95);
}
bool plane_horizon(int* rgb)
{
    if (const Json* h = at("looks." + look_name + ".horizon")) {
        if (h->items.size() < 3)
            return false;
        *rgb = ((int)h->items[0].number & 255) | ((int)h->items[1].number & 255) << 8 | ((int)h->items[2].number & 255) << 16;
        return true;
    }
    float gain = num("looks." + look_name + ".horizon_gain", num("stage.plane.horizon_gain", 1));
    int level = (int)fminf(255.0f, fmaxf(0.0f, stage_grey() * gain + 0.5f));
    *rgb = level | level << 8 | level << 16;
    return true;
}
const Item* current;
std::vector<unsigned char> file_data, rig_data, base_data, hold_data, seq_common_data, seq_battle_data; // hold_data: the weapon a character holds (model.hold); the sequence sets of a character
int applied_hold = -2, applied_material = -2, applied_sets = -2; // (applied_sets: the weapon the loaded sequence sets were chosen for)
int seq_category; // the hold (and material) hold_data and the loaded scene belong to; -2: not looked at yet
int base_id = -1;
Camera camera;
bool again;           // a render is wanted once this one has landed (the camera is not fitted yet)
bool framed;          // the model's box has been measured and the camera fitted to it
int frame_attempts;
float centre[3];      // the stage's centre (the player's feet)
bool have_centre;
std::string scene_message, scene_info;
int scene_slot = -1, scene_animation = -1, scene_animation_frames;
unsigned scenes;      // renders that built a scene
// What entering changed that is not in the guest's memory (given back on leaving).
int saved_fog_global, saved_occlusion, saved_interpolate, saved_holds;
bool looks_applied;

// The model a SHP's textures belong to (its texture block holds just that model's number), or -1: the file's own
// (game/battle/shp_file.zig: the model at +0xF4, then the sequence block, then the texture block).
int shared_texture_of(const unsigned char* shp, size_t size)
{
    auto i32 = [&](size_t at) { return at + 4 <= size ? (long)(int)(shp[at] | shp[at + 1] << 8 | shp[at + 2] << 16 | (unsigned)shp[at + 3] << 24) : -1L; };
    long model = i32(0xF4);
    if (model < 0 || model > (long)size)
        return -1;
    long seq = 0xF8 + model, seq_length = i32((size_t)seq + 4);
    if (seq_length < 0)
        return -1;
    size_t block = (size_t)(seq + 8 + seq_length);
    return i32(block) == 4 ? (int)i32(block + 4) : -1;
}
// A shape's sequence sets (studio.h pc_studio_sequences).
static int weapon_category_of(int weapon_id)
{
    if (weapon_id < 0)
        return 10;
    static unsigned char limits[12];
    static int have = -1;
    if (have < 0) { // _wepIdCategories: BATTLE.PRG's data, 0x7F9E4 bytes into the file
        unsigned char* data = nullptr;
        unsigned size = 0;
        have = 0;
        if (pc_ui_disc_read("BATTLE/BATTLE.PRG", &data, &size)) {
            const size_t at = 0x7F9E4;
            if (size >= at + sizeof limits)
                memcpy(limits, data + at, sizeof limits), have = 1;
            free(data);
        }
    }
    if (!have)
        return 10;
    for (int i = 1; i < 11; i++)
        if (limits[i] >= weapon_id)
            return i;
    return 11;
}
static bool sequence_set(const unsigned char* overlays, int set, unsigned char** out, unsigned* size)
{
    if (set < 0 || set > 11)
        return false;
    unsigned lba = overlays[0x70 + 4 * set] | overlays[0x71 + 4 * set] << 8 | overlays[0x72 + 4 * set] << 16 | (unsigned)overlays[0x73 + 4 * set] << 24;
    unsigned bytes = ((overlays[0xA0 + 2 * set] | overlays[0xA1 + 2 * set] << 8) >> 11) << 11; // (the game reads the size >> 11 sectors)
    if (!bytes || !lba || !pc_ui_disc_read_sectors(lba, bytes, out))
        return false;
    *size = bytes;
    return true;
}
extern "C" int pc_studio_sequence_set(const unsigned char* overlays, int set, unsigned char** data, unsigned* size) { return sequence_set(overlays, set, data, size); }
extern "C" int pc_studio_sequences(const unsigned char* overlays, int weapon_id, unsigned char** common, unsigned* common_size, unsigned char** battle, unsigned* battle_size, int* category)
{
    *common = *battle = nullptr, *common_size = *battle_size = 0;
    *category = weapon_category_of(weapon_id);
    if (!sequence_set(overlays, 0, common, common_size))
        return 0;
    if (*category <= 10 && !sequence_set(overlays, *category, battle, battle_size))
        *battle = nullptr, *battle_size = 0;
    return 1;
}
bool read_disc(const std::string& path, std::vector<unsigned char>& out)
{
    unsigned char* data = nullptr;
    unsigned size = 0;
    if (!pc_ui_disc_read(path.c_str(), &data, &size))
        return false;
    out.assign(data, data + size);
    free(data);
    return true;
}


// ---------------------------------------------------------------- the model's orientation (rood-studio's display only)
// model.orient {"OBJ/60.WEP": [pitch, yaw, roll]} (degrees, a file's own entry, the user's overlay) over model.orient_defaults {"shield": [..]}
// (a group's, shipped): the whole model turned about its centre, the lowest point kept where it was, before the turntable and the camera.
struct Orient {
    float a[3] = { 0, 0, 0 }; // pitch, yaw, roll
    const char* source = "none"; // "file", "group", "none"
};
bool orient_read(const Json* j, float a[3])
{
    if (!j || j->type != Json::Array || j->items.size() < 3)
        return false;
    for (int k = 0; k < 3; k++) {
        if (j->items[(size_t)k].type != Json::Number)
            return false;
        a[k] = (float)j->items[(size_t)k].number;
    }
    return true;
}
Orient orient_of(const Item* item)
{
    Orient o;
    if (!item)
        return o;
    if (const Json* m = at("model.orient"); m && m->type == Json::Object)
        if (orient_read(m->get(item->file.c_str()), o.a)) {
            o.source = "file";
            return o;
        }
    if (!item->group.empty())
        if (const Json* m = at("model.orient_defaults"); m && m->type == Json::Object)
            if (orient_read(m->get(item->group.c_str()), o.a)) {
                o.source = "group";
                return o;
            }
    return o;
}
// Keeps (value set) or forgets (null) the file's own entry, in the running data and the user's overlay (the file's name has a dot: not a dotted path).
void orient_store(const Item* item, const float* value, bool persist = true) // persist: also write the user overlay (a slider being dragged only changes the running data)
{
    auto put = [&](Json& root) {
        Json* model = root.get("model");
        if (!model || model->type != Json::Object)
            root.set("model", Json::object()), model = root.get("model");
        Json* map = model->get("orient");
        if (!map || map->type != Json::Object)
            model->set("orient", Json::object()), map = model->get("orient");
        if (!value)
            map->remove(item->file.c_str());
        else {
            Json arr = Json::array();
            for (int k = 0; k < 3; k++)
                arr.items.push_back(Json::num(value[k]));
            map->set(item->file.c_str(), arr);
        }
    };
    put(cfg());
    if (!persist)
        return;
    Json user = Json::object();
    if (!parse_file(user_path(), user, false))
        user = Json::object();
    put(user);
    write_user(user, nullptr);
}
// The box measured is the old orientation's: forgotten, measured again, and the camera fitted to it (the zoom is the user's).
void orient_reframe()
{
    if (pc_studio_bounds_reset)
        pc_studio_bounds_reset();
    framed = false, frame_attempts = 0;
}
void orient_set(const float a[3], bool persist = true)
{
    if (!current)
        return;
    float v[3];
    for (int k = 0; k < 3; k++) {
        v[k] = fmodf(a[k], 360.0f);
        if (v[k] > 180)
            v[k] -= 360;
        if (v[k] <= -180)
            v[k] += 360;
    }
    orient_store(current, v, persist);
    orient_reframe();
    if (entered)
        request();
}

// ---------------------------------------------------------------- the model index: content key -> catalog entry
// A model on screen in the game names itself by its content key (model_key.h); the studio summons by file. The index is made once, by decoding
// every model the catalog can summon (the native decoders rood-studio uses) and keying it as the game's renderer keys what it draws, so a key
// picked in any room finds the file it was loaded from. (The people and props the rooms draw are the catalog's: every zone file's model, its
// ZUD's first part, is the same model as an OBJ character file or a Bestiary enemy: checked over all 455 ZUDs, none has a model of its own.)
struct KeyEntry {
    uint64_t key;
    const Item* item;
};
std::vector<KeyEntry> key_index;
bool key_index_built;
double key_index_seconds;

uint64_t key_of_file(const Item& item, const std::vector<unsigned char>& data)
{
    pc_nm_model m;
    char err[160];
    memset(&m, 0, sizeof m);
    int r;
    uint64_t key = 0;
    if (item.kind == "weapon") {
        r = pc_nm_wep_decode(data.data(), data.size(), &m, err, sizeof err);
        if (!r)
            key = pc_nm_content_key(&m, 0, 224); // (the loader's texture fix-up: row 0xE0; the key leaves the page out)
    } else {
        const unsigned char* shp = data.data();
        size_t size = data.size();
        if (item.kind == "enemy") { // a ZUD's first part is the SHP
            unsigned at = size > 0x10 ? (unsigned)(shp[8] | shp[9] << 8 | shp[10] << 16 | (unsigned)shp[11] << 24) : 0;
            if (!at || at >= size)
                return 0;
            shp += at, size -= at;
        }
        r = pc_nm_shp_decode(shp, size, &m, err, sizeof err);
        if (!r)
            key = pc_nm_content_key(&m, 0, 0);
    }
    if (!r)
        pc_nm_free(&m);
    return r ? 0 : key;
}
void build_key_index()
{
    if (key_index_built)
        return;
    key_index_built = true;
    build_items();
    double start = photo::now_seconds();
    // Enemies first: where a character file and an enemy's ZUD hold one model, the enemy names it (then the characters, then the weapons).
    for (const char* kind : { "enemy", "character", "weapon" })
        for (const Item& i : items)
            if (i.kind == kind && i.key)
                key_index.push_back({ i.key, &i });
    key_index_seconds = photo::now_seconds() - start;
}
// The content key of an entry (10 hex digits); "" when its file does not decode.
std::string item_key(const Item* item)
{
    if (!item || !item->key)
        return "";
    char text[24];
    snprintf(text, sizeof text, "%010llx", (unsigned long long)item->key);
    return text;
}
// The entry a content key (10 hex digits, with or without the leading m) was made from; null when no model of the disc has it.
const Item* find_key(const std::string& text)
{
    const char* t = text.c_str();
    if (*t == 'm' || *t == 'M')
        t++;
    char* end = nullptr;
    uint64_t key = strtoull(t, &end, 16);
    if (!key || !end || *end || end == t)
        return nullptr;
    build_key_index();
    for (const KeyEntry& e : key_index)
        if (e.key == key)
            return e.item;
    return nullptr;
}

// ---------------------------------------------------------------- the look

// ---------------------------------------------------------------- the turntable

float wrap360(float a)
{
    a = fmodf(a, 360.0f);
    return a < 0 ? a + 360.0f : a;
}
bool turntable_running() { return (flag("turntable.model") || flag("turntable.light")) && !flag("turntable.paused"); }
// One step per render: the angles move by speed x the time since the last render (`turntable.fixed_dt` seconds when set: a
// test's clock), so the motion is the same however fast the renders come, starts from where it stands and wraps without a jump.
void advance_turntable()
{
    bool running = turntable_running();
    double now = photo::now_seconds();
    if (running) {
        float fixed = num("turntable.fixed_dt", 0);
        float dt = fixed > 0 ? fixed : turn_was_running ? (float)fmin(fmax(now - turn_last, 0.0), 0.1) : 0.0f;
        if (flag("turntable.model"))
            model_angle = wrap360(model_angle + num("turntable.model_speed", 30) * dt);
        if (flag("turntable.light"))
            light_angle = wrap360(light_angle + num("turntable.light_speed", 30) * dt);
    }
    turn_was_running = running;
    turn_last = now;
}

// The picture's quality (data: render.*): the renderer's internal resolution, the GI's and the width, while the studio is up. The internal resolution is
// the window's or render.height lines, whichever is larger (a detail view: gpu_hw.c, the picture is then scaled to the window), the GI's is one pixel
// to a line of that (render.gi_resolution, 0: from the height), and rood-studio's picture is 16:9 (render.widescreen). The user's settings are not
// changed (a save keeps what the file had) and the game's own are given back when the studio is left.
struct RenderState {
    bool on = false;
    int lines = 0;
    float saved_gi = 0;
    int saved_shadow_samples = 0, saved_rays = 0;
    std::string saved_aa, applied_aa;
    float dithered = 0;
} render_state;
void apply_render()
{
    int lines = (int)num("render.height", 1080);
    if (lines <= 1) {
        return;
    }
    if (!render_state.on) {
        render_state.saved_gi = &pc_gi_resolution ? pc_gi_resolution : 0;
        render_state.saved_shadow_samples = &pc_shadow_samples ? pc_shadow_samples : 0;
        render_state.saved_rays = &pc_gi_rays ? pc_gi_rays : 0;
        render_state.saved_aa = pc_aa_string ? pc_aa_string() : "";
    }
    if (!render_state.on || render_state.lines != lines) {
        if (pc_hw_detail_view)
            pc_hw_detail_view(lines);
        render_state.lines = lines;
    }
    if (&pc_gi_resolution) {
        float want = num("render.gi_resolution", 0);
        if (want <= 0)
            want = (float)lines / 224.0f;
        want = fmaxf(0.25f, fminf(8.0f, want));
        if (pc_gi_resolution != want) {
            pc_gi_resolution = want;
            if (pc_settings_env_override)
                pc_settings_env_override("gi_resolution"); // (not saved as the user's: project_settings.cpp)
        }
    }
    // The sun's shadow rays a pixel (render.shadow_rays, 0: the settings'): more rays, a smoother penumbra from the sun's disc (the look's sun.angle).
    if (&pc_shadow_samples) {
        int rays = (int)num("render.shadow_rays", 0);
        if (rays > 0 && pc_shadow_samples != rays) {
            pc_shadow_samples = rays > 8 ? 8 : rays;
            if (pc_settings_env_override)
                pc_settings_env_override("shadow_rays");
        }
    }
    // Progressive rendering (render.progressive, render.samples; render.rays the GI's paths a pixel a frame): a view that stays the same is traced every frame with no
    // denoiser until the samples are reached, then nothing is traced (vk_rt.inc); any change starts it again.
    if (&pc_gi_progressive) {
        pc_gi_progressive = flag("render.progressive") ? (int)fmaxf(2.0f, fminf(4096.0f, num("render.samples", 256))) : 0;
        int rays = (int)num("render.rays", 0);
        if (&pc_gi_rays && rays > 0 && pc_gi_progressive && pc_gi_rays != rays) {
            pc_gi_rays = rays > 16 ? 16 : rays;
            if (pc_settings_env_override)
                pc_settings_env_override("rays_per_pixel");
        } else if (&pc_gi_rays && !pc_gi_progressive && render_state.saved_rays > 0)
            pc_gi_rays = render_state.saved_rays;
    }
    // The anti-aliasing (render.aa, as the setting's text: "smaa", "msaa4+smaa"; empty: the settings'), rood-studio only.
    if (app_mode && pc_aa_parse) {
        const Json* aa = at("render.aa");
        if (aa && aa->type == Json::String && !aa->string.empty() && pc_aa_string && aa->string != pc_aa_string()) { // (the first run's pick comes after the first frame)
            if (pc_aa_parse(aa->string.c_str()) && pc_settings_env_override)
                pc_settings_env_override("aa");
            render_state.applied_aa = aa->string;
        }
    }
    pc_stage_crease = num("stage.crease", 70); // (the stage's vertex normals: studio_stage.c)
    // Dither (render.dither: 8-bit levels of triangular noise before the picture's 8 bits, a post field the studio holds as its own): a smooth gradient shows no contour steps.
    if (pc_post_override_set) {
        float dither = num("render.dither", 1);
        const Json* mode = at("backdrop.mode");
        if (mode && mode->type == Json::String && mode->string == "solid")
            dither = 0; // (a solid backdrop is its colour exactly)
        if (dither != render_state.dithered) {
            char why[96] = "", value[16];
            snprintf(value, sizeof value, "%g", dither);
            if (dither > 0)
                pc_post_override_set("studio", "dither", value, why, sizeof why);
            else if (pc_post_override_clear)
                pc_post_override_clear("studio", "dither");
            render_state.dithered = dither;
        }
    }
    render_state.on = true;
}
void remove_render()
{
    if (!render_state.on)
        return;
    render_state.on = false;
    pc_stage_crease = 0;
    if (pc_post_override_clear)
        pc_post_override_clear("studio", nullptr), render_state.dithered = 0;
    if (pc_hw_detail_view)
        pc_hw_detail_view(0);
    if (&pc_gi_resolution && render_state.saved_gi > 0)
        pc_gi_resolution = render_state.saved_gi;
    if (&pc_shadow_samples && render_state.saved_shadow_samples > 0)
        pc_shadow_samples = render_state.saved_shadow_samples;
    if (&pc_gi_progressive)
        pc_gi_progressive = 0;
    if (&pc_gi_rays && render_state.saved_rays > 0)
        pc_gi_rays = render_state.saved_rays;
    if (!render_state.applied_aa.empty() && pc_aa_parse && !render_state.saved_aa.empty())
        pc_aa_parse(render_state.saved_aa.c_str());
    render_state.applied_aa.clear();
}

// ---------------------------------------------------------------- the look's lights
//
// A look may carry lights of its own (looks.<name>.lights: softboxes, key, fill and rim lights) and every look has the pointer light
// (pointer_light: a light that follows the pointer while its key is held, or always with `on`). They are the room's light list's (lights.cpp
// pc_lights_studio): ray-traced and shaded like the game's own, so a polished surface mirrors a rect light as a crisp shape and a rough one
// smears it. Placed about the model: azimuth in degrees from the side the camera first looks from (positive towards the viewer's left, as
// the sun's azimuth turns), elevation above the floor, distance, size and reach in model radii (the box's half diagonal), so the same look
// suits a dagger and a dragon. They go round with the turntable's light angle (turntable: false keeps one still).
int studio_light_count;                  // the lights handed to the renderers by the last render (the look's and the pointer's)
float model_reach;                       // the model's box's half diagonal, world units (0: not measured)
struct PointerLight {
    bool active = false, have = false;  // lit now; the world point under the pointer is known
    float at[3] = { 0, 0, 0 };
} pointer_light;
float default_view_yaw();
// One look light (or the pointer's) from its data; false when it is off.
bool studio_light_of(const Json& j, const float target[3], float reach, float floor_y, float turn, const float* at_world, pc_studio_light* out)
{
    auto number = [&](const char* k, float fb) { const Json* v = j.get(k); return v && v->type == Json::Number ? (float)v->number : fb; };
    auto on = [&](const char* k, bool fb) { const Json* v = j.get(k); return v && v->type == Json::Bool ? v->boolean : v && v->type == Json::Number ? v->number != 0 : fb; };
    auto triple = [&](const char* k, float fb, float* o) {
        const Json* v = j.get(k);
        for (int i = 0; i < 3; i++)
            o[i] = v && v->type == Json::Array && v->items.size() >= 3 ? (float)v->items[i].number : fb;
    };
    if (!on("enabled", true))
        return false;
    memset(out, 0, sizeof *out);
    const Json* t = j.get("type");
    out->type = t && t->type == Json::String ? (t->string == "rect" ? 2 : t->string == "spot" ? 1 : 0) : 0;
    float reach_u = fmaxf(reach, 1.0f);
    if (at_world)
        memcpy(out->position, at_world, sizeof out->position);
    else {
        float az = number("azimuth", 0) + (on("turntable", true) ? turn : 0) + num("model.facing", 0) * 360.0f / 4096 + default_view_yaw() + 180.0f;
        float el = number("elevation", 30) * PI_F / 180, a = az * PI_F / 180;
        float d[3] = { cosf(el) * sinf(a), -sinf(el), cosf(el) * cosf(a) }; // toward the light (the sun's convention)
        float dist = number("distance", 3) * reach_u;
        for (int k = 0; k < 3; k++)
            out->position[k] = target[k] + d[k] * dist;
        out->position[1] = fminf(out->position[1], floor_y - 0.02f * reach_u); // (never under the floor)
    }
    float to[3], len = 0;
    for (int k = 0; k < 3; k++)
        to[k] = target[k] - out->position[k], len += to[k] * to[k];
    len = sqrtf(len);
    for (int k = 0; k < 3; k++)
        out->direction[k] = len > 1e-4f ? to[k] / len : (k == 1);
    float rgb[3];
    triple("color", 1.0f, rgb);
    for (int k = 0; k < 3; k++)
        out->color[k] = rgb[k];
    out->intensity = number("intensity", 1);
    out->radius = number("radius", 6) * reach_u;
    const Json* sz = j.get("size");
    out->size[0] = (sz && sz->type == Json::Array && sz->items.size() >= 2 ? (float)sz->items[0].number : 1.0f) * reach_u;
    out->size[1] = (sz && sz->type == Json::Array && sz->items.size() >= 2 ? (float)sz->items[1].number : 1.0f) * reach_u;
    out->cone = number("cone", 45), out->inner = number("inner", 0);
    out->shadows = on("shadows", false) ? 1 : 0;
    return out->intensity > 0;
}
void apply_studio_lights(const Json* look)
{
    std::vector<pc_studio_light> list;
    const float target[3] = { camera.target[0], camera.target[1], camera.target[2] };
    const float floor_y = have_centre ? centre[1] : 0.0f;
    const float reach = model_reach > 1 ? model_reach : 150.0f;
    pc_studio_light one;
    if (look)
        if (const Json* lights = look->get("lights"); lights && lights->type == Json::Array)
            for (const Json& j : lights->items)
                if (j.type == Json::Object && studio_light_of(j, target, reach, floor_y, light_angle, nullptr, &one))
                    list.push_back(one);
    if (pointer_light.active && pointer_light.have)
        if (const Json* base = at("pointer_light")) {
            Json merged = *base;
            if (look)
                if (const Json* over = look->get("pointer_light"))
                    for (const auto& m : over->members)
                        merged.set(m.first.c_str(), m.second);
            if (studio_light_of(merged, target, reach, floor_y, 0, pointer_light.at, &one))
                list.push_back(one);
        }
    studio_light_count = (int)list.size();
    pc_lights_studio(list.data(), (int)list.size());
}

// The look's room settings (room_settings.cpp's keys) as a transient layer over the room's, the sun and sky, the fog.
void apply_look()
{
    apply_render();
    const Json* look = at("looks." + look_name);
    if (!look) {
        scene_message = "no look called " + look_name;
        return;
    }
    Json env = Json::object();
    if (const Json* s = look->get("sun")) {
        Json sun = *s;
        if (const Json* az = sun.get("azimuth")) // the turntable turns the key light about the model
            sun.set("azimuth", Json::num(wrap360((float)az->number + light_angle)));
        env.set("sun", sun);
    }
    if (const Json* s = look->get("sky"))
        env.set("sky", *s);
    pc_env_studio(prefab::json_write(env).c_str());
    pc_room_look_clear();
    apply_studio_lights(look);
    if (const Json* room = look->get("room"))
        for (const auto& m : room->members)
            if (m.second.type == Json::Number)
                pc_room_look_set(m.first.c_str(), (float)m.second.number);
    const Json* fog = look->get("fog");
    pc_fog_global = fog && fog->type == Json::Bool && fog->boolean ? 1 : 0;
    // what stands between the camera and a character fades in an ellipse about her (occlusion.h): on a stage that is a hole in
    // the floor about the model's feet
    const Json* occlusion = look->get("occlusion");
    pc_occlusion = occlusion && occlusion->type == Json::Bool && occlusion->boolean ? saved_occlusion : PC_OCCLUSION_OFF;
    if (&pc_interp_holds)
        pc_interp_holds = 0; // (nor a pose eased in over the renders that held the one before)
    if (&pc_hw_interpolate)
        pc_hw_interpolate = 0; // a render is a picture of its own: not a blend with the one before (a turned model would smear)
    looks_applied = true;
}
void remove_look()
{
    remove_render();
    if (!looks_applied)
        return;
    pc_env_studio(nullptr);
    pc_lights_studio(nullptr, 0);
    studio_light_count = 0;
    pc_room_look_clear();
    pc_fog_global = saved_fog_global;
    pc_occlusion = saved_occlusion;
    if (&pc_interp_holds)
        pc_interp_holds = saved_holds;
    if (&pc_hw_interpolate)
        pc_hw_interpolate = saved_interpolate;
    looks_applied = false;
}

// ---------------------------------------------------------------- the camera

void forward(float yaw, float pitch, float f[3])
{
    f[0] = cosf(pitch) * sinf(yaw);
    f[1] = -sinf(pitch);
    f[2] = cosf(pitch) * cosf(yaw);
}
// rood-studio's side columns (below: column_load, columns_edges)
struct Column {
    float width = 16, min = 10, max = 48; // font units
    bool open = true;
    float px = 0; // the width drawn now, window pixels (0 when hidden)
};
struct Columns {
    bool loaded = false;
    Column side[2]; // left (the models), right (the controls)
    int dragging = -1;
} columns;
float app_fit = 1; // rood-studio: the picture area is narrower than the model needs: the distance is this many times the fit
float app_shift_px, app_shift_py, app_height; // rood-studio's Split view: the model is shown this many window pixels to the right (negative: left), and below (negative: above), of the picture's centre
// The eye for the orbit: the target, `zoom` x the fitting distance away, looking at it from yaw and elevation.
void put_camera()
{
    if (!pc_editor_photo_set)
        return;
    // camera.yaw 0 is the model's front: the model faces `model.facing` (4096 a turn) and the view looks the way it faces
    float yaw = (camera.yaw + num("model.facing", 0) * 360.0f / 4096) * PI_F / 180, pitch = -camera.elevation * PI_F / 180, f[3];
    forward(yaw, pitch, f);
    float d = camera.distance * camera.zoom, eye[3];
    for (int k = 0; k < 3; k++)
        eye[k] = camera.target[k] - f[k] * d;
    pc_editor_photo_set(eye, yaw, pitch, 0, camera.fov);
}
float default_view_yaw() { return current && current->kind == "weapon" ? num("camera.weapon_yaw", 90) : num("camera.yaw", 20); }
void read_camera_defaults()
{
    camera.yaw = current && current->kind == "weapon" ? num("camera.weapon_yaw", 90) : num("camera.yaw", 20);
    camera.elevation = num("camera.elevation", 12);
    camera.zoom = 1;
    camera.fov = num("camera.fov", 40);
}
// The camera's target and fitting distance from the model's box (measured by the render before this one); `framed` when there is one.
void fit_camera()
{
    float lo[3], hi[3];
    if (!pc_studio_bounds_get || pc_studio_bounds_get(lo, hi) <= 8)
        return;
    float half[3], mid[3];
    for (int k = 0; k < 3; k++)
        mid[k] = (lo[k] + hi[k]) * 0.5f, half[k] = (hi[k] - lo[k]) * 0.5f;
    float radius = sqrtf(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]);
    model_reach = radius;
    float margin = num("camera.fit", 1.25f);
    camera.target[0] = mid[0], camera.target[1] = mid[1], camera.target[2] = mid[2];
    camera.distance = fmaxf(radius * margin / sinf(camera.fov * 0.5f * PI_F / 180), num("camera.min_distance", 40));
    framed = true;
}

// ---------------------------------------------------------------- the texel locator (studio_locate.h)
//
// Each render that lands leaves the model's triangles, posed, with the view the picture was drawn with (when no change is waiting:
// then the marker and the pick agree with the picture on screen exactly; a camera change hides the marker for the one render it
// takes). A texel is asked for by its texture's content key and its place in that texture (what a painted page's pixel is, through
// the sprite's slices: pc/tools/paint_live.py), or by the page, palette and page texel directly; every triangle that samples it
// gets a footprint, drawn over the picture by pc_studio_overlay. Hovering or clicking the model picks the texel under the cursor
// (the same maths run the other way) and leaves it for the bridge (RPC studio {action: picked}).

struct Located {
    bool on = false;
    std::string key;                 // the texture's content key ("" when asked by page)
    int lx = 0, ly = 0;              // the place in the texture
    int page = 0, clut = -1, x = 0, y = 0; // asked by page (clut -1: any palette)
    bool by_key = false;
    std::vector<studio_locate::Hit> hits;
    unsigned for_capture = ~0u;      // the capture the hits were made for
    int targets = 0;                 // (page, clut, page texel) triples the key resolved to
};
struct PickedTexel {
    unsigned serial = 0;
    bool hit = false;
    bool scroll = false; // a click: the painter's view goes to it (hover only selects)
    studio_locate::Pick pick;
    std::string key;     // its texture's content key and the place in the texture ("" when no use of the picture has it)
    int lx = 0, ly = 0;
    uint64_t model = 0;
    int polygon = -1, quad = 0;
    float screen[2] = { 0, 0 };
};
struct Capture {
    std::vector<studio_locate::Tri> tris;
    studio_locate::View view;
    unsigned long long keys[16];
    int meshes = 0;
    unsigned serial = 0;     // counts captures
    bool valid = false;      // the picture on screen is this capture's (no camera change waiting)
    bool uses_known = false; // `uses` is this capture's
    std::vector<emissive::UseInfo> uses;
};
Capture capture;
Located located;
PickedTexel picked;
// The layers' synced marker (studio_layers_mark): the texel the texture view's pointer is on, drawn on every place it lands on the model.
struct SyncMark {
    bool on = false;
    int page = 0, clut = 0, x = 0, y = 0;
    bool draw = false;
    std::vector<studio_locate::Hit> hits;
    unsigned for_capture = ~0u;
    int places = 0, visible = 0;
};
SyncMark sync_mark;
float app_texture_rect[4] = { 1e9f, 1e9f, 1e9f, 1e9f }; // rood-studio: the texture view's part of the window (x0, y0, x1, y1; 1e9: none); the model is not picked from there on
bool app_on_texture(const ImVec2& m) { return m.x >= app_texture_rect[0] && m.y >= app_texture_rect[1] && m.x < app_texture_rect[2] && m.y < app_texture_rect[3]; }
bool app_texture_only = false; // the picture is the texture alone (no model to mark)

// The content keys of the models the picture drew, as hex text ("61c3d37af4"): what a painter's export is named after.
std::vector<std::string> capture_model_keys()
{
    std::vector<std::string> out;
    for (int m = 0; m < capture.meshes && m < 16; m++) {
        char text[16];
        snprintf(text, sizeof text, "%010llx", capture.keys[m]);
        if (capture.keys[m] && std::find(out.begin(), out.end(), text) == out.end())
            out.push_back(text);
    }
    return out;
}

void capture_clear()
{
    capture.tris.clear();
    capture.valid = capture.uses_known = false;
    capture.uses.clear();
    ++capture.serial;
    located.hits.clear();
    located.for_capture = ~0u;
}
const std::vector<emissive::UseInfo>& capture_uses()
{
    if (!capture.uses_known) {
        capture.uses = emissive::use_list(true);
        capture.uses_known = true;
    }
    return capture.uses;
}
std::string reference_path; // RPC dump_model: written by the next render that lands
// The triangles of the model and the view of the picture that has just landed.
void capture_take(bool clean)
{
    capture.valid = false;
    capture.uses_known = false;
    ++capture.serial;
    located.for_capture = ~0u;
    if (!clean || !entered || !current)
        return;
    unsigned meshes[16];
    capture.meshes = pc_studio_meshes ? pc_studio_meshes(meshes, capture.keys, 16) : 0;
    if (!reference_path.empty()) { // RPC dump_model: the models as drawn (render_mesh_reference), one file per mesh: <path>.<k>
        for (int m = 0; m < capture.meshes; m++)
            if (render_mesh_reference) {
                render_mesh_reference(meshes[m], (reference_path + "." + std::to_string(m)).c_str());
                pc_actor_native_pose_dump(meshes[m], (reference_path + "." + std::to_string(m) + ".pose").c_str());
            }
        reference_path.clear();
    }
    capture.tris.clear();
    static std::vector<render_posed_triangle> buffer;
    buffer.resize(40000);
    for (int m = 0; m < capture.meshes; m++) {
        int n = render_mesh_posed ? render_mesh_posed(meshes[m], buffer.data(), (int)buffer.size()) : -1;
        for (int i = 0; i < n; i++) {
            studio_locate::Tri t;
            memcpy(t.p, buffer[i].position, sizeof t.p);
            memcpy(t.uv, buffer[i].uv, sizeof t.uv);
            t.page = (uint16_t)(buffer[i].tpage & 31), t.clut = buffer[i].clut;
            t.polygon = buffer[i].polygon, t.quad = buffer[i].quad, t.mesh = m;
            capture.tris.push_back(t);
        }
    }
    pc_overlay_view ov;
    if (capture.tris.empty() || !pc_lights_tools_view || !pc_lights_tools_view(&ov, nullptr))
        return;
    memcpy(capture.view.view, ov.view, sizeof ov.view);
    memcpy(capture.view.projection, ov.projection, sizeof ov.projection);
    memcpy(capture.view.rect, ov.rect, sizeof ov.rect);
    capture.view.valid = true;
    capture.valid = true;
}

// The (page, clut, page texel) triples a texel of a texture is, in this picture: one for each use of that texture.
struct PageTexel {
    int page, clut, x, y;
};
std::vector<PageTexel> texel_targets(const std::string& key, int lx, int ly)
{
    std::vector<PageTexel> out;
    for (const emissive::UseInfo& u : capture_uses()) {
        int w = u.box[2] - u.box[0] + 1, h = u.box[3] - u.box[1] + 1;
        if (u.key == key && lx >= 0 && ly >= 0 && lx < w && ly < h)
            out.push_back({ (int)(u.page & 31), (int)u.clut, u.box[0] + lx, u.box[1] + ly });
    }
    return out;
}
// The texture of a page texel of the picture (a use whose box has it; the smallest) and the place in it.
bool texture_of(int page, int clut, int x, int y, std::string* key, int* lx, int* ly)
{
    const emissive::UseInfo* best = nullptr;
    for (const emissive::UseInfo& u : capture_uses()) {
        if ((int)(u.page & 31) != page || (int)u.clut != clut || x < u.box[0] || x > u.box[2] || y < u.box[1] || y > u.box[3])
            continue;
        if (!best || (u.box[2] - u.box[0]) * (u.box[3] - u.box[1]) < (best->box[2] - best->box[0]) * (best->box[3] - best->box[1]))
            best = &u;
    }
    if (!best)
        return false;
    *key = best->key, *lx = x - best->box[0], *ly = y - best->box[1];
    return true;
}
float marker_tolerance() { return fmaxf(camera.distance * camera.zoom * num("locate.occlusion_tolerance", 0.002f), 1.0f); }
// The hits of the asked-for texel for the current capture (made once per capture and ask).
void locate_update()
{
    if (!located.on || located.for_capture == capture.serial)
        return;
    located.for_capture = capture.serial;
    located.hits.clear();
    located.targets = 0;
    if (!capture.valid)
        return;
    std::vector<PageTexel> targets;
    if (located.by_key)
        targets = texel_targets(located.key, located.lx, located.ly);
    else
        targets.push_back({ located.page, located.clut, located.x, located.y });
    located.targets = (int)targets.size();
    for (const PageTexel& t : targets) {
        std::vector<studio_locate::Hit> h = studio_locate::locate(capture.tris, t.page, t.clut, t.x, t.y);
        for (auto& x : h)
            located.hits.push_back(std::move(x));
    }
    studio_locate::shade(capture.tris, capture.view, located.hits, marker_tolerance());
}
// A pick at window pixel (x, y) of the picture: the texel there, with its texture.
PickedTexel pick_at(float px, float py)
{
    PickedTexel r;
    r.screen[0] = px, r.screen[1] = py;
    if (!capture.valid)
        return r;
    r.pick = studio_locate::pick(capture.tris, capture.view, px, py);
    r.hit = r.pick.hit;
    if (!r.hit)
        return r;
    const studio_locate::Tri& t = capture.tris[(size_t)r.pick.tri];
    r.polygon = t.polygon, r.quad = t.quad;
    r.model = t.mesh < capture.meshes ? capture.keys[t.mesh] : 0;
    texture_of(r.pick.page, r.pick.clut, r.pick.x, r.pick.y, &r.key, &r.lx, &r.ly);
    return r;
}
// The world point under window pixel (x, y) on the plane through the camera's target square to the view (the pointer light's place, before its lift
// toward the camera). The picture's own projection gives the pixels a world step makes, so the picture's shift and zoom are included.
bool pointer_world(float x, float y, float out[3])
{
    if (!capture.view.valid || model_reach <= 0)
        return false;
    float yaw = (camera.yaw + num("model.facing", 0) * 360.0f / 4096) * PI_F / 180, pitch = -camera.elevation * PI_F / 180, f[3];
    forward(yaw, pitch, f);
    float r[3] = { f[2], 0, -f[0] }, rl = sqrtf(r[0] * r[0] + r[2] * r[2]);
    for (float& v : r)
        v /= rl > 1e-6f ? rl : 1;
    const float u[3] = { r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0] };
    const float step = model_reach;
    float c[3] = { camera.target[0], camera.target[1], camera.target[2] }, pc[2], pr[2], pu[2];
    float wr[3], wu[3];
    for (int k = 0; k < 3; k++)
        wr[k] = c[k] + r[k] * step, wu[k] = c[k] + u[k] * step;
    if (!studio_locate::project(capture.view, c, pc, nullptr) || !studio_locate::project(capture.view, wr, pr, nullptr) || !studio_locate::project(capture.view, wu, pu, nullptr))
        return false;
    const float ar[2] = { pr[0] - pc[0], pr[1] - pc[1] }, au[2] = { pu[0] - pc[0], pu[1] - pc[1] };
    const float det = ar[0] * au[1] - ar[1] * au[0];
    if (fabsf(det) < 1e-6f)
        return false;
    const float dx = x - pc[0], dy = y - pc[1];
    const float a = (dx * au[1] - dy * au[0]) / det, b = (ar[0] * dy - ar[1] * dx) / det;
    for (int k = 0; k < 3; k++)
        out[k] = c[k] + (r[k] * a + u[k] * b) * step;
    return true;
}
// Puts the pointer light at the pixel (lifted toward the camera by pointer_light.lift model radii); true when it moved.
bool pointer_light_to(float x, float y)
{
    float w[3];
    if (!pointer_world(x, y, w))
        return false;
    float yaw = (camera.yaw + num("model.facing", 0) * 360.0f / 4096) * PI_F / 180, pitch = -camera.elevation * PI_F / 180, f[3];
    forward(yaw, pitch, f);
    float lift = num("pointer_light.lift", 0.6f) * model_reach, d = 0;
    for (int k = 0; k < 3; k++) {
        w[k] -= f[k] * lift;
        d += (w[k] - pointer_light.at[k]) * (w[k] - pointer_light.at[k]);
    }
    bool moved = !pointer_light.have || d > 0.01f;
    memcpy(pointer_light.at, w, sizeof w);
    pointer_light.have = true;
    return moved;
}
// The pointer light each frame: lit while its key is held or `pointer_light.on`, following the pointer over the picture.
void pointer_light_update(const ImGuiIO& io, bool pointer_in_picture)
{
    const Json* key = at("pointer_light.key");
    bool held = false;
    if (key && key->type == Json::String && key->string.size() == 1 && isalpha((unsigned char)key->string[0]) && !io.WantTextInput)
        held = ImGui::IsKeyDown((ImGuiKey)(ImGuiKey_A + (toupper((unsigned char)key->string[0]) - 'A')));
    bool active = flag("pointer_light.on") || held, changed = active != pointer_light.active;
    pointer_light.active = active;
    if (active && pointer_in_picture && !io.WantCaptureMouse)
        changed |= pointer_light_to(io.MousePos.x, io.MousePos.y);
    if (changed)
        request();
}
ImU32 marker_colour(const char* path, float alpha_scale, const char* alpha_path, float alpha_fallback)
{
    float c[3] = { 255, 60, 200 };
    if (const Json* j = at(path); j && j->type == Json::Array && j->items.size() >= 3)
        for (int k = 0; k < 3; k++)
            c[k] = (float)j->items[(size_t)k].number;
    float a = fminf(fmaxf(num(alpha_path, alpha_fallback) * alpha_scale, 0), 1);
    return IM_COL32((int)c[0], (int)c[1], (int)c[2], (int)(a * 255));
}
// One texel's footprints over the picture. `style`: "locate.marker" or "locate.pick".
void draw_hits(ImDrawList* d, const std::vector<studio_locate::Hit>& hits, const std::string& style, double time)
{
    float hz = num((style + ".pulse_hz").c_str(), 1.5f), depth = num((style + ".pulse_depth").c_str(), 0.35f);
    float pulse = hz > 0 ? 0.5f + 0.5f * sinf((float)(time * hz * 6.2831853)) : 1.0f; // 0..1
    float back = num((style + ".back_alpha").c_str(), 0.3f);
    float ring = num((style + ".ring_radius").c_str(), 14) * (1 + depth * (pulse - 0.5f));
    float ring_w = num((style + ".ring_width").c_str(), 2), line_w = num((style + ".line_width").c_str(), 1.5f);
    bool cross = flag((style + ".crosshair").c_str());
    for (const studio_locate::Hit& h : hits) {
        if (!h.on_screen)
            continue;
        float scale = h.visible ? 1.0f : back;
        float glow = 1.0f - depth * (1 - pulse); // the fill breathes with the ring
        std::vector<ImVec2> poly;
        bool ok = true;
        for (size_t i = 0; i + 2 < h.ring.size() && ok; i += 3) {
            float o[2];
            ok = studio_locate::project(capture.view, &h.ring[i], o, nullptr);
            poly.push_back(ImVec2(o[0], o[1]));
        }
        if (ok && poly.size() >= 3) {
            // (a footprint of either winding: ImGui's convex fill wants one)
            float s = 0;
            for (size_t i = 0; i < poly.size(); i++)
                s += poly[i].x * poly[(i + 1) % poly.size()].y - poly[(i + 1) % poly.size()].x * poly[i].y;
            if (s < 0)
                std::reverse(poly.begin(), poly.end());
            d->AddConvexPolyFilled(poly.data(), (int)poly.size(), marker_colour((style + ".color").c_str(), scale * glow, (style + ".fill_alpha").c_str(), 0.5f));
            d->AddPolyline(poly.data(), (int)poly.size(), marker_colour((style + ".color").c_str(), scale, (style + ".outline_alpha").c_str(), 1.0f),
                ImDrawFlags_Closed, line_w);
        }
        ImVec2 c(h.screen[0], h.screen[1]);
        ImU32 col = marker_colour((style + ".color").c_str(), scale, (style + ".outline_alpha").c_str(), 1.0f);
        if (ring > 0) {
            d->AddCircle(c, ring + 1, IM_COL32(0, 0, 0, (int)(255 * scale * 0.6f)), 24, ring_w + 2); // (a dark edge: it reads on any colour)
            d->AddCircle(c, ring, col, 24, ring_w);
        }
        if (cross && ring > 0) {
            d->AddLine(ImVec2(c.x - ring * 1.6f, c.y), ImVec2(c.x - ring * 0.5f, c.y), col, ring_w);
            d->AddLine(ImVec2(c.x + ring * 0.5f, c.y), ImVec2(c.x + ring * 1.6f, c.y), col, ring_w);
            d->AddLine(ImVec2(c.x, c.y - ring * 1.6f), ImVec2(c.x, c.y - ring * 0.5f), col, ring_w);
            d->AddLine(ImVec2(c.x, c.y + ring * 0.5f), ImVec2(c.x, c.y + ring * 1.6f), col, ring_w);
        }
    }
}

// ---------------------------------------------------------------- the render callbacks

// The weapon a character holds follows the data (model.hold, model.hold_material: the panel's pickers, the RPC `studio look set=`, the data editor): its file is read
// when the weapon changes, and the app loads its parts again (the serial); the game's studio builds its scene on every render and needs only the file.
void sync_hold()
{
    int want = current && current->kind == "character" ? (int)num("model.hold", -1) : -1;
    int material = (int)num("model.hold_material", 0);
    if (want != applied_hold) {
        hold_data.clear();
        if (want >= 0 && !read_disc("OBJ/" + hex2(want) + ".WEP", hold_data)) {
            hold_data.clear();
            scene_message = "cannot read the weapon a character holds";
        }
        applied_hold = want;
        ++app_serial;
    }
    if (want >= 0 && material != applied_material)
        applied_material = material, ++app_serial;
    // the sequence sets the shape's header lists (model.sequences: on): the common one and the held weapon's category's (the unarmed one when it holds none)
    int sets = current && current->kind == "character" && flag("model.sequences") ? want : -3;
    if (sets != applied_sets) {
        seq_common_data.clear(), seq_battle_data.clear();
        if (sets != -3 && file_data.size() >= 0xC + 0xE8) {
            unsigned char *common, *battle;
            unsigned common_size, battle_size;
            if (pc_studio_sequences(file_data.data() + 0xC, want, &common, &common_size, &battle, &battle_size, &seq_category)) {
                seq_common_data.assign(common, common + common_size);
                if (battle)
                    seq_battle_data.assign(battle, battle + battle_size);
            }
            free(common);
            free(battle);
        }
        applied_sets = sets;
        ++app_serial;
    }
}
void studio_render()
{
    dirty = false;
    pc_studio_edges = entered && !leaving; // (the presenter keeps the stage's far rim apart from the backdrop while the studio is up)
    if (leaving)
        clean_seen = true;
    if (!entered)
        return;
    again = false;
    advance_turntable();
    apply_look();
    if (!pc_studio_scene && !app_mode)
        return;
    if (!glows_kept && !app_mode) { // the room's glows are game-time state: kept while the stage replaces its scene, given back on leaving
        pc_glows_keep();
        glows_kept = true;
    }
    // The box the render before this one measured; the camera is fitted to it before the frames run.
    if (current && !framed)
        fit_camera();
    sync_hold();
    pc_studio_scene_cfg c;
    memset(&c, 0, sizeof c);
    // The stage grows with the camera's reach (a dragon is a model of a thousand units), never smaller than its data says.
    float radius = num("stage.radius", 900), fillet = num("stage.fillet", 450), height = num("stage.height", 1600);
    float reach = camera.distance * camera.zoom * num("stage.reach", 1.15f);
    float scale = fmaxf(1.0f, fminf(reach / (radius + fillet), num("stage.max_scale", 12)));
    // ... in steps (stage.scale_step, each a share larger than the one before; 0 or 1: continuously): the stage is rebuilt (its mesh, the scene capture and
    // the GI's acceleration structures, whose history then starts again) when a step is crossed, not at every turn of the wheel
    float step = num("stage.scale_step", 1.5f);
    if (step > 1.001f && scale > 1.0f)
        scale = fminf(powf(step, ceilf(logf(scale) / logf(step) - 0.001f)), fmaxf(1.0f, num("stage.max_scale", 12)));
    c.stage = 1;
    c.radius = radius * scale, c.fillet = fillet * scale, c.height = height * scale;
    if (stage_is_plane()) { // built once: it reaches past every camera the studio allows, so the camera's reach never rebuilds it
        c.shape = PC_STAGE_PLANE, c.radius = num("stage.plane.radius", 30000), c.fillet = c.height = 0;
        c.ring_max = num("stage.plane.ring_max", 700), c.ring_growth = num("stage.plane.ring_growth", 0.35f);
        c.facet_growth = num("stage.plane.facet_growth", 0.05f);
    }
    c.grey = (int)stage_grey(), c.facet = num("stage.facet", 400);
    c.floor_step = num("stage.floor_step", 450), c.wall_step = num("stage.wall_step", 800);
    c.actor_light = (int)num("stage.actor_light", 0x808080);
    c.hide_others = 1;
    if (const Json* b = at("backdrop.color")) { // a solid colour for the background, no stage
        if (at("backdrop.mode") && at("backdrop.mode")->string == "solid" && b->items.size() >= 3) {
            c.backdrop = 1;
            c.backdrop_rgb = ((int)b->items[0].number & 255) | ((int)b->items[1].number & 255) << 8 | ((int)b->items[2].number & 255) << 16;
        }
    }
    if (c.shape == PC_STAGE_PLANE && !c.backdrop && plane_horizon(&c.backdrop_rgb))
        c.sky = 1;
    c.equipment = (int)num("model.equipment", 1);
    c.weapon_drawn = flag("animation.weapon_drawn");
    c.animation = (int)num("model.animation", 1);
    c.animation_frame = (int)num("model.animation_frame", 0);
    c.facing = (int)lroundf(num("model.facing", 0) + model_angle * 4096.0f / 360.0f) & 0xfff; // (the turntable turns the model)
    c.model_id = (int)num("model.loader_id", 200);
    if (current) {
        c.file = file_data.data(), c.size = (unsigned)file_data.size();
        if (base_id >= 0)
            c.base = base_data.data(), c.base_size = (unsigned)base_data.size(), c.base_id = base_id;
        if (current->kind == "character")
        {
            c.kind = PC_STUDIO_SHP, c.material = (int)num("model.material", 0);
            if (!seq_common_data.empty())
                c.seq_common = seq_common_data.data(), c.seq_common_size = (unsigned)seq_common_data.size();
            if (!seq_battle_data.empty())
                c.seq_battle = seq_battle_data.data(), c.seq_battle_size = (unsigned)seq_battle_data.size();
            c.weapon_category = seq_category;
            if (!hold_data.empty())
                c.weapon = hold_data.data(), c.weapon_size = (unsigned)hold_data.size(), c.weapon_id = (int)num("model.hold", -1), c.weapon_material = (int)num("model.hold_material", 0);
        }
        else if (current->kind == "enemy")
            c.kind = PC_STUDIO_ZUD;
        else {
            c.kind = PC_STUDIO_WEP;
            c.rig = rig_data.data(), c.rig_size = (unsigned)rig_data.size();
            c.material = (int)num("model.weapon_material", 0);
        }
    }
    pc_studio_scene_out out;
    int status = 0;
    if (app_mode) {
        memset(&out, 0, sizeof out);
        out.slot = out.weapon_slot = -1;
        app_scene = c;
    } else
        status = pc_studio_scene(&c, &out);
    scene_message = out.message;
    scene_info = out.info;
    (void)status;
    scene_slot = out.slot;
    scene_animation = out.animation, scene_animation_frames = out.animation_frames;
    pc_studio_hide_bodies = (c.kind == PC_STUDIO_WEP && out.slot >= 0 ? 1 << out.slot : 0) | 0x30000;
    memcpy(centre, out.position, sizeof centre);
    have_centre = true;
    ++scenes;
    if (!current) { // the empty stage: about the centre
        camera.target[0] = centre[0], camera.target[1] = centre[1] - num("camera.guess_height", 220) * 0.5f;
        camera.target[2] = centre[2];
        camera.distance = num("camera.guess_distance", 600);
        framed = true;
    } else if (!framed) { // nothing measured yet: a guess about the centre, and another render once this one has landed
        camera.target[0] = centre[0], camera.target[1] = centre[1] - num("camera.guess_height", 220) * 0.5f;
        camera.target[2] = centre[2];
        camera.distance = num("camera.guess_distance", 600);
        if (++frame_attempts >= 4)
            framed = true;
        else
            again = true;
    }
    put_camera();
    if (pc_studio_bounds_reset)
        pc_studio_bounds_reset();
}

// A render has landed (the game is at M again): the camera was not fitted, so another.
void studio_landed()
{
    landed_at = photo::now_seconds();
    capture_take(entered && !(again || dirty));
    if (entered && (again || dirty)) {
        again = false;
        request();
    } else if (leaving) {
        if (clean_seen) {
            leaving = false;
            pc_photo_release(OWNER); // the pause, the camera (the game's own again) and the hidden HUD
        } else
            request(); // the render that was running when the studio was left drew the stage
    }
}

// Held and idle: the turntable asks for its next step (a render a poll later than the last, so that the RPC and the window are
// served between renders).
double asked_at;
void studio_idle()
{
    // a request the photo mode dropped (asked before the hold began, or while it could not render) is asked again
    if (entered && dirty && photo::now_seconds() - asked_at >= 0.2) {
        asked_at = photo::now_seconds();
        ::pc_photo_redraw();
    }
    if (entered && turntable_running() && photo::now_seconds() - landed_at >= num("turntable.interval", 0.02f))
        request();
}

// ---------------------------------------------------------------- enter, leave, summon

std::string leave();
std::string enter()
{
    if (entered || app_mode)
        return "";
    if (leaving) { // still holding the game from the last visit: this one goes on from there
        leaving = false;
        entered = true;
        framed = false;
        frame_attempts = 0;
        read_camera_defaults();
        request();
        return "";
    }
    char why[256] = "";
    saved_fog_global = pc_fog_global;
    saved_occlusion = pc_occlusion;
    saved_interpolate = &pc_hw_interpolate ? pc_hw_interpolate : 0;
    saved_holds = &pc_interp_holds ? pc_interp_holds : 1;
    if (pc_photo_pause(OWNER, why, sizeof why))
        return why;
    if (pc_photo_camera_begin(OWNER, why, sizeof why)) {
        pc_photo_release(OWNER);
        return why;
    }
    pc_photo_ui_hide(OWNER, PC_PHOTO_HIDE_HUD | PC_PHOTO_HIDE_GAME2D);
    entered = true;
    framed = false;
    frame_attempts = 0;
    have_centre = false;
    read_camera_defaults();
    request();
    return "";
}
std::string leave()
{
    if (!entered || app_mode)
        return "";
    entered = false;
    pc_emissive_forget_unused_palettes(0);
    pc_studio_hide_bodies = 0;
    capture_clear();
    if (pc_studio_bounds_stop)
        pc_studio_bounds_stop();
    remove_look();
    current = nullptr;
    file_data.clear(), rig_data.clear(), base_data.clear(), hold_data.clear(), seq_common_data.clear(), seq_battle_data.clear(), applied_hold = applied_material = applied_sets = -2;
    base_id = -1;
    // The renderers keep what they built from the last picture (the stage's ray-traced scene, its lighting): one render of the game
    // as it is rebuilds them from the room, the room's glows being the ones kept at the start of the visit and put back by that
    // render (they are game-time state: rebuilt, the sparks would pop away and grow back). Then the pause, the camera and the HUD
    // are given back.
    if (glows_kept)
        pc_glows_give_back();
    glows_kept = false;
    if (pc_photo_holding() || pc_photo_rendering) {
        leaving = true, clean_seen = false;
        request();
    } else
        pc_photo_release(OWNER);
    return "";
}
std::string summon(const std::string& kind, int id)
{
    pc_emissive_forget_unused_palettes(1); // (the model's next game material, loaded into the slot of the last, is a palette of its own: see emissive.h)
    const Item* item = find_item(kind, id);
    if (!item)
        return "no " + kind + " " + std::to_string(id) + " in the catalog";
    std::vector<unsigned char> data, rig;
    if (!read_disc(item->file, data))
        return "cannot read " + item->file + " from the disc";
    if (kind == "weapon" && !read_disc(("OBJ/" + hex2((int)num("model.rig", 0)) + ".SHP"), rig))
        return "cannot read the rig that holds a weapon";
    // The SHP is the file itself, or a ZUD's first part (its offset at +8); a shared texture needs its model.
    const unsigned char* shp = data.data();
    size_t shp_size = data.size();
    if (kind == "enemy" && data.size() > 0x10) {
        unsigned at = data[8] | data[9] << 8 | data[10] << 16 | (unsigned)data[11] << 24;
        if (at < data.size())
            shp += at, shp_size -= at;
    }
    int shared = kind == "weapon" ? -1 : shared_texture_of(shp, shp_size);
    std::vector<unsigned char> base;
    if (shared >= 0 && !read_disc("OBJ/" + hex2(shared) + ".SHP", base))
        return "cannot read the model " + hex2(shared) + " whose textures " + item->name + " shares";
    if (shared >= 0 && shared_texture_of(base.data(), base.size()) >= 0)
        return item->name + " shares textures through a chain of models";
    base_data = std::move(base);
    base_id = shared;
    current = item;
    ++app_serial;
    animation.id = -1, animation.time = 1, animation.ids.clear(), animation.frames = 1;
    file_data = std::move(data), rig_data = std::move(rig), hold_data.clear(), seq_common_data.clear(), seq_battle_data.clear(), applied_hold = applied_material = applied_sets = -2; // (the weapon: sync_hold reads it)
    if (pc_studio_bounds_reset)
        pc_studio_bounds_reset();
    framed = false;
    frame_attempts = 0;
    read_camera_defaults();
    if (entered)
        request();
    return "";
}
// summon {key}: the model with that content key (the key a picked model's Details page shows), from the file the index finds it in.
std::string summon_key(const std::string& text)
{
    const Item* item = find_key(text);
    if (!item)
        return "no model of the disc has the content key " + text + " (a model made by the game's scripts or a mod is not in the files)";
    return summon(item->kind, item->id);
}
void clear()
{
    current = nullptr;
    ++app_serial;
    file_data.clear(), rig_data.clear(), base_data.clear(), hold_data.clear(), seq_common_data.clear(), seq_battle_data.clear(), applied_hold = applied_material = applied_sets = -2;
    base_id = -1;
    pc_studio_hide_bodies = 0;
    if (pc_studio_bounds_reset)
        pc_studio_bounds_reset();
    framed = false;
    frame_attempts = 0;
    if (entered)
        request();
}

// The photo mode's Part: a release by the safety, an engine reload or the owner itself.
void part_release(const std::string& owner)
{
    if (owner == OWNER && (entered || leaving)) {
        entered = leaving = false;
        if (glows_kept)
            pc_glows_give_back();
        glows_kept = false;
        pc_studio_hide_bodies = 0;
        capture_clear();
        remove_look();
        current = nullptr;
    }
}
void part_owners(std::vector<std::string>& out)
{
    if (entered)
        out.push_back(OWNER);
}
void part_reset()
{
    entered = leaving = false;
    pc_studio_hide_bodies = 0;
    capture_clear();
    remove_look();
    current = nullptr;
}
photo::Register part({ "studio", part_release, part_owners, part_reset, nullptr, nullptr, studio_render, studio_idle, studio_landed });

// ---------------------------------------------------------------- RPC

std::string jstr(const std::string& s) { return prefab::json_quote(s); }
std::string jnum(double v)
{
    char b[48];
    snprintf(b, sizeof b, "%.6g", v);
    return b;
}
std::string pick_json(const PickedTexel& r)
{
    if (!r.hit && !r.serial)
        return "{\"hit\":false,\"serial\":0}";
    char model[24];
    snprintf(model, sizeof model, "%010llx", (unsigned long long)r.model);
    return "{\"serial\":" + std::to_string(r.serial) + ",\"hit\":" + (r.hit ? "true" : "false") + ",\"scroll\":" + (r.scroll ? "true" : "false")
        + ",\"page\":" + std::to_string(r.pick.page) + ",\"clut\":" + std::to_string(r.pick.clut) + ",\"x\":" + std::to_string(r.pick.x)
        + ",\"y\":" + std::to_string(r.pick.y) + ",\"u\":" + jnum(r.pick.u) + ",\"v\":" + jnum(r.pick.v) + ",\"key\":" + jstr(r.key)
        + ",\"lx\":" + std::to_string(r.lx) + ",\"ly\":" + std::to_string(r.ly) + ",\"model\":" + jstr(r.model ? model : "")
        + ",\"label\":" + jstr(std::string(r.model ? "m" + std::string(model) : std::string()) + studio_locate::page_label(r.pick.page, r.pick.clut))
        + ",\"polygon\":" + std::to_string(r.polygon) + ",\"quad\":" + std::to_string(r.quad) + ",\"world\":[" + jnum(r.pick.world[0]) + ","
        + jnum(r.pick.world[1]) + "," + jnum(r.pick.world[2]) + "],\"screen\":[" + jnum(r.screen[0]) + "," + jnum(r.screen[1]) + "]}";
}

// What the Studio window drew last frame (rectangles in screen pixels; `visible`: inside what its parent clips to), for `state`.
struct WindowLayout {
    bool drawn = false;
    float window[4] = {}, status[4] = {}, controls[4] = {}, catalog[4] = {};
    bool leave_shown = false, leave_visible = false, window_scrolls = false;
    float leave[4] = {};
} wl;

std::string state_json()
{
    std::string j = "{\"entered\":";
    j += entered ? "true" : "false";
    j += ",\"settled\":";
    j += entered && photo::settled() ? "true" : "false";
    j += ",\"look\":" + jstr(look_name);
    j += ",\"scenes\":" + std::to_string(scenes);
    j += ",\"framed\":";
    j += framed ? "true" : "false";
    j += ",\"item\":";
    j += current ? "{\"kind\":" + jstr(current->kind) + ",\"id\":" + std::to_string(current->id) + ",\"name\":" + jstr(current->name)
            + ",\"file\":" + jstr(current->file) + (current->group.empty() ? "" : ",\"group\":" + jstr(current->group)) + ",\"key\":" + jstr(item_key(current)) + "}"
                 : std::string("null");
    j += ",\"camera\":{\"yaw\":" + jnum(camera.yaw) + ",\"elevation\":" + jnum(camera.elevation) + ",\"zoom\":" + jnum(camera.zoom)
        + ",\"fov\":" + jnum(camera.fov) + ",\"distance\":" + jnum(camera.distance) + ",\"target\":[" + jnum(camera.target[0]) + ","
        + jnum(camera.target[1]) + "," + jnum(camera.target[2]) + "]}";
    if (app_mode && columns.loaded) // rood-studio's side columns (window pixels drawn now) and what the camera does for the picture they leave
        j += ",\"app\":{\"left\":{\"px\":" + jnum(columns.side[0].px) + ",\"open\":" + (columns.side[0].open ? "true" : "false") + "},\"right\":{\"px\":"
            + jnum(columns.side[1].px) + ",\"open\":" + (columns.side[1].open ? "true" : "false") + "},\"shift\":" + jnum(app_shift_px) + ",\"shift_y\":" + jnum(app_shift_py) + ",\"fit\":" + jnum(app_fit) + "}";
    if (current) {
        Orient o = orient_of(current);
        j += ",\"orient\":{\"pitch\":" + jnum(o.a[0]) + ",\"yaw\":" + jnum(o.a[1]) + ",\"roll\":" + jnum(o.a[2]) + ",\"source\":" + jstr(o.source) + "}";
    }
    float lo[3], hi[3];
    if (pc_studio_bounds_get && pc_studio_bounds_get(lo, hi))
        j += ",\"box\":{\"lo\":[" + jnum(lo[0]) + "," + jnum(lo[1]) + "," + jnum(lo[2]) + "],\"hi\":[" + jnum(hi[0]) + "," + jnum(hi[1])
            + "," + jnum(hi[2]) + "]}";
    if (&pc_gi_progress_target)
        j += ",\"progress\":{\"samples\":" + std::to_string(pc_gi_progress_count) + ",\"target\":" + std::to_string(pc_gi_progress_target) + "}";
    j += ",\"lights\":" + std::to_string(studio_light_count);
    j += std::string(",\"pointer_light\":{\"on\":") + (flag("pointer_light.on") ? "true" : "false") + ",\"active\":" + (pointer_light.active ? "true" : "false") + ",\"at\":["
        + jnum(pointer_light.at[0]) + "," + jnum(pointer_light.at[1]) + "," + jnum(pointer_light.at[2]) + "]}";
    j += ",\"turntable\":{\"model_angle\":" + jnum(model_angle) + ",\"light_angle\":" + jnum(light_angle) + ",\"running\":";
    j += turntable_running() ? "true}" : "false}";
    if (app_mode) {
        j += ",\"sequence\":{\"shown\":" + std::to_string(animation.shown) + ",\"chosen\":" + std::to_string(animation.id) + ",\"frames\":"
            + std::to_string(animation.frames) + ",\"time\":" + jnum(animation.time) + ",\"playing\":" + (animation.playing ? "true" : "false") + ",\"ids\":[";
        for (size_t i = 0; i < animation.ids.size(); i++)
            j += (i ? "," : "") + std::to_string(animation.ids[i]);
        j += "]}";
    }
    j += ",\"slot\":" + std::to_string(scene_slot) + ",\"animation\":" + std::to_string(scene_animation) + ",\"animation_frames\":" + std::to_string(scene_animation_frames);
    j += ",\"message\":" + jstr(scene_message);
    j += ",\"info\":" + jstr(scene_info);
    if (key_index_built)
        j += ",\"key_index\":{\"models\":" + std::to_string(key_index.size()) + ",\"seconds\":" + jnum(key_index_seconds) + "}";
    j += ",\"leaving\":";
    j += leaving ? "true" : "false";
    j += ",\"error\":" + jstr(load_error);
    {
        auto rect = [](const float r[4]) {
            char b[96];
            snprintf(b, sizeof b, "[%.0f,%.0f,%.0f,%.0f]", r[0], r[1], r[2], r[3]);
            return std::string(b);
        };
        j += std::string(",\"window\":{\"drawn\":") + (wl.drawn ? "true" : "false") + ",\"rect\":" + rect(wl.window)
            + ",\"status\":" + rect(wl.status) + ",\"controls\":" + rect(wl.controls) + ",\"catalog\":" + rect(wl.catalog)
            + ",\"leave\":" + rect(wl.leave) + ",\"leave_shown\":" + (wl.leave_shown ? "true" : "false")
            + ",\"leave_visible\":" + (wl.leave_visible ? "true" : "false") + ",\"scrolls\":" + (wl.window_scrolls ? "true" : "false") + "}";
    }
    j += ",\"models\":[";
    {
        const std::vector<std::string> keys = capture_model_keys();
        for (size_t i = 0; i < keys.size(); i++)
            j += (i ? ",\"" : "\"") + keys[i] + "\"";
    }
    j += "]";
    j += ",\"capture\":{\"triangles\":" + std::to_string(capture.tris.size()) + ",\"meshes\":" + std::to_string(capture.meshes)
        + ",\"valid\":" + (capture.valid ? "true" : "false") + ",\"serial\":" + std::to_string(capture.serial) + "}";
    return j + "}";
}
}

// ---------------------------------------------------------------- the locator's picture and the cursor

// The picture takes clicks (dev_overlay.cpp hands them to ImGui when the editor is hidden): the studio is open and picks.
extern "C" int pc_studio_app_active(void) { return app_mode; }
extern "C" int pc_studio_wants_mouse(void)
{
    if (app_mode)
        return 1; // (rood-studio's own screen: the panels and the picture take the pointer)
    const Json* m = at("locate.pick_on");
    return entered && capture.valid && !(m && m->type == Json::String && m->string == "off");
}
// ---------------------------------------------------------------- rood-studio's side columns

const char* const COLUMN_NAME[2] = { "left", "right" };
void column_load()
{
    columns.loaded = true;
    for (int i = 0; i < 2; i++) {
        const std::string base = std::string("app.") + COLUMN_NAME[i] + ".";
        Column& c = columns.side[i];
        c.width = num(base + "width", i ? 22.0f : 16.0f), c.min = num(base + "min", i ? 16.0f : 10.0f), c.max = num(base + "max", i ? 64.0f : 48.0f);
        const Json* o = at(base + "open");
        c.open = !o || (o->type == Json::Bool ? o->boolean : o->type != Json::Number || o->number != 0);
    }
}
void column_save(int i)
{
    const std::string base = std::string("app.") + COLUMN_NAME[i] + ".";
    save_user_value(base + "width", Json::num(columns.side[i].width));
    save_user_value(base + "open", Json::boolean_(columns.side[i].open));
}
// The toggle key's name (studio.json app.toggle_key: Tab, Grave, F1 .. F12) as Dear ImGui's key; None when unknown.
ImGuiKey toggle_key()
{
    const Json* j = at("app.toggle_key");
    std::string n = j && j->type == Json::String ? j->string : "Tab";
    if (n == "Tab")
        return ImGuiKey_Tab;
    if (n == "Grave" || n == "Backquote")
        return ImGuiKey_GraveAccent;
    if (n.size() >= 2 && n[0] == 'F' && atoi(n.c_str() + 1) >= 1 && atoi(n.c_str() + 1) <= 12)
        return (ImGuiKey)(ImGuiKey_F1 + atoi(n.c_str() + 1) - 1);
    return ImGuiKey_None;
}
// The columns' edges: a strip to drag (resize), a small button to hide the column, and where one is hidden a button at the window's edge to show it;
// the toggle key hides both (or shows both when either is hidden).
void columns_edges(float W, float H, float unit, float left, float right)
{
    ImGuiIO& io = ImGui::GetIO();
    const ImGuiWindowFlags bare = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings
        | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    const float strip = fmaxf(num("app.edge", 0.5f) * unit, 4.0f), button = num("app.button", 1.6f) * unit;
    const std::string key_name = at("app.toggle_key") && at("app.toggle_key")->type == Json::String ? at("app.toggle_key")->string : "Tab";
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    for (int i = 0; i < 2; i++) {
        Column& c = columns.side[i];
        const float edge = i ? W - right : left; // the column's inner edge
        if (c.open) {
            ImGui::SetNextWindowPos(ImVec2(edge - strip * 0.5f, 0));
            ImGui::SetNextWindowSize(ImVec2(strip, H));
            if (ImGui::Begin(i ? "rood-studio right edge" : "rood-studio left edge", nullptr, bare)) {
                ImGui::InvisibleButton("##drag", ImVec2(strip, H));
                const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
                if (hot)
                    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                if (ImGui::IsItemActive()) {
                    columns.dragging = i;
                    c.width += (i ? -io.MouseDelta.x : io.MouseDelta.x) / unit;
                    c.width = fminf(fmaxf(c.width, c.min), c.max);
                } else if (columns.dragging == i) {
                    columns.dragging = -1;
                    column_save(i);
                }
                if (hot)
                    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(edge - 1, 0), ImVec2(edge + 1, H), IM_COL32(110, 170, 255, 200));
            }
            ImGui::End();
        }
        // the show / hide button on the edge, a third of the way down
        const float bx = c.open ? (i ? edge - button : edge) : (i ? W - button : 0), by = H * 0.33f;
        ImGui::SetNextWindowPos(ImVec2(bx, by));
        ImGui::SetNextWindowSize(ImVec2(button, button * 1.5f));
        if (ImGui::Begin(i ? "rood-studio right toggle" : "rood-studio left toggle", nullptr, bare | ImGuiWindowFlags_NoFocusOnAppearing)) {
            const bool points_left = (i == 0) == c.open; // (the arrow points the way the edge moves)
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.12f, 0.14f, 0.2f, 0.85f));
            if (ImGui::Button(points_left ? "<##t" : ">##t", ImVec2(button, button * 1.5f))) {
                c.open = !c.open;
                column_save(i);
            }
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s the %s column (%s hides both)", c.open ? "Hide" : "Show", i ? "controls" : "models", key_name.c_str());
        }
        ImGui::End();
    }
    ImGui::PopStyleVar(2);
    ImGuiKey key = toggle_key();
    if (key != ImGuiKey_None && !io.WantTextInput && ImGui::IsKeyPressed(key, false)) {
        bool any = columns.side[0].open || columns.side[1].open;
        for (int i = 0; i < 2; i++) {
            columns.side[i].open = !any;
            column_save(i);
        }
    }
}

static void app_screen();
extern "C" void pc_studio_overlay(void)
{
    if (app_mode && app_ui)
        app_screen();
    if (!entered || !capture.valid || !capture.view.valid)
        return;
    ImGuiIO& io = ImGui::GetIO();
    const float* r = capture.view.rect;
    bool in_view = io.MousePos.x >= r[0] && io.MousePos.y >= r[1] && io.MousePos.x < r[0] + r[2] && io.MousePos.y < r[1] + r[3];
    std::string mode = at("locate.pick_on") && at("locate.pick_on")->type == Json::String ? at("locate.pick_on")->string : "hover";
    if (app_mode && app_ui && app_on_texture(io.MousePos))
        in_view = false; // (the pointer is on the texture view: its texel is the layers' business, not a pick of the model behind)
    bool clicked = in_view && !io.WantCaptureMouse && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    if (in_view && !io.WantCaptureMouse && (clicked || mode == "hover") && mode != "off") {
        PickedTexel p = pick_at(io.MousePos.x, io.MousePos.y);
        bool same = p.hit == picked.hit && p.pick.page == picked.pick.page && p.pick.clut == picked.pick.clut && p.pick.x == picked.pick.x
            && p.pick.y == picked.pick.y && picked.serial != 0;
        if ((p.hit && (!same || clicked)) || (clicked && !p.hit)) {
            p.serial = picked.serial + 1;
            p.scroll = clicked && flag("locate.click_scrolls");
            picked = p;
        }
    }
    pointer_light_update(io, in_view);
    ImDrawList* d = ImGui::GetForegroundDrawList();
    locate_update();
    if (located.on)
        draw_hits(d, located.hits, "locate.marker", ImGui::GetTime());
    if (sync_mark.on && sync_mark.draw && !app_texture_only && capture.view.valid)
        draw_hits(d, sync_mark.hits, "locate.sync", ImGui::GetTime());
    if (picked.hit && flag("locate.pick.show") && capture.valid && !app_texture_only && !(app_mode && app_ui && app_on_texture(io.MousePos))) {
        // the picked texel's own footprint (made now for this capture; the cursor's texel is cheap)
        static std::vector<studio_locate::Hit> shown;
        static unsigned shown_serial = ~0u, shown_capture = ~0u;
        if (shown_serial != picked.serial || shown_capture != capture.serial) {
            shown_serial = picked.serial, shown_capture = capture.serial;
            shown = studio_locate::locate(capture.tris, picked.pick.page, picked.pick.clut, picked.pick.x, picked.pick.y);
            studio_locate::shade(capture.tris, capture.view, shown, marker_tolerance());
        }
        draw_hits(d, shown, "locate.pick", ImGui::GetTime());
    }
}

// ---------------------------------------------------------------- the Studio window (dev overlay: Window > Studio)

extern "C" {
bool pc_studio_open;
}
namespace {
// Every number, colour and switch under `node`, as rows (the data is the Details: a change is made at once and shown).
bool rows(Json& node, const std::string& path, int depth)
{
    bool changed = false;
    for (auto& m : node.members) {
        Json& v = m.second;
        const char* key = m.first.c_str();
        if (v.type == Json::Object) {
            if (ImGui::TreeNodeEx(key, depth < 1 ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                changed |= rows(v, path + key + ".", depth + 1);
                ImGui::TreePop();
            }
        } else if (v.type == Json::Number) {
            float f = (float)v.number;
            if (ImGui::DragFloat(key, &f, fabsf(f) > 20 ? 1.0f : 0.01f))
                v.number = f, changed = true;
        } else if (v.type == Json::Bool) {
            changed |= ImGui::Checkbox(key, &v.boolean);
        } else if (v.type == Json::Array && !v.items.empty() && v.items[0].type == Json::Object) {
            if (ImGui::TreeNodeEx(key, ImGuiTreeNodeFlags_DefaultOpen)) {
                for (size_t i = 0; i < v.items.size(); i++) {
                    const Json* kind = v.items[i].get("type");
                    std::string label = std::to_string(i + 1) + (kind && kind->type == Json::String ? " " + kind->string : std::string());
                    ImGui::PushID((int)i);
                    if (ImGui::TreeNode(label.c_str())) {
                        changed |= rows(v.items[i], path + key + ".", depth + 1);
                        ImGui::TreePop();
                    }
                    ImGui::PopID();
                }
                ImGui::TreePop();
            }
        } else if (v.type == Json::Array && v.items.size() == 2 && v.items[0].type == Json::Number) {
            float c[2] = { (float)v.items[0].number, (float)v.items[1].number };
            if (ImGui::DragFloat2(key, c, 0.01f)) {
                v.items[0].number = c[0], v.items[1].number = c[1];
                changed = true;
            }
        } else if (v.type == Json::Array && v.items.size() == 3 && v.items[0].type == Json::Number) {
            float c[3] = { (float)v.items[0].number, (float)v.items[1].number, (float)v.items[2].number };
            if (ImGui::ColorEdit3(key, c, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR)) {
                for (int k = 0; k < 3; k++)
                    v.items[k].number = c[k];
                changed = true;
            }
        } else if (v.type == Json::String && m.first == "about") {
            ImGui::TextDisabled("%s", v.string.c_str());
        } else if (v.type == Json::String && m.first == "type") { // a light's kind
            static const char* const kinds[] = { "point", "spot", "rect" };
            int k = v.string == "rect" ? 2 : v.string == "spot" ? 1 : 0;
            if (ImGui::Combo(key, &k, "point\0spot\0rect\0"))
                v.string = kinds[k], changed = true;
        }
    }
    return changed;
}
}


// The two halves of the Studio window, shared by it (the editor's) and by rood-studio's own screen (pc_studio_app_screen).
static void controls_body()
{
    if (!entered) {
        ImGui::TextDisabled("Holds the game and shows its models on a neutral stage.");
    } else {
        if (ImGui::Button("Clear"))
            clear();
        ImGui::SameLine();
        if (ImGui::Button("Save looks")) {
            std::string why;
            if (!save_config(&why))
                scene_message = why;
        }
        ImGui::SameLine();
        if (ImGui::Button("Reload data")) {
            load_config();
            catalog_loaded = items_built = false;
            items.clear(), key_index.clear(), key_index_built = false;
            request();
        }
        if (!scene_message.empty())
            ImGui::TextWrapped("%s", scene_message.c_str());
        {
            const std::vector<std::string> keys = capture_model_keys();
            if (!keys.empty()) {
                std::string text = "Model key:";
                for (const std::string& k : keys)
                    text += " " + k;
                ImGui::TextUnformatted(text.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Copy"))
                    ImGui::SetClipboardText(keys[0].c_str());
            }
        }
        studio_layers::panel(app_mode);
        if (studio_layers::take_redraw())
            request();
        // the look
        if (const Json* looks = at("looks")) {
            std::string names;
            int selected = 0, n = 0;
            for (const auto& m : looks->members) {
                names += m.first + '\0';
                if (m.first == look_name)
                    selected = n;
                n++;
            }
            if (ImGui::Combo("Look", &selected, names.c_str()) && selected < n) {
                look_name = looks->members[(size_t)selected].first;
                request();
            }
            if (const Json* about = at("looks." + look_name + ".about"); about && about->type == Json::String)
                ImGui::TextDisabled("%s", about->string.c_str());
        }
        {
            bool on = flag("pointer_light.on");
            if (ImGui::Checkbox("Pointer light", &on)) {
                set_at("pointer_light.on", Json::boolean_(on));
                request();
            }
            if (ImGui::IsItemHovered()) {
                const Json* key = at("pointer_light.key");
                ImGui::SetTooltip("A light that follows the pointer over the picture: always with this on, or while %s is held (pointer_light in the studio data: colour, intensity, reach, lift)",
                    key && key->type == Json::String && !key->string.empty() ? key->string.c_str() : "its key");
            }
        }
        // the camera
        bool moved = false;
        moved |= ImGui::SliderFloat("Yaw", &camera.yaw, -360, 360, "%.0f deg");
        moved |= ImGui::SliderFloat("Elevation", &camera.elevation, -85, 85, "%.0f deg");
        moved |= ImGui::SliderFloat("Zoom", &camera.zoom, 0.1f, 4, "%.2f x", ImGuiSliderFlags_Logarithmic);
        moved |= ImGui::SliderFloat("Field of view", &camera.fov, 10, 90, "%.0f deg");
        if (ImGui::Button("Frame the model")) {
            framed = false, frame_attempts = 0, camera.zoom = 1;
            moved = true;
        }
        if (moved) {
            put_camera();
            request();
        }
        if (current && app_mode) { // the model's orientation (data model.orient per file, model.orient_defaults per group): pitch, yaw, roll about the model's centre
            ImGui::Separator();
            Orient o = orient_of(current);
            float a[3] = { o.a[0], o.a[1], o.a[2] };
            bool edited = false, dragging = false, released = false;
            const bool snap = ImGui::GetIO().KeyCtrl; // Ctrl held: a drag moves in steps of snap degrees
            const float step = num("model.orient_snap", 15);
            static const char* const labels[3] = { "Pitch##orient", "Yaw##orient", "Roll##orient" };
            for (int k = 0; k < 3; k++)
            {
                if (ImGui::SliderFloat(labels[k], &a[k], -180, 180, "%.0f deg")) {
                    if (snap && step > 0)
                        a[k] = roundf(a[k] / step) * step;
                    edited = true;
                }
                dragging |= ImGui::IsItemActive();
                released |= ImGui::IsItemDeactivatedAfterEdit();
            }
            static const char* const quarter[3] = { "Pitch +90##orient", "Yaw +90##orient", "Roll +90##orient" };
            for (int k = 0; k < 3; k++) {
                if (k)
                    ImGui::SameLine();
                if (ImGui::Button(quarter[k]))
                    a[k] += 90, edited = true;
            }
            if (edited)
                orient_set(a, !dragging), o = orient_of(current);
            else if (released) /* (the drag's last value, kept in the running data, written once on release) */
                orient_store(current, o.a, true);
            if (ImGui::Button("Reset orientation##orient")) {
                orient_store(current, nullptr);
                orient_reframe();
                request();
                o = orient_of(current);
            }
            ImGui::SameLine();
            ImGui::TextDisabled("%s", !strcmp(o.source, "file") ? "this model's own" : !strcmp(o.source, "group") ? "the group's default" : "as the file");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Turns the whole model about its centre, for the studio only (the game never sees it). Each change is kept for this model file in the user's studio data (model.orient); Reset goes back to the group's default (model.orient_defaults) or none");
        }
        if (current && current->kind == "character") { // the weapon in his hand: the data model.hold and model.hold_material, as the RPC sets them
            build_items();
            ImGui::Separator();
            int hold = (int)num("model.hold", -1);
            const Item* held = hold < 0 ? nullptr : find_item("weapon", hold);
            std::string preview = hold < 0 ? "none" : held ? held->name : "Weapon " + hex2(hold);
            if (ImGui::BeginCombo("Holds", preview.c_str())) {
                if (ImGui::Selectable("none", hold < 0))
                    set_at("model.hold", Json::num(-1)), request();
                for (const Item& w : items)
                    if (w.kind == "weapon" && ImGui::Selectable(w.name.c_str(), w.id == hold))
                        set_at("model.hold", Json::num(w.id)), request();
                ImGui::EndCombo();
            }
            if (hold >= 0) {
                int material = (int)num("model.hold_material", 0), count = (int)num("model.materials", 16);
                if (ImGui::SliderInt("Material", &material, 0, count - 1))
                    set_at("model.hold_material", Json::num(material)), request();
            }
        }
        if (app_mode && !animation.ids.empty()) { // the sequence: which, where in it, running
            ImGui::Separator();
            std::string preview = animation.id < 0 ? "auto (" + std::to_string(animation.shown) + ")" : std::to_string(animation.id);
            if (ImGui::BeginCombo("Animation", preview.c_str())) {
                if (ImGui::Selectable("auto", animation.id < 0))
                    animation.id = -1, animation.time = 1;
                for (int id : animation.ids)
                    if (ImGui::Selectable(std::to_string(id).c_str(), animation.id == id))
                        animation.id = id, animation.time = 1;
                ImGui::EndCombo();
            }
            {
                bool changed_world = false;
                bool on = flag("animation.handover");
                if (ImGui::Checkbox("Play on into the next animation", &on))
                    set_at("animation.handover", Json::boolean_(on)), changed_world = true;
                if (on) {
                    for (const char* key : { "weapon_drawn", "stance_a5", "stance_a0_3", "stance_a6", "action_done", "event_playback" }) {
                        bool v = flag(std::string("animation.") + key);
                        if (ImGui::Checkbox(key, &v))
                            set_at(std::string("animation.") + key, Json::boolean_(v)), changed_world = true;
                    }
                    int tick = (int)num("animation.tickspeed", 2);
                    if (ImGui::RadioButton("Update every 2", tick != 4))
                        set_at("animation.tickspeed", Json::num(2)), changed_world = true;
                    ImGui::SameLine();
                    if (ImGui::RadioButton("every 4", tick == 4))
                        set_at("animation.tickspeed", Json::num(4)), changed_world = true;
                }
                if (changed_world)
                    request();
            }
            ImGui::Checkbox("Play", &animation.playing);
            ImGui::SameLine();
            bool smooth = !at("animation.smooth") || flag("animation.smooth");
            if (ImGui::Checkbox("Smooth", &smooth))
                set_at("animation.smooth", Json::boolean_(smooth));
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Show the pose between the game's steps (its rotations slerped); off: the game's own 30 or 15 poses a second");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
            ImGui::SliderFloat("Speed", &animation.speed, 0.1f, 4, "%.1f x");
            float t = animation.time;
            if (ImGui::SliderFloat("Frame", &t, 1, (float)animation.frames + 0.999f, "%.2f"))
                animation.time = t, animation.playing = false;
        }
        ImGui::Separator();
        bool changed = false;
        if (ImGui::CollapsingHeader("Stage, camera and look values")) {
            Json& root = cfg();
            for (const char* group : { "window", "stage", "camera", "model", "animation", "turntable", "backdrop", "locate", "pointer_light" })
                if (Json* g = root.get(group))
                    if (ImGui::TreeNode(group)) {
                        changed |= rows(*g, std::string(group) + ".", 1);
                        ImGui::TreePop();
                    }
            if (Json* l = root.get("looks"))
                if (Json* look = l->get(look_name.c_str()))
                    if (ImGui::TreeNodeEx(look_name.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                        changed |= rows(*look, "looks." + look_name + ".", 1);
                        ImGui::TreePop();
                    }
        }
        {
            bool on = flag("render.progressive");
            if (ImGui::Checkbox("Progressive rendering", &on)) {
                set_at("render.progressive", Json::boolean_(on));
                changed = true;
            }
            if (on && &pc_gi_progress_target) {
                ImGui::SameLine();
                ImGui::TextDisabled("%d / %d samples%s", pc_gi_progress_count, pc_gi_progress_target, pc_gi_progress_count >= pc_gi_progress_target ? " (done)" : "");
            }
        }
        if (ImGui::Button("Turntable: stop and reset")) {
            set_at("turntable.model", Json::boolean_(false)), set_at("turntable.light", Json::boolean_(false));
            model_angle = light_angle = 0;
            changed = true;
        }
        // (the backdrop's buttons wrap to the window's width)
        auto wrap = [](const std::string& label) {
            const ImGuiStyle& st = ImGui::GetStyle();
            float w = ImGui::CalcTextSize(label.c_str()).x + st.FramePadding.x * 2 + st.ItemSpacing.x;
            if (ImGui::GetCursorPosX() > st.WindowPadding.x + 1 && ImGui::GetContentRegionAvail().x < w)
                ImGui::NewLine();
        };
        ImGui::TextDisabled("Backdrop");
        for (const char* preset : { "black", "grey", "white" }) {
            std::string label = std::string("Backdrop ") + preset;
            wrap(label);
            if (ImGui::SmallButton(label.c_str())) {
                if (const Json* c = at(std::string("backdrop.presets.") + preset))
                    set_at("backdrop.color", *c), set_at("backdrop.mode", Json::str("solid")), changed = true;
            }
            ImGui::SameLine();
        }
        wrap("Backdrop: stage");
        if (ImGui::SmallButton("Backdrop: stage"))
            set_at("backdrop.mode", Json::str("stage")), changed = true;
        if (changed)
            request();
    }
}
static void catalog_body()
{
    build_items();
    static char filter[64];
    static int kind = 0;
    static bool show_hidden;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
    ImGui::Combo("##kind", &kind, "All\0Characters\0Enemies\0Weapons\0");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
    ImGui::InputTextWithHint("##filter", "filter name or file", filter, sizeof filter);
    ImGui::SameLine();
    if (ImGui::Button("Reload names")) {
        std::string problems = reload_names();
        scene_message = problems.empty() ? "" : problems;
    }
    ImGui::SameLine();
    ImGui::Checkbox("Hidden", &show_hidden);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Also list the models names.json hides (a character file the same model as an enemy's)");
    static const char* const kinds[] = { "", "character", "enemy", "weapon" };
    auto lower = [](std::string t) {
        for (char& ch : t)
            ch = (char)tolower((unsigned char)ch);
        return t;
    };
    std::string low = lower(filter);
    if (ImGui::BeginChild("##models", ImVec2(0, 0), ImGuiChildFlags_None)) {
        std::string open_category;
        bool open = false;
        for (const Item* ip : sorted_items) {
            const Item& i = *ip;
            if ((kind && i.kind != kinds[kind]) || (i.hidden && !show_hidden))
                continue;
            if (!low.empty() && lower(i.name).find(low) == std::string::npos && lower(i.file).find(low) == std::string::npos)
                continue;
            if (open_category.empty() || i.category != open_category) { // (the list is sorted by category: one header each)
                if (open)
                    ImGui::TreePop();
                open_category = i.category;
                if (!low.empty())
                    ImGui::SetNextItemOpen(true, ImGuiCond_Always); // (a filter shows what it found)
                open = ImGui::TreeNodeEx((i.category + "##cat").c_str(), ImGuiTreeNodeFlags_DefaultOpen);
            }
            if (!open)
                continue;
            std::string label = i.name + "##" + i.kind + std::to_string(i.id);
            bool on = current == &i;
            if (ImGui::Selectable(label.c_str(), on)) {
                if (!entered) {
                    std::string why = enter();
                    if (!why.empty())
                        scene_message = why;
                }
                if (entered) {
                    std::string why = summon(i.kind, i.id);
                    if (!why.empty())
                        scene_message = why;
                }
            }
        }
        if (open)
            ImGui::TreePop();
    }
    ImGui::EndChild();
}

extern "C" void pc_studio_window(void)
{
    if (!pc_studio_open)
        return;
    rood_shell::dock_tool_window("Studio");
    wl = WindowLayout();
    if (!ImGui::Begin("Studio", &pc_studio_open)) {
        ImGui::End();
        return;
    }
    auto item_rect = [](float r[4]) {
        ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        r[0] = a.x, r[1] = a.y, r[2] = b.x - a.x, r[3] = b.y - a.y;
    };
    wl.drawn = true;
    wl.window[0] = ImGui::GetWindowPos().x, wl.window[1] = ImGui::GetWindowPos().y;
    wl.window[2] = ImGui::GetWindowSize().x, wl.window[3] = ImGui::GetWindowSize().y;
    // The state first, always in sight: in the studio (and the way out) or not. Below it two columns, each scrolling on its own
    // (the window is docked short and wide): the controls left, the catalog right.
    if (app_mode) {
        ImGui::TextColored(ImVec4(0.45f, 0.9f, 0.5f, 1), "rood-studio");
        ImGui::SameLine();
        ImGui::TextDisabled("pick a model; no game is running");
        wl.leave_shown = false;
    } else if (entered) {
        ImGui::TextColored(ImVec4(0.45f, 0.9f, 0.5f, 1), "In the studio");
        ImGui::SameLine();
        bool left = ImGui::Button("Leave");
        item_rect(wl.leave);
        wl.leave_shown = true, wl.leave_visible = ImGui::IsItemVisible();
        if (left)
            leave();
        ImGui::SameLine();
        ImGui::TextDisabled("the game is held; leaving gives it back exactly");
    } else {
        ImGui::TextDisabled("Not in the studio: the game is running");
        ImGui::SameLine();
        bool go = ImGui::Button("Enter the studio");
        item_rect(wl.leave);
        wl.leave_visible = ImGui::IsItemVisible();
        if (go) {
            std::string why = enter();
            if (!why.empty())
                scene_message = why;
        }
        if (!scene_message.empty())
            ImGui::TextWrapped("%s", scene_message.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("(or pick a model)");
    }
    wl.status[0] = wl.window[0], wl.status[1] = ImGui::GetCursorScreenPos().y;
    const float column = fmaxf(ImGui::GetContentRegionAvail().x * num("window.controls_share", 0.55f), 260.0f);
    ImGui::BeginChild("##controls", ImVec2(column, 0), ImGuiChildFlags_Borders);
    controls_body();
    ImGui::EndChild();
    item_rect(wl.controls);
    ImGui::SameLine();
    // the catalog
    ImGui::BeginChild("##catalog", ImVec2(0, 0), ImGuiChildFlags_Borders);
    catalog_body();
    ImGui::EndChild();
    item_rect(wl.catalog);
    wl.window_scrolls = ImGui::GetScrollMaxY() > 0;
    ImGui::End();
}

// The game's studio on the model with this content key: the window opened, the studio entered and the model summoned. 0, or -1 with the reason.
extern "C" int pc_studio_open_model(const char* key, char* why, int size)
{
    std::string r;
    if (!find_key(key ? key : ""))
        r = std::string("no model of the disc has the content key ") + (key ? key : "") + " (a model the game's scripts or a mod made is not in the files)";
    else if (app_mode)
        r = summon_key(key);
    else {
        if (!entered)
            r = enter();
        if (r.empty())
            r = summon_key(key);
        if (r.empty())
            pc_studio_open = true;
    }
    if (!r.empty() && why)
        snprintf(why, (size_t)size, "%s", r.c_str());
    return r.empty() ? 0 : -1;
}
// rood-studio on the model, a detached child of the game (it outlives the game; the game's RPC socket is not its own: its socket is rpc-studio.sock beside it).
// 0 and the child's pid, or -1 with the reason.
extern "C" int pc_studio_launch_app(const char* key, int* pid_out, char* why, int size)
{
    auto fail = [&](const std::string& m) {
        if (why)
            snprintf(why, (size_t)size, "%s", m.c_str());
        return -1;
    };
    if (!find_key(key ? key : ""))
        return fail(std::string("no model of the disc has the content key ") + (key ? key : ""));
    std::string exe;
#ifdef _WIN32
    extern char* _pgmptr;
    exe = _pgmptr ? _pgmptr : "";
    size_t cut = exe.find_last_of("\\/");
    exe = (cut == std::string::npos ? std::string() : exe.substr(0, cut + 1)) + "rood-studio.exe";
#else
    char self[4096];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n <= 0)
        return fail("cannot find the game's own folder");
    self[n] = 0;
    exe = self;
    exe = exe.substr(0, exe.find_last_of('/') + 1) + "rood-studio";
    if (access(exe.c_str(), X_OK) != 0)
        return fail("rood-studio is not built beside the game (" + exe + ")");
#endif
    std::string key_arg = key;
    std::vector<std::string> env;
    std::string socket = "pc/build/boot/rpc-studio.sock";
    for (char** e = environ; e && *e; e++) {
        if (!strncmp(*e, "ROOD_RPC=", 9)) {
            std::string game = *e + 9;
            size_t cut = game.find_last_of("/\\");
            socket = (cut == std::string::npos ? std::string() : game.substr(0, cut + 1)) + "rpc-studio.sock";
        } else
            env.push_back(*e);
    }
    env.push_back("ROOD_RPC=" + socket);
    std::vector<char*> envp;
    for (std::string& e : env)
        envp.push_back(e.data());
    envp.push_back(nullptr);
    std::string window = "--window", flag = "--model";
    char* argv[] = { exe.data(), window.data(), flag.data(), key_arg.data(), nullptr };
#ifdef _WIN32
    intptr_t child = _spawnve(_P_DETACH, exe.c_str(), argv, envp.data());
    if (child < 0)
        return fail("cannot start rood-studio");
    if (pid_out)
        *pid_out = (int)child;
    return 0;
#else
    int fds[2];
    if (pipe(fds))
        return fail("cannot start rood-studio");
    pid_t first = fork();
    if (first < 0)
        return fail("cannot start rood-studio");
    if (first == 0) { // the middle process: starts the app and goes, so the app is nobody's child (no zombie when it ends)
        close(fds[0]);
        pid_t app = fork();
        if (app == 0) {
            setsid();
            for (int fd = 0; fd < 3; fd++)
                close(fd);
            open("/dev/null", O_RDONLY), open("/dev/null", O_WRONLY), open("/dev/null", O_WRONLY);
            close(fds[1]);
            execve(exe.c_str(), argv, envp.data());
            _exit(127);
        }
        ssize_t ignored = write(fds[1], &app, sizeof app);
        (void)ignored;
        _exit(0);
    }
    close(fds[1]);
    pid_t app = -1;
    ssize_t got = read(fds[0], &app, sizeof app);
    close(fds[0]);
    waitpid(first, nullptr, 0);
    if (got != (ssize_t)sizeof app || app <= 0)
        return fail("cannot start rood-studio");
    if (pid_out)
        *pid_out = (int)app;
    return 0;
#endif
}

// ---------------------------------------------------------------- the material layer stack's view of the model (studio_layers.cpp)
// The summoned model as the newest picture drew it: its content key, the (page, palette) pairs its triangles sample and, on each, the
// textures (uses) whose boxes hold those triangles' texels (the smallest box that holds a triangle, as the export assigns them).
std::vector<render_posed_triangle> studio_layers_bind_triangles(const std::string& key)
{
    std::vector<render_posed_triangle> out, buffer;
    if (!capture.valid || !pc_studio_meshes || !render_mesh_bind_triangles)
        return out;
    unsigned meshes[16];
    unsigned long long keys[16];
    int n = pc_studio_meshes(meshes, keys, 16);
    for (int m = 0; m < n; ++m) {
        char text[16];
        snprintf(text, sizeof text, "%010llx", keys[m]);
        if (key != text)
            continue;
        buffer.resize(1024);
        int count;
        do {
            count = render_mesh_bind_triangles(meshes[m], buffer.data(), (int)buffer.size());
            if (count == (int)buffer.size())
                buffer.resize(buffer.size() * 2);
            else
                break;
        } while (true);
        if (count > 0)
            out.insert(out.end(), buffer.begin(), buffer.begin() + count);
    }
    return out;
}

bool studio_layers_source(studio_layers::ModelSource* out, std::string* why)
{
    if (!capture.valid || capture.tris.empty()) {
        *why = "the studio has no picture of a model yet: summon one and let it settle";
        return false;
    }
    std::vector<std::string> keys = capture_model_keys();
    if (keys.empty()) {
        *why = "the summoned model has no content key (a model the game made by script)";
        return false;
    }
    *out = studio_layers::ModelSource();
    out->key = keys.front();
    for (const auto& row : emissive::all_model_ids())
        if (row[2] == out->key)
            out->legacy = row[1];
    const std::vector<emissive::UseInfo>& uses = capture_uses();
    std::map<std::pair<int, int>, int> extents; /* (page, palette) -> the palette entries the textures drawn with it index (a model's palette key) */
    for (const studio_locate::Tri& t : capture.tris) {
        char key[16];
        if (t.mesh >= capture.meshes || !capture.keys[t.mesh])
            continue;
        snprintf(key, sizeof key, "%010llx", capture.keys[t.mesh]);
        if (out->key != key)
            continue;
        int u0 = std::min({ t.uv[0][0], t.uv[1][0], t.uv[2][0] }), u1 = std::max({ t.uv[0][0], t.uv[1][0], t.uv[2][0] });
        int v0 = std::min({ t.uv[0][1], t.uv[1][1], t.uv[2][1] }), v1 = std::max({ t.uv[0][1], t.uv[1][1], t.uv[2][1] });
        const emissive::UseInfo* best = nullptr;
        for (const emissive::UseInfo& u : uses) {
            if ((int)(u.page & 31) != t.page || (int)u.clut != t.clut || u.key.empty())
                continue;
            if (u0 < u.box[0] || u1 > u.box[2] + 1 || v0 < u.box[1] || v1 > u.box[3] + 1)
                continue;
            if (!best || (u.box[2] - u.box[0]) * (u.box[3] - u.box[1]) < (best->box[2] - best->box[0]) * (best->box[3] - best->box[1]))
                best = &u;
        }
        studio_layers::PageSource* page = nullptr;
        for (auto& ps : out->pages)
            if (ps.page == t.page && ps.clut == t.clut)
                page = &ps;
        if (!page)
            out->pages.push_back({ t.page, t.clut, {} }), page = &out->pages.back();
        studio_brush::UvTri uv;
        memcpy(uv.uv, t.uv, sizeof uv.uv);
        uv.polygon = t.polygon;
        bool seen = false;
        for (const studio_brush::UvTri& other : page->tris)
            seen |= memcmp(other.uv, uv.uv, sizeof uv.uv) == 0;
        if (!seen)
            page->tris.push_back(uv);
        if (!best)
            continue;
        int& most = extents[{ t.page, t.clut }];
        most = std::max(most, emissive::palette_extent(best->page, best->clut, best->box));
        bool known = false;
        for (const auto& s : page->slices)
            known |= s.key == best->key && s.box[0] == best->box[0] && s.box[1] == best->box[1];
        if (!known)
            page->slices.push_back({ best->key, { best->box[0], best->box[1], best->box[2], best->box[3] }, best->page });
    }
    std::sort(out->pages.begin(), out->pages.end(), [](const auto& a, const auto& b) { return a.page != b.page ? a.page < b.page : a.clut < b.clut; });
    /* A page's palette key; the model's, when every page that has a texture on it shares one and it is a weapon shown alone in a game material (the only models that come in several palettes of one texture). */
    for (auto& ps : out->pages)
        for (const emissive::UseInfo& u : uses)
            if (ps.palette.empty() && (int)(u.page & 31) == ps.page && (int)u.clut == ps.clut && !u.key.empty())
                ps.palette = emissive::object_palette_key(u.page, u.clut, extents[{ ps.page, ps.clut }]);
    for (const auto& ps : out->pages) {
        if (ps.slices.empty())
            continue;
        if (ps.palette.empty() || (!out->palette_key.empty() && out->palette_key != ps.palette)) {
            out->palette_key.clear();
            break;
        }
        out->palette_key = ps.palette;
    }
    if (!current || current->kind != "weapon")
        out->palette_key.clear(); /* (a character or an enemy has one palette: its stack stays the model's, as before) */
    if (!out->palette_key.empty()) {
        const int material = (int)num("model.weapon_material", 0);
        const Json* names = at("layers.material_names");
        if (material >= 1 && names && names->type == Json::Array && material <= (int)names->items.size() && names->items[(size_t)material - 1].type == Json::String)
            out->palette_name = names->items[(size_t)material - 1].string;
    }
    if (const Json* pal = at("layers.id_palette"); pal && pal->type == Json::Array)
        for (const Json& c : pal->items)
            if (c.type == Json::String && c.string.size() == 7 && c.string[0] == '#')
                out->palette.push_back((uint32_t)strtoul(c.string.c_str() + 1, nullptr, 16));
    out->undo_limit = (int)num("layers.undo_limit", 200);
    for (auto [path, field] : { std::pair<const char*, std::string*>{ "layers.labels.shipped", &out->label_shipped }, { "layers.labels.yours", &out->label_yours },
                                { "layers.labels.revert", &out->label_revert }, { "layers.labels.shipped_tip", &out->tip_shipped }, { "layers.labels.revert_tip", &out->tip_revert } })
        if (const Json* j = at(path); j && j->type == Json::String)
            *field = j->string;
    out->brush_max_size = num("layers.brush.max_size", 64), out->view_zoom_step = num("layers.view.zoom_step", 1.2f), out->view_max_zoom = num("layers.view.max_zoom", 48);
    out->view_split_min = num("layers.view.split_min", 0.2f), out->view_split_max = num("layers.view.split_max", 0.8f), out->view_fit = num("layers.view.fit", 0.92f);
    out->view_grid_zoom = num("layers.view.grid_zoom", 8), out->view_split = num("layers.view.split", 0.5f), out->view_mask_alpha = num("layers.view.mask_alpha", 0.55f);
    out->view_id_threshold = num("layers.view.id_threshold", 0.5f);
    if (const Json* gr = at("layers.view.id_grey"); gr && gr->type == Json::Array && gr->items.size() == 3)
        for (int k = 0; k < 3; k++)
            out->view_id_grey[k] = (float)gr->items[(size_t)k].number;
    out->panel_rows = (int)num("layers.panel.list_rows", 6);
    auto key_text = [&](const char* path, const char* fallback) {
        const Json* j = at(path);
        return j && j->type == Json::String ? j->string : std::string(fallback);
    };
    out->view_split_below = key_text("layers.view.split_layout", "below") != "right";
    out->key_mask = key_text("layers.keys.mask", "Q");
    out->view_mask_overlay = num("layers.view.mask_overlay_opacity", 0.5f);
    out->key_brush = key_text("layers.keys.brush", "B"), out->key_eraser = key_text("layers.keys.eraser", "E");
    out->key_rect = key_text("layers.keys.rect", "U"), out->key_line = key_text("layers.keys.line", "L"), out->key_polygons = key_text("layers.keys.polygons", "W");
    out->key_fill = key_text("layers.keys.fill", "G"), out->key_pointer = key_text("layers.keys.pointer", "V");
    out->key_smaller = key_text("layers.keys.smaller", "["), out->key_larger = key_text("layers.keys.larger", "]");
    out->key_size_step = num("layers.keys.size_step", 1.25f);
    if (const Json* c = at("layers.sync.color"); c && c->type == Json::Array && c->items.size() == 3)
        for (int k = 0; k < 3; k++)
            out->sync_colour[k] = (float)c->items[(size_t)k].number / 255;
    out->sync_fill = num("layers.sync.fill_alpha", 0.4f), out->sync_outline = num("layers.sync.outline_alpha", 1);
    out->screen_radius = num("layers.brush.screen_radius", 14), out->screen_max_radius = num("layers.brush.screen_max_radius", 120);
    out->screen_samples = (int)num("layers.brush.screen_samples", 2), out->screen_spacing = num("layers.brush.screen_spacing", 0.25f);
    if (const Json* bg = at("layers.view.background"); bg && bg->type == Json::Array && bg->items.size() == 3)
        for (int k = 0; k < 3; k++)
            out->view_background[k] = (float)bg->items[(size_t)k].number / 255.0f;
    auto colour3 = [&](const char* path, float* into) {
        if (const Json* c = at(path); c && c->type == Json::Array && c->items.size() == 3)
            for (int k = 0; k < 3; k++)
                into[k] = (float)c->items[(size_t)k].number / 255.0f;
    };
    colour3("layers.view.background_light", out->view_light), colour3("layers.view.checker.a", out->view_checker_a), colour3("layers.view.checker.b", out->view_checker_b);
    out->view_outside_shade = num("layers.view.outside_shade", 0.8f);
    out->view_checker_cell = num("layers.view.checker.cell_texels", 2), out->view_checker_min_px = num("layers.view.checker.min_cell_px", 6);
    out->view_transparency = num("layers.view.transparency", 1) != 0;
    {
        const Json* b = at("layers.view.backdrop");
        const std::string name = b && b->type == Json::String ? b->string : "dark";
        out->view_backdrop = name == "light" ? 1 : name == "checker" ? 2 : 0;
    }
    out->key_transparency = key_text("layers.keys.transparency", "X");
    out->fill_tolerance = (int)num("layers.fill.tolerance", 0), out->fill_by = key_text("layers.fill.by", "region");
    out->fill_colour_tolerance = (int)num("layers.fill.colour_tolerance", 0), out->fill_contiguous = at("layers.fill.contiguous") && at("layers.fill.contiguous")->type == Json::Bool && at("layers.fill.contiguous")->boolean;
    if (const Json* c = at("layers.fill.preview.color"); c && c->type == Json::Array && c->items.size() == 3)
        for (int k = 0; k < 3; k++)
            out->fill_preview_colour[k] = (float)c->items[(size_t)k].number / 255;
    out->fill_preview_alpha = num("layers.fill.preview.alpha", 0.6f), out->fill_preview_model_alpha = num("layers.fill.preview.model_alpha", 0.6f);
    out->shape_outline = at("layers.shape.outline") && at("layers.shape.outline")->type == Json::Bool && at("layers.shape.outline")->boolean;
    out->polygons_on = at("layers.view.polygons.on") && at("layers.view.polygons.on")->type == Json::Bool && at("layers.view.polygons.on")->boolean;
    if (const Json* c = at("layers.view.polygons.color"); c && c->type == Json::Array && c->items.size() == 3)
        for (int k = 0; k < 3; k++)
            out->polygons_colour[k] = (float)c->items[(size_t)k].number / 255;
    out->polygons_alpha = num("layers.view.polygons.alpha", 0.55f), out->polygons_width = num("layers.view.polygons.width", 1);
    out->polygons_hover_alpha = num("layers.view.polygons.hover_alpha", 0.35f);
    out->brush_size = num("layers.brush.size", 3), out->brush_hardness = num("layers.brush.hardness", 0.8f), out->brush_flow = num("layers.brush.flow", 1);
    return true;
}
bool studio_layers_screen_texels(const std::string& key, float x, float y, float radius, float hardness, std::vector<studio_locate::DiscTexel>* out, std::string* why)
{
    // (the newest clean capture: a paint redraws the picture, which leaves `valid` off until it lands, but the triangles and the view are still those of the
    // camera the brush is held on; the capture is cleared when the model changes)
    if (!capture.view.valid || capture.tris.empty()) {
        *why = "the studio has no picture of a model yet: summon one and let it settle";
        return false;
    }
    unsigned mask = 0;
    for (int m = 0; m < capture.meshes && m < 16; m++) {
        char text[16];
        snprintf(text, sizeof text, "%010llx", capture.keys[m]);
        if (capture.keys[m] && key == text)
            mask |= 1u << m;
    }
    studio_locate::texels_in_disc(capture.tris, capture.view, x, y, radius, hardness, (int)num("layers.brush.screen_samples", 2), mask, out);
    return true;
}
bool studio_layers_model_pixels(const std::string& key, int rect[4], unsigned* mesh_mask, const std::vector<studio_locate::PixelTexel>** out)
{
    if (!capture.view.valid || capture.tris.empty())
        return false;
    static std::vector<studio_locate::PixelTexel> pixels;
    static unsigned made_for = ~0u;
    static int made_rect[4];
    const float* r = capture.view.rect;
    int want[4] = { (int)floorf(r[0]), (int)floorf(r[1]), (int)ceilf(r[2]), (int)ceilf(r[3]) };
    if (made_for != capture.serial || memcmp(made_rect, want, sizeof want)) {
        studio_locate::raster_texels(capture.tris, capture.view, want[0], want[1], want[2], want[3], &pixels);
        made_for = capture.serial;
        memcpy(made_rect, want, sizeof want);
    }
    memcpy(rect, want, sizeof want);
    *mesh_mask = 0;
    for (int m = 0; m < capture.meshes && m < 16; m++) {
        char text[16];
        snprintf(text, sizeof text, "%010llx", capture.keys[m]);
        if (capture.keys[m] && key == text)
            *mesh_mask |= 1u << m;
    }
    *out = &pixels;
    return true;
}
bool studio_layers_pick(const std::string& key, float x, float y, int* page, int* clut, int* tx, int* ty)
{
    if (!capture.view.valid || capture.tris.empty())
        return false;
    studio_locate::Pick p = studio_locate::pick(capture.tris, capture.view, x, y);
    if (!p.hit)
        return false;
    const studio_locate::Tri& t = capture.tris[(size_t)p.tri];
    char text[16];
    snprintf(text, sizeof text, "%010llx", t.mesh < capture.meshes ? capture.keys[t.mesh] : 0ull);
    if (key != text)
        return false;
    *page = p.page, *clut = p.clut, *tx = p.x, *ty = p.y;
    return true;
}
int studio_layers_mark(int page, int clut, int x, int y, bool draw, int* visible)
{
    SyncMark& m = sync_mark;
    if (page < 0 || !capture.view.valid || capture.tris.empty()) {
        m.on = false;
        if (visible)
            *visible = 0;
        return 0;
    }
    if (!m.on || m.page != page || m.clut != clut || m.x != x || m.y != y || m.for_capture != capture.serial) {
        m.on = true, m.page = page, m.clut = clut, m.x = x, m.y = y, m.for_capture = capture.serial;
        m.hits = studio_locate::locate(capture.tris, page, clut, x, y);
        studio_locate::shade(capture.tris, capture.view, m.hits, marker_tolerance());
        m.places = (int)m.hits.size(), m.visible = 0;
        for (const studio_locate::Hit& h : m.hits)
            m.visible += h.visible;
    }
    m.draw = draw;
    if (visible)
        *visible = m.visible;
    return m.places;
}
unsigned studio_layers_capture_serial() { return capture.serial; }
void studio_layers_user_set(const std::string& path, double value) { save_user_value(path, Json::num(value)); }
void studio_layers_user_set_text(const std::string& path, const std::string& value) { save_user_value(path, Json::str(value)); }
bool studio_layers_summoned_key(std::string* key, std::string* palette, bool* autoload)
{
    if (!capture.valid || capture.tris.empty())
        return false;
    const std::vector<std::string> keys = capture_model_keys();
    *key = keys.empty() ? std::string() : keys.front();
    static unsigned palette_serial = ~0u;
    static std::string palette_now;
    if (palette_serial != capture.serial) {
        studio_layers::ModelSource src;
        std::string why;
        palette_now = studio_layers_source(&src, &why) ? src.palette_key : std::string();
        palette_serial = capture.serial;
    }
    *palette = palette_now;
    const Json* j = at("layers.autoload");
    *autoload = !j || (j->type == Json::Bool ? j->boolean : j->type != Json::Number || j->number != 0);
    return true;
}
bool studio_layers_key_known(const std::string& key) { return find_key(key) != nullptr; }

extern "C" int pc_studio_rpc(const char* params_text, char* out, int size)
{
    Json p;
    std::string error;
    if (!prefab::json_parse(params_text && *params_text ? params_text : "{}", p, &error) || p.type != Json::Object) {
        snprintf(out, (size_t)size, "params: %s", error.empty() ? "expected an object" : error.c_str());
        return -1;
    }
    auto text = [&](const char* key, const char* fallback = "") {
        const Json* j = p.get(key);
        return j && j->type == Json::String ? j->string : std::string(fallback);
    };
    auto number = [&](const char* key, float* into) {
        const Json* j = p.get(key);
        if (!j || j->type != Json::Number)
            return false;
        *into = (float)j->number;
        return true;
    };
    std::string action = text("action", "state"), result, why;
    if (action == "enter") {
        why = enter();
    } else if (action == "leave") {
        why = leave();
    } else if (action == "summon") {
        float id = -1;
        number("id", &id);
        why = !text("key").empty() ? summon_key(text("key")) : summon(text("kind"), (int)id);
    } else if (action == "open") { // the editor's Open in Studio: the window open, the studio entered, the model with this key summoned
        char reason[256] = "";
        if (pc_studio_open_model(text("key").c_str(), reason, sizeof reason))
            why = reason;
    } else if (action == "launch_app") { // rood-studio on the model, a detached child
        char reason[256] = "";
        int pid = 0;
        if (pc_studio_launch_app(text("key").c_str(), &pid, reason, sizeof reason))
            why = reason;
        else
            result = ",\"app\":{\"pid\":" + std::to_string(pid) + "}";
    } else if (action == "layers") { // the material layer stack (studio_layers.cpp)
        why = studio_layers::rpc(p, &result);
        if (why.empty() && entered)
            request();
    } else if (action == "clear") {
        clear();
    } else if (action == "camera") {
        float v;
        if (number("yaw", &v))
            camera.yaw = v;
        if (number("elevation", &v))
            camera.elevation = fmaxf(-85, fminf(85, v));
        if (number("zoom", &v))
            camera.zoom = fmaxf(0.05f, fminf(20, v));
        if (number("fov", &v))
            camera.fov = fmaxf(5, fminf(120, v));
        if (number("orbit_yaw", &v))
            camera.yaw += v;
        if (number("orbit_elevation", &v))
            camera.elevation = fmaxf(-85, fminf(85, camera.elevation + v));
        if (number("zoom_by", &v))
            camera.zoom = fmaxf(0.05f, fminf(20, camera.zoom * v));
        const Json* f = p.get("frame");
        if (f && (f->type == Json::Bool ? f->boolean : f->number != 0)) {
            framed = false, frame_attempts = 0, camera.zoom = 1;
            read_camera_defaults();
        }
        if (entered) {
            put_camera();
            request();
        }
    } else if (action == "look") {
        std::string name = text("name");
        if (!name.empty()) {
            if (!at("looks." + name))
                why = "no look called " + name;
            else
                look_name = name;
        }
        std::string path = text("set");
        if (why.empty() && !path.empty()) {
            const Json* value = p.get("value");
            if (!value || !set_at(path, *value))
                why = "set needs a path and a value";
        }
        if (why.empty() && p.get("save") && !save_config(&why)) {
        }
        if (why.empty() && p.get("reload")) {
            load_config();
            catalog_loaded = items_built = false;
            items.clear(), key_index.clear(), key_index_built = false;
        }
        if (why.empty() && entered)
            request();
    } else if (action == "turntable") {
        // {model, light: on/off; model_speed, light_speed: degrees a second (negative: the other way); paused; fixed_dt;
        //  reset: both angles to 0; model_angle, light_angle: set}; each is the data `turntable.*`
        static const char* const flags[] = { "model", "light", "paused" };
        for (const char* k : flags)
            if (const Json* v = p.get(k))
                set_at(std::string("turntable.") + k, Json::boolean_(v->type == Json::Bool ? v->boolean : v->number != 0));
        static const char* const numbers[] = { "model_speed", "light_speed", "fixed_dt" };
        for (const char* k : numbers)
            if (const Json* v = p.get(k))
                set_at(std::string("turntable.") + k, *v);
        float v;
        if (const Json* r = p.get("reset"); r && (r->type == Json::Bool ? r->boolean : r->number != 0))
            model_angle = light_angle = 0;
        if (number("model_angle", &v))
            model_angle = wrap360(v);
        if (number("light_angle", &v))
            light_angle = wrap360(v);
        if (entered)
            request();
    } else if (action == "orient") {
        // {pitch, yaw, roll: degrees, those given set the summoned model's own entry (the others as they are now); reset: forget its own entry (the group's default or none)}
        if (!current) {
            why = "orient needs a summoned model";
        } else {
            Orient now = orient_of(current);
            float v;
            bool changed = false;
            if (const Json* r = p.get("reset"); r && (r->type == Json::Bool ? r->boolean : r->number != 0)) {
                orient_store(current, nullptr);
                orient_reframe();
                changed = true;
            }
            static const char* const axes[3] = { "pitch", "yaw", "roll" };
            float a[3] = { now.a[0], now.a[1], now.a[2] };
            bool given = false;
            for (int k = 0; k < 3; k++)
                if (number(axes[k], &v))
                    a[k] = v, given = true;
            if (given)
                orient_set(a), changed = true;
            if (changed && entered)
                request();
        }
    } else if (action == "pointer_light") {
        // {on: the light follows the pointer always (the data pointer_light.on); x, y: put it where window pixel (x, y) is (what the pointer would do; for tests);
        //  clear: forget the place}; the key held does the same by hand
        if (const Json* v = p.get("on"))
            set_at("pointer_light.on", Json::boolean_(v->type == Json::Bool ? v->boolean : v->number != 0));
        float x, y;
        pointer_light.active = flag("pointer_light.on");
        if (number("x", &x) && number("y", &y)) {
            if (!pointer_light_to(x, y))
                if (!pointer_light.have)
                    why = "no place for the light yet: the model is not drawn";
        }
        if (const Json* c = p.get("clear"); c && (c->type == Json::Bool ? c->boolean : c->number != 0))
            pointer_light.have = false;
        if (entered)
            request();
    } else if (action == "live") {
        // live {kind, id}: for tests: the model built once in the game as it runs (not held), by the same scene the renders build; the game's own frames then
        // play it (live_dump writes what the renderer draws of it, frame by frame)
        if (!text("kind").empty()) {
            float id = -1;
            number("id", &id);
            why = summon(text("kind"), (int)id);
        }
        if (why.empty()) {
            bool was = entered;
            entered = true;
            studio_render();
            entered = was;
            dirty = false;
        }
    } else if (action == "live_dump") {
        // live_dump {path}: the meshes drawn since the last live build, as dump_model writes them (<path>.<k>), now
        std::string base = text("path");
        unsigned meshes[16];
        unsigned long long keys[16];
        int n = pc_studio_meshes ? pc_studio_meshes(meshes, keys, 16) : 0;
        for (int m = 0; m < n && !base.empty(); m++)
            if (render_mesh_reference) {
                render_mesh_reference(meshes[m], (base + "." + std::to_string(m)).c_str());
                pc_actor_native_pose_dump(meshes[m], (base + "." + std::to_string(m) + ".pose").c_str());
            }
        result = ",\"meshes\":" + std::to_string(n);
    } else if (action == "animation") {
        // {id: a number of the model's (-1: the game's choice), time: frame, play: bool, speed}; the reply's state lists the model's animations
        float v;
        if (number("id", &v))
            animation.id = (int)v, animation.time = 1;
        if (number("time", &v))
            animation.time = fmaxf(1, v), animation.playing = false;
        if (const Json* pl = p.get("play"))
            animation.playing = pl->type == Json::Bool ? pl->boolean : pl->number != 0;
        if (number("speed", &v))
            animation.speed = v;
        request();
    } else if (action == "backdrop") {
        // {mode: stage | solid; color: [r, g, b] 0..255; preset: a name of backdrop.presets}
        if (const Json* m = p.get("mode"); m && m->type == Json::String)
            set_at("backdrop.mode", *m);
        if (const Json* c = p.get("color"))
            set_at("backdrop.color", *c);
        std::string preset = text("preset");
        if (!preset.empty()) {
            const Json* c = at("backdrop.presets." + preset);
            if (!c)
                why = "no backdrop preset called " + preset;
            else
                set_at("backdrop.color", *c);
        }
        if (why.empty() && entered)
            request();
    } else if (action == "get") {
        const Json* j = at(text("path"));
        result = ",\"value\":" + (j ? prefab::json_write(*j) : std::string("null"));
    } else if (action == "names") {
        // names {op: reload}: names.json and the user's overlay read again (the items stay as they are); {op: state} (default) only reports.
        std::string op = text("op");
        if (op == "reload") {
            std::string problems = reload_names();
            scene_message = problems;
        } else if (!op.empty() && op != "state") {
            why = "names op: reload, state";
        } else {
            build_items();
        }
        if (why.empty()) {
            std::string list = "[";
            for (const std::string& p : names_problems)
                list += (list.size() > 1 ? "," : "") + jstr(p);
            result = ",\"names\":{\"items\":" + std::to_string(items.size()) + ",\"shipped\":" + jstr(names_shipped_path()) + ",\"user\":" + jstr(names_user_path())
                + ",\"problems\":" + list + "]}";
        }
    } else if (action == "list") {
        // list {kind, filter (name or file), all}: sorted by category (Character, Enemy, Weapon, Prop, the rest alphabetically), then name; hidden items only with all
        build_items();
        std::string kind = text("kind"), filter = text("filter");
        bool all = false;
        if (const Json* a = p.get("all"))
            all = a->type == Json::Bool ? a->boolean : a->number != 0;
        auto lower = [](std::string t) {
            for (char& c : t)
                c = (char)tolower((unsigned char)c);
            return t;
        };
        filter = lower(filter);
        std::string list = "[";
        int count = 0;
        for (const Item* ip : sorted_items) {
            const Item& i = *ip;
            if ((!kind.empty() && i.kind != kind) || (i.hidden && !all)
                || (!filter.empty() && lower(i.name).find(filter) == std::string::npos && lower(i.file).find(filter) == std::string::npos))
                continue;
            list += (count++ ? "," : "") + std::string("{\"kind\":") + jstr(i.kind) + ",\"id\":" + std::to_string(i.id)
                + ",\"name\":" + jstr(i.name) + ",\"category\":" + jstr(i.category) + ",\"hidden\":" + (i.hidden ? "true" : "false")
                + ",\"file\":" + jstr(i.file) + (i.group.empty() ? "" : ",\"group\":" + jstr(i.group)) + "}";
        }
        std::string problems = "[";
        for (const std::string& pr : names_problems)
            problems += (problems.size() > 1 ? "," : "") + jstr(pr);
        result = ",\"count\":" + std::to_string(count) + ",\"items\":" + list + "],\"problems\":" + problems + "]";
    } else if (action == "locate") {
        // {key, x, y}: texel (x, y) of the texture with that content key; {page, clut, x, y}: a texel of a texture page (clut omitted: any
        // palette); {label: "m<model>_p<page>_c<clut>", x, y}: a painted page's pixel; {clear: true}: no marker. The reply lists where it is.
        float x = 0, y = 0, v;
        if (const Json* c = p.get("clear"); c && (c->type == Json::Bool ? c->boolean : c->number != 0)) {
            located = Located();
        } else if (!number("x", &x) || !number("y", &y)) {
            why = "locate needs x and y with a key, a label or a page";
        } else {
            Located l;
            l.on = true;
            l.lx = l.x = (int)x, l.ly = l.y = (int)y;
            std::string key = text("key"), label = text("label");
            int page = 0, clut = 0;
            uint64_t model = 0;
            if (!label.empty()) {
                if (!studio_locate::parse_label(label, &page, &clut, &model))
                    why = "label: m<model>_p<page>_c<clut>";
                l.page = page, l.clut = clut;
            } else if (!key.empty()) {
                l.by_key = true, l.key = key;
            } else if (number("page", &v)) {
                l.page = (int)v;
                l.clut = number("clut", &v) ? (int)v : -1;
            } else {
                why = "locate needs a key, a label or a page";
            }
            if (why.empty())
                located = l;
        }
        if (why.empty()) {
            located.for_capture = ~0u;
            locate_update();
            std::string hits = "[";
            int n = 0;
            for (const studio_locate::Hit& h : located.hits) {
                const studio_locate::Tri& t = capture.tris[(size_t)h.tri];
                hits += (n++ ? "," : "") + std::string("{\"polygon\":") + std::to_string(t.polygon) + ",\"quad\":" + std::to_string(t.quad)
                    + ",\"mesh\":" + std::to_string(t.mesh) + ",\"centre\":[" + jnum(h.centre[0]) + "," + jnum(h.centre[1]) + ","
                    + jnum(h.centre[2]) + "],\"screen\":" + (h.on_screen ? "[" + jnum(h.screen[0]) + "," + jnum(h.screen[1]) + "]" : "null")
                    + ",\"visible\":" + (h.visible ? "true" : "false") + ",\"area\":" + jnum(h.area) + "}";
            }
            result = ",\"locate\":{\"on\":" + std::string(located.on ? "true" : "false") + ",\"captured\":" + (capture.valid ? "true" : "false")
                + ",\"textures\":" + std::to_string(located.targets) + ",\"triangles\":" + std::to_string(located.hits.size()) + ",\"hits\":" + hits
                + "]}";
        }
    } else if (action == "pick" || action == "picked") {
        // pick {x, y}: the texel under window pixel (x, y) of the picture, and (tell, default true) left for the bridge as the studio's pick;
        // picked: the last pick (a hover or a click in the window, or this action), by its serial
        if (action == "pick") {
            float x = 0, y = 0;
            if (!number("x", &x) || !number("y", &y)) {
                why = "pick needs x and y (window pixels)";
            } else {
                PickedTexel r = pick_at(x, y);
                const Json* tell = p.get("tell");
                if (r.hit && (!tell || (tell->type == Json::Bool ? tell->boolean : tell->number != 0))) {
                    r.serial = picked.serial + 1;
                    r.scroll = true;
                    picked = r;
                } else if (!r.hit) {
                    result = ",\"pick\":{\"hit\":false,\"captured\":" + std::string(capture.valid ? "true" : "false") + "}";
                }
                if (r.hit)
                    result = ",\"pick\":" + pick_json(r);
            }
        } else {
            result = ",\"pick\":" + pick_json(picked);
        }
    } else if (action == "dump_model") {
        // dump_model {path}: the next render's models as drawn, binary (render_mesh_reference), in <path>.0, <path>.1 ...; for parity checks
        reference_path = text("path");
        if (reference_path.empty())
            why = "dump_model needs a path";
        else
            request();
    } else if (action != "state") {
        why = "action: state, enter, leave, summon (kind and id, or key), open, launch_app, clear, camera, look, turntable, orient, pointer_light, backdrop, locate, pick, picked, get, list, names";
    }
    if (!why.empty()) {
        snprintf(out, (size_t)size, "%s", why.c_str());
        return -1;
    }
    std::string reply = state_json();
    reply.pop_back();
    reply += result + "}";
    if ((int)reply.size() >= size) {
        snprintf(out, (size_t)size, "the reply is too big for one RPC line (%d bytes)", (int)reply.size());
        return -1;
    }
    memcpy(out, reply.c_str(), reply.size() + 1);
    return 0;
}

// SPIKE (docs/plans/2026-11-24-standalone-studio-spike.md): ROOD_STUDIO_BOOT=1 starts a New Game with no title menu
// (TITLE.PRG vs_title_exec asks); the studio then enters from the first room's frames.
extern "C" int pc_studio_boot_skip_title(void)
{
    const char* v = getenv("ROOD_STUDIO_BOOT");
    return v && *v && *v != '0';
}

// rood-studio (rood_studio.c): the studio's data and look without the game. The look's sun and sky go through the environment layer and the
// room settings as in the game; the stage's measures are the data's.
// rood-studio's window when ROOD_WINDOW does not say: render.window_width x render.window_height (studio.json), 1920 x 1080.
extern "C" int pc_studio_app_window(int* w, int* h)
{
    *w = (int)num("render.window_width", 1920), *h = (int)num("render.window_height", 1080);
    return *w >= 320 && *h >= 240;
}
extern "C" int pc_studio_app_look(const char* name)
{
    look_name = name && *name ? name : "neutral";
    apply_look();
    return 0;
}
// The plane's background colour (0xBBGGRR) of the current look; 0 when the stage has none (the cyclorama's wall is the background).
extern "C" int pc_studio_app_sky(int* rgb)
{
    return stage_is_plane() && plane_horizon(rgb);
}
extern "C" void pc_studio_app_stage(pc_stage_cfg* k, int* actor_light)
{
    memset(k, 0, sizeof *k);
    k->radius = num("stage.radius", 900), k->fillet = num("stage.fillet", 450), k->height = num("stage.height", 1600);
    k->grey = (int)stage_grey(), k->facet = num("stage.facet", 400);
    k->floor_step = num("stage.floor_step", 450), k->wall_step = num("stage.wall_step", 800);
    if (stage_is_plane()) {
        k->shape = PC_STAGE_PLANE, k->radius = num("stage.plane.radius", 30000);
        k->ring_max = num("stage.plane.ring_max", 700), k->ring_growth = num("stage.plane.ring_growth", 0.35f);
        k->facet_growth = num("stage.plane.facet_growth", 0.05f);
    }
    *actor_light = (int)num("stage.actor_light", 0x808080);
}

// ---------------------------------------------------------------- rood-studio's app (rood_studio.c)
//
// The same studio code (the catalog, the looks, the camera, the turntable, the backdrops, the Studio window, RPC `studio`) with no game behind it: no photo
// hold, no render requests. The app draws a picture every frame and asks for this frame's state first; it tells what it measured of the model after.

extern "C" void pc_studio_app_begin(void)
{
    app_mode = true;
    entered = true;
    framed = false;
    frame_attempts = 0;
    have_centre = false;
    read_camera_defaults();
    pc_studio_open = true;
}
// This frame: the studio's state for the app. Returns the serial of the model (it changes with every summon and clear).
extern "C" int pc_studio_app_frame(pc_studio_app_view* v)
{
    if (!app_mode)
        return -1;
    studio_render();
    memset(v, 0, sizeof *v);
    v->serial = app_serial;
    if (current) {
        v->has_item = 1;
        snprintf(v->kind, sizeof v->kind, "%s", current->kind.c_str());
        v->id = current->id;
    }
    v->scene = app_scene;
    v->scene.file = v->scene.rig = v->scene.base = v->scene.weapon = v->scene.seq_common = v->scene.seq_battle = nullptr;
    v->seq_common = seq_common_data.empty() ? nullptr : seq_common_data.data(), v->seq_common_size = (unsigned)seq_common_data.size();
    v->seq_battle = seq_battle_data.empty() ? nullptr : seq_battle_data.data(), v->seq_battle_size = (unsigned)seq_battle_data.size();
    const float pi = PI_F;
    v->yaw = (camera.yaw + num("model.facing", 0) * 360.0f / 4096) * pi / 180, v->pitch = -camera.elevation * pi / 180;
    v->distance = camera.distance * camera.zoom * app_fit, v->fov = camera.fov;
    memcpy(v->target, camera.target, sizeof v->target);
    if ((app_shift_px != 0 || app_shift_py != 0) && app_height > 0) { // the Split view: the picture moved sideways and up or down by that many pixels, as a pan does
        float f[3];
        forward(v->yaw, v->pitch, f);
        float r[3] = { f[2], 0, -f[0] }, rl = sqrtf(r[0] * r[0] + r[2] * r[2]), pixel = 2 * v->distance * tanf(camera.fov * 0.5f * PI_F / 180) / app_height;
        for (float& c : r)
            c /= rl > 1e-6f ? rl : 1;
        const float up[3] = { r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0] }; // (the pan's own up; y grows downward)
        for (int k = 0; k < 3; k++)
            v->target[k] += (-r[k] * app_shift_px + up[k] * app_shift_py) * pixel;
    }
    v->framed = framed;
    v->rig = (int)num("model.rig", 0);
    if (current) {
        Orient o = orient_of(current);
        memcpy(v->orient, o.a, sizeof v->orient);
    }
    v->weapon_material = (int)num("model.weapon_material", 0);
    v->hold = current && current->kind == "character" ? (int)num("model.hold", -1) : -1, v->hold_material = (int)num("model.hold_material", 0);
    snprintf(v->look, sizeof v->look, "%s", look_name.c_str());
    // the sequence: time runs at the game's 30 frames a second (the animations' own rate in the field) when playing
    double now = photo::now_seconds();
    if (animation.playing && animation.frames > 1 && animation.last > 0)
        animation.time += (float)(fmin(fmax(now - animation.last, 0.0), 0.1) * 30.0 * animation.speed);
    animation.last = now;
    if (animation.frames > 0 && !flag("animation.handover")) { // (a handover plays on: the player's own commands carry the animation past its end)
        while (animation.time >= animation.frames + 1)
            animation.time -= animation.frames;
        if (animation.time < 1)
            animation.time = 1;
    }
    v->animation = animation.id;
    v->animation_time = animation.time;
    v->holds = !at("animation.holds") || flag("animation.holds");
    v->smooth = !at("animation.smooth") || flag("animation.smooth"), v->smooth_blend = (float)num("animation.smooth_blend", 6);
    v->handover = flag("animation.handover"), v->weapon_drawn = flag("animation.weapon_drawn"), v->stance_a5 = flag("animation.stance_a5");
    v->stance_a0_3 = flag("animation.stance_a0_3"), v->stance_a6 = flag("animation.stance_a6"), v->action_done = flag("animation.action_done");
    v->tickspeed = (int)num("animation.tickspeed", 2), v->collision_radius = (int)num("animation.collision_radius", 0), v->event_playback = flag("animation.event_playback");
    return app_serial;
}
// The model's world box and drawn meshes (what actor_native.c measures in the game), for the camera's fit and the locator.
extern "C" void pc_studio_app_measured(const float lo[3], const float hi[3], const unsigned* meshes, const unsigned long long* keys, int count)
{
    if (pc_studio_bounds_set)
        pc_studio_bounds_set(lo, hi, meshes, keys, count);
}
// A picture has been drawn: the locator's capture of it (a change waiting means the next picture shows it).
extern "C" void pc_studio_app_landed(void) { capture_take(entered && !(again || dirty)); }
// The app's own start: a model and a look from its command line (the same actions RPC `studio` has).
extern "C" int pc_studio_app_summon(const char* kind, int id, char* why, int size)
{
    std::string r = summon(kind, id);
    if (!r.empty())
        snprintf(why, (size_t)size, "%s", r.c_str());
    return r.empty() ? 0 : -1;
}
// The kind and id of the model with this content key (rood-studio --model KEY); 0 when no model of the disc has it.
extern "C" int pc_studio_app_find_key(const char* key, char* kind, int kind_size, int* id)
{
    const Item* item = find_key(key ? key : "");
    if (!item)
        return 0;
    snprintf(kind, (size_t)kind_size, "%s", item->kind.c_str());
    *id = item->id;
    return 1;
}
extern "C" void pc_studio_app_set_look(const char* name)
{
    if (name && *name)
        look_name = name;
}

// rood-studio's own screen: the models on the left, the controls on the right, the picture between them and behind them; the pointer on the picture
// orbits (drag), pans (middle drag) and zooms (wheel), F frames the model (and undoes a pan), T starts and stops the turntable.
static void app_screen()
{
    ImGuiIO& io = ImGui::GetIO();
    const float W = io.DisplaySize.x, H = io.DisplaySize.y, unit = ImGui::GetFontSize();
    if (&pc_gte_widescreen && flag("render.widescreen") && !getenv("ROOD_WIDESCREEN") && H > 0) { // the picture is the window's shape (16:9 or 4:3), not bars
        int wide = W / H > 1.5f ? 1 : 0;
        if (pc_gte_widescreen != wide) {
            pc_gte_widescreen = wide;
            if (pc_settings_env_override)
                pc_settings_env_override("widescreen"); // (not saved as the user's)
        }
    }
    // the side columns: widths (font units), min and max, and whether each is shown are data (studio.json `app`, the user's choices remembered in
    // their overlay); dragging an inner edge resizes, the edge's button or the toggle key (app.toggle_key, Tab) hides and shows them
    if (!columns.loaded)
        column_load();
    const float picture_min = num("app.picture_min", 12) * unit;
    for (Column& c : columns.side)
        c.width = fminf(fmaxf(c.width, c.min), c.max);
    auto px = [&](int i) { return columns.side[i].open ? columns.side[i].width * unit : 0.0f; };
    {
        float over = px(0) + px(1) + picture_min - W; // (a window too narrow for both: the right one gives way first)
        for (int i = 1; i >= 0 && over > 0; i--) {
            float give = fminf(over, fmaxf(px(i) - columns.side[i].min * unit, 0));
            columns.side[i].width -= give / unit, over -= give;
        }
    }
    const float left = px(0), right = px(1);
    columns.side[0].px = left, columns.side[1].px = right;
    const ImGuiWindowFlags fixed = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings
        | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (left > 0) {
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(left, H));
        ImGui::SetNextWindowBgAlpha(0.88f);
        if (ImGui::Begin("rood-studio models", nullptr, fixed)) {
            ImGui::TextColored(ImVec4(0.45f, 0.9f, 0.5f, 1), "rood-studio");
            ImGui::SameLine();
            ImGui::TextDisabled("models");
            ImGui::Separator();
            catalog_body();
        }
        ImGui::End();
    }
    if (right > 0) {
        ImGui::SetNextWindowPos(ImVec2(W - right, 0));
        ImGui::SetNextWindowSize(ImVec2(right, H));
        ImGui::SetNextWindowBgAlpha(0.88f);
        if (ImGui::Begin("rood-studio controls", nullptr, fixed)) {
            ImGui::TextUnformatted(current ? current->name.c_str() : "pick a model");
            ImGui::SameLine();
            ImGui::TextDisabled("%s", current ? current->kind.c_str() : "");
            ImGui::Separator();
            controls_body();
        }
        ImGui::End();
    }
    columns_edges(W, H, unit, left, right);
    // the texture view (Texture, or the right of Split) takes the pointer over it; else the pointer over the picture (no panel under it) moves the camera
    {
        float shown[4] = { left, 0, W - right, H };
        studio_layers::model_area(left, 0, W - right, H, shown);
        const float want = (shown[0] + shown[2]) * 0.5f - W * 0.5f, want_y = (shown[1] + shown[3]) * 0.5f - H * 0.5f;
        // the model is shown in the part of the picture the panels leave: a part narrower or lower than the model needs is zoomed out to hold it
        float fit = fmaxf(fmaxf(1.0f, num("app.fit_aspect", 0.5f) * H / fmaxf(shown[2] - shown[0], 1.0f)), H / fmaxf(shown[3] - shown[1], 1.0f));
        float blo[3], bhi[3];
        const Orient turned = orient_of(current);
        if (current && framed && (turned.a[0] != 0 || turned.a[1] != 0 || turned.a[2] != 0) && pc_studio_bounds_get && pc_studio_bounds_get(blo, bhi) > 8) { // a turned model wider than the part is wide (a shield face on): zoomed out until its width is inside it
            float f[3];
            forward((camera.yaw + num("model.facing", 0) * 360.0f / 4096) * PI_F / 180, -camera.elevation * PI_F / 180, f);
            float rx = f[2], rz = -f[0], rl = sqrtf(rx * rx + rz * rz);
            rx /= rl > 1e-6f ? rl : 1, rz /= rl > 1e-6f ? rl : 1;
            float wide = fabsf(rx) * (bhi[0] - blo[0]) + fabsf(rz) * (bhi[2] - blo[2]);
            float near = (fabsf(rz) * (bhi[0] - blo[0]) + fabsf(rx) * (bhi[2] - blo[2])) * 0.5f; // (the model's near side is this much closer than its middle)
            float view = 2 * fmaxf(camera.distance * camera.zoom - near, 1.0f) * tanf(camera.fov * 0.5f * PI_F / 180); // world units the picture's height shows there
            float need = wide / fmaxf(view, 1.0f) * H / fmaxf(shown[2] - shown[0], 1.0f) * num("app.fit_width", 1.3f);
            fit = fmaxf(fit, need);
        }
        if (want != app_shift_px || want_y != app_shift_py || H != app_height || fit != app_fit) {
            app_shift_px = want, app_shift_py = want_y, app_height = H, app_fit = fit;
            put_camera();
            request();
        }
    }
    {
        float tr[4];
        if (studio_layers::texture_area(left, 0, W - right, H, tr)) {
            memcpy(app_texture_rect, tr, sizeof tr);
            app_texture_only = tr[0] <= left && tr[1] <= 0;
        } else {
            for (float& c : app_texture_rect)
                c = 1e9f;
            app_texture_only = false;
        }
    }
    const bool texture_owns = current && studio_layers::viewport(left, 0, W - right, H, !io.WantCaptureMouse);
    // with a paint tool active the left button paints the model (Alt+left orbits); the layers' stroke is theirs from press to release
    const bool brush_owns = current && !texture_owns && studio_layers::model_brush(left, 0, W - right, H, !io.WantCaptureMouse);
    studio_layers::model_tint();
    if (current)
        studio_layers::hover_sync(left, 0, W - right, H, !io.WantCaptureMouse);
    if (studio_layers::take_redraw())
        request();
    if (!io.WantCaptureMouse && current && !texture_owns) {
        bool moved = false;
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2) && !(brush_owns && !io.KeyAlt)) {
            camera.yaw -= io.MouseDelta.x * 0.4f;
            camera.elevation = fmaxf(-85, fminf(85, camera.elevation + io.MouseDelta.y * 0.3f));
            moved = true;
        }
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 2) && H > 0) {
            // the picture follows the pointer: the target moves across the view, by the world size of a pixel at the target's depth
            float yaw = (camera.yaw + num("model.facing", 0) * 360.0f / 4096) * PI_F / 180, pitch = -camera.elevation * PI_F / 180, f[3];
            forward(yaw, pitch, f);
            // the view's right and up (y grows downward), as the editor's camera builds them
            float r[3] = { f[2], 0, -f[0] }, rl = sqrtf(r[0] * r[0] + r[2] * r[2]);
            for (float& v : r)
                v /= rl > 1e-6f ? rl : 1;
            const float u[3] = { r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0] };
            float pixel = 2 * camera.distance * camera.zoom * app_fit * tanf(camera.fov * 0.5f * PI_F / 180) / H * num("camera.pan_speed", 1);
            for (int k = 0; k < 3; k++)
                camera.target[k] += (-r[k] * io.MouseDelta.x + u[k] * io.MouseDelta.y) * pixel;
            moved = true;
        }
        if (io.MouseWheel != 0) {
            camera.zoom = fmaxf(0.05f, fminf(20, camera.zoom * powf(0.9f, io.MouseWheel)));
            moved = true;
        }
        if (moved)
            request();
    }
    if (!io.WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_F) && current) {
            framed = false, frame_attempts = 0, camera.zoom = 1;
            request();
        }
        if (current && studio_layers::keys())
            request();
        if (io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_Z) || ImGui::IsKeyPressed(ImGuiKey_Y))) { // the layer stack's undo / redo
            bool redo = ImGui::IsKeyPressed(ImGuiKey_Y) || io.KeyShift;
            std::string label;
            if (studio_layers::step(redo, &label).empty())
                request();
        } else if (ImGui::IsKeyPressed(ImGuiKey_T)) {
            set_at("turntable.model", Json::boolean_(!flag("turntable.model")));
            request();
        }
    }
}
extern "C" void pc_studio_app_ui(int on) { app_ui = on != 0; }

// The app tells which animations the model has, the length of the one shown and its number.
extern "C" void pc_studio_app_animations(const int* ids, int count, int frames, int shown)
{
    animation.ids.assign(ids, ids + count);
    animation.frames = frames > 0 ? frames : 1;
    animation.shown = shown;
}
