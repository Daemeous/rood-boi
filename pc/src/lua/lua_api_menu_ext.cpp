// Menu extensions (pc/docs/Extensions.md, "Menu extensions"): what a plugin adds to the bag's menus and the loot, through
// three registry kinds (rood.registry.register: ids "<plugin id>/<name>", ordered by after / before), and the core's named
// effects it may request (rood.game.effect).
//   menu.item_action      {label, help, state = fn(item) -> ok, reason, run = fn(item)}
//                         a row of the Items menus' action list; item = {category, slot}
//   menu.loot_organize    the same for the loot's Organize menu; item = {category, record}; listed only while state says ok
//   menu.take_all_hook    {ask = fn(left) -> question | nil, apply = fn(row)}: Take all would leave rows behind
//                         (left = {{category, record}, ...}); ask returns the question to put (Yes / No) or nil to say nothing;
//                         on Yes the core takes what fits and calls apply(row) for each row left, which requests effects
// The C menus (menu_ext.h) list the entries, ask their queries and run their actions through the provider set here. A query runs
// under the plugin's budget and may read the core's effects (rood.game.effect.check); an action may also run them: only the
// core moves anything, with the game's own logic (menu_effects.h). An entry whose plugin is not loaded is not listed.
#include "rl_internal.h"
#include "ui/menu_effects.h"
#include "ui/menu_ext.h"

#include <cstring>

// The game build links the core's side (ui/menu_effects.c, ui/menu_ext.c); the Lua probes do not: weak, so the effects refuse there.
extern "C" {
void pc_ext_set_provider(const pc_ext_provider* provider) __attribute__((weak));
void pc_effect_loot_session(const void* loot_inventory) __attribute__((weak));
int pc_effect_check(const char* name, int category, int index) __attribute__((weak));
int pc_effect_run(const char* name, int category, int index) __attribute__((weak));
const char* pc_effect_code(int result) __attribute__((weak));
void pc_effect_reset(void) __attribute__((weak));
int pc_effect_done(void) __attribute__((weak));
int pc_effect_loot_stored(int category, int record) __attribute__((weak));
}

namespace rl {
namespace {
const char* const KIND_ITEM = "menu.item_action";
const char* const KIND_ORGANIZE = "menu.loot_organize";
const char* const KIND_TAKE_ALL = "menu.take_all_hook";
const char* const CATEGORY[7] = { "weapon", "blade", "grip", "shield", "armor", "gem", "misc" };

int acting; // > 0: inside an action's run or a hook's apply (rood.game.effect.run is allowed)

struct Row {
    std::string id, label, help, after;
    std::shared_ptr<FunctionRef> state, run, ask, apply;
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
        if (std::strcmp(kind, KIND_TAKE_ALL) == 0 ? !r.ask : r.label.empty())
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

// ---- rood.game.effect ----
bool effect_args(lua_State* L, int idx, int* category, int* index)
{
    luaL_checktype(L, idx, LUA_TTABLE);
    lua_getfield(L, idx, "category");
    *category = -1;
    if (lua_type(L, -1) == LUA_TSTRING) {
        const char* name = lua_tostring(L, -1);
        for (int k = 0; k < 7; ++k)
            if (std::strcmp(name, CATEGORY[k]) == 0)
                *category = k;
    } else if (lua_isinteger(L, -1)) {
        *category = (int)lua_tointeger(L, -1);
    }
    lua_pop(L, 1);
    *index = -1;
    for (const char* key : { "slot", "record", "index" }) {
        lua_getfield(L, idx, key);
        if (lua_isinteger(L, -1))
            *index = (int)lua_tointeger(L, -1);
        lua_pop(L, 1);
    }
    return *category >= 0 && *category < 7 && *index >= 0;
}

int effect_call(lua_State* L, bool run)
{
    const char* name = luaL_checkstring(L, 1);
    int category, index;
    if (run && acting == 0)
        return luaL_error(L, "rood.game.effect.run: effects run only inside a menu action's run or a Take all hook's apply");
    if (!effect_args(L, 2, &category, &index)) {
        lua_pushboolean(L, 0);
        lua_pushstring(L, "no_item");
        return 2;
    }
    if (!pc_effect_run)
        return luaL_error(L, "rood.game.effect: not available in this build");
    int result = run ? pc_effect_run(name, category, index) : pc_effect_check(name, category, index);
    if (result == PC_EFFECT_UNKNOWN)
        return luaL_error(L, "rood.game.effect: unknown effect '%s'", name);
    lua_pushboolean(L, result == 0);
    lua_pushstring(L, pc_effect_code(result));
    return 2;
}
int api_check(lua_State* L) { return effect_call(L, false); }
int api_run(lua_State* L) { return effect_call(L, true); }

struct Register {
    Register()
    {
        static const pc_ext_provider provider = { host_defs, host_state, host_run, host_take_all_ask,
            host_take_all_apply };
        if (pc_ext_set_provider)
            pc_ext_set_provider(&provider);
    }
} register_menu_ext;
} // namespace

// rood.game.effect.check(name, {category, slot | record}) -> ok, code; run(...) the same, and does it.
void open_game_effects(lua_State* L)
{
    lua_newtable(L);
    set_cfunction(L, -1, "check", api_check);
    set_cfunction(L, -1, "run", api_run);
    lock_table(L);
    lua_setfield(L, -2, "effect");
}
} // namespace rl
