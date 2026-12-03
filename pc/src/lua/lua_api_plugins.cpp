// rood.plugins (pc/docs/Extensions.md, "The Plugins page"): the plugin list for the Options > Plugins page, and the switch.
//   rood.plugins.list()               {{id, name, description, optional, enabled, state}, ...} every plugin found
//   rood.plugins.set_enabled(id, on)  settings.cfg's plugin_enabled (the normal settings save); the plugin loads or unloads at the next
//                                     safe point, no restart. Shipped plugins only (the Options page is one); the target must be optional.
// `optional` is the manifest's field of that name: true lists a plugin on the page and lets the player switch it; false keeps it off the
// page (rood.classic, rood.options and the like). Unsaid: true for the player's own plugins, false for the shipped ones.
#include "rl_internal.h"

namespace rl {
namespace {
void put(lua_State* L, const char* key, const std::string& value)
{
    lua_pushlstring(L, value.data(), value.size());
    lua_setfield(L, -2, key);
}

int api_list(lua_State* L)
{
    lua_newtable(L);
    lua_Integer n = 0;
    for (auto& up : all()) {
        Plugin* p = up.get();
        if (p->console || !p->manifest_ok)
            continue;
        lua_createtable(L, 0, 6);
        put(L, "id", p->id());
        put(L, "name", p->manifest.name.empty() ? p->id() : p->manifest.name);
        put(L, "description", p->manifest.description);
        lua_pushboolean(L, plugin_optional(p));
        lua_setfield(L, -2, "optional");
        lua_pushboolean(L, plugin_enabled(p));
        lua_setfield(L, -2, "enabled");
        put(L, "state", state_name(p->state));
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

int api_set_enabled(lua_State* L)
{
    const char* id = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TBOOLEAN);
    Plugin* caller = plugin_of(L);
    if (!caller->shipped)
        return luaL_error(L, "rood.plugins.set_enabled: only the shipped plugins (the Options page) switch plugins");
    Plugin* target = find(id);
    if (!target || target->console || !target->manifest_ok)
        return luaL_error(L, "rood.plugins.set_enabled: no plugin '%s'", id);
    if (!plugin_optional(target) || target == caller)
        return luaL_error(L, "rood.plugins.set_enabled: '%s' is not optional (manifest optional = true)", id);
    bool on = lua_toboolean(L, 2) != 0;
    if (plugin_enabled(target) != on)
        set_enabled(target->id(), on);
    return 0;
}

void open_plugins(lua_State* L, Plugin*)
{
    lua_newtable(L);
    set_cfunction(L, -1, "list", api_list);
    set_cfunction(L, -1, "set_enabled", api_set_enabled);
    lock_table(L);
    lua_setfield(L, -2, "plugins");
}

struct Register {
    Register() { api_openers().push_back(open_plugins); }
} register_plugins;
} // namespace
} // namespace rl
