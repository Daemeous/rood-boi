// The view published at the cut (T1 W4: pc/docs/plans/2026-12-20-t1-host-off-the-game-thread.md section 11): what a
// plugin's tick handlers and game-time timers read of the game's state, as it was at the field boundary.
//
// A read (lua_api_table.cpp's class) made in a tick is an entry of the plugin's view, kept in its own state's registry:
// the function, its arguments and its results. At each cut, before the tick's handlers run, every entry is run again on
// the game's thread (view_publish), so the tick's reads are served from it without touching the game's state; an entry
// no tick asked for in view_keep cuts is let go. A read not in the view yet (a miss) runs at once and is published from
// the next cut. Its results are the read's own (the same read-only table a second call would give in this vsync); a
// plain table is served as a copy, as each call of the read gives a new one.
//
// Writes (step 2): a write made in a tick is queued (the function and a copy of its arguments, in the plugin's registry)
// and returns true; the queue is applied at the next cut, before the view is published, in the order the plugin made
// it (view_apply_writes): the cut that, with ticks on the plugin thread, follows the field the tick ran beside. A
// refusal is the plugin's fault then. Read-your-writes (section 4): a read that a pending write changes (the table's
// shadows) or a game function first applies the plugin's queue so far, then runs at once, and so does every read after
// it in that tick. Other plugins' changes made in the same tick are not seen until the next cut: a tick reads the
// cut's view.
//
// On the plugin thread (step 3: lua_pipeline.cpp) a tick's read not in the view, a read after its queue was applied
// and a game function are game calls: they run on the game's thread at the next cut (its queue first, when it has one),
// the tick waiting for them.
//
// Arguments are the key: nil, booleans, numbers, strings, the API's read-only tables by identity and plain tables by
// their contents (at most 4 deep, 256 values); a read with any other argument (a function, userdata) is not kept.
#include "rl_internal.h"

#include <cstdio>
#include <cstring>

namespace rl {
namespace {
thread_local bool in_tick; /* (the plugin thread's ticks; the probes' on the game thread) */
unsigned long long cut; /* cuts published */
char view_key;          /* the registry's view table: key string -> {fn, args, results, used, key} */
char queue_key;         /* the registry's queue: {{fn, name, args}, ...} in the order made */
thread_local bool applying; /* a queued write runs: as itself (in a tick too, for an early apply) */

bool locked(lua_State* L, int idx)
{
    if (!lua_getmetatable(L, idx))
        return false;
    lua_getfield(L, -1, "__metatable");
    bool yes = lua_type(L, -1) == LUA_TSTRING && !std::strcmp(lua_tostring(L, -1), "locked");
    lua_pop(L, 2);
    return yes;
}

bool has_metatable(lua_State* L, int idx)
{
    if (!lua_getmetatable(L, idx))
        return false;
    lua_pop(L, 1);
    return true;
}

bool add_key(lua_State* L, int idx, std::string& key, int depth, int& budget)
{
    if (--budget < 0)
        return false;
    idx = lua_absindex(L, idx);
    char text[64];
    switch (lua_type(L, idx)) {
    case LUA_TNIL:
        key += 'z';
        return true;
    case LUA_TBOOLEAN:
        key += lua_toboolean(L, idx) ? "b1" : "b0";
        return true;
    case LUA_TNUMBER:
        if (lua_isinteger(L, idx))
            std::snprintf(text, sizeof text, "i%lld;", (long long)lua_tointeger(L, idx));
        else
            std::snprintf(text, sizeof text, "n%a;", (double)lua_tonumber(L, idx));
        key += text;
        return true;
    case LUA_TSTRING:
    {
        size_t n;
        const char* s = lua_tolstring(L, idx, &n);
        key += 's' + std::to_string(n) + ':';
        key.append(s, n);
        return true;
    }
    case LUA_TTABLE:
    {
        if (locked(L, idx)) { /* the API's tables are immutable: their identity (the entry keeps them alive) */
            std::snprintf(text, sizeof text, "v%p;", lua_topointer(L, idx));
            key += text;
            return true;
        }
        if (depth >= 4 || has_metatable(L, idx))
            return false;
        if (!lua_checkstack(L, 4))
            return false;
        key += '{';
        lua_pushnil(L);
        while (lua_next(L, idx)) {
            if (!add_key(L, -2, key, depth + 1, budget) || !add_key(L, -1, key, depth + 1, budget)) {
                lua_pop(L, 2);
                return false;
            }
            lua_pop(L, 1);
        }
        key += '}';
        return true;
    }
    default:
        return false;
    }
}

/* The key of a call: the function's name and its arguments at [first, first + n). */
bool call_key(lua_State* L, const char* name, int first, int n, std::string* key)
{
    *key = name;
    *key += '(';
    int budget = 256;
    for (int k = 0; k < n; k++)
        if (!add_key(L, first + k, *key, 0, budget))
            return false;
    return true;
}

/* A plain table's copy (what a new call would give); anything else as it is. */
void push_result(lua_State* L, int idx, int depth)
{
    idx = lua_absindex(L, idx);
    if (lua_type(L, idx) != LUA_TTABLE || depth >= 8 || has_metatable(L, idx) || !lua_checkstack(L, 4)) {
        lua_pushvalue(L, idx);
        return;
    }
    lua_newtable(L);
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        lua_pushvalue(L, -2);
        push_result(L, -2, depth + 1);
        lua_rawset(L, -5);
        lua_pop(L, 1);
    }
}

/* A registry table of the plugin's on top (made when absent): its view, its queue. */
void push_table(lua_State* L, const char* key)
{
    if (lua_rawgetp(L, LUA_REGISTRYINDEX, key) == LUA_TTABLE)
        return;
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, -1);
    lua_rawsetp(L, LUA_REGISTRYINDEX, key);
}
void push_view(lua_State* L) { push_table(L, &view_key); }

/* {n = count, ...} of the `count` values at [first, first + count) on top. */
void pack(lua_State* L, int first, int count)
{
    lua_createtable(L, count, 1);
    for (int k = 0; k < count; k++) {
        lua_pushvalue(L, first + k);
        lua_rawseti(L, -2, k + 1);
    }
    lua_pushinteger(L, count);
    lua_setfield(L, -2, "n");
}
int unpack(lua_State* L, int table)
{
    table = lua_absindex(L, table);
    lua_getfield(L, table, "n");
    int n = (int)lua_tointeger(L, -1);
    lua_pop(L, 1);
    luaL_checkstack(L, n + 4, "view");
    for (int k = 1; k <= n; k++)
        lua_rawgeti(L, table, k);
    return n;
}

void set_used(lua_State* L, int entry)
{
    lua_pushinteger(L, (lua_Integer)cut);
    lua_setfield(L, entry, "used");
}

/* One plugin's entries run again (inside run, on the game thread, at the cut). */
void publish(lua_State* L, Plugin* p)
{
    ViewStats& v = p->view;
    push_view(L);
    int view = lua_gettop(L);
    std::vector<std::string> keys;
    lua_pushnil(L);
    while (lua_next(L, view)) {
        if (lua_type(L, -2) == LUA_TSTRING)
            keys.emplace_back(lua_tostring(L, -2), lua_rawlen(L, -2));
        lua_pop(L, 1);
    }
    size_t entries = 0;
    for (const std::string& key : keys) {
        lua_pushlstring(L, key.data(), key.size());
        lua_rawget(L, view);
        int entry = lua_gettop(L);
        lua_getfield(L, entry, "used");
        unsigned long long used = (unsigned long long)lua_tointeger(L, -1);
        lua_pop(L, 1);
        bool keep = cut - used <= (unsigned long long)(config.view_keep > 0 ? config.view_keep : 1);
        if (keep) {
            lua_getfield(L, entry, "name");
            std::string name = lua_tostring(L, -1) ? lua_tostring(L, -1) : "?";
            lua_pop(L, 1);
            int base = lua_gettop(L);
            lua_getfield(L, entry, "fn");
            lua_getfield(L, entry, "args");
            int n = unpack(L, -1);
            lua_remove(L, base + 2); /* fn, args... */
            std::string now;
            keep = call_key(L, name.c_str(), base + 2, n, &now) && now == key; /* a plain table argument changed */
            if (keep && lua_pcall(L, n, LUA_MULTRET, 0) == LUA_OK) {
                int count = lua_gettop(L) - base;
                pack(L, base + 1, count);
                lua_setfield(L, entry, "results");
                ++v.published;
            } else {
                keep = false;
            }
            lua_settop(L, entry);
        }
        if (!keep) {
            lua_pushlstring(L, key.data(), key.size());
            lua_pushnil(L);
            lua_rawset(L, view);
            ++v.dropped;
        } else {
            ++entries;
        }
        lua_settop(L, view);
        if (p->budget.killed)
            break;
    }
    v.entries = entries;
}
/* A write in a tick: queued with a copy of its arguments (a plain table as it is now). */
int queue_write(lua_State* L, Plugin* p, const char* name)
{
    int nargs = lua_gettop(L);
    luaL_checkstack(L, nargs + 8, "queue");
    lua_newtable(L);
    int entry = lua_gettop(L);
    lua_Debug ar;
    if (lua_getstack(L, 0, &ar) && lua_getinfo(L, "f", &ar))
        lua_setfield(L, entry, "fn");
    lua_pushstring(L, name);
    lua_setfield(L, entry, "name");
    lua_createtable(L, nargs, 1);
    for (int k = 1; k <= nargs; k++) {
        push_result(L, k, 0);
        lua_rawseti(L, -2, k);
    }
    lua_pushinteger(L, nargs);
    lua_setfield(L, -2, "n");
    lua_setfield(L, entry, "args");
    push_table(L, &queue_key);
    lua_pushvalue(L, entry);
    lua_rawseti(L, -2, (lua_Integer)lua_rawlen(L, -2) + 1);
    lua_settop(L, nargs);
    ViewStats& v = p->view;
    ++v.pending;
    ++v.queued;
    v.shadows.push_back(api_shadows(name));
    lua_pushboolean(L, 1);
    return 1;
}

/* The plugin's queue applied in order (in its state, on the game's thread); a refusal is its fault. */
void apply_queue(lua_State* L, Plugin* p, bool early)
{
    ViewStats& v = p->view;
    v.pending = 0;
    v.shadows.clear();
    if (lua_rawgetp(L, LUA_REGISTRYINDEX, &queue_key) != LUA_TTABLE) {
        lua_pop(L, 1);
        return;
    }
    int queue = lua_gettop(L);
    lua_pushnil(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &queue_key); /* a write that queues (none should) starts a new one */
    lua_Integer n = (lua_Integer)lua_rawlen(L, queue);
    for (lua_Integer k = 1; k <= n && !p->budget.killed; k++) {
        lua_rawgeti(L, queue, k);
        int entry = lua_gettop(L);
        lua_getfield(L, entry, "name");
        std::string name = lua_tostring(L, -1) ? lua_tostring(L, -1) : "?";
        lua_pop(L, 1);
        lua_getfield(L, entry, "fn");
        lua_getfield(L, entry, "args");
        int count = unpack(L, -1);
        lua_remove(L, entry + 2);
        applying = true;
        int status = lua_pcall(L, count, 0, 0);
        applying = false;
        if (status == LUA_OK) {
            ++v.applied;
            if (early)
                ++v.early;
        } else {
            ++v.refused;
            const char* text = lua_tostring(L, -1);
            fault(p, (name + " (queued in a tick)").c_str(), text ? text : "(error without a message)", false, true);
        }
        lua_settop(L, queue);
    }
    lua_pop(L, 1);
}

bool shadowed(const ViewStats& v, const char* name)
{
    for (const std::string& prefixes : v.shadows) {
        size_t at = 0;
        while (at < prefixes.size()) {
            size_t end = prefixes.find(' ', at);
            std::string prefix = prefixes.substr(at, end == std::string::npos ? std::string::npos : end - at);
            if (prefix == "*" || (!prefix.empty() && std::strncmp(name, prefix.c_str(), prefix.size()) == 0))
                return true;
            at = end == std::string::npos ? prefixes.size() : end + 1;
        }
    }
    return false;
}
/* A call made at once: on the plugin thread, on the game's at the next cut (its queue applied first, when `apply`). */
int call_now(lua_State* L, Plugin* p, lua_CFunction f, bool apply)
{
    if (on_plugin_thread())
        return game_call(L, f, apply);
    if (apply)
        apply_queue(L, p, true);
    return f(L);
}
} // namespace

void view_apply_queue(lua_State* L, Plugin* p, bool early) { apply_queue(L, p, early); }

void view_apply_writes()
{
    for (auto& up : all()) {
        Plugin* p = up.get();
        if (!p->view.pending)
            continue;
        if (!p->L || p->state != PLUGIN_LOADED) {
            p->view.pending = 0;
            p->view.shadows.clear();
            continue;
        }
        run(p, "queued writes", BUDGET_VIEW, [p](lua_State* L) { apply_queue(L, p, false); });
    }
}

void view_publish()
{
    ++cut;
    for (auto& up : all()) {
        Plugin* p = up.get();
        p->view.stale = false;
        if (!p->L || p->state != PLUGIN_LOADED || p->view.entries == 0)
            continue;
        double start = now_seconds();
        run(p, "view", BUDGET_VIEW, [p](lua_State* L) { publish(L, p); });
        p->view.publish_ms += (now_seconds() - start) * 1000.0;
    }
}

void view_tick(bool on) { in_tick = on; }
bool view_active() { return in_tick; }

int view_call(lua_State* L, lua_CFunction f, int cls)
{
    Plugin* p = plugin_of(L);
    ViewStats& v = p->view;
    if (applying)
        return f(L);
    const char* name = lua_tostring(L, lua_upvalueindex(3));
    if (!in_tick) { /* outside a tick, its last tick's writes pending: they go first before a change or a read of one */
        if (v.pending && (cls != API_READ || !name || shadowed(v, name)))
            apply_queue(L, p, true);
        return f(L);
    }
    if (cls == API_WRITE && name)
        return queue_write(L, p, name);
    if (cls != API_READ || (v.pending && (!name || shadowed(v, name)))) {
        bool apply = v.pending > 0; /* its writes so far first, in order: it sees them */
        v.stale = true;             /* what it reads after this in the tick is read at once */
        if (cls != API_READ)
            return call_now(L, p, f, apply);
        ++v.live;
        return call_now(L, p, f, apply);
    }
    if (v.stale) {
        ++v.live;
        return call_now(L, p, f, false);
    }
    int nargs = lua_gettop(L);
    std::string key;
    if (!name || !lua_checkstack(L, nargs + 8) || !call_key(L, name, 1, nargs, &key)) {
        ++v.uncached;
        return call_now(L, p, f, false);
    }
    push_view(L);
    lua_pushlstring(L, key.data(), key.size());
    if (lua_rawget(L, -2) == LUA_TTABLE) {
        int entry = lua_gettop(L);
        set_used(L, entry);
        lua_getfield(L, entry, "results");
        int results = lua_gettop(L);
        lua_getfield(L, results, "n");
        int n = (int)lua_tointeger(L, -1);
        lua_pop(L, 1);
        luaL_checkstack(L, n + 4, "view");
        for (int k = 1; k <= n; k++) {
            lua_rawgeti(L, results, k);
            push_result(L, -1, 0);
            lua_remove(L, -2);
        }
        lua_remove(L, results);
        lua_remove(L, entry);
        lua_remove(L, entry - 1); /* the view */
        ++v.hits;
        return n;
    }
    lua_pop(L, 2);
    /* A miss: the entry (the running function and its arguments), then the read; stored when it returns. */
    lua_newtable(L);
    lua_Debug ar;
    if (lua_getstack(L, 0, &ar) && lua_getinfo(L, "f", &ar))
        lua_setfield(L, -2, "fn");
    pack(L, 1, nargs);
    lua_setfield(L, -2, "args");
    lua_pushstring(L, name);
    lua_setfield(L, -2, "name");
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    struct Unref {
        lua_State* L;
        int ref;
        ~Unref() { luaL_unref(L, LUA_REGISTRYINDEX, ref); }
    } unref{ L, ref }; /* a read that raises keeps nothing */
    int n = call_now(L, p, f, false);
    int first = lua_gettop(L) - n + 1;
    luaL_checkstack(L, 8, "view");
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    int entry = lua_gettop(L);
    pack(L, first, n);
    lua_setfield(L, entry, "results");
    set_used(L, entry);
    push_view(L);
    lua_pushlstring(L, key.data(), key.size());
    lua_pushvalue(L, entry);
    lua_rawset(L, -3);
    lua_settop(L, entry - 1);
    ++v.misses;
    ++v.entries;
    return n;
}

std::string view_json()
{
    std::string out = "\"views\":{\"cut\":" + std::to_string(cut) + ",\"plugins\":{";
    bool first = true;
    char ms[32];
    for (auto& up : all()) {
        const ViewStats& v = up->view;
        if (!v.hits && !v.misses && !v.live && !v.uncached && !v.entries && !v.queued)
            continue;
        std::snprintf(ms, sizeof ms, "%.3f", v.publish_ms);
        out += std::string(first ? "" : ",") + "\"" + up->id() + "\":{\"entries\":" + std::to_string(v.entries)
            + ",\"hits\":" + std::to_string(v.hits) + ",\"misses\":" + std::to_string(v.misses) + ",\"live\":"
            + std::to_string(v.live) + ",\"uncached\":" + std::to_string(v.uncached) + ",\"published\":"
            + std::to_string(v.published) + ",\"dropped\":" + std::to_string(v.dropped) + ",\"publish_ms\":" + ms
            + ",\"queued\":" + std::to_string(v.queued) + ",\"applied\":" + std::to_string(v.applied) + ",\"early\":"
            + std::to_string(v.early) + ",\"refused\":" + std::to_string(v.refused) + "}";
        first = false;
    }
    return out + "}}";
}

} // namespace rl
