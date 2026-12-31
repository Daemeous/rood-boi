// Where each rood function may run (T1 W4: pc/docs/plans/2026-12-20-t1-host-off-the-game-thread.md section 11). Plugins'
// tick handlers and game-time timers move to a plugin thread that runs while the game runs its next field; this table says
// what each function of the API does there, as dev_rpc.c's rpc_methods says it for the RPC's methods:
//   immediate  it touches the plugin's own state (its store, its files, its handlers and timers), the Lua host's own
//              structures, or nothing: it runs on the thread that calls it (the plugin thread guards the host's
//              structures with their own lock)
//   read       it reads what the game thread writes (game memory, the host's game-side state, settings): served from the
//              view published at the cut (lua_view.cpp), with the plugin's own queued writes over it (read-your-writes)
//   write      it changes what the game thread reads, and its result is no more than its arguments checked: in a tick,
//              queued and applied at the next cut in the order the plugin made them (it returns true at once; a refusal
//              is the plugin's fault at the cut); it names the reads it changes, so a tick that reads one of them after
//              it has its queue applied first (read-your-writes)
//   game       the game thread only: a draw inside the host's draw callbacks (no draw is open in a tick), a call whose
//              result is the game's work now (combine, an effect, a selection), one that runs other plugins' code (emit,
//              registry changes and their events), a registration the game reads during its field (claims, pages,
//              windows), the developer RPC and restarts. From the plugin thread it runs at the next cut, and the tick
//              waits for it.
// A function missing here is unclassified: RPC lua {action "api"} lists it and lua_smoke fails on it. Unclassified and
// functions outside rood (print, require) run as immediate.
#include "rl_internal.h"

#include <cstring>
#include <map>
#include <set>

namespace rl {
namespace {
struct Entry {
    const char* name; /* "rood.game.ashley"; a name ending in ".*": everything below it */
    ApiClass cls;
    const char* shadows; /* a write's: the reads it changes, as name prefixes ("*": every read) */
};
#define I(name) { name, API_IMMEDIATE, "" }
#define R(name) { name, API_READ, "" }
#define W(name, shadows) { name, API_WRITE, shadows }
#define G(name) { name, API_GAME, "" }
const Entry TABLE[] = {
    // rood (lua_api_core.cpp, lua_events.cpp): the log; events and timers (the Lua host's lists); clocks (the game clock
    // moves at the cut, before the tick)
    I("rood.log"), I("rood.warn"), I("rood.error"), I("rood.on"), I("rood.off"), G("rood.emit"), I("rood.timer.after"),
    I("rood.timer.every"), I("rood.timer.cancel"), I("rood.clock.game"), I("rood.clock.seconds"), I("rood.clock.real"), I("rood.clock.budget"),
    // rood.registry (lua_registry.cpp): the C menus read it during the field; a change emits registry.changed
    R("rood.registry.get"), R("rood.registry.list"), R("rood.registry.kinds"), G("rood.registry.register"),
    G("rood.registry.remove"),
    // rood.storage (lua_storage.cpp): the plugin's own store and folders
    I("rood.storage.get"), I("rood.storage.set"), I("rood.storage.remove"), I("rood.storage.keys"), I("rood.storage.flush"),
    I("rood.storage.read"), I("rood.storage.read_data"), I("rood.storage.write_data"), I("rood.storage.list_data"),
    // rood.test (lua_test.cpp)
    I("rood.test.case"), I("rood.test.wait"), I("rood.test.eq"), I("rood.test.near"), I("rood.test.ok"),
    I("rood.test.raises"), I("rood.test.skip"),
    // capabilities (lua_caps.cpp): files in granted folders; the stubs refuse
    I("rood.fs.read"), I("rood.fs.exists"), I("rood.fs.list"), I("rood.fs.write"), I("rood.fs.remove"),
    I("rood.net.request"), I("rood.exec.run"), I("rood.memory.read"), I("rood.memory.write"), I("rood.flags.write"),
    I("rood.native.load"),
    // rood.plugins (lua_api_plugins.cpp)
    R("rood.plugins.list"), G("rood.plugins.set_enabled"),
    // rood.data (lua_api_data.cpp): the data layers the game reads
    R("rood.data.get"), R("rood.data.base"), R("rood.data.layers"), W("rood.data.patch", "rood.data."),
    // rood.battle (lua_api_battle.cpp): select and attack answer from the game's list as it is now
    R("rood.battle.targets"), R("rood.battle.state"), G("rood.battle.select"), G("rood.battle.attack"),
    G("rood.battle.begin_attack"), G("rood.battle.action_mode"),
    // rood.follow_camera (lua_api_follow_camera.cpp)
    W("rood.follow_camera.eye", "rood.follow_camera."), R("rood.follow_camera.eye_state"),
    // rood.effects (lua_api_effects.cpp): the renderer's primitives the game draws
    W("rood.effects.patch", ""), W("rood.effects.quads", ""), W("rood.effects.remove", ""), W("rood.effects.clear", ""),
    // rood.game (lua_api_game.cpp, lua_api_player.cpp, lua_api_photo.cpp, lua_api_menu_ext.cpp)
    R("rood.game.ashley"), R("rood.game.mode"), R("rood.game.room"), R("rood.game.first_person"), R("rood.game.menu"),
    R("rood.game.paused"), W("rood.game.pause", "rood.game.paused"), W("rood.game.resume", "rood.game.paused"),
    R("rood.game.status_timings"), R("rood.game.save_safe"),
    R("rood.game.status_rules"), R("rood.game.battle_ability_learning"), R("rood.game.break_art_learning"),
    R("rood.game.item_catalog"), R("rood.game.material_catalog"), R("rood.game.workshop_catalog"),
    R("rood.game.inventory"), R("rood.game.weapons"), R("rood.game.shields"), R("rood.game.armour"),
    R("rood.game.accessories"), R("rood.game.equipment"), R("rood.game.workshop"), R("rood.game.labels"),
    R("rood.game.craftable"), R("rood.game.storage"), R("rood.game.storage_counts"), G("rood.game.combine"),
    G("rood.game.combine_key"), G("rood.game.grip_fits"), G("rood.game.template"), G("rood.game.effect.check"),
    G("rood.game.effect.run"), G("rood.game.workshop_screen.*"),
    // rood.hud, rood.draw (lua_api_hud.cpp): the HUD pass reads the claims during the field; draws need its draw
    R("rood.hud.kinds"), R("rood.hud.honoured"), R("rood.hud.look"), R("rood.hud.look_data"), R("rood.hud.view"),
    W("rood.hud.notice", ""),
    G("rood.hud.claim"), G("rood.hud.release"), G("rood.hud.typography"), G("rood.draw.*"),
    // rood.imgui (lua_api_imgui.cpp), rood.dev (lua_dev_tools.cpp, lua_bench.cpp, lua_api_hud.cpp's moments)
    G("rood.imgui.*"), G("rood.dev.*"),
    // rood.menu (lua_api_menu.cpp): the Option pages' model; style with a table sets, without reads
    R("rood.menu.pages"), R("rood.menu.rows"), R("rood.menu.actions"), R("rood.menu.generation"), G("rood.menu.page"),
    G("rood.menu.action"), G("rood.menu.remove"), G("rood.menu.style"),
    // rood.settings (lua_api_settings.cpp): run is a System row's action; define registers a schema kind and loads
    // the plugin's settings.json; the change watchers are the Lua host's (polled at the cut)
    R("rood.settings.get"), R("rood.settings.list"), R("rood.settings.pages"), W("rood.settings.set", "*"),
    W("rood.settings.reset", "*"), G("rood.settings.run"), G("rood.settings.define"), I("rood.settings.on_change"),
    I("rood.settings.off_change"),
    // the photo mode's grants (lua_photo_*.cpp): begin and finish take and give back the view; capture's handler and
    // photo's done are called by the host
    R("rood.camera.get"), R("rood.camera.active"), G("rood.camera.begin"), G("rood.camera.finish"),
    W("rood.camera.set", "rood.camera."), W("rood.camera.orbit", "rood.camera."), W("rood.camera.move", "rood.camera."),
    R("rood.post.get"), R("rood.post.list"), R("rood.post.overrides"), W("rood.post.set", "rood.post."),
    W("rood.post.reset", "rood.post."), R("rood.ui.hidden"), W("rood.ui.hide", "rood.ui."), W("rood.ui.show", "rood.ui."),
    R("rood.input.state"), R("rood.input.captured"), G("rood.input.capture"), W("rood.input.release", "rood.input."),
    R("rood.capture.status"), G("rood.capture.photo"),
};
#undef I
#undef R
#undef W
#undef G

/* Every rood function seen in a plugin's state so far: its class (API_UNKNOWN: not in the table). */
std::map<std::string, int>& seen()
{
    static auto* names = new std::map<std::string, int>();
    return *names;
}

bool locked_view(lua_State* L, int idx)
{
    if (!lua_getmetatable(L, idx))
        return false;
    lua_getfield(L, -1, "__metatable");
    bool locked = lua_type(L, -1) == LUA_TSTRING && !std::strcmp(lua_tostring(L, -1), "locked");
    lua_pop(L, 1);
    if (locked) {
        lua_getfield(L, -1, "__index");
        lua_remove(L, -2); /* the view's table on top */
        if (lua_istable(L, -1))
            return true;
    }
    lua_pop(L, 1);
    return false;
}

void walk(lua_State* L, int table, const std::string& prefix, int depth)
{
    table = lua_absindex(L, table);
    lua_pushnil(L);
    while (lua_next(L, table)) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            std::string name = prefix + "." + lua_tostring(L, -2);
            if (lua_isfunction(L, -1)) {
                ApiClass cls = api_class(name);
                seen()[name] = cls;
                annotate(L, -1, cls, name);
            } else if (lua_istable(L, -1) && depth < 4) {
                if (locked_view(L, -1)) {
                    walk(L, -1, name, depth + 1);
                    lua_pop(L, 1);
                } else {
                    walk(L, -1, name, depth + 1);
                }
            }
        }
        lua_pop(L, 1);
    }
}
} // namespace

const char* api_class_name(int cls)
{
    switch (cls) {
    case API_IMMEDIATE:
        return "immediate";
    case API_READ:
        return "read";
    case API_WRITE:
        return "write";
    case API_GAME:
        return "game";
    default:
        return "unclassified";
    }
}

static const Entry* entry_of(const std::string& name)
{
    const Entry* below = nullptr;
    size_t below_len = 0;
    for (const Entry& e : TABLE) {
        size_t n = std::strlen(e.name);
        if (n > 2 && e.name[n - 1] == '*' && e.name[n - 2] == '.') {
            if (name.size() > n - 1 && name.compare(0, n - 1, e.name, n - 1) == 0 && n > below_len) {
                below = &e;
                below_len = n;
            }
        } else if (name == e.name) {
            return &e;
        }
    }
    return below;
}
ApiClass api_class(const std::string& name)
{
    const Entry* e = entry_of(name);
    return e ? e->cls : API_UNKNOWN;
}
const char* api_shadows(const std::string& name)
{
    const Entry* e = entry_of(name);
    return e ? e->shadows : "*";
}

void classify_rood(lua_State* L, int table) { walk(L, table, "rood", 0); }

std::string api_json()
{
    std::string out = "{\"functions\":{";
    std::map<std::string, int> counts;
    std::vector<std::string> unclassified;
    bool first = true;
    for (const auto& [name, cls] : seen()) {
        out += std::string(first ? "" : ",") + "\"" + name + "\":\"" + api_class_name(cls) + "\"";
        first = false;
        counts[api_class_name(cls)]++;
        if (cls == API_UNKNOWN)
            unclassified.push_back(name);
    }
    out += "},\"counts\":{";
    first = true;
    for (const auto& [cls, n] : counts) {
        out += std::string(first ? "" : ",") + "\"" + cls + "\":" + std::to_string(n);
        first = false;
    }
    out += "},\"unclassified\":[";
    for (size_t k = 0; k < unclassified.size(); k++)
        out += std::string(k ? "," : "") + "\"" + unclassified[k] + "\"";
    /* Table entries no state has shown (a stale entry, or a module this build or these grants leave out). */
    out += "],\"unseen\":[";
    first = true;
    for (const Entry& e : TABLE) {
        std::string name = e.name;
        bool found = false;
        if (name.size() > 2 && name.compare(name.size() - 2, 2, ".*") == 0) {
            std::string stem = name.substr(0, name.size() - 1);
            for (const auto& s : seen())
                found |= s.first.compare(0, stem.size(), stem) == 0;
        } else {
            found = seen().count(name) != 0;
        }
        if (!found) {
            out += std::string(first ? "" : ",") + "\"" + name + "\"";
            first = false;
        }
    }
    return out + "]," + view_json() + "}";
}

} // namespace rl
