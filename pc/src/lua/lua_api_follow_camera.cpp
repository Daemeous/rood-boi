// rood.follow_camera (pc/docs/Extensions.md "The follow camera's shoulder view"; design
// pc/docs/plans/2026-12-17-ots-camera-design.md): the host's follow camera (pc/src/camera_stick.c) as a plugin may shape it.
//   rood.follow_camera.shoulder(t)       the shoulder view: t = {engaged, aim, side, distance, height, pitch, look_ahead,
//                                        ease_in, ease_out, lag, orbit_yaw, orbit_pitch, recentre, radius, let_out,
//                                        lift, keep_body, fov, fov_fixed}: fov the lens drawn (vertical degrees at the game's
//                                        field lens; 0 the game's own; fov_fixed: an action's zoom not applied)
//                                        (camera_stick.h pc_camera_shoulder; fields left out keep their value); one plugin
//                                        owns it (released, eased back, when it unloads) -> true
//   rood.follow_camera.shoulder(false)   released: eases back to the player's camera (its owner only) -> true
//   rood.follow_camera.state()           {owner, weight, suspended, held, returning, yaw, orbit = {yaw, pitch}, drawn,
//                                        arm, wanted, hit, pulls, engages, returns, lens = {game, drawn}, ...}
// The camera's mechanics (easing, the stick's orbit, collision, what suspends it) are the host's; the plugin says when and
// where to look.
#include "rl_internal.h"
#include "camera_stick.h"
#include "light_prefabs.h"

#include <cstdio>
#include <cstring>
#include <string>

extern "C" {
void pc_camera_shoulder_set(const pc_camera_shoulder* settings) __attribute__((weak));
void pc_camera_shoulder_get(pc_camera_shoulder* out) __attribute__((weak));
int pc_camera_shoulder_json(char* out, int size) __attribute__((weak));
}

namespace rl {
namespace {
std::string owner; // the plugin that has the shoulder view ("" none)

struct Field {
    const char* key;
    float pc_camera_shoulder::* member;
    float lo, hi;
};
const Field FIELDS[] = {
    { "aim", &pc_camera_shoulder::aim, -100000, 100000 },
    { "side", &pc_camera_shoulder::side, -1000, 1000 },
    { "distance", &pc_camera_shoulder::distance, 50, 4000 },
    { "height", &pc_camera_shoulder::height, -500, 1000 },
    { "pitch", &pc_camera_shoulder::pitch, -40, 80 },
    { "look_ahead", &pc_camera_shoulder::look_ahead, 0, 8000 },
    { "ease_in", &pc_camera_shoulder::ease_in, 0, 5 },
    { "ease_out", &pc_camera_shoulder::ease_out, 0, 5 },
    { "lag", &pc_camera_shoulder::lag, 0, 5 },
    { "orbit_yaw", &pc_camera_shoulder::orbit_yaw, 0, 180 },
    { "orbit_pitch", &pc_camera_shoulder::orbit_pitch, 0, 80 },
    { "recentre", &pc_camera_shoulder::recentre, 0, 30 },
    { "radius", &pc_camera_shoulder::radius, 0, 300 },
    { "let_out", &pc_camera_shoulder::let_out, 1, 20000 },
    { "lift", &pc_camera_shoulder::lift, 0, 80 },
    { "fov", &pc_camera_shoulder::fov, 0, 150 },
};

void release()
{
    owner.clear();
    if (!pc_camera_shoulder_get || !pc_camera_shoulder_set)
        return;
    pc_camera_shoulder c;
    pc_camera_shoulder_get(&c);
    c.engaged = 0; // the host eases back with the settings it has
    pc_camera_shoulder_set(&c);
}

int api_shoulder(lua_State* L)
{
    Plugin* p = plugin_of(L);
    if (!lua_toboolean(L, 1)) {
        if (owner.empty() || owner == p->id())
            release();
        lua_pushboolean(L, 1);
        return 1;
    }
    luaL_checktype(L, 1, LUA_TTABLE);
    if (!owner.empty() && owner != p->id())
        return luaL_error(L, "rood.follow_camera.shoulder: owned by %s", owner.c_str());
    if (!pc_camera_shoulder_get || !pc_camera_shoulder_set) {
        lua_pushnil(L);
        lua_pushstring(L, "no follow camera");
        return 2;
    }
    pc_camera_shoulder c;
    pc_camera_shoulder_get(&c);
    if (owner.empty()) { // a new owner starts from the host's defaults, not another plugin's leftovers
        int engaged = c.engaged;
        pc_camera_shoulder_set(nullptr);
        pc_camera_shoulder_get(&c);
        c.engaged = engaged;
    }
    for (const Field& f : FIELDS) {
        lua_getfield(L, 1, f.key);
        if (!lua_isnil(L, -1)) {
            if (!lua_isnumber(L, -1))
                return luaL_error(L, "rood.follow_camera.shoulder: %s is a number", f.key);
            double v = lua_tonumber(L, -1);
            if (!(v >= f.lo && v <= f.hi)) {
                char text[160];
                std::snprintf(text, sizeof text, "rood.follow_camera.shoulder: %s is %g..%g, not %g", f.key, f.lo, f.hi, v);
                return luaL_error(L, "%s", text);
            }
            c.*f.member = (float)v;
        }
        lua_pop(L, 1);
    }
    lua_getfield(L, 1, "engaged");
    if (!lua_isnil(L, -1))
        c.engaged = lua_toboolean(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, 1, "fov_fixed");
    if (!lua_isnil(L, -1))
        c.fov_fixed = lua_toboolean(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, 1, "keep_body");
    if (!lua_isnil(L, -1))
        c.keep_body = lua_toboolean(L, -1);
    lua_pop(L, 1);
    owner = p->id();
    pc_camera_shoulder_set(&c);
    lua_pushboolean(L, 1);
    return 1;
}

int api_state(lua_State* L)
{
    char json[2048];
    if (!pc_camera_shoulder_json || pc_camera_shoulder_json(json, sizeof json) <= 0) {
        lua_pushnil(L);
        return 1;
    }
    prefab::Json j;
    if (!prefab::json_parse(json, j, nullptr)) {
        lua_pushnil(L);
        return 1;
    }
    Value v = from_json(j);
    if (!owner.empty())
        v.set("owner", Value::str(owner));
    push(L, v);
    return 1;
}

void open_follow_camera(lua_State* L, Plugin*)
{
    lua_newtable(L);
    set_cfunction(L, -1, "shoulder", api_shoulder);
    set_cfunction(L, -1, "state", api_state);
    lock_table(L);
    lua_setfield(L, -2, "follow_camera");
}

void drop_owner(Plugin* p)
{
    if (!owner.empty() && owner == p->id())
        release();
}

struct Register {
    Register()
    {
        api_openers().push_back(open_follow_camera);
        unload_hooks().push_back(drop_owner);
    }
} register_follow_camera;
} // namespace
} // namespace rl
