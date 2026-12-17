// rood.battle (pc/docs/Extensions.md "Battle targeting"; design pc/docs/plans/2026-12-14-targeting-plugin-design.md):
// the game's target list for any plugin, which reads it and picks or attacks with an entry through the game's own
// selection and commit (pc/src/battle_targeting.c). The game decides what is listed, the hit chances and the attack.
//   rood.battle.targets()        nil while no list is open, else {{index, actor, limb, hit, angle, distance, enemy}, ...}
//                                in list order (index 1-based; actor nil for an entry that is not an actor; limb nil for
//                                the body; hit the screen's percentage; angle the signed turn from Ashley's facing to
//                                the entry's actor in degrees; distance on the floor in world units)
//   rood.battle.state()          nil, or {count, action, hidden, selected, direct, sides} of the open list (selected
//                                as the list opens: the game's default target; sides {self, ally, enemy, neutral}:
//                                who the action may aim at, the game's own rule for who is listed)
//   rood.battle.select(i)        highlight entry i (as the d-pad would) -> bool
//   rood.battle.attack(i)        confirm with entry i (as ○ would) -> bool
//   rood.battle.begin_attack()   start the ○ attack's selection with its screen hidden -> bool (asked)
//   rood.battle.last_target()    nil, or {actor, limb, angle, distance, enemy}: the actor the last confirmed selection
//                                struck while it stands, its turn from Ashley's facing (degrees) and distance now
//   rood.battle.action_mode(t)   {hold = seconds} on, false off: ○ tapped is the hidden selection, held the screen;
//                                one plugin owns it (off when it unloads); no argument: {on, hold, owner}
//   event battle.targets         {count, action, hidden, direct}: a list is ready (the screen opens, or the hidden one)
#include "rl_internal.h"
#include "battle_targeting.h"

#include <string>

// The battle build links the game's side (battle_targeting.c); the Lua probes do not: weak, so the list is never open there.
extern "C" {
int pc_battle_targets(pc_battle_target* out, int max) __attribute__((weak));
int pc_battle_target_info(int* action, int* hidden, int* selected, int* direct) __attribute__((weak));
int pc_battle_last_target(pc_battle_target* out) __attribute__((weak));
int pc_battle_target_sides(void) __attribute__((weak));
int pc_battle_target_select(int index) __attribute__((weak));
int pc_battle_target_attack(int index) __attribute__((weak));
int pc_battle_begin_attack(void) __attribute__((weak));
void pc_battle_action_mode(int on, double hold) __attribute__((weak));
int pc_battle_action_mode_state(double* hold) __attribute__((weak));
void pc_battle_set_targets_sink(pc_battle_targets_sink sink) __attribute__((weak));
}

namespace rl {
namespace {
std::string mode_owner; // the plugin whose action mode is on ("" none)

void set_int(lua_State* L, const char* k, lua_Integer v)
{
    lua_pushinteger(L, v);
    lua_setfield(L, -2, k);
}

int api_targets(lua_State* L)
{
    pc_battle_target list[24];
    int n = pc_battle_targets ? pc_battle_targets(list, 24) : -1;
    if (n < 0) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, n, 0);
    for (int i = 0; i < n; ++i) {
        const pc_battle_target& t = list[i];
        lua_createtable(L, 0, 7);
        set_int(L, "index", t.index + 1);
        if (t.actor >= 0)
            set_int(L, "actor", t.actor);
        if (t.limb >= 0)
            set_int(L, "limb", t.limb);
        set_int(L, "hit", t.hit);
        lua_pushnumber(L, t.angle * 360.0 / 4096.0);
        lua_setfield(L, -2, "angle");
        set_int(L, "distance", t.distance);
        lua_pushboolean(L, t.enemy);
        lua_setfield(L, -2, "enemy");
        lock_table(L);
        lua_rawseti(L, -2, i + 1);
    }
    lock_table(L);
    return 1;
}

int api_last_target(lua_State* L)
{
    pc_battle_target t;
    if (!pc_battle_last_target || !pc_battle_last_target(&t)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 5);
    set_int(L, "actor", t.actor);
    if (t.limb >= 0)
        set_int(L, "limb", t.limb);
    lua_pushnumber(L, t.angle * 360.0 / 4096.0);
    lua_setfield(L, -2, "angle");
    set_int(L, "distance", t.distance);
    lua_pushboolean(L, t.enemy);
    lua_setfield(L, -2, "enemy");
    lock_table(L);
    return 1;
}

int api_state(lua_State* L)
{
    int action = 0, hidden = 0, selected = -1, direct = 0;
    pc_battle_target list[24];
    int n = pc_battle_targets ? pc_battle_targets(list, 24) : -1;
    if (n < 0 || !pc_battle_target_info || !pc_battle_target_info(&action, &hidden, &selected, &direct)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 6);
    set_int(L, "count", n);
    set_int(L, "action", action);
    lua_pushboolean(L, hidden);
    lua_setfield(L, -2, "hidden");
    if (selected >= 0)
        set_int(L, "selected", selected + 1);
    lua_pushboolean(L, direct);
    lua_setfield(L, -2, "direct");
    const int sides = pc_battle_target_sides ? pc_battle_target_sides() : 0;
    lua_createtable(L, 0, 4);
    static const struct {
        const char* name;
        int bit;
    } SIDES[] = { { "self", PC_BATTLE_SIDE_SELF }, { "ally", PC_BATTLE_SIDE_ALLY }, { "enemy", PC_BATTLE_SIDE_ENEMY },
        { "neutral", PC_BATTLE_SIDE_NEUTRAL } };
    for (const auto& side : SIDES) {
        lua_pushboolean(L, (sides & side.bit) != 0);
        lua_setfield(L, -2, side.name);
    }
    lock_table(L);
    lua_setfield(L, -2, "sides");
    lock_table(L);
    return 1;
}

int api_select(lua_State* L)
{
    lua_Integer i = luaL_checkinteger(L, 1);
    lua_pushboolean(L, pc_battle_target_select && i >= 1 && i <= 24 && pc_battle_target_select((int)i - 1));
    return 1;
}

int api_attack(lua_State* L)
{
    lua_Integer i = luaL_checkinteger(L, 1);
    lua_pushboolean(L, pc_battle_target_attack && i >= 1 && i <= 24 && pc_battle_target_attack((int)i - 1));
    return 1;
}

int api_begin_attack(lua_State* L)
{
    lua_pushboolean(L, pc_battle_begin_attack && pc_battle_begin_attack());
    return 1;
}

int api_action_mode(lua_State* L)
{
    Plugin* p = plugin_of(L);
    if (lua_isnone(L, 1)) {
        double hold = 0;
        int on = pc_battle_action_mode_state ? pc_battle_action_mode_state(&hold) : 0;
        lua_createtable(L, 0, 3);
        lua_pushboolean(L, on);
        lua_setfield(L, -2, "on");
        lua_pushnumber(L, hold);
        lua_setfield(L, -2, "hold");
        if (on && !mode_owner.empty()) {
            lua_pushstring(L, mode_owner.c_str());
            lua_setfield(L, -2, "owner");
        }
        return 1;
    }
    if (!lua_toboolean(L, 1)) { // false / nil: off (only its owner turns it off)
        if (mode_owner.empty() || mode_owner == p->id()) {
            mode_owner.clear();
            if (pc_battle_action_mode)
                pc_battle_action_mode(0, -1);
        }
        lua_pushboolean(L, 1);
        return 1;
    }
    luaL_checktype(L, 1, LUA_TTABLE);
    if (!mode_owner.empty() && mode_owner != p->id())
        return luaL_error(L, "rood.battle.action_mode: owned by %s", mode_owner.c_str());
    lua_getfield(L, 1, "hold");
    double hold = luaL_optnumber(L, -1, -1);
    lua_pop(L, 1);
    if (hold != -1 && (hold < 0 || hold > 5))
        return luaL_error(L, "rood.battle.action_mode: hold is 0..5 seconds, not %f", hold);
    mode_owner = p->id();
    if (pc_battle_action_mode)
        pc_battle_action_mode(1, hold);
    lua_pushboolean(L, 1);
    return 1;
}

// The game's list is ready (battle_targeting.c, inside the battle's frame): the core event to every plugin.
void targets_ready(int count, int action, int hidden, int direct)
{
    if (!initialized())
        return;
    Value v = Value::new_table();
    v.set("count", Value::integer(count));
    v.set("action", Value::integer(action));
    v.set("hidden", Value::boolean(hidden != 0));
    v.set("direct", Value::boolean(direct != 0));
    emit("battle.targets", v);
}

void drop_mode(Plugin* p)
{
    if (!mode_owner.empty() && mode_owner == p->id()) {
        mode_owner.clear();
        if (pc_battle_action_mode)
            pc_battle_action_mode(0, -1);
    }
}

void open_battle(lua_State* L, Plugin*)
{
    lua_newtable(L);
    set_cfunction(L, -1, "targets", api_targets);
    set_cfunction(L, -1, "state", api_state);
    set_cfunction(L, -1, "select", api_select);
    set_cfunction(L, -1, "attack", api_attack);
    set_cfunction(L, -1, "begin_attack", api_begin_attack);
    set_cfunction(L, -1, "action_mode", api_action_mode);
    set_cfunction(L, -1, "last_target", api_last_target);
    lock_table(L);
    lua_setfield(L, -2, "battle");
}

struct Register {
    Register()
    {
        api_openers().push_back(open_battle);
        unload_hooks().push_back(drop_mode);
        if (pc_battle_set_targets_sink)
            pc_battle_set_targets_sink(targets_ready);
    }
} register_battle;
} // namespace
} // namespace rl
