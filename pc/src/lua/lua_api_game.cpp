// rood.game (pc/docs/Extensions.md "Queries"; plan
// pc/docs/plans/2026-10-18-lua-visible-layer.md, binding layer 3): read-only
// game state as Lua tables, for logic and for draw functions.
//   rood.game.ashley()        nil, or {hp, max_hp, mp, max_mp, risk, str, int, agl,
//                             position = {x, y, z}, facing, battle, statuses = {{name,
//                             buff, seconds}, ...}}
//   rood.game.mode()          "title", "attract", "cutscene", "menu", "battle", "field",
//                             or "none" (no room: loading, another overlay)
//   rood.game.room()          nil, or {zone, room, area, name}
//   rood.game.first_person()  boolean
//   rood.game.menu()          nil (no menu frame), or the classic menus' model (classic/menu_model.h; plan
//                             2026-10-20-classic-ui-in-lua.md §2.3): {menu, screen, loaded, submenu, hidden,
//                             rows = {{id, state, x, y, w, background, target_x, target_y, selected,
//                             unselectable, invert, scrollable, gradient, anim, button, icon, outset, material,
//                             color, count, max, page, text, glyphs = {codes}, sub}, ...} (live rows, by id),
//                             cursor = {row, page, sub_menu, row_info, rows, list_open, list_row, row_offset,
//                             memory_row, memory_page}, command, command_next, fade, fade_in, info (text box 7,
//                             nil while it is down)}
//   rood.game.save_safe()     ok, code: whether the field (the one a menu is open over) can be saved now, else why not
//                             (save_safe.h: "hostile", "room_state", ...; "no_room" without the battle build)
//   rood.game.paused()        the photo mode's pause holds (or is asked for); pause() and
//                             resume() with the game.pause grant (lua_api_photo.cpp)
//   rood.game.inventory(), weapons(), shields(), armour(), accessories(), equipment(),
//   workshop(), labels(), combine(a, b), craftable()   the player state (lua_api_player.cpp)
// The game's records are copied (hud/query_bridge.c) at most once per game vsync, on
// the first query; each plugin gets one read-only table per query per vsync (the
// same table until the next vsync: compare with ==, no churn in a draw function).
#include "rl_internal.h"
#include "status_catalog.h"
#include "item_catalog.h"
#include "material_catalog.h"
#include "workshop_catalog.h"
#include "../save_safe.h"
#include "hud/game_query.h"
#include "classic/menu_model.h"

#include <cstring>

extern "C" int pc_game_phase __attribute__((weak));          // boot_runtime.c: 1 title, 2 attract demo
extern "C" int pc_ui_menu_active(void) __attribute__((weak)); // ui/menu_bridge.c: the modern menus
extern "C" int pc_menu_model_fill(pc_menu_model*) __attribute__((weak)); // classic/menu_model.c (battle builds)
extern "C" const char* pc_menu_model_state_name(int) __attribute__((weak));

// The catalogs live in status_catalog.cpp, which the Lua probes do not link: weak, nil when absent.
void pc_status_catalog_push_lua(struct lua_State*) __attribute__((weak));
void pc_status_rules_push_lua(struct lua_State*) __attribute__((weak));
void pc_break_art_learning_push_lua(struct lua_State*) __attribute__((weak));
void pc_battle_ability_learning_push_lua(struct lua_State*) __attribute__((weak));
void pc_material_catalog_push_lua(struct lua_State*) __attribute__((weak));
void pc_workshop_catalog_push_lua(struct lua_State*) __attribute__((weak));
void pc_item_catalog_push_lua(struct lua_State*, const char*) __attribute__((weak));

namespace rl {
namespace {
pc_game_query state;
unsigned long long ticks = 1; // query generations (a tick hook moves it on)
unsigned long long filled;    // the generation `state` holds
struct Names {
    int zone = -1, room = -1;
    bool found = false;
    char area[64] = "", name[96] = "";
} names;

const pc_game_query& now()
{
    if (filled != ticks) {
        if (pc_game_query_fill)
            pc_game_query_fill(&state);
        else {
            std::memset(&state, 0, sizeof state);
            state.zone = state.room = -1;
        }
        filled = ticks;
    }
    return state;
}

void set_int(lua_State* L, const char* k, lua_Integer v)
{
    lua_pushinteger(L, v);
    lua_setfield(L, -2, k);
}
void set_str(lua_State* L, const char* k, const char* v)
{
    lua_pushstring(L, v);
    lua_setfield(L, -2, k);
}
void set_bool(lua_State* L, const char* k, bool v)
{
    lua_pushboolean(L, v);
    lua_setfield(L, -2, k);
}

// This vsync's table for `key` on top (true), or false with nothing pushed: made by
// build() (which leaves a table, or nil, on top) once per vsync, read-only, kept in the
// plugin's registry.
bool cached(lua_State* L, const char* key)
{
    lua_getfield(L, LUA_REGISTRYINDEX, key);
    if (lua_istable(L, -1)) {
        lua_rawgeti(L, -1, 1);
        bool fresh = (unsigned long long)lua_tointeger(L, -1) == ticks;
        lua_pop(L, 1);
        if (fresh) {
            lua_rawgeti(L, -1, 2);
            lua_remove(L, -2);
            return true;
        }
    }
    lua_pop(L, 1);
    return false;
}
void keep(lua_State* L, const char* key)
{
    lua_createtable(L, 2, 0);
    lua_pushinteger(L, (lua_Integer)ticks);
    lua_rawseti(L, -2, 1);
    lua_pushvalue(L, -2);
    lua_rawseti(L, -2, 2);
    lua_setfield(L, LUA_REGISTRYINDEX, key);
}

int api_ashley(lua_State* L)
{
    if (cached(L, "rood.game.ashley"))
        return 1;
    const pc_game_query& s = now();
    if (!s.ashley) {
        lua_pushnil(L);
    } else {
        lua_createtable(L, 0, 14);
        set_int(L, "hp", s.hp);
        set_int(L, "max_hp", s.max_hp);
        set_int(L, "mp", s.mp);
        set_int(L, "max_mp", s.max_mp);
        set_int(L, "risk", s.risk);
        set_int(L, "str", s.str);
        set_int(L, "int", s.intel);
        set_int(L, "agl", s.agl);
        set_int(L, "facing", s.facing);
        set_bool(L, "battle", s.battle != 0);
        lua_createtable(L, 0, 3);
        set_int(L, "x", s.x);
        set_int(L, "y", s.y);
        set_int(L, "z", s.z);
        lock_table(L);
        lua_setfield(L, -2, "position");
        lua_createtable(L, s.status_count, 0);
        for (int i = 0; i < s.status_count && i < PC_GAME_STATUSES; ++i) {
            lua_createtable(L, 0, 3);
            set_str(L, "name", s.statuses[i].name);
            set_bool(L, "buff", s.statuses[i].buff != 0);
            set_int(L, "seconds", s.statuses[i].seconds);
            lock_table(L);
            lua_rawseti(L, -2, i + 1);
        }
        lock_table(L);
        lua_setfield(L, -2, "statuses");
        lock_table(L);
    }
    keep(L, "rood.game.ashley");
    return 1;
}

const char* mode_of(const pc_game_query& s)
{
    if (&pc_game_phase && pc_game_phase == 1)
        return "title";
    if (&pc_game_phase && pc_game_phase == 2)
        return "attract";
    if (!s.field)
        return "none";
    if (s.event)
        return "cutscene";
    if (s.menu || (pc_ui_menu_active && pc_ui_menu_active()))
        return "menu";
    return s.ashley && s.battle ? "battle" : "field";
}

int api_mode(lua_State* L)
{
    lua_pushstring(L, mode_of(now()));
    return 1;
}

int api_room(lua_State* L)
{
    if (cached(L, "rood.game.room"))
        return 1;
    const pc_game_query& s = now();
    if (!s.field || s.zone < 0) {
        lua_pushnil(L);
    } else {
        if (names.zone != s.zone || names.room != s.room) {
            names = Names();
            names.zone = s.zone, names.room = s.room;
            names.found = pc_game_query_room_names
                && pc_game_query_room_names(s.zone, s.room, names.area, sizeof names.area, names.name,
                    sizeof names.name);
        }
        lua_createtable(L, 0, 4);
        set_int(L, "zone", s.zone);
        set_int(L, "room", s.room);
        set_str(L, "area", names.area);
        set_str(L, "name", names.name);
        lock_table(L);
    }
    keep(L, "rood.game.room");
    return 1;
}

int api_first_person(lua_State* L)
{
    lua_pushboolean(L, now().first_person != 0);
    return 1;
}

extern "C" const char* pc_save_reason_code(int) __attribute__((weak)); // save_safe_rules.c (the Lua probes do not link it)

// save_auto.c, inside the field's frame.
extern "C" void pc_lua_room_clear(int zone, int room, const char* cause)
{
    if (!initialized())
        return;
    Value v = Value::new_table();
    v.set("zone", Value::integer(zone));
    v.set("room", Value::integer(room));
    v.set("cause", Value::str(cause));
    emit("room.clear", v);
}
extern "C" void pc_lua_autosave_ended(int file)
{
    if (!initialized())
        return;
    Value v = Value::new_table();
    if (file)
        v.set("file", Value::integer(file));
    emit(file ? "save.written" : "save.failed", v);
}

int api_save_safe(lua_State* L)
{
    int reason = PC_SAVE_NO_ROOM;
    bool ok = pc_save_safe_field && pc_save_safe_field(&reason);
    lua_pushboolean(L, ok);
    lua_pushstring(L, pc_save_reason_code ? pc_save_reason_code(reason) : "no_room");
    return 2;
}

pc_menu_model menu_model;
unsigned long long menu_filled; // the generation menu_model holds

int api_menu(lua_State* L)
{
    if (cached(L, "rood.game.menu"))
        return 1;
    if (menu_filled != ticks) {
        if (!pc_menu_model_fill || !pc_menu_model_fill(&menu_model))
            menu_model.items = 0;
        menu_filled = ticks;
    }
    const pc_menu_model& m = menu_model;
    if (!m.items) {
        lua_pushnil(L);
        keep(L, "rood.game.menu");
        return 1;
    }
    lua_createtable(L, 0, 14);
    set_int(L, "menu", m.menu);
    set_str(L, "screen", m.screen ? m.screen : "");
    set_bool(L, "loaded", m.loaded != 0);
    set_int(L, "submenu", m.submenu);
    set_bool(L, "hidden", m.hidden != 0);
    lua_createtable(L, m.row_count, 0);
    for (int i = 0; i < m.row_count; ++i) {
        const pc_menu_model_row& r = m.rows[i];
        lua_createtable(L, 0, 26);
        set_int(L, "id", r.id);
        set_str(L, "state", pc_menu_model_state_name ? pc_menu_model_state_name(r.state) : "");
        set_int(L, "x", r.x);
        set_int(L, "y", r.y);
        set_int(L, "w", r.w);
        set_int(L, "background", r.background);
        set_int(L, "target_x", r.target_x);
        set_int(L, "target_y", r.target_y);
        set_bool(L, "selected", r.selected != 0);
        set_bool(L, "unselectable", r.unselectable != 0);
        set_bool(L, "invert", r.invert != 0);
        set_int(L, "scrollable", r.scrollable);
        set_int(L, "gradient", r.gradient);
        set_int(L, "anim", r.anim);
        set_int(L, "button", r.button);
        set_int(L, "icon", r.icon);
        set_int(L, "outset", r.outset);
        set_int(L, "material", r.material);
        set_int(L, "color", r.color);
        set_int(L, "count", r.count);
        set_int(L, "max", r.max);
        set_int(L, "page", r.page);
        set_str(L, "text", r.text);
        set_str(L, "sub", r.sub);
        lua_createtable(L, r.glyph_count, 0);
        for (int g = 0; g < r.glyph_count; ++g) {
            lua_pushinteger(L, r.glyphs[g]);
            lua_rawseti(L, -2, g + 1);
        }
        lock_table(L);
        lua_setfield(L, -2, "glyphs");
        lock_table(L);
        lua_rawseti(L, -2, i + 1);
    }
    lock_table(L);
    lua_setfield(L, -2, "rows");
    lua_createtable(L, 0, 10);
    set_int(L, "row", m.cursor.row);
    set_int(L, "page", m.cursor.page);
    set_int(L, "sub_menu", m.cursor.sub_menu);
    set_int(L, "row_info", m.cursor.row_info);
    set_int(L, "rows", m.cursor.rows);
    set_bool(L, "list_open", m.cursor.list_open != 0);
    set_int(L, "list_row", m.cursor.list_row);
    set_int(L, "row_offset", m.cursor.row_offset);
    set_int(L, "memory_row", m.cursor.memory_row);
    set_int(L, "memory_page", m.cursor.memory_page);
    lock_table(L);
    lua_setfield(L, -2, "cursor");
    set_int(L, "command", m.command);
    set_int(L, "command_next", m.command_next);
    set_int(L, "fade", m.fade);
    set_bool(L, "fade_in", m.fade_in != 0);
    if (m.info_shown)
        set_str(L, "info", m.info);
    lock_table(L);
    keep(L, "rood.game.menu");
    return 1;
}


int api_status_timings(lua_State* L)
{
    if (pc_status_catalog_push_lua)
        pc_status_catalog_push_lua(L);
    else
        lua_pushnil(L);
    if (lua_istable(L, -1))
        lock_table(L);
    return 1;
}

int api_status_rules(lua_State* L)
{
    if (pc_status_rules_push_lua)
        pc_status_rules_push_lua(L);
    else
        lua_pushnil(L);
    if (lua_istable(L, -1))
        lock_table(L);
    return 1;
}

int api_break_art_learning(lua_State* L)
{
    if (pc_break_art_learning_push_lua)
        pc_break_art_learning_push_lua(L);
    else
        lua_pushnil(L);
    if (lua_istable(L, -1))
        lock_table(L);
    return 1;
}

int api_battle_ability_learning(lua_State* L)
{
    if (pc_battle_ability_learning_push_lua)
        pc_battle_ability_learning_push_lua(L);
    else
        lua_pushnil(L);
    if (lua_istable(L, -1))
        lock_table(L);
    return 1;
}

int api_item_catalog(lua_State* L)
{
    const char* group = luaL_checkstring(L, 1);
    if (strcmp(group, "names") && strcmp(group, "help") && strcmp(group, "category_ends"))
        return luaL_argerror(L, 1, "expected names, help, or category_ends");
    if (pc_item_catalog_push_lua)
        pc_item_catalog_push_lua(L, group);
    else
        lua_pushnil(L);
    if (lua_istable(L, -1))
        lock_table(L);
    return 1;
}

int api_material_catalog(lua_State* L)
{
    if (pc_material_catalog_push_lua)
        pc_material_catalog_push_lua(L);
    else
        lua_pushnil(L);
    if (lua_istable(L, -1))
        lock_table(L);
    return 1;
}

int api_workshop_catalog(lua_State* L)
{
    if (pc_workshop_catalog_push_lua)
        pc_workshop_catalog_push_lua(L);
    else
        lua_pushnil(L);
    if (lua_istable(L, -1))
        lock_table(L);
    return 1;
}

void open_game(lua_State* L, Plugin* p)
{
    lua_newtable(L);
    set_cfunction(L, -1, "ashley", api_ashley);
    set_cfunction(L, -1, "status_timings", api_status_timings);
    set_cfunction(L, -1, "status_rules", api_status_rules);
    set_cfunction(L, -1, "battle_ability_learning", api_battle_ability_learning);
    set_cfunction(L, -1, "item_catalog", api_item_catalog);
    set_cfunction(L, -1, "material_catalog", api_material_catalog);
    set_cfunction(L, -1, "workshop_catalog", api_workshop_catalog);
    set_cfunction(L, -1, "break_art_learning", api_break_art_learning);
    set_cfunction(L, -1, "mode", api_mode);
    set_cfunction(L, -1, "room", api_room);
    set_cfunction(L, -1, "first_person", api_first_person);
    set_cfunction(L, -1, "menu", api_menu);
    set_cfunction(L, -1, "save_safe", api_save_safe);
    open_game_pause(L, p); /* paused; pause and resume with the game.pause grant (lua_api_photo.cpp) */
    open_game_player(L);   /* the bag, equipment, workshop, combine (lua_api_player.cpp) */
    open_game_effects(L);  /* effect.check / run: the core's named effects (lua_api_menu_ext.cpp) */
    open_game_screen(L);   /* workshop_screen.stats / category / sort_*: the workshop screen's own game pieces (lua_api_menu_ext.cpp) */
    lock_table(L);
    lua_setfield(L, -2, "game");
}

void next_tick() { ++ticks; }

struct Register {
    Register()
    {
        api_openers().push_back(open_game);
        tick_hooks().push_back(next_tick);
    }
} register_game;
} // namespace
} // namespace rl
