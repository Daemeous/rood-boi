// rood.data (pc/docs/Extensions.md "Data layers"): the data layer engine (pc/src/data_layers.cpp) for plugins.
//   rood.data.get(path)          the effective document (play) as a read-only table, or nil, reason
//   rood.data.base(path)         the base document alone (the content tree), or nil, reason
//   rood.data.patch(path, tbl)   adds a dynamic patch owned by this plugin (applied right after its data/ layer);
//                                dropped when the plugin unloads -> true
//   rood.data.layers(path)       {{layer=, state="applied"|"skipped"|"absent", reason=}, ...}, lowest first
// Game side: not in lua_probe.
#include "rl_internal.h"
#include "data_layers.h"
#include "light_prefabs.h"

#include <cmath>
#include <string>

namespace rl {
namespace {

/* A document as nested read-only tables (arrays 1-based). */
void push_locked(lua_State* L, const prefab::Json& v)
{
    switch (v.type) {
    case prefab::Json::Null:
        lua_pushnil(L);
        return;
    case prefab::Json::Bool:
        lua_pushboolean(L, v.boolean);
        return;
    case prefab::Json::Number:
    {
        lua_Integer n = 0; /* a whole number in lua_Integer's range is an integer; anything else (1e300) a float */
        if (std::floor(v.number) == v.number && lua_numbertointeger(v.number, &n))
            lua_pushinteger(L, n);
        else
            lua_pushnumber(L, v.number);
        return;
    }
    case prefab::Json::String:
        lua_pushlstring(L, v.string.data(), v.string.size());
        return;
    case prefab::Json::Array:
        lua_createtable(L, (int)v.items.size(), 0);
        for (size_t i = 0; i < v.items.size(); ++i) {
            push_locked(L, v.items[i]);
            lua_rawseti(L, -2, (lua_Integer)i + 1);
        }
        lock_table(L);
        return;
    case prefab::Json::Object:
        lua_createtable(L, 0, (int)v.members.size());
        for (const auto& [key, member] : v.members) {
            push_locked(L, member);
            lua_setfield(L, -2, key.c_str());
        }
        lock_table(L);
        return;
    }
}

int fail(lua_State* L, const std::string& why)
{
    lua_pushnil(L);
    lua_pushlstring(L, why.data(), why.size());
    return 2;
}

int api_get(lua_State* L)
{
    const std::string path = luaL_checkstring(L, 1);
    data::Effective eff;
    std::string error;
    if (!data::effective(path, data::Context::Play, &eff, &error))
        return fail(L, error);
    push_locked(L, eff.doc);
    return 1;
}

int api_base(lua_State* L)
{
    const std::string path = luaL_checkstring(L, 1);
    prefab::Json doc;
    std::string error;
    if (!data::base(path, &doc, &error))
        return fail(L, error);
    push_locked(L, doc);
    return 1;
}

int api_patch(lua_State* L)
{
    Plugin* p = plugin_of(L);
    const std::string path = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    const std::string text = to_json(Value::from_lua(L, 2));
    prefab::Json patch;
    std::string error;
    if (!prefab::json_parse(text.c_str(), patch, &error))
        return luaL_error(L, "rood.data.patch: %s", error.c_str());
    if (!data::add_dynamic(p->id(), path, patch, &error))
        return luaL_error(L, "rood.data.patch: %s", error.c_str());
    lua_pushboolean(L, 1);
    return 1;
}

int api_layers(lua_State* L)
{
    const std::string path = luaL_checkstring(L, 1);
    std::string error;
    if (!data::valid_path(path, &error))
        return fail(L, error);
    const std::vector<data::LayerState> states = data::layer_states(path, data::Context::Play);
    lua_createtable(L, (int)states.size(), 0);
    for (size_t i = 0; i < states.size(); ++i) {
        lua_createtable(L, 0, 3);
        lua_pushstring(L, states[i].layer.c_str());
        lua_setfield(L, -2, "layer");
        lua_pushstring(L, states[i].state.c_str());
        lua_setfield(L, -2, "state");
        lua_pushstring(L, states[i].reason.c_str());
        lua_setfield(L, -2, "reason");
        lua_rawseti(L, -2, (lua_Integer)i + 1);
    }
    return 1;
}

void open_data(lua_State* L, Plugin*)
{
    lua_newtable(L);
    set_cfunction(L, -1, "get", api_get);
    set_cfunction(L, -1, "base", api_base);
    set_cfunction(L, -1, "patch", api_patch);
    set_cfunction(L, -1, "layers", api_layers);
    lock_table(L);
    lua_setfield(L, -2, "data");
}

void drop_patches(Plugin* p)
{
    data::drop_dynamic(p->id());
}

struct Register {
    Register()
    {
        api_openers().push_back(open_data);
        unload_hooks().push_back(drop_patches);
    }
} register_data;
} // namespace
} // namespace rl
