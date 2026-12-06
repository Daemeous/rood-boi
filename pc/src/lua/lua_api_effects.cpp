// rood.effects: the renderer's effect primitives for plugins (pc/docs/plans/2026-12-05-t24-effects.md, draw_items.h "pc_lua_patch").
// A plugin hands over world points once; the game projects them through the battle camera every frame and draws them as one item
// each, in the ordering table the game's own effects use (so they sort with them). Battle only; nothing is saved.
//   rood.effects.patch(id, {points = {{x, y, z}, ...}, rows =, cols =, wrap =, flat =, tpage =, clut =, depth_add =,
//                           rgb = 0xBBGGRR | {per row}, uv = {u0, uw, v0, vh}})
//   rood.effects.quads(id, {tpage =, clut =, textured =, quads = {{points = {p1, p2, p3, p4}, rgb = 0xBBGGRR,
//                           uv = {u0, v0, u1, v1}}, ...}})
//   rood.effects.remove(id)   rood.effects.clear()      (a plugin's own: all go at its unload)
#include "rl_internal.h"
#include "draw_items.h"

#include <cstring>
#include <string>
#include <vector>

// The game build links the renderer's side (draw_items.c); the Lua probes do not: weak, so the calls answer false there.
extern "C" {
int pc_prim_lua_patch(const char* id, const pc_lua_patch* p) __attribute__((weak));
int pc_prim_lua_quads(const char* id, const pc_lua_quads* q) __attribute__((weak));
void pc_prim_lua_remove(const char* id) __attribute__((weak));
void pc_prim_lua_remove_prefix(const char* prefix) __attribute__((weak));
}

namespace rl {
namespace {
std::string owned(lua_State* L, const char* id)
{
    Plugin* p = plugin_of(L);
    return (p ? p->id() : std::string("?")) + "/" + id;
}

int field_int(lua_State* L, int t, const char* key, int def)
{
    lua_getfield(L, t, key);
    int v = lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) : def;
    lua_pop(L, 1);
    return v;
}

// A point {x, y, z} or {x =, y =, z =} at the table on top of the stack's index `t`.
bool point(lua_State* L, int t, short* out)
{
    if (lua_type(L, t) != LUA_TTABLE)
        return false;
    for (int k = 0; k < 3; ++k) {
        lua_rawgeti(L, t, k + 1);
        if (!lua_isnumber(L, -1)) {
            lua_pop(L, 1);
            lua_getfield(L, t, k == 0 ? "x" : k == 1 ? "y" : "z");
        }
        if (!lua_isnumber(L, -1)) {
            lua_pop(L, 1);
            return false;
        }
        out[k] = (short)lua_tointeger(L, -1);
        lua_pop(L, 1);
    }
    return true;
}

bool points(lua_State* L, int t, std::vector<short>& out, size_t want)
{
    if (lua_type(L, t) != LUA_TTABLE || (size_t)lua_rawlen(L, t) != want)
        return false;
    for (size_t i = 0; i < want; ++i) {
        lua_rawgeti(L, t, (int)i + 1);
        short p3[3];
        bool ok = point(L, lua_gettop(L), p3);
        lua_pop(L, 1);
        if (!ok)
            return false;
        out.insert(out.end(), p3, p3 + 3);
    }
    return true;
}

int api_patch(lua_State* L)
{
    const char* id = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    int rows = field_int(L, 2, "rows", 0), cols = field_int(L, 2, "cols", 0);
    if (rows < 2 || rows > 9 || cols < 2 || cols > 16)
        return luaL_error(L, "rood.effects.patch: rows must be 2..9 and cols 2..16");
    std::vector<short> world;
    lua_getfield(L, 2, "points");
    bool ok = points(L, lua_gettop(L), world, (size_t)rows * cols);
    lua_pop(L, 1);
    if (!ok)
        return luaL_error(L, "rood.effects.patch: points must be rows * cols {x, y, z} entries");
    int row_rgb[9] = { 0x808080 };
    lua_getfield(L, 2, "rgb");
    if (lua_isnumber(L, -1)) {
        for (int& c : row_rgb)
            c = (int)lua_tointeger(L, -1);
    } else if (lua_type(L, -1) == LUA_TTABLE) {
        for (int k = 0; k < rows; ++k) {
            lua_rawgeti(L, -1, k + 1);
            row_rgb[k] = lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) : 0x808080;
            lua_pop(L, 1);
        }
    } else {
        for (int& c : row_rgb)
            c = 0x808080;
    }
    lua_pop(L, 1);
    int uv[4] = { 0, 0, 0, 0 };
    lua_getfield(L, 2, "uv");
    if (lua_type(L, -1) == LUA_TTABLE)
        for (int k = 0; k < 4; ++k) {
            lua_rawgeti(L, -1, k + 1);
            uv[k] = (int)lua_tointeger(L, -1);
            lua_pop(L, 1);
        }
    lua_pop(L, 1);
    lua_getfield(L, 2, "flat");
    int flat = lua_toboolean(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, 2, "wrap");
    int wrap = lua_toboolean(L, -1);
    lua_pop(L, 1);
    pc_lua_patch p;
    memset(&p, 0, sizeof p);
    p.rows = rows, p.cols = cols, p.wrap = wrap, p.flat = flat, p.tpage = field_int(L, 2, "tpage", 0), p.clut = field_int(L, 2, "clut", 0);
    p.depth_add = field_int(L, 2, "depth_add", 0), p.row_rgb = row_rgb;
    p.u0 = uv[0], p.uw = uv[1], p.v0 = uv[2], p.vh = uv[3];
    p.world = (const short(*)[3])world.data();
    std::string key = owned(L, id);
    lua_pushboolean(L, pc_prim_lua_patch && pc_prim_lua_patch(key.c_str(), &p));
    return 1;
}

int api_quads(lua_State* L)
{
    const char* id = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    lua_getfield(L, 2, "quads");
    if (lua_type(L, -1) != LUA_TTABLE || lua_rawlen(L, -1) < 1 || lua_rawlen(L, -1) > 64)
        return luaL_error(L, "rood.effects.quads: quads must be a list of 1..64 quads");
    int n = (int)lua_rawlen(L, -1), quads_at = lua_gettop(L);
    std::vector<short> world;
    std::vector<unsigned char> uv;
    std::vector<int> rgb;
    for (int i = 0; i < n; ++i) {
        lua_rawgeti(L, quads_at, i + 1);
        int q = lua_gettop(L);
        luaL_checktype(L, q, LUA_TTABLE);
        lua_getfield(L, q, "points");
        bool ok = points(L, lua_gettop(L), world, 4);
        lua_pop(L, 1);
        if (!ok)
            return luaL_error(L, "rood.effects.quads: quad %d needs four {x, y, z} points", i + 1);
        lua_getfield(L, q, "rgb");
        rgb.push_back(lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) : 0x808080);
        lua_pop(L, 1);
        unsigned char t[4] = { 0, 0, 0, 0 };
        lua_getfield(L, q, "uv");
        if (lua_type(L, -1) == LUA_TTABLE)
            for (int k = 0; k < 4; ++k) {
                lua_rawgeti(L, -1, k + 1);
                t[k] = (unsigned char)lua_tointeger(L, -1);
                lua_pop(L, 1);
            }
        lua_pop(L, 1);
        uv.insert(uv.end(), t, t + 4);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    lua_getfield(L, 2, "textured");
    int textured = lua_toboolean(L, -1);
    lua_pop(L, 1);
    pc_lua_quads q;
    memset(&q, 0, sizeof q);
    q.count = n, q.tpage = field_int(L, 2, "tpage", 0), q.clut = field_int(L, 2, "clut", 0), q.textured = textured;
    q.world = (const short(*)[3])world.data();
    q.uv = (const unsigned char(*)[4])uv.data();
    q.rgb = rgb.data();
    std::string key = owned(L, id);
    lua_pushboolean(L, pc_prim_lua_quads && pc_prim_lua_quads(key.c_str(), &q));
    return 1;
}

int api_remove(lua_State* L)
{
    std::string key = owned(L, luaL_checkstring(L, 1));
    if (pc_prim_lua_remove)
        pc_prim_lua_remove(key.c_str());
    return 0;
}

int api_clear(lua_State* L)
{
    std::string key = owned(L, "");
    if (pc_prim_lua_remove_prefix)
        pc_prim_lua_remove_prefix(key.c_str());
    return 0;
}

void open_effects(lua_State* L, Plugin*)
{
    lua_newtable(L);
    set_cfunction(L, -1, "patch", api_patch);
    set_cfunction(L, -1, "quads", api_quads);
    set_cfunction(L, -1, "remove", api_remove);
    set_cfunction(L, -1, "clear", api_clear);
    lock_table(L);
    lua_setfield(L, -2, "effects");
}

void drop_effects(Plugin* p)
{
    std::string prefix = p->id() + "/";
    if (pc_prim_lua_remove_prefix)
        pc_prim_lua_remove_prefix(prefix.c_str());
}

struct Register {
    Register()
    {
        api_openers().push_back(open_effects);
        unload_hooks().push_back(drop_effects);
    }
} register_effects;
} // namespace
} // namespace rl
