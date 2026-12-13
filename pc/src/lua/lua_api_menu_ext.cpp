// Menu extensions (pc/docs/Extensions.md, "Menu extensions"): what a plugin adds to the bag's menus and the loot, through
// three registry kinds (rood.registry.register: ids "<plugin id>/<name>", ordered by after / before), and the core's named
// effects it may request (rood.game.effect).
//   menu.item_action      {label, help, state = fn(item) -> ok, reason, run = fn(item)}
//                         a row of the Items menus' action list; item = {category, slot}
//   menu.loot_organize    the same for the loot's Organize menu; item = {category, record}; listed only while state says ok
//   menu.take_all_hook    {ask = fn(left) -> question | nil, apply = fn(row)}: Take all would leave rows behind
//                         (left = {{category, record}, ...}); ask returns the question to put (Yes / No) or nil to say nothing;
//                         on Yes the core takes what fits and calls apply(row) for each row left, which requests effects
//   menu.workshop_screen  {open = fn(look), button = fn(name), tick = fn() -> "running" | "back" | "classic", close = fn()}:
//                         a screen that replaces Setup > Combine (and the modern Workshop's Combine); only the first registered
//                         is honoured (ui/workshop_screen.h). look: "classic" | "modern"; button: the pad's pressed edges as PS1
//                         names ("cross", "circle", "up", ... never "triangle", which leaves the menu); close: the screen ended
//                         whatever way. rood.game.effect.run is allowed in all four
// The C menus (menu_ext.h) list the entries, ask their queries and run their actions through the provider set here. A query runs
// under the plugin's budget and may read the core's effects (rood.game.effect.check); an action may also run them: only the
// core moves anything, with the game's own logic (menu_effects.h). An entry whose plugin is not loaded is not listed.
#include "rl_internal.h"
#include "ui/menu_effects.h"
#include "ui/menu_ext.h"
#include "ui/workshop_screen.h"

#include <algorithm>
#include <cstring>

// The game build links the core's side (ui/menu_effects.c, ui/menu_ext.c); the Lua probes do not: weak, so the effects refuse there.
extern "C" {
void pc_ext_set_provider(const pc_ext_provider* provider) __attribute__((weak));
void pc_ws_set_provider(const pc_ws_provider* provider) __attribute__((weak));
int pc_ws_screen_open(void) __attribute__((weak));
void pc_effect_loot_session(const void* loot_inventory) __attribute__((weak));
int pc_effect_check_args(const char* name, const pc_effect_args* args) __attribute__((weak));
int pc_effect_run_args(const char* name, const pc_effect_args* args) __attribute__((weak));
const char* pc_effect_code(int result) __attribute__((weak));
void pc_effect_reset(void) __attribute__((weak));
int pc_effect_done(void) __attribute__((weak));
int pc_effect_loot_stored(int category, int record) __attribute__((weak));
void pc_menuc_screen_stats(int kind, const void* record, unsigned size) __attribute__((weak));
void pc_menuc_screen_category(int category) __attribute__((weak));
void pc_menuc_screen_panels(int on) __attribute__((weak));
int pc_menuc_screen_sort_open(int kind, const char* label, const char* help) __attribute__((weak));
int pc_menuc_screen_sort_poll(void) __attribute__((weak));
int pc_menuc_screen_sorting(void) __attribute__((weak));
int pc_menuc_screen_sort_value(int kind, int stat, const void* record, unsigned size) __attribute__((weak));
}

namespace rl {
namespace {
const char* const KIND_ITEM = "menu.item_action";
const char* const KIND_ORGANIZE = "menu.loot_organize";
const char* const KIND_TAKE_ALL = "menu.take_all_hook";
const char* const KIND_SCREEN = "menu.workshop_screen";
const char* const CATEGORY[7] = { "weapon", "blade", "grip", "shield", "armor", "gem", "misc" };

int acting; // > 0: inside an action's run or a hook's apply (rood.game.effect.run is allowed)

struct Row {
    std::string id, label, help, after;
    std::shared_ptr<FunctionRef> state, run, ask, apply, open, button, tick, close;
};

const Value* field(const Value& data, const char* key, Value::Kind kind)
{
    const Value* v = data.kind == Value::TABLE ? data.get(key) : nullptr;
    return v && v->kind == kind ? v : nullptr;
}

// The kind's entries in order, those of loaded plugins with the fields they need (a row: a label; a hook: ask).
std::vector<Row> rows(const char* kind)
{
    std::vector<Row> out;
    for (const RegistryEntry* e : registry_list(kind)) {
        Plugin* p = find(e->owner);
        if (!p || p->state != PLUGIN_LOADED)
            continue;
        Row r;
        r.id = e->id;
        for (const std::string& a : e->after)
            if (r.after.empty() && a.compare(0, 5, "core/") == 0)
                r.after = a;
        if (const Value* v = field(e->data, "label", Value::STRING))
            r.label = v->s;
        if (const Value* v = field(e->data, "help", Value::STRING))
            r.help = v->s;
        if (const Value* v = field(e->data, "state", Value::FUNCTION))
            r.state = v->fn;
        if (const Value* v = field(e->data, "run", Value::FUNCTION))
            r.run = v->fn;
        if (const Value* v = field(e->data, "ask", Value::FUNCTION))
            r.ask = v->fn;
        if (const Value* v = field(e->data, "apply", Value::FUNCTION))
            r.apply = v->fn;
        if (const Value* v = field(e->data, "open", Value::FUNCTION))
            r.open = v->fn;
        if (const Value* v = field(e->data, "button", Value::FUNCTION))
            r.button = v->fn;
        if (const Value* v = field(e->data, "tick", Value::FUNCTION))
            r.tick = v->fn;
        if (const Value* v = field(e->data, "close", Value::FUNCTION))
            r.close = v->fn;
        if (std::strcmp(kind, KIND_SCREEN) == 0 ? !r.tick : std::strcmp(kind, KIND_TAKE_ALL) == 0 ? !r.ask : r.label.empty())
            continue;
        out.push_back(r);
    }
    return out;
}

const char* kind_of(int surface) { return surface == PC_EXT_ORGANIZE ? KIND_ORGANIZE : KIND_ITEM; }

Value item_value(int surface, pc_ext_ref ref)
{
    Value t = Value::new_table();
    t.set("category", Value::str(ref.category >= 0 && ref.category < 7 ? CATEGORY[ref.category] : "?"));
    t.set(surface == PC_EXT_ORGANIZE ? "record" : "slot", Value::integer(ref.index));
    return t;
}

void copy(char* to, size_t size, const std::string& from)
{
    std::snprintf(to, size, "%s", from.c_str());
}

// ---- the provider ----
int host_defs(int surface, pc_ext_def* out, int max)
{
    int n = 0;
    for (const Row& r : rows(kind_of(surface))) {
        if (n >= max)
            break;
        copy(out[n].id, sizeof out[n].id, r.id);
        copy(out[n].label, sizeof out[n].label, r.label);
        copy(out[n].help, sizeof out[n].help, r.help);
        copy(out[n].after, sizeof out[n].after, r.after);
        ++n;
    }
    return n;
}

int host_state(int surface, const char* id, const void* loot, pc_ext_ref ref, pc_ext_status* out)
{
    for (const Row& r : rows(kind_of(surface))) {
        if (r.id != id)
            continue;
        out->enabled = 1;
        out->reason[0] = 0;
        if (!r.state)
            return 1;
        std::vector<Value> results;
        std::string error;
        pc_effect_loot_session(loot);
        bool ok = call_function(r.state, { item_value(surface, ref) }, &results, &error);
        pc_effect_loot_session(nullptr);
        if (!ok) { // a failing query: greyed, the fault is the plugin's (logged, counted)
            out->enabled = 0;
            return 1;
        }
        if (!results.empty() && results[0].kind == Value::BOOLEAN)
            out->enabled = results[0].b;
        else if (!results.empty() && results[0].kind == Value::NIL && results.size() > 1)
            out->enabled = 0;
        if (results.size() > 1 && results[1].kind == Value::STRING)
            copy(out->reason, sizeof out->reason, results[1].s);
        return 1;
    }
    return 0;
}

int host_run(int surface, const char* id, const void* loot, pc_ext_ref ref)
{
    for (const Row& r : rows(kind_of(surface))) {
        if (r.id != id || !r.run)
            continue;
        std::string error;
        pc_effect_reset();
        pc_effect_loot_session(loot);
        ++acting;
        call_function(r.run, { item_value(surface, ref) }, nullptr, &error);
        --acting;
        pc_effect_loot_session(nullptr);
        return pc_effect_done();
    }
    return 0;
}

Value left_value(const pc_ext_ref* left, int count)
{
    Value list = Value::new_table();
    for (int k = 0; k < count; ++k)
        list.push_back(item_value(PC_EXT_ORGANIZE, left[k]));
    return list;
}

int host_take_all_ask(const void* loot, const pc_ext_ref* left, int count, char* question, int size)
{
    for (const Row& r : rows(KIND_TAKE_ALL)) {
        std::vector<Value> results;
        std::string error;
        pc_effect_loot_session(loot);
        bool ok = call_function(r.ask, { left_value(left, count) }, &results, &error);
        pc_effect_loot_session(nullptr);
        if (ok && !results.empty() && results[0].kind == Value::STRING && !results[0].s.empty()) {
            copy(question, (size_t)size, results[0].s);
            return 1;
        }
        return 0; // the first hook decides
    }
    return 0;
}

void host_take_all_apply(const void* loot, const pc_ext_ref* left, int count, unsigned char* stored)
{
    for (const Row& r : rows(KIND_TAKE_ALL)) {
        if (!r.apply)
            return;
        for (int k = 0; k < count; ++k) {
            std::string error;
            pc_effect_reset();
            pc_effect_loot_session(loot);
            ++acting;
            call_function(r.apply, { item_value(PC_EXT_ORGANIZE, left[k]) }, nullptr, &error);
            --acting;
            pc_effect_loot_session(nullptr);
            stored[k] = (unsigned char)pc_effect_loot_stored(left[k].category, left[k].index);
        }
        return;
    }
}

// ---- the workshop screen (ui/workshop_screen.h) ----
// The first registered screen of a loaded plugin; its calls run as an action's does (effects allowed).
bool screen_row(Row* out)
{
    std::vector<Row> all = rows(KIND_SCREEN);
    if (all.empty())
        return false;
    *out = all[0];
    return true;
}

// A call into the screen's plugin; false when it failed (logged and counted by the host).
bool screen_call(const std::shared_ptr<FunctionRef>& fn, std::vector<Value> args, std::vector<Value>* results)
{
    std::string error;
    ++acting;
    bool ok = call_function(fn, args, results, &error);
    --acting;
    return ok;
}

int host_screen_held()
{
    Row r;
    return screen_row(&r) ? 1 : 0;
}

void host_screen_open(int look)
{
    Row r;
    if (screen_row(&r) && r.open)
        screen_call(r.open, { Value::str(look == PC_WS_LOOK_MODERN ? "modern" : "classic") }, nullptr);
}

void host_screen_button(const char* name)
{
    Row r;
    if (screen_row(&r) && r.button)
        screen_call(r.button, { Value::str(name) }, nullptr);
}

int host_screen_tick()
{
    Row r;
    std::vector<Value> results;
    if (!screen_row(&r))
        return PC_WS_BACK;
    if (!screen_call(r.tick, {}, &results))
        return PC_WS_CLASSIC; // a faulting screen hands the original Combine back
    if (!results.empty() && results[0].kind == Value::STRING) {
        if (results[0].s == "back")
            return PC_WS_BACK;
        if (results[0].s == "classic")
            return PC_WS_CLASSIC;
    }
    return PC_WS_RUNNING;
}

void host_screen_close()
{
    Row r;
    if (screen_row(&r) && r.close)
        screen_call(r.close, {}, nullptr);
}

// ---- rood.game.effect ----
// An integer field of the args table, -1 when it is not one.
int integer_field(lua_State* L, int idx, const char* key)
{
    lua_getfield(L, idx, key);
    int v = lua_isinteger(L, -1) ? (int)lua_tointeger(L, -1) : -1;
    lua_pop(L, 1);
    return v;
}

// The args: category (a name or the container's number), the record as slot, record, index, blade or a (the first of a pair), the
// second as b or grip, gems packed as the workshop's request (a gem record + 1 per byte). False: nothing the effects can name.
bool effect_args(lua_State* L, int idx, pc_effect_args* out)
{
    luaL_checktype(L, idx, LUA_TTABLE);
    lua_getfield(L, idx, "category");
    out->category = -1;
    if (lua_type(L, -1) == LUA_TSTRING) {
        const char* name = lua_tostring(L, -1);
        for (int k = 0; k < 7; ++k)
            if (std::strcmp(name, CATEGORY[k]) == 0)
                out->category = k;
    } else if (lua_isinteger(L, -1)) {
        out->category = (int)lua_tointeger(L, -1);
    }
    lua_pop(L, 1);
    out->index = -1;
    for (const char* key : { "slot", "record", "index", "blade", "a" }) {
        int v = integer_field(L, idx, key);
        if (v >= 0)
            out->index = v;
    }
    out->second = -1;
    for (const char* key : { "grip", "b" }) {
        int v = integer_field(L, idx, key);
        if (v >= 0)
            out->second = v;
    }
    out->gems = std::max(0, integer_field(L, idx, "gems"));
    return out->category < 7 && out->index >= 0;
}

int effect_call(lua_State* L, bool run)
{
    const char* name = luaL_checkstring(L, 1);
    pc_effect_args args;
    if (run && acting == 0)
        return luaL_error(L, "rood.game.effect.run: effects run only inside a menu action's run or a Take all hook's apply");
    if (!effect_args(L, 2, &args)) {
        lua_pushboolean(L, 0);
        lua_pushstring(L, "no_item");
        return 2;
    }
    if (!pc_effect_run_args)
        return luaL_error(L, "rood.game.effect: not available in this build");
    int result = run ? pc_effect_run_args(name, &args) : pc_effect_check_args(name, &args);
    if (result == PC_EFFECT_UNKNOWN)
        return luaL_error(L, "rood.game.effect: unknown effect '%s'", name);
    lua_pushboolean(L, result == 0);
    lua_pushstring(L, pc_effect_code(result));
    return 2;
}
int api_check(lua_State* L) { return effect_call(L, false); }
int api_run(lua_State* L) { return effect_call(L, true); }

// ---- rood.game.workshop_screen ----
// The game's own pieces a plugin's workshop screen (menu.workshop_screen) drives, by the screen's calls only (open, button, tick,
// close: the game thread). A record is the part's hex `raw` as the combine answers it; kind "blade", "shield" or "armor".
int screen_kind(lua_State* L, int idx)
{
    const char* name = luaL_checkstring(L, idx);
    for (int k = 0; k < 3; ++k)
        if (std::strcmp(name, CATEGORY[k == 0 ? 1 : k == 1 ? 3 : 4]) == 0)
            return k;
    return luaL_error(L, "rood.game.workshop_screen: kind is blade, shield or armor, not '%s'", name);
}

void screen_guard(lua_State* L, const char* fn)
{
    if (acting == 0 || !pc_ws_screen_open || !pc_ws_screen_open())
        luaL_error(L, "rood.game.workshop_screen.%s: only inside the workshop screen's open, button or tick, while it is open", fn);
}

// The record's bytes from its hex.
std::vector<unsigned char> screen_record(lua_State* L, int idx)
{
    size_t n = 0;
    const char* hex = luaL_checklstring(L, idx, &n);
    std::vector<unsigned char> bytes;
    auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    for (size_t i = 0; i + 1 < n; i += 2) {
        int hi = digit(hex[i]), lo = digit(hex[i + 1]);
        if (hi < 0 || lo < 0)
            luaL_error(L, "rood.game.workshop_screen: a record is hex digits");
        bytes.push_back((unsigned char)(hi << 4 | lo));
    }
    return bytes;
}

// stats(kind, raw): the stat panels (the DP / PP gauges, the class / affinity / type page, the ORG / EQP numbers: the game's own, as
// the Items and Equip screens set them for a part) show that record; stats() clears them.
int api_screen_stats(lua_State* L)
{
    screen_guard(L, "stats");
    if (!pc_menuc_screen_stats)
        return luaL_error(L, "rood.game.workshop_screen: not available in this build");
    if (lua_isnoneornil(L, 1)) {
        pc_menuc_screen_stats(-1, nullptr, 0);
        return 0;
    }
    int kind = screen_kind(L, 1);
    std::vector<unsigned char> rec = screen_record(L, 2);
    pc_menuc_screen_stats(kind, rec.data(), (unsigned)rec.size());
    return 0;
}

// category(name): the item category strip of the Items screens with that kind's icon lit; category() slides it out.
int api_screen_category(lua_State* L)
{
    screen_guard(L, "category");
    if (!pc_menuc_screen_category)
        return luaL_error(L, "rood.game.workshop_screen: not available in this build");
    static const int ICON[3] = { 2, 4, 5 }; // itemCategory + 1: blades, shields, armour
    pc_menuc_screen_category(lua_isnoneornil(L, 1) ? 0 : ICON[screen_kind(L, 1)]);
    return 0;
}

// panels(on): the stat panels slid in (true: the Combine screens') or out.
int api_screen_panels(lua_State* L)
{
    screen_guard(L, "panels");
    if (!pc_menuc_screen_panels)
        return luaL_error(L, "rood.game.workshop_screen: not available in this build");
    pc_menuc_screen_panels(lua_toboolean(L, 1));
    return 0;
}

// sort_open(kind, label, help): the game's sort list of that kind's items (its criteria, its rows and pad, its description under
// INFORMATION) with one row more, the screen's own (label, help: UTF-8). The screen gets no pad until it ends. -> opened.
int api_screen_sort_open(lua_State* L)
{
    screen_guard(L, "sort_open");
    if (!pc_menuc_screen_sort_open)
        return luaL_error(L, "rood.game.workshop_screen: not available in this build");
    int kind = screen_kind(L, 1);
    lua_pushboolean(L, pc_menuc_screen_sort_open(kind, luaL_checkstring(L, 2), luaL_checkstring(L, 3)));
    return 1;
}

// sort_poll() -> nil while the list is open; then false (left without a choice), or the criterion chosen: a number (the game's sort
// stat, 57 By name, 1000 the screen's own row).
int api_screen_sort_poll(lua_State* L)
{
    screen_guard(L, "sort_poll");
    int r = pc_menuc_screen_sort_poll ? pc_menuc_screen_sort_poll() : -1;
    if (r == -2)
        lua_pushnil(L);
    else if (r < 0)
        lua_pushboolean(L, 0);
    else
        lua_pushinteger(L, r);
    return 1;
}

int api_screen_sorting(lua_State* L)
{
    lua_pushboolean(L, pc_menuc_screen_sorting && pc_menuc_screen_sorting());
    return 1;
}

// sort_value(kind, stat, raw) -> the number the game's sort orders that record by under that criterion (highest first).
int api_screen_sort_value(lua_State* L)
{
    screen_guard(L, "sort_value");
    if (!pc_menuc_screen_sort_value)
        return luaL_error(L, "rood.game.workshop_screen: not available in this build");
    int kind = screen_kind(L, 1);
    int stat = (int)luaL_checkinteger(L, 2);
    std::vector<unsigned char> rec = screen_record(L, 3);
    lua_pushinteger(L, pc_menuc_screen_sort_value(kind, stat, rec.data(), (unsigned)rec.size()));
    return 1;
}

struct Register {
    Register()
    {
        static const pc_ext_provider provider = { host_defs, host_state, host_run, host_take_all_ask,
            host_take_all_apply };
        static const pc_ws_provider screen = { host_screen_held, host_screen_open, host_screen_button, host_screen_tick,
            host_screen_close };
        if (pc_ext_set_provider)
            pc_ext_set_provider(&provider);
        if (pc_ws_set_provider)
            pc_ws_set_provider(&screen);
    }
} register_menu_ext;
} // namespace

void effects_acting(int delta) { acting += delta; }

// rood.game.effect.check(name, args) -> ok, code; run(...) the same, and does it. args: {category, slot | record | index}, or the
// workshop's {category = "blade" | "shield" | "armor", a, b}, {blade, grip, gems}, {record}.
void open_game_effects(lua_State* L)
{
    lua_newtable(L);
    set_cfunction(L, -1, "check", api_check);
    set_cfunction(L, -1, "run", api_run);
    lock_table(L);
    lua_setfield(L, -2, "effect");
}

// open() -> whether the workshop screen is open (opened by the game's tick, closed when the menu is left by any way, a soft reset too).
int api_screen_open(lua_State* L)
{
    lua_pushboolean(L, pc_ws_screen_open && pc_ws_screen_open());
    return 1;
}

void open_game_screen(lua_State* L)
{
    lua_newtable(L);
    set_cfunction(L, -1, "open", api_screen_open);
    set_cfunction(L, -1, "stats", api_screen_stats);
    set_cfunction(L, -1, "category", api_screen_category);
    set_cfunction(L, -1, "panels", api_screen_panels);
    set_cfunction(L, -1, "sort_open", api_screen_sort_open);
    set_cfunction(L, -1, "sort_poll", api_screen_sort_poll);
    set_cfunction(L, -1, "sorting", api_screen_sorting);
    set_cfunction(L, -1, "sort_value", api_screen_sort_value);
    lock_table(L);
    lua_setfield(L, -2, "workshop_screen");
}
} // namespace rl
