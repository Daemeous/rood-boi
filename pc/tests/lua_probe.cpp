// The extension system without the game (pc/src/lua; pc/docs/Extensions.md):
// Lua compiled as C++, the allocator's cap, the budgets, the sandbox, values
// between plugins, events, timers, the registry, plugins on disk, storage,
// capabilities, hot reload, the test harness, the RPC and the HUD layer
// (claims, the draw API, rood.dev; pc/src/hud). ctest lua_probe
// (argv[1]: a scratch directory the probe owns).
#include "lua/lua_runtime.h"
#include "lua/rl_internal.h"
#include "lua/sha256.h"
#include "hud/hud_internal.h"
#include "hud/game_query.h"
#include "light_prefabs.h"
#include "photo.h"
#include "post.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <sys/stat.h>
#include <thread>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <vector>

static int failures;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                                    \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

static std::string scratch;
static bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
/* luaL_dostring with its status (the macro's || gives only 0 or 1). */
static int dostring(lua_State* L, const char* code)
{
    int status = luaL_loadstring(L, code);
    return status == LUA_OK ? lua_pcall(L, 0, LUA_MULTRET, 0) : status;
}

/* Lua is compiled as C++: an error unwinds to lua_pcall as an exception; the
 * pattern matcher calls rood_lua_pattern_step (rood_luauser.h). */
static void lua_core()
{
    rl::Plugin p;
    p.manifest.id = "@probe-core";
    lua_State* L = rl::new_state(&p);
    CHECK(L != nullptr);
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    lua_settop(L, 0);
    CHECK(dostring(L, "error('boom')") == LUA_ERRRUN && contains(lua_tostring(L, -1), "boom"));
    lua_settop(L, 0);
    unsigned long long before = rl::pattern_steps;
    CHECK(dostring(L, "return string.find(string.rep('a', 50), 'a-b')") == LUA_OK);
    CHECK(rl::pattern_steps > before);
    lua_close(L);
}

/* Each plugin's allocator counts its memory and refuses past the cap: Lua
 * raises "not enough memory", the state stays usable, and closing it gives
 * every byte back. */
static void allocator_cap()
{
    rl::Plugin p;
    p.manifest.id = "@probe-memory";
    p.mem.cap = 2u << 20;
    lua_State* L = rl::new_state(&p);
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    lua_settop(L, 0);
    CHECK(p.mem.used > 0 && p.mem.used < p.mem.cap);
    CHECK(dostring(L, "local t = {} for i = 1, 1e7 do t[i] = ('x'):rep(64) .. i end") == LUA_ERRMEM);
    lua_settop(L, 0);
    CHECK(p.mem.refusals > 0);
    CHECK(p.mem.peak <= p.mem.cap);
    lua_gc(L, LUA_GCCOLLECT);
    CHECK(p.mem.used < p.mem.cap / 2);
    CHECK(dostring(L, "return 1 + 1") == LUA_OK && lua_tointeger(L, -1) == 2);
    lua_close(L);
    CHECK(p.mem.used == 0);
}

static int budget_run(rl::Plugin& p, const char* code, double* ms)
{
    rl::begin_budget(&p, rl::BUDGET_CALL);
    int status = dostring(p.L, code);
    *ms = rl::end_budget(&p);
    return status;
}

/* A runaway script is stopped by its instruction budget or its wall clock,
 * pcall and coroutines cannot keep it alive, a string pattern (C code) is
 * stopped too, and the next call runs normally. */
static void budgets()
{
    rl::Plugin p;
    p.manifest.id = "@probe-budget";
    p.L = rl::new_state(&p);
    luaL_requiref(p.L, LUA_GNAME, luaopen_base, 1);
    luaL_requiref(p.L, LUA_STRLIBNAME, luaopen_string, 1);
    luaL_requiref(p.L, LUA_COLIBNAME, luaopen_coroutine, 1);
    luaL_requiref(p.L, LUA_TABLIBNAME, luaopen_table, 1);
    luaL_requiref(p.L, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_settop(p.L, 0);
    double ms = 0;
    rl::config.budget_instructions = 200000;
    rl::config.budget_ms = 2000;
    CHECK(budget_run(p, "while true do end", &ms) == LUA_ERRRUN);
    CHECK(contains(lua_tostring(p.L, -1), "budget exceeded"));
    CHECK(p.budget.instructions >= 200000 && p.budget.instructions < 200000 + 2 * RL_HOOK_STEP);
    lua_settop(p.L, 0);
    CHECK(budget_run(p, "while true do pcall(function() while true do end end) end", &ms) == LUA_ERRRUN);
    lua_settop(p.L, 0);
    CHECK(budget_run(p, "local co = coroutine.wrap(function() while true do end end) co()", &ms) == LUA_ERRRUN);
    lua_settop(p.L, 0);
    /* killed in a coroutine, the error caught by resume: the resumer stops at once too */
    CHECK(budget_run(p, "local co = coroutine.create(function() while true do end end) coroutine.resume(co) "
                        "local n = 0 for i = 1, 100 do n = n + 1 end return n", &ms) == LUA_ERRRUN);
    lua_settop(p.L, 0);
    rl::config.budget_instructions = 1LL << 50;
    rl::config.budget_ms = 30;
    CHECK(budget_run(p, "while true do end", &ms) == LUA_ERRRUN && ms >= 29 && ms < 500);
    lua_settop(p.L, 0);
    CHECK(budget_run(p, "return string.find(string.rep('a', 4000), '.-.-.-.-.-.-.-b')", &ms) == LUA_ERRRUN);
    CHECK(contains(lua_tostring(p.L, -1), "string pattern") && ms < 500);
    lua_settop(p.L, 0);
    /* Other C loops a plugin can make long (each ran for hours or forever before
     * the budget reached them): repeating nothing, a plain find with a long
     * near-match, moving, inserting or removing across a huge range, sorting
     * many copies of a long string. */
    CHECK(budget_run(p, "return #string.rep('', math.maxinteger) + #string.rep('', 1 << 40, '')", &ms) == LUA_OK);
    CHECK(lua_tointeger(p.L, -1) == 0 && ms < 100);
    lua_settop(p.L, 0);
    static const char* const loops[] = {
        "local s = string.rep('a', 1 << 22) return s:find(string.rep('a', 1 << 21) .. 'b', 1, true)",
        "table.move({}, 1, 1 << 40, 2)",
        "table.move({}, 1, 1 << 40, 0)",
        "table.insert(setmetatable({}, { __len = function() return 1 << 40 end }), 1, 'x')",
        "table.remove(setmetatable({}, { __len = function() return 1 << 40 end }), 1)",
        "local s = string.rep('a', 1 << 22) local t = {} for i = 1, 20000 do t[i] = s end table.sort(t)",
    };
    for (const char* code : loops) {
        int status = budget_run(p, code, &ms);
        CHECK(status == LUA_ERRRUN && contains(lua_tostring(p.L, -1), "budget exceeded") && ms < 1000);
        if (status != LUA_ERRRUN || ms >= 1000)
            std::printf("  (%s: %.0f ms)\n", code, ms);
        lua_settop(p.L, 0);
    }
    rl::config = rl::Config();
    CHECK(budget_run(p, "local n = 0 for i = 1, 1000 do n = n + i end return n", &ms) == LUA_OK);
    CHECK(lua_tointeger(p.L, -1) == 500500);
    lua_close(p.L);
}

static std::string eval_json(rl::Plugin* p, const char* code)
{
    if (!p)
        return "no plugin";
    std::vector<rl::Value> results;
    std::string error;
    if (!rl::eval(p, code, &results, &error))
        return "error: " + error;
    std::string s;
    for (size_t k = 0; k < results.size(); k++)
        s += (k ? "," : "") + rl::to_json(results[k]);
    return s;
}
static std::string eval_error(rl::Plugin* p, const char* code)
{
    std::string error;
    if (!p || rl::eval(p, code, nullptr, &error))
        return "";
    return error;
}
/* Runs code inside rl::run, errors propagating (unlike luaL_dostring). */
static void lua_do(lua_State* L, const char* code)
{
    if (luaL_loadstring(L, code) != LUA_OK)
        lua_error(L);
    lua_call(L, 0, LUA_MULTRET);
}

/* Protected calls with tracebacks; plain data is copied between plugin
 * states; a function stays in its plugin and is called there through a
 * proxy; only the game thread may call in. */
static void values_and_calls()
{
    rl::Plugin* a = rl::console("@probe-a");
    rl::Plugin* b = rl::console("@probe-b");
    CHECK(a->state == rl::PLUGIN_LOADED && b->state == rl::PLUGIN_LOADED && a->console);
    CHECK(eval_json(a, "1 + 2, 'x', nil, true") == "3,\"x\",null,true");
    CHECK(eval_json(a, "{10, 20, 30}") == "[10,20,30]");
    CHECK(eval_json(a, "local t = {1, 2, n = {k = 'v'}} return t") == "{\"1\":1,\"2\":2,\"n\":{\"k\":\"v\"}}");
    CHECK(eval_json(a, "x = 5") == "");
    std::string e = eval_error(a, "local function f() error('deep') end f()");
    CHECK(contains(e, "deep") && contains(e, "stack traceback"));
    CHECK(contains(rl::log_lines().back().text, "deep") && rl::log_lines().back().level == rl::LOG_ERROR);
    for (int k = 0; k < 10; k++)
        eval_error(a, "error('again')");
    CHECK(a->state == rl::PLUGIN_LOADED); /* a console sandbox is never disabled */
    std::string error;
    rl::Value v;
    bool ok = rl::run(a, "probe", rl::BUDGET_TEST, [&](lua_State* L) {
        lua_do(L, "local t = {} t.self = t return t");
        v = rl::Value::from_lua(L, -1);
    }, &error);
    CHECK(!ok && contains(error, "contains itself"));
    ok = rl::run(a, "probe", rl::BUDGET_TEST, [&](lua_State* L) {
        lua_do(L, "return coroutine.create(print)");
        v = rl::Value::from_lua(L, -1);
    }, &error);
    CHECK(!ok && contains(error, "cannot pass a thread"));
    rl::Value fn;
    CHECK(rl::run(a, "probe", rl::BUDGET_TEST, [&](lua_State* L) {
        lua_do(L, "secret = 'only a' return function(x) return x * 2, secret end");
        fn = rl::Value::from_lua(L, -1);
    }));
    CHECK(fn.kind == rl::Value::FUNCTION && fn.fn->owner == "@probe-a");
    CHECK(rl::run(b, "probe", rl::BUDGET_TEST, [&](lua_State* L) {
        rl::push(L, fn);
        lua_setglobal(L, "from_a");
    }));
    CHECK(eval_json(b, "type(from_a), from_a(21)") == "\"function\",42,\"only a\"");
    CHECK(eval_json(b, "secret") == "null");
    std::vector<rl::Value> results;
    CHECK(rl::call_function(fn.fn, { rl::Value::integer(5) }, &results, &error));
    CHECK(results.size() == 2 && results[0].kind == rl::Value::INTEGER && results[0].i == 10);
    /* a table passed on is the receiver's own */
    rl::Value t = rl::Value::new_table();
    t.set("n", rl::Value::integer(1));
    CHECK(rl::run(b, "probe", rl::BUDGET_TEST, [&](lua_State* L) {
        rl::push(L, t);
        lua_setglobal(L, "copy");
    }));
    CHECK(eval_json(b, "copy.n = 2 return copy.n") == "2" && t.get("n")->i == 1);
    /* only the game thread may call in */
    std::thread other([&] { ok = rl::eval(a, "1", nullptr, &error); });
    other.join();
    CHECK(!ok && contains(error, "game thread"));
    CHECK(a->stats.calls > 0 && a->stats.faults >= 11);
}

/* What reaches outside the sandbox is gone; load takes text only; require
 * loads the plugin's own files; print goes to the log. */
static void sandbox()
{
    rl::Plugin* s = rl::console("@probe-sandbox");
    CHECK(eval_json(s, "io, os, debug, package, dofile, loadfile, warn, string.dump")
        == "null,null,null,null,null,null,null,null");
    CHECK(contains(eval_error(s, "load(function() return nil end)"), "text chunks"));
    CHECK(contains(eval_json(s, "select(2, load('\\27LuaT\\0', '=bin'))"), "binary chunk"));
    CHECK(contains(eval_json(s, "select(2, load('return 1', '=c', 'b'))"), "text chunks"));
    CHECK(eval_json(s, "load('return x', '=c', 't', {x = 5})()") == "5");
    CHECK(eval_json(s, "getmetatable('')") == "\"locked\"");
    CHECK(contains(eval_error(s, "collectgarbage('stop')"), "not allowed"));
    CHECK(contains(eval_json(s, "collectgarbage('count') > 0"), "true"));
    /* a handler that is a C function catching the kill (pcall) returns without a Lua
     * instruction after it: still a runaway, a fault */
    std::string error;
    unsigned long long faults = s->stats.faults;
    CHECK(!rl::run(s, "probe", rl::BUDGET_CALL, [](lua_State* L) {
        lua_getglobal(L, "pcall");
        lua_do(L, "return function() while true do end end");
        lua_call(L, 1, 0);
    }, &error) && contains(error, "budget exceeded") && s->stats.faults == faults + 1);
    CHECK(contains(eval_error(s, "require('os')"), "no folder"));
    CHECK(contains(eval_error(s, "require('../x')"), "bad module name"));
    /* no finalizers: they would run with the budget's hook off (an endless one hung the game) */
    CHECK(contains(eval_error(s, "setmetatable({}, { __gc = function() while true do end end }) collectgarbage()"),
        "__gc is not available"));
    CHECK(contains(eval_error(s, "setmetatable({}, { __gc = true })"), "__gc is not available"));
    CHECK(eval_json(s, "local mt = {} local t = setmetatable({}, mt) mt.__gc = function() ran = true end "
                       "t = nil collectgarbage() collectgarbage() return ran")
        == "null");
    CHECK(contains(eval_error(s, "setmetatable(rood, {})"), "protected"));
    CHECK(eval_json(s, "print('hello from print')") == "");
    CHECK(rl::log_lines().back().text == "hello from print" && rl::log_lines().back().plugin == "@probe-sandbox");
}

/* rood: log levels, version, api_version, the plugin's own manifest; read-only. */
static void core_api()
{
    rl::Plugin* c = rl::console("@probe-api");
    CHECK(eval_json(c, "rood.version, rood.api_version, rood.plugin.id, rood.plugin.elevated")
        == "\"0.1.0\",1,\"@probe-api\",false");
    CHECK(eval_json(c, "rood.warn('careful', 1)") == "");
    CHECK(rl::log_lines().back().level == rl::LOG_WARN && rl::log_lines().back().text == "careful 1");
    CHECK(eval_json(c, "rood.error('bad')") == "" && rl::log_lines().back().level == rl::LOG_ERROR);
    CHECK(contains(eval_error(c, "rood.log = nil"), "read-only"));
    CHECK(contains(eval_error(c, "rood.plugin.id = 'x'"), "read-only"));
    CHECK(eval_json(c, "getmetatable(rood)") == "\"locked\"");
    CHECK(eval_json(c, "local n = 0 for k in pairs(rood) do n = n + 1 end return n >= 6") == "true");
}

/* rood.on/off/emit: each plugin gets its own copy of a payload; a handler's
 * error is its own plugin's fault, with a traceback; plugins emit only
 * namespaced events; the core's tick reaches every plugin. */
static void events()
{
    rl::Plugin* a = rl::console("@probe-ev-a");
    rl::Plugin* b = rl::console("@probe-ev-b");
    CHECK(eval_json(b, "got = {} from = {} h = rood.on('probe/ping', function(v, sender) got[#got + 1] = v "
                       "from[#from + 1] = sender end) return h > 0") == "true");
    CHECK(eval_json(a, "payload = { n = 1, list = { 1, 2 } } return rood.emit('probe/ping', payload)") == "1");
    CHECK(eval_json(b, "got[1].n, got[1].list[2]") == "1,2");
    CHECK(eval_json(b, "from[1]") == "\"@probe-ev-a\""); /* who emitted it: another plugin's namespace can be used */
    CHECK(eval_json(b, "got[1].list[1] = 99 return got[1].list[1]") == "99");
    CHECK(eval_json(a, "payload.list[1]") == "1");
    CHECK(contains(eval_error(a, "rood.emit('tick', {})"), "namespaced"));
    CHECK(contains(eval_error(a, "rood.on('bad name!', print)"), "bad event name"));
    CHECK(eval_json(b, "rood.on('probe/boom', function() error('handler failed') end) return true") == "true");
    unsigned long long faults = b->stats.faults;
    CHECK(eval_json(a, "rood.emit('probe/boom')") == "1");
    CHECK(b->stats.faults == faults + 1);
    CHECK(contains(rl::log_lines().back().text, "handler failed") && contains(rl::log_lines().back().text, "stack traceback"));
    CHECK(eval_json(b, "rood.off(h), rood.off(h)") == "true,false");
    CHECK(eval_json(a, "rood.emit('probe/ping', 2)") == "0");
    CHECK(eval_json(a, "ticks = 0 rood.on('tick', function(t) ticks = ticks + 1 last = t.vsync end) return true") == "true");
    rl::tick_events(41);
    rl::tick_events(42);
    CHECK(eval_json(a, "ticks, last") == "2,42");
    CHECK(eval_json(a, "s = 1 hs = rood.on('tick', function(t, sender) s = sender end) return hs > 0") == "true");
    rl::tick_events(43);
    CHECK(eval_json(a, "s, rood.off(hs)") == "null,true"); /* the core's events have no sender */
    CHECK(rl::handler_count("@probe-ev-a") == 1 && rl::handler_count("@probe-ev-b") == 1);
}

/* rood.timer: game time advances with ticks (and stops when the game is
 * paused), real time with frames; every / cancel; bad arguments refused. */
static void timers()
{
    rl::Plugin* t = rl::console("@probe-timers");
    CHECK(eval_json(t, "fired = 0 rood.timer.after(0.05, function() fired = fired + 1 end) return fired") == "0");
    rl::tick_events(1);
    rl::tick_events(2);
    CHECK(eval_json(t, "fired") == "0");
    rl::tick_events(3);
    CHECK(eval_json(t, "fired") == "1");
    rl::tick_events(4);
    CHECK(eval_json(t, "fired") == "1");
    CHECK(eval_json(t, "n = 0 id = rood.timer.every(1 / 59.94, function() n = n + 1 end) return true") == "true");
    for (int k = 0; k < 3; k++)
        rl::tick_events(10 + k);
    CHECK(eval_json(t, "n >= 2, rood.timer.cancel(id), rood.timer.cancel(id)") == "true,true,false");
    CHECK(eval_json(t, "before = n return true") == "true");
    for (int k = 0; k < 3; k++)
        rl::tick_events(20 + k);
    CHECK(eval_json(t, "n == before") == "true");
    CHECK(eval_json(t, "real = 0 rood.timer.after(0, function() real = real + 1 end, { clock = 'real' }) return real")
        == "0");
    rl::frame_events(1.0 / 60);
    CHECK(eval_json(t, "real") == "1");
    CHECK(contains(eval_error(t, "rood.timer.after(-1, print)"), "seconds"));
    CHECK(contains(eval_error(t, "rood.timer.after(1, print, { clock = 'wall' })"), "clock"));
    CHECK(eval_json(t, "rood.clock.game() > 0, rood.clock.real() >= 0") == "true,true");
    CHECK(rl::timer_count("@probe-timers") == 0);
}

/* rood.registry: open kinds, ids in the owner's namespace, order by
 * after / before / group:<name>, entries as copies with callable functions,
 * only the owner removes; a cycle falls back to registration order. */
static void registry()
{
    rl::Plugin* r = rl::console("@probe-reg");
    rl::Plugin* o = rl::console("@probe-other");
    CHECK(eval_json(r,
        "local R = rood.registry "
        "R.register('probe.thing', '@probe-reg/b', { v = 'b' }, { after = '@probe-reg/a' }) "
        "R.register('probe.thing', '@probe-reg/a', { v = 'a', fn = function(x) return x + 1 end }) "
        "R.register('probe.thing', '@probe-reg/c', { v = 'c' }, { before = '@probe-reg/a', group = 'early' }) "
        "R.register('probe.thing', '@probe-reg/d', { v = 'd' }, { after = 'group:early', before = '@probe-reg/a' }) "
        "return true") == "true");
    CHECK(eval_json(o, "local ids = {} for _, e in ipairs(rood.registry.list('probe.thing')) do ids[#ids + 1] = e.id end "
                       "return table.concat(ids, ' ')")
        == "\"@probe-reg/c @probe-reg/d @probe-reg/a @probe-reg/b\"");
    CHECK(eval_json(o, "#rood.registry.list('probe.thing', { group = 'early' })") == "1");
    CHECK(eval_json(o, "local e = rood.registry.get('probe.thing', '@probe-reg/a') return e.owner, e.data.v, e.data.fn(41)")
        == "\"@probe-reg\",\"a\",42");
    CHECK(eval_json(o, "rood.registry.get('probe.thing', '@probe-reg/zz')") == "null");
    CHECK(contains(eval_error(o, "rood.registry.register('probe.thing', '@probe-reg/x', {})"), "namespace"));
    CHECK(contains(eval_error(o, "rood.registry.remove('probe.thing', '@probe-reg/a')"), "belongs"));
    CHECK(contains(eval_error(r, "rood.registry.register('probe.thing', '@probe-reg/a', {})"), "already"));
    CHECK(contains(eval_error(r, "rood.registry.register('Bad Kind', '@probe-reg/z', {})"), "bad kind"));
    CHECK(eval_json(r, "rood.registry.register('probe.loop', '@probe-reg/x', {}, { after = '@probe-reg/y' }) "
                       "rood.registry.register('probe.loop', '@probe-reg/y', {}, { after = '@probe-reg/x' }) "
                       "return #rood.registry.list('probe.loop')") == "2");
    CHECK(rl::registry_count("@probe-reg") == 6);
    CHECK(eval_json(r, "rood.registry.remove('probe.loop', '@probe-reg/y'), rood.registry.kinds()['probe.thing']")
        == "true,4");
    rl::drop_registry("@probe-reg");
    CHECK(eval_json(o, "#rood.registry.list('probe.thing')") == "0" && rl::registry_count("@probe-reg") == 0);
    /* bounded: entries per plugin, ids per relation; a listing of thousands related to
     * their whole group stays fast (it was quadratic in entries and relations) */
    rl::Plugin* big = rl::console("@probe-reg-big");
    rl::config.load_budget_ms = 10000;
    CHECK(eval_json(big, "for i = 1, 4096 do rood.registry.register('probe.many', '@probe-reg-big/e' .. i, i, "
                         "{ group = 'g', after = 'group:g' }) end return true") == "true");
    rl::config.load_budget_ms = 250;
    CHECK(contains(eval_error(big, "rood.registry.register('probe.many', '@probe-reg-big/more', 1)"), "more than 4096"));
    std::string refs = "local t = {} for i = 1, 33 do t[i] = 'x' .. i end "
                       "rood.registry.register('probe.refs', '@probe-reg/r', 1, { after = t })";
    CHECK(contains(eval_error(r, refs.c_str()), "more than 32 ids"));
    double start = rl::budget_now(); /* this thread's CPU time: wall time counts a busy machine's waits */
    CHECK(rl::registry_list("probe.many").size() == 4096);
    CHECK(rl::budget_now() - start < 1.0);
    CHECK(rl::budget_clock_is_thread());
    start = rl::budget_now(); /* (a wait is no part of it) */
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CHECK(rl::budget_now() - start < 0.015);
    rl::drop_registry("@probe-reg-big");
}

static void files_and_hash()
{
    CHECK(rl::sha256_hex("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(rl::sha256_hex("", 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    std::string million(1000000, 'a');
    CHECK(rl::sha256_hex(million.data(), million.size())
        == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    std::string why;
    CHECK(rl::safe_relative("data/a-b_c.txt", &why));
    CHECK(!rl::safe_relative("../x", &why) && contains(why, ".."));
    CHECK(!rl::safe_relative("/etc/passwd", &why));
    CHECK(!rl::safe_relative("a//b", &why));
    CHECK(!rl::safe_relative("C:/x", &why));
    CHECK(!rl::safe_relative("a\\b", &why));
    CHECK(!rl::safe_relative("con", &why) && !rl::safe_relative("data/COM1.txt", &why) && !rl::safe_relative("Nul.lua", &why));
    CHECK(!rl::safe_relative("data/a.", &why) && rl::safe_relative("console.txt", &why) && rl::safe_relative("com10", &why));
    std::string dir = scratch + "/files";
    CHECK(rl::write_file(dir + "/deep/er/note.txt", "hello", &why));
    std::string text;
    CHECK(rl::read_file(dir + "/deep/er/note.txt", &text, 100, &why) && text == "hello");
    CHECK(!rl::read_file(dir + "/deep/er/note.txt", &text, 3, &why) && contains(why, "larger"));
    CHECK((rl::list_dir(dir + "/deep") == std::vector<std::string>{ "er" }));
    long long mtime = 0, size = 0;
    bool is_dir = true;
    CHECK(rl::file_stat(dir + "/deep/er/note.txt", &mtime, &size, &is_dir) && size == 5 && !is_dir && mtime > 0);
}

static void write_text(const std::string& path, const std::string& text)
{
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
static std::string state_of(const char* id)
{
    rl::Plugin* p = rl::find(id);
    return p ? std::string(rl::state_name(p->state)) : std::string("missing");
}
static std::string settings_text()
{
    FILE* f = std::tmpfile();
    pc_lua_settings_write(f);
    std::rewind(f);
    char buffer[8192] = {};
    size_t n = std::fread(buffer, 1, sizeof buffer - 1, f);
    std::fclose(f);
    return std::string(buffer, n);
}

/* Plugins from folders: manifests (Lua or JSON) checked, dependencies
 * first, a plugin that faults on every tick disabled at the next safe point
 * while the others go on, enable/disable and order through settings lines. */
static void plugins_on_disk()
{
    std::string root = scratch + "/plugins";
    write_text(root + "/probe.alpha/plugin.lua",
        "return { id = 'probe.alpha', name = 'Alpha', version = '1.2.0', api_version = 1 }\n");
    write_text(root + "/probe.alpha/main.lua",
        "ticks = 0\n"
        "rood.on('tick', function() ticks = ticks + 1 end)\n"
        "rood.registry.register('probe.entry', 'probe.alpha/one', { version = 1 })\n");
    write_text(root + "/probe.beta/plugin.json",
        "{ \"id\": \"probe.beta\", \"version\": \"0.1.0\", \"api_version\": 1,\n"
        "  \"depends\": [ { \"id\": \"probe.alpha\", \"version\": \">=1.0.0\" } ] }\n");
    write_text(root + "/probe.beta/main.lua",
        "rood.registry.register('probe.entry', 'probe.beta/two', {}, { after = 'probe.alpha/one' })\n");
    write_text(root + "/probe.misnamed/plugin.lua", "return { id = 'probe.other', api_version = 1 }\n");
    write_text(root + "/probe.misnamed/main.lua", "\n");
    write_text(root + "/probe.future/plugin.lua", "return { id = 'probe.future', api_version = 99 }\n");
    write_text(root + "/probe.future/main.lua", "\n");
    write_text(root + "/probe.faulty/plugin.lua", "return { id = 'probe.faulty', api_version = 1 }\n");
    write_text(root + "/probe.faulty/main.lua", "rood.on('tick', function() error('every tick') end)\n");
    write_text(root + "/probe.broken/plugin.lua", "return { id = 'probe.broken', api_version = 1 }\n");
    write_text(root + "/probe.broken/main.lua", "this is not lua\n");
    write_text(root + "/probe.off/plugin.lua", "return { id = 'probe.off', api_version = 1, default_enabled = false }\n");
    write_text(root + "/probe.off/main.lua", "\n");
    write_text(root + "/rood.reserved/plugin.lua", "return { id = 'rood.reserved', api_version = 1 }\n");
    write_text(root + "/rood.reserved/main.lua", "\n");
    pc_lua_settings_parse("plugin_order", "probe.beta,probe.alpha\n");
    pc_lua_init();
    CHECK(state_of("probe.alpha") == "loaded" && state_of("probe.beta") == "loaded");
    CHECK(state_of("probe.off") == "off");
    CHECK(state_of("probe.misnamed") == "failed" && contains(rl::find("probe.misnamed")->status, "named after its id"));
    CHECK(state_of("probe.future") == "failed" && contains(rl::find("probe.future")->status, "api_version"));
    CHECK(state_of("probe.broken") == "failed" && contains(rl::find("probe.broken")->status, "main chunk"));
    CHECK(state_of("rood.reserved") == "failed" && contains(rl::find("rood.reserved")->status, "reserved"));
    std::vector<std::string> ids;
    for (rl::Plugin* p : rl::load_order())
        ids.push_back(p->id());
    CHECK(std::find(ids.begin(), ids.end(), "probe.alpha") < std::find(ids.begin(), ids.end(), "probe.beta"));
    CHECK(rl::find("probe.alpha")->data_dir == scratch + "/data/probe.alpha");
    CHECK(eval_json(rl::find("probe.alpha"), "rood.plugin.name, rood.plugin.version, rood.plugin.shipped")
        == "\"Alpha\",\"1.2.0\",false");
    for (int k = 0; k < 6; k++)
        pc_lua_tick();
    CHECK(state_of("probe.faulty") == "disabled" && contains(rl::find("probe.faulty")->status, "faults within"));
    CHECK(eval_json(rl::find("probe.alpha"), "ticks") == "6");
    pc_lua_settings_parse("plugin_enabled", "probe.alpha 0\n");
    pc_lua_settings_end();
    pc_lua_tick();
    CHECK(state_of("probe.alpha") == "off" && state_of("probe.beta") == "failed");
    CHECK(rl::registry_list("probe.entry").empty());
    pc_lua_settings_parse("plugin_enabled", "probe.alpha 1\n");
    pc_lua_settings_end();
    pc_lua_tick();
    CHECK(state_of("probe.alpha") == "loaded" && state_of("probe.beta") == "loaded");
    std::string written = settings_text();
    CHECK(contains(written, "plugin_budget_ms 4\n") && contains(written, "plugin_enabled probe.alpha 1\n"));
    CHECK(contains(written, "plugin_order probe.beta,probe.alpha\n") && contains(written, "plugins_elevated 0\n"));
}

/* rood.storage: plain data kept as JSON in the plugin's data folder (kept
 * across a reload); its own folder read-only; data files in the data folder. */
static void storage()
{
    rl::Plugin* a = rl::find("probe.alpha");
    CHECK(eval_json(a, "rood.storage.set('answer', { n = 42, list = { 1, 2 } }) return rood.storage.get('answer').n") == "42");
    CHECK(eval_json(a, "rood.storage.get('missing', 'fallback')") == "\"fallback\"");
    CHECK(contains(eval_error(a, "rood.storage.set('f', print)"), "function"));
    CHECK(eval_json(a, "rood.storage.flush()") == "true");
    std::string text, why;
    CHECK(rl::read_file(scratch + "/data/probe.alpha/store.json", &text, 4096, &why));
    CHECK(contains(text, "\"n\":42") && contains(text, "\"list\":[1,2]"));
    CHECK(contains(eval_json(a, "rood.storage.read('main.lua')"), "rood.on('tick'"));
    CHECK(contains(eval_error(a, "rood.storage.read('../probe.beta/main.lua')"), "bad path"));
    CHECK(eval_json(a, "rood.storage.write_data('notes/today.txt', 'x') return rood.storage.read_data('notes/today.txt')")
        == "\"x\"");
    CHECK(contains(eval_error(a, "rood.storage.write_data('store.json', '{}')"), "reserved"));
    CHECK(eval_json(a, "rood.storage.keys()[1], #rood.storage.list_data()") == "\"answer\",1");
    CHECK(eval_json(rl::console("@probe-nostore"), "pcall(rood.storage.get, 'x')") != "true");
    a->reload_requested = true;
    pc_lua_tick();
    CHECK(eval_json(rl::find("probe.alpha"), "rood.storage.get('answer').list[2]") == "2");
}

/* Ungranted capabilities are absent; a grant needs the master switch and the
 * plugin's current code; fs is scoped; unimplemented ones refuse plainly;
 * elevated calls are audited; revoking or changing the code takes them away. */
static void capabilities()
{
    std::string why;
    CHECK(!rl::filesystem_grant_ok("fs.write:" + scratch, &why));
    CHECK(!rl::filesystem_grant_ok("fs.write:" + rl::user_root(), &why));
    CHECK(!rl::filesystem_grant_ok("fs.write:" + rl::data_root(), &why));
    CHECK(!rl::filesystem_grant_ok("fs.write:/", &why));
    CHECK(rl::filesystem_grant_ok("fs.write:" + scratch + "/exports/new", &why));
    CHECK(rl::filesystem_grant_ok("fs.read:" + scratch, &why));
    // Missing components must not hide traversal back into a protected root.
    CHECK(!rl::filesystem_grant_ok("fs.write:" + scratch + "/missing/..", &why));
    CHECK(!rl::filesystem_grant_ok("fs.write:" + scratch + "/missing/../plugins/new", &why));
    CHECK(!rl::filesystem_grant_ok("fs.write:" + rl::user_root() + "/../plugins", &why));
    CHECK(!rl::capability_ok("fs.write:" + scratch + "/missing/../exports", &why));
    CHECK(!rl::capability_ok("fs.write:" + scratch + "/missing\\..\\exports", &why));
#ifndef _WIN32
    CHECK(symlink(rl::user_root().c_str(), (scratch + "/grant-link").c_str()) == 0);
    CHECK(!rl::filesystem_grant_ok("fs.write:" + scratch + "/grant-link", &why));
    CHECK(!rl::filesystem_grant_ok("fs.write:" + scratch + "/grant-link/..", &why));
    CHECK(symlink((scratch + "/missing-target").c_str(), (scratch + "/dangling-grant").c_str()) == 0);
    CHECK(!rl::filesystem_grant_ok("fs.write:" + scratch + "/dangling-grant/new", &why));
#endif
    size_t grants_before = rl::grants().size();
    pc_lua_settings_parse("plugin_grant", ("probe.caps hash fs.write:" + scratch).c_str());
    CHECK(rl::grants().size() == grants_before);
    std::string root = scratch + "/plugins";
    write_text(root + "/probe.caps/plugin.lua",
        "return { id = 'probe.caps', api_version = 1, capabilities = { 'fs.read', 'fs.write', 'net:example.com', 'exec' } }\n");
    write_text(root + "/probe.caps/main.lua", "\n");
    write_text(root + "/probe.badcap/plugin.lua", "return { id = 'probe.badcap', api_version = 1, capabilities = { 'fs.read:../up' } }\n");
    write_text(root + "/probe.badcap/main.lua", "\n");
    rl::scan();
    rl::config_changed();
    pc_lua_tick();
    rl::Plugin* c = rl::find("probe.caps");
    CHECK(c && c->state == rl::PLUGIN_LOADED);
    CHECK(state_of("probe.badcap") == "failed" && contains(rl::find("probe.badcap")->status, ".."));
    CHECK(eval_json(c, "rood.fs, rood.net, rood.exec, #rood.plugin.missing") == "null,null,null,4");
    std::string error;
    CHECK(!rl::grant("probe.caps", "native", false, &error) && contains(error, "does not declare"));
    CHECK(rl::grant("probe.caps", "fs.read", false, &error) && rl::grant("probe.caps", "fs.write", false, &error)
        && rl::grant("probe.caps", "net:example.com", false, &error));
    pc_lua_tick();
    CHECK(eval_json(rl::find("probe.caps"), "rood.fs") == "null"); /* the master switch is off */
    rl::config.elevated = true;
    rl::config_changed();
    pc_lua_tick();
    c = rl::find("probe.caps");
    CHECK((c->granted == std::vector<std::string>{ "fs.read", "fs.write", "net:example.com" }));
    CHECK(eval_json(c, "rood.fs.write('out/a.txt', 'hi'), rood.fs.read('out/a.txt'), rood.fs.exists('out/a.txt')")
        == "true,\"hi\",true");
    CHECK(contains(eval_error(c, "rood.fs.write('../escape.txt', 'x')"), "bad path"));
    CHECK(contains(eval_error(c, "rood.fs.read('/etc/hostname')"), "bad path"));
    CHECK(contains(eval_error(c, "rood.net.request('https://example.com')"), "not available in this version"));
    CHECK(eval_json(c, "rood.exec, rood.plugin.elevated, rood.plugin.missing[1]") == "null,true,\"exec\"");
    CHECK(!rl::audit_lines().empty() && contains(rl::audit_lines().back(), "probe.caps net"));
    std::string written = settings_text();
    CHECK(contains(written, "plugin_grant probe.caps " + c->hash + " fs.write\n") && contains(written, "plugins_elevated 1\n"));
    CHECK(rl::grant("probe.caps", "fs.write", true, &error));
    pc_lua_tick();
    CHECK(eval_json(rl::find("probe.caps"), "rood.fs.write, type(rood.fs.read)") == "null,\"function\"");
    write_text(root + "/probe.caps/main.lua", "-- changed\n");
    rl::find("probe.caps")->reload_requested = true;
    pc_lua_tick();
    c = rl::find("probe.caps");
    CHECK(c->granted.empty() && rl::pending_grants(c).size() == 2 && eval_json(c, "rood.fs") == "null");
    rl::config.elevated = false;
    rl::config_changed();
    pc_lua_tick();
}

/* A plugin's folder comes from an archive or a clone, links included: no link
 * may lead a read, a require, an entry or a write out of it (storage.read, which
 * needs no capability, read any file of the user's through one). */
static void links()
{
    namespace fs = std::filesystem;
    std::string root = scratch + "/plugins", out = scratch + "/outside", dir = root + "/probe.links";
    write_text(out + "/secret.txt", "SECRET");
    write_text(out + "/victim.txt", "victim");
    write_text(out + "/sub/mod.lua", "return 'outside'\n");
    write_text(dir + "/plugin.lua", "return { id = 'probe.links', api_version = 1, capabilities = { 'fs.read', 'fs.write' } }\n");
    write_text(dir + "/main.lua", "\n");
    write_text(dir + "/inside.txt", "fine");
    fs::create_symlink(out + "/secret.txt", dir + "/secret");
    fs::create_symlink(out, dir + "/dirlink");
    fs::create_symlink(out + "/victim.txt", dir + "/out.txt.tmp");
    fs::create_symlink(out + "/nowhere", dir + "/dangling");
    fs::create_symlink(dir + "/inside.txt", dir + "/samefolder");
    CHECK(mkfifo((dir + "/fifo").c_str(), 0600) == 0);
    write_text(root + "/probe.linkentry/plugin.lua", "return { id = 'probe.linkentry', api_version = 1 }\n");
    fs::create_symlink(out + "/sub/mod.lua", root + "/probe.linkentry/main.lua");
    rl::scan();
    rl::config_changed();
    pc_lua_tick();
    CHECK(state_of("probe.linkentry") == "failed" && contains(rl::find("probe.linkentry")->status, "outside"));
    rl::Plugin* p = rl::find("probe.links");
    CHECK(p && p->state == rl::PLUGIN_LOADED);
    CHECK(contains(eval_error(p, "rood.storage.read('secret')"), "outside its folder"));
    CHECK(contains(eval_error(p, "rood.storage.read('dirlink/secret.txt')"), "outside its folder"));
    CHECK(eval_json(p, "rood.storage.read('samefolder')") == "\"fine\"");
    CHECK(contains(eval_error(p, "assert(rood.storage.read('fifo'))"), "not a regular file")); /* open blocked */
    CHECK(contains(eval_error(p, "require('dirlink.sub.mod')"), "outside its folder"));
    std::string error;
    rl::config.elevated = true;
    CHECK(rl::grant("probe.links", "fs.read", false, &error) && rl::grant("probe.links", "fs.write", false, &error));
    pc_lua_tick();
    p = rl::find("probe.links");
    CHECK(eval_json(p, "rood.fs.read('samefolder'), rood.fs.read('inside.txt')") == "\"fine\",\"fine\"");
    CHECK(contains(eval_error(p, "rood.fs.read('secret')"), "outside its folder"));
    CHECK(contains(eval_error(p, "rood.fs.exists('dirlink/secret.txt')"), "outside its folder"));
    CHECK(contains(eval_error(p, "rood.fs.list('dirlink')"), "outside its folder"));
    CHECK(contains(eval_error(p, "rood.fs.write('dirlink/new/f.txt', 'x')"), "outside its folder"));
    CHECK(contains(eval_error(p, "rood.fs.write('dangling', 'x')"), "leads nowhere"));
    CHECK(eval_json(p, "rood.fs.write('out.txt', 'mine')") == "true"); /* through out.txt.tmp before */
    std::string text, why;
    CHECK(rl::read_file(out + "/victim.txt", &text, 100, &why) && text == "victim");
    CHECK(rl::read_file(dir + "/out.txt", &text, 100, &why) && text == "mine");
    CHECK(!fs::exists(out + "/new") && !fs::exists(out + "/nowhere"));
    rl::config.elevated = false;
    rl::config_changed();
    pc_lua_tick();
}

/* Grants follow the content hash, so whatever a plugin can load as code must
 * be in it: no hidden entry or test file, no module deeper than the hash
 * looks, any case of .lua, no plugin with more code files than it counts. */
static void hash_coverage()
{
    std::string root = scratch + "/plugins";
    write_text(root + "/probe.hidden/plugin.lua", "return { id = 'probe.hidden', api_version = 1, entry = '.main.lua' }\n");
    write_text(root + "/probe.hidden/.main.lua", "\n");
    write_text(root + "/probe.many/plugin.lua", "return { id = 'probe.many', api_version = 1 }\n");
    write_text(root + "/probe.many/main.lua", "\n");
    for (int k = 0; k < 2001; k++)
        write_text(root + "/probe.many/lib/m" + std::to_string(k) + ".lua", "\n");
    std::string deep = root + "/probe.deep/a/b/c/d/e/f/g/h";
    write_text(root + "/probe.deep/plugin.lua", "return { id = 'probe.deep', api_version = 1 }\n");
    write_text(root + "/probe.deep/main.lua", "\n");
    write_text(deep + "/ok.lua", "return 'eight folders'\n");
    write_text(deep + "/i/m.lua", "return 'nine folders'\n");
    write_text(root + "/probe.deep/UPPER.LUA", "return 1\n");
    rl::scan();
    rl::config_changed();
    pc_lua_tick();
    CHECK(state_of("probe.hidden") == "failed" && contains(rl::find("probe.hidden")->status, "hidden"));
    CHECK(state_of("probe.many") == "failed" && contains(rl::find("probe.many")->status, "code files"));
    rl::Plugin* p = rl::find("probe.deep");
    CHECK(p && p->state == rl::PLUGIN_LOADED);
    CHECK(eval_json(p, "require('a.b.c.d.e.f.g.h.ok')") == "\"eight folders\"");
    CHECK(contains(eval_error(p, "require('a.b.c.d.e.f.g.h.i.m')"), "folders deep"));
    std::string before = rl::content_hash(p->dir);
    write_text(root + "/probe.deep/UPPER.LUA", "return 2\n");
    CHECK(rl::content_hash(p->dir) != before);
    before = rl::content_hash(p->dir);
    write_text(deep + "/ok.lua", "return 'changed'\n");
    CHECK(rl::content_hash(p->dir) != before);
}

/* What the host keeps or copies for a plugin is bounded like its own memory:
 * a value passed on (a string shared by many parts was copied for each), log
 * lines and error messages, registry entries. */
static void host_memory()
{
    rl::Plugin* m = rl::console("@probe-mem");
    CHECK(contains(eval_error(m, "local s = string.rep('x', 1 << 20) local t = {} for i = 1, 200 do t[i] = s end "
                                 "rood.emit('probe/big', t)"),
        "too large"));
    CHECK(eval_json(m, "rood.log(string.rep('y', 1 << 20))") == "");
    CHECK(rl::log_lines().back().text.size() < 20000 && contains(rl::log_lines().back().text, "1048576 bytes"));
    std::string e = eval_error(m, "error(string.rep('z', 1 << 20))");
    CHECK(e.size() < 20000 && contains(rl::log_lines().back().text, "bytes)"));
    CHECK(contains(eval_error(m, "local s = string.rep('r', 4 << 20) for i = 1, 20 do "
                                 "rood.registry.register('probe.big', '@probe-mem/e' .. i, { s = s }) end"),
        "more than 32 MB"));
    CHECK(rl::registry_list("probe.big").size() >= 6 && rl::registry_list("probe.big").size() < 9);
    eval_json(m, "for i = 1, 20 do rood.registry.remove('probe.big', '@probe-mem/e' .. i) end");
    /* a loop of costly rood calls (each copying 60000 parts) stops at the first call past the
     * budget, not RL_HOOK_STEP instructions later (3 s for a 250 ms eval before). Timed on the
     * budget's own clock (this thread's CPU time): wall time counts the waits for a core on a busy
     * machine, which made this check fail under load though the budget stopped where it should */
    double start = rl::budget_now();
    CHECK(contains(eval_error(m, "local t = {} for i = 1, 60000 do t[i] = i end while true do rood.emit('probe/x', t) end"),
        "budget exceeded"));
    CHECK(rl::budget_now() - start < 0.6);
    CHECK(rl::registry_list("probe.big").empty());
}

/* Hot reload: an edit reloads the plugin and what depends on it, with
 * everything it registered gone first; a new folder loads; a broken edit
 * fails and fixing it reloads. */
static void hot_reload()
{
    std::string root = scratch + "/plugins";
    rl::Plugin* a = rl::find("probe.alpha");
    unsigned generation = a->generation;
    size_t handlers = rl::handler_count("probe.alpha");
    write_text(root + "/probe.alpha/main.lua",
        "ticks = 0\n"
        "rood.on('tick', function() ticks = ticks + 1 end)\n"
        "rood.registry.register('probe.entry', 'probe.alpha/one-v2', { version = 2 })\n");
    rl::config.watch_vsyncs = 2;
    pc_lua_tick();
    pc_lua_tick();
    a = rl::find("probe.alpha");
    CHECK(a->generation > generation && a->state == rl::PLUGIN_LOADED);
    CHECK(rl::handler_count("probe.alpha") == handlers);
    std::vector<std::string> ids;
    for (const rl::RegistryEntry* e : rl::registry_list("probe.entry"))
        ids.push_back(e->id);
    CHECK((ids == std::vector<std::string>{ "probe.alpha/one-v2", "probe.beta/two" }));
    write_text(root + "/probe.late/plugin.lua", "return { id = 'probe.late', api_version = 1 }\n");
    write_text(root + "/probe.late/main.lua", "late = true\n");
    pc_lua_tick();
    pc_lua_tick();
    CHECK(state_of("probe.late") == "loaded");
    write_text(root + "/probe.late/main.lua", "late = \n");
    pc_lua_tick();
    pc_lua_tick();
    CHECK(state_of("probe.late") == "failed");
    write_text(root + "/probe.late/main.lua", "late = 2\n");
    pc_lua_tick();
    pc_lua_tick();
    CHECK(state_of("probe.late") == "loaded" && eval_json(rl::find("probe.late"), "late") == "2");
    rl::config.watch_vsyncs = 30;
}

/* rood.test: cases collected from the .lua files in a plugin's tests folder,
 * run as coroutines (wait(n) resumes after n ticks); pass / fail / skip with
 * messages; a runaway case is stopped by the budget and the plugin stays
 * loaded. */
static void test_harness()
{
    std::string root = scratch + "/plugins";
    write_text(root + "/probe.alpha/tests/alpha_test.lua",
        "local t = rood.test\n"
        "t.case('passes', function() t.eq({ 1, { 2 } }, { 1, { 2 } }) end)\n"
        "t.case('fails', function() t.eq(1, 2, 'one') end)\n"
        "t.case('skips', function() t.skip('not here') end)\n"
        "t.case('waits', function() t.wait(1) local before = ticks t.wait(3) t.eq(ticks, before + 3) end)\n"
        "t.case('raises', function() t.raises(function() error('x marks') end, 'marks') end)\n");
    int run = rl::start_tests("probe.alpha", "");
    std::string json = rl::test_run_json(run);
    CHECK(contains(json, "\"done\":false") && contains(json, "\"waiting\":1"));
    for (int k = 0; k < 4; k++)
        pc_lua_tick();
    json = rl::test_run_json(run);
    CHECK(contains(json, "\"done\":true") && contains(json, "\"passed\":3") && contains(json, "\"failed\":1")
        && contains(json, "\"skipped\":1"));
    CHECK(contains(json, "expected 2, got 1") && contains(json, "not here"));
    write_text(root + "/probe.alpha/tests/zz_runaway_test.lua", "rood.test.case('runaway', function() while true do end end)\n");
    run = rl::start_tests("probe.alpha", "runaway");
    json = rl::test_run_json(run);
    CHECK(contains(json, "\"done\":true") && contains(json, "budget exceeded") && contains(json, "\"failed\":1"));
    CHECK(state_of("probe.alpha") == "loaded");
    std::filesystem::remove(root + "/probe.alpha/tests/zz_runaway_test.lua");
    CHECK(contains(eval_error(rl::find("probe.alpha"), "rood.test.case('x', print)"), "only in a test file"));
}

static std::string rpc(const char* params)
{
    static char out[262144];
    int n = pc_lua_rpc(params, out, (int)sizeof out);
    return n < 0 ? std::string("error: ") + out : std::string(out);
}

/* RPC lua: eval with output, the plugin list, budgets, the console's path,
 * the registry, enable, emit, tests, the log; unknown actions refused. */
static void rpc_actions()
{
    CHECK(contains(rpc("{\"action\":\"eval\",\"code\":\"return 6 * 7\"}"), "\"results\":[42]"));
    std::string r = rpc("{\"action\":\"eval\",\"code\":\"print('from eval') error('nope')\"}");
    CHECK(contains(r, "\"ok\":false") && contains(r, "nope") && contains(r, "from eval"));
    r = rpc("{\"action\":\"plugins\"}");
    CHECK(contains(r, "\"id\":\"probe.alpha\"") && contains(r, "\"state\":\"loaded\"") && contains(r, "\"api_version\":1"));
    r = rpc("{\"action\":\"budget\",\"budget_ms\":8}");
    CHECK(contains(r, "\"budget_ms\":8") && rl::config.budget_ms == 8);
    rpc("{\"action\":\"budget\",\"budget_ms\":4}");
    r = rpc("{\"action\":\"console\",\"input\":\"return 1 + 1\"}");
    CHECK(contains(r, "\"results\":[2]") && rl::console_history().back() == "return 1 + 1");
    CHECK(contains(rpc("{\"action\":\"registry\",\"kind\":\"probe.entry\"}"), "probe.alpha/one-v2"));
    rpc("{\"action\":\"enable\",\"plugin\":\"probe.off\",\"enabled\":true}");
    CHECK(state_of("probe.off") == "loaded");
    CHECK(contains(rpc("{\"action\":\"emit\",\"event\":\"probe/rpc\",\"payload\":{\"x\":1}}"), "\"handlers\":0"));
    CHECK(rpc("{\"action\":\"nope\"}").rfind("error: ", 0) == 0);
    r = rpc("{\"action\":\"test\",\"plugin\":\"probe.alpha\",\"filter\":\"passes\"}");
    CHECK(contains(r, "\"done\":true") && contains(r, "\"passed\":1"));
    CHECK(contains(rpc("{\"action\":\"test_status\",\"run\":1}"), "\"run\":1"));
    CHECK(contains(rpc("{\"action\":\"log\",\"since\":0}"), "\"lines\":["));
    CHECK(contains(rpc("{\"action\":\"audit\"}"), "probe.caps"));
}


/* An element as the game's hook reports it (hud_bridge.c): SLOW!, aged 10. */
static int record_status(int age = 10)
{
    pc_hud_fields f = {};
    f.kind = PC_HUD_STATUS;
    std::snprintf(f.text, sizeof f.text, "SLOW!");
    f.x = 44, f.y = 53, f.w = 40, f.h = 10;
    f.rgb = 0xC0FF40;
    f.timing = 3;
    f.age = age, f.life = 46;
    f.anchor = 1;
    return pc_hud_record(&f);
}
static std::string command_text(int i)
{
    const hud::Command& c = hud::commands()[i];
    return c.type == hud::CMD_TEXT ? std::string(hud::text_arena() + c.text, c.length) : std::string("<rect>");
}
static std::string hud_rpc(const char* params)
{
    static char out[65536];
    int n = pc_hud_rpc(params, out, (int)sizeof out);
    return n < 0 ? std::string("error: ") + out : std::string(out);
}

/* The HUD layer (pc/src/hud, lua_api_hud.cpp): the draw API's validation,
 * a claim honoured (the game's packets suppressed) and drawn into the
 * command buffer, a failing draw falls back to the game's drawing, claims
 * and styles dropped on reload, the bounded command buffer, rood.dev only
 * in dev mode, show away from the field (a synthetic element), RPC hud. */
static void hud_layer()
{
    std::string root = scratch + "/plugins";
    unsetenv("ROOD_RPC");
    unsetenv("ROOD_DEV");
    write_text(root + "/probe.hud/plugin.lua", "return { id = 'probe.hud', api_version = 1 }\n");
    write_text(root + "/probe.hud/main.lua",
        "local d = rood.draw\n"
        "word = d.style{ font = 'labels', size = 12, color = 0xFFEEDD, stroke = 1.5, align = 'center', anchor = 'middle' }\n"
        "rood.hud.claim('status', function(e, d) d.text(word, e.text .. '/v1', e.x, e.y, e.rgb) end)\n");
    rl::config.watch_vsyncs = 2;
    pc_lua_tick();
    pc_lua_tick();
    rl::Plugin* p = rl::find("probe.hud");
    CHECK(p && p->state == rl::PLUGIN_LOADED);
    if (!p || p->state != rl::PLUGIN_LOADED)
        return;
    // validation
    CHECK(contains(eval_error(p, "rood.draw.style{ colour = 0xFF, sizes = 3 }"), "unknown field 'sizes'"));
    CHECK(contains(eval_error(p, "rood.draw.style{ font = 'comic' }"), "is not one of dialogue"));
    CHECK(contains(eval_error(p, "rood.draw.style{ size = 0 }"), "outside"));
    CHECK(contains(eval_error(p, "rood.draw.style{ color = 'red' }"), "0xRRGGBB"));
    CHECK(contains(eval_error(p, "rood.draw.style{ 12 }"), "fields are named"));
    CHECK(contains(eval_error(p, "rood.hud.claim('compass', print)"), "unknown HUD kind 'compass'"));
    CHECK(contains(eval_error(p, "rood.hud.claim('status', 3)"), "function expected"));
    CHECK(contains(eval_error(p, "rood.draw.text(word, 'x', 1, 2)"), "only inside a HUD draw function"));
    CHECK(contains(eval_error(p, "rood.draw.text({}, 'x', 1, 2)"), "must be a style"));
    CHECK(contains(eval_error(p, "word.size = 3"), "immutable"));
    CHECK(eval_json(p, "word.size, word.font, word.align") == "12,\"labels\",\"center\"");
    CHECK(eval_json(p, "rood.draw.style{ font = 'labels', size = 12, color = 0xFFEEDD, stroke = 1.5, align = 'center',"
                       " anchor = 'middle' } ~= nil") == "true");
    CHECK(eval_json(p, "select('#', rood.draw.measure(word, 'SLOW!'))") == "2");
    CHECK(eval_json(p, "rood.dev") == "null"); // not in dev mode
    // claimed: the game's packets suppressed, the claim draws the element
    CHECK(hud::claimed(PC_HUD_STATUS));
    CHECK(record_status() == 1);
    pc_hud_frame();
    CHECK(hud::command_count() == 1 && command_text(0) == "SLOW!/v1");
    CHECK(hud::commands()[0].color == 0xC0FF40 && hud::commands()[0].anchor == 1);
    CHECK(contains(hud_rpc("{\"action\":\"stats\"}"), "\"claimed_by\":\"probe.hud\""));
    CHECK(contains(hud_rpc("{\"action\":\"list\"}"), "\"text\":\"SLOW!\""));
    // reload: the claim and its styles go with the old load, the new one claims again
    write_text(root + "/probe.hud/main.lua",
        "local d = rood.draw\n"
        "word = d.style{ font = 'status', size = 14 }\n"
        "rood.hud.claim('status', function(e, d) d.rect(e.x, e.y, 4, 4, 0xFF0000) d.text(word, e.text .. '/v2', e.x, e.y) end)\n");
    pc_lua_tick();
    pc_lua_tick();
    p = rl::find("probe.hud");
    CHECK(record_status() == 1);
    pc_hud_frame();
    CHECK(hud::command_count() == 2 && command_text(1) == "SLOW!/v2");
    int styles = 0;
    for (int i = 0; i < HUD_STYLES; ++i)
        styles += hud::styles()[i].used && hud::styles()[i].owner == "probe.hud";
    CHECK(styles == 1);
    write_text(root + "/probe.hud/main.lua", "-- no claim\n");
    pc_lua_tick();
    pc_lua_tick();
    CHECK(!hud::claimed(PC_HUD_STATUS) && record_status() == 0); // the game draws it
    pc_hud_frame();
    CHECK(hud::command_count() == 0);
    // a draw that raises: counted, and the game draws it from then on
    write_text(root + "/probe.hud/main.lua",
        "rood.hud.claim('status', function(e, d) error('broken draw') end)\n");
    pc_lua_tick();
    pc_lua_tick();
    unsigned long long faults = hud::stats(PC_HUD_STATUS).faults;
    CHECK(record_status() == 1);
    pc_hud_frame();
    CHECK(hud::stats(PC_HUD_STATUS).faults == faults + 1 && record_status() == 0);
    // the command buffer is bounded: past it draws are refused, nothing grows
    write_text(root + "/probe.hud/main.lua",
        "local s = rood.draw.style{}\n"
        "refused = 0\n"
        "rood.hud.claim('status', function(e, d) refused = 0 for i = 1, 3000 do if not d.text(s, 'many', i, 1) then"
        " refused = refused + 1 end end end)\n");
    pc_lua_tick();
    pc_lua_tick();
    p = rl::find("probe.hud");
    CHECK(record_status() == 1);
    pc_hud_frame();
    CHECK(hud::command_count() == HUD_COMMANDS && eval_json(p, "refused") == std::to_string(3000 - HUD_COMMANDS));
    // dev mode: rood.dev; show away from the field gives a synthetic element claims draw
    setenv("ROOD_DEV", "1", 1);
    write_text(root + "/probe.hud/main.lua",
        "local s = rood.draw.style{ size = 9 }\n"
        "rood.hud.claim('status', function(e, d) d.text(s, e.text, e.x, e.y) end)\n");
    pc_lua_tick();
    pc_lua_tick();
    p = rl::find("probe.hud");
    CHECK(eval_json(p, "type(rood.dev)") == "\"table\"");
    CHECK(contains(eval_error(p, "rood.dev.show('status', { timing = 'sluggish' })"), "timing must be"));
    for (int k = 0; k < 10; k++)
        pc_lua_tick(); // the recorded element is gone (not drawn for a while)
    CHECK(eval_json(p, "rood.dev.show('status', { timing = 'too_fast' })") == "true");
    CHECK(eval_json(p, "#rood.dev.list(), rood.dev.list()[1].text, rood.dev.list()[1].synthetic") == "1,\"TOO FAST!\",true");
    for (int k = 0; k < 60; k++)
        pc_lua_tick(); // held: it stays
    pc_hud_frame();
    CHECK(hud::command_count() == 1 && command_text(0) == "TOO FAST!");
    CHECK(contains(hud_rpc("{\"action\":\"clear\"}"), "\"ok\":true"));
    pc_hud_frame();
    CHECK(hud::command_count() == 0);
    CHECK(contains(hud_rpc("{\"action\":\"show\",\"kind\":\"status\",\"timing\":\"success\",\"variant\":4,\"hold\":false}"),
        "\"ok\":true"));
    pc_hud_frame();
    CHECK(hud::command_count() == 1 && command_text(0) == "PERFECT!");
    for (int k = 0; k < 60; k++)
        pc_lua_tick(); // not held: it plays out
    pc_hud_frame();
    CHECK(hud::command_count() == 0);
    // a panel (rood.draw.panel): the plugin's own layer, drawn every frame by pc_hud_panels whatever the HUD
    // hides, in the picture's square pixels (240 high); one per plugin; a raising one stops until set again
    CHECK(eval_json(p, "local s = rood.draw.style{ size = 9 } rood.draw.panel(function(d, v) "
                       "d.rect(1, 2, v.width, 3, 0x102030) d.text(s, string.format('%s/%d', v.look, v.height), 4, 5) end)") == "");
    pc_hud_panels(0.016f, 1280, 720);
    CHECK(hud::command_count() == 2 && hud::commands()[0].anchor == PC_HUD_ANCHOR_SCREEN
        && hud::commands()[0].w > 426.6f && hud::commands()[0].w < 426.7f
        && (command_text(1) == "classic/240" || command_text(1) == "modern/240"));
    CHECK(contains(eval_error(p, "rood.draw.panel(3)"), "function expected"));
    CHECK(eval_json(p, "rood.draw.panel(function(d) error('boom') end)") == "");
    pc_hud_panels(0.016f, 1280, 720);
    CHECK(hud::command_count() == 0);
    CHECK(eval_json(p, "rood.draw.panel(function(d) d.anchor('screen') d.rect(0, 0, 1, 1, 0) end)") == "");
    pc_hud_panels(0.016f, 960, 720);
    CHECK(hud::command_count() == 1);
    CHECK(eval_json(p, "rood.draw.panel(nil)") == "");
    pc_hud_frame();
    pc_hud_panels(0.016f, 960, 720); // (none: the HUD's commands left as they are, for RPC hud stats)
    CHECK(hud::command_count() == 0);
    // the other kinds (tasks 5-6), away from the field: synthetic elements with their fields; d.fit
    // (a buff's boxes), d.glyph (the Travel prompt's icon), every kind claimed at once
    write_text(root + "/probe.hud/main.lua",
        "local w = rood.draw.style{ size = 9, stroke = 1, cap = 6 }\n"
        "for _, k in ipairs(rood.hud.kinds()) do rood.hud.claim(k, function(e, d)\n"
        "  if e.kind == 'buff' then for _, p in ipairs(e.parts) do d.fit(w, p.text, p.x, p.y, p.w, p.h, e.rgb) end\n"
        "  elseif e.kind == 'travel' then d.text(w, e.text, e.x + d.glyph(e.glyph, e.x, e.y, 8, w), e.y)\n"
        "  else d.text(w, e.text .. (e.value and ('#' .. e.value) or ''), e.x, e.y + (e.bounce or 0)) end\n"
        "end) end\n");
    pc_lua_tick();
    pc_lua_tick();
    p = rl::find("probe.hud");
    CHECK(eval_json(p, "#rood.hud.kinds(), rood.hud.kinds()[5], rood.hud.kinds()[6]") == "6,\"travel\",\"notice\"");
    CHECK(contains(hud_rpc("{\"action\":\"show\",\"kind\":\"chain\",\"count\":5}"), "\"ok\":true"));
    CHECK(contains(hud_rpc("{\"action\":\"show\",\"kind\":\"buff\",\"slot\":\"head\",\"stat\":\"fire\",\"value\":3,"
                           "\"sign\":-1}"), "\"ok\":true"));
    CHECK(eval_json(p, "rood.dev.show('damage', { value = 77, heal = true, pool = 'mp' })") == "true");
    CHECK(eval_json(p, "rood.dev.show('travel')") == "true");
    CHECK(contains(eval_error(p, "rood.dev.show('buff', { slot = 'tail' })"), "an unknown name"));
    std::string list = hud_rpc("{\"action\":\"list\"}");
    CHECK(contains(list, "\"text\":\"5 CHAINS\"") && contains(list, "\"text\":\"HEAD FIRE -3\"")
        && contains(list, "\"text\":\"77\"") && contains(list, "\"text\":\"TRAVEL\""));
    CHECK(eval_json(p, "(function() for _, e in ipairs(rood.dev.list()) do if e.kind == 'buff' then return #e.parts,"
                       " e.parts[1].text, e.parts[2].text, e.parts[4].text, e.slot, e.stat, e.sign end end end)()")
        == "4,\"HEAD\",\"FIRE\",\"3\",\"HEAD\",\"FIRE\",-1");
    CHECK(eval_json(p, "(function() for _, e in ipairs(rood.dev.list()) do if e.kind == 'damage' then return e.pool,"
                       " e.sign, e.anchor end end end)()") == "\"mp\",1,\"centre\"");
    CHECK(eval_json(p, "(function() for _, e in ipairs(rood.dev.list()) do if e.kind == 'travel' then return e.glyph,"
                       " e.anchor, e.unit > 0 end end end)()") == "\"travel\",\"picture\",true");
    pc_hud_frame();
    int fitted = 0, glyphs = 0;
    std::string texts;
    for (int i = 0; i < hud::command_count(); ++i) {
        const hud::Command& c = hud::commands()[i];
        fitted += c.type == hud::CMD_TEXT && c.fit && c.w > 0 && c.h > 0;
        glyphs += c.type == hud::CMD_GLYPH && c.button == 16 && c.h == 8 && c.anchor == PC_HUD_ANCHOR_PICTURE;
        texts += command_text(i) + "|";
    }
    CHECK(fitted == 4 && glyphs == 1);
    CHECK(contains(texts, "5 CHAINS#5|") && contains(texts, "77#77|") && contains(texts, "TRAVEL|"));
    // styles let go when their handles are collected (a look rebuilt as settings change)
    CHECK(eval_json(p, "for i = 1, 200 do rood.draw.style{ size = 1 + i / 2 } end collectgarbage() collectgarbage()"
                       " for i = 1, 200 do rood.draw.style{ size = 2 + i / 3, stroke = 2 } end return true") == "true");
    // typography needs ui_text (not in this probe)
    CHECK(contains(eval_error(p, "rood.hud.typography('status', { size = 2 })"), "no ui_text in this build"));
    CHECK(contains(hud_rpc("{\"action\":\"clear\"}"), "\"ok\":true"));
    CHECK(hud_rpc("{\"action\":\"nope\"}").rfind("error: ", 0) == 0);
    unsetenv("ROOD_DEV");
    std::filesystem::remove_all(root + "/probe.hud");
    pc_lua_tick();
    pc_lua_tick();
    rl::config.watch_vsyncs = 30;
}

/* The look (project_settings.cpp's ui_menus; absent from this probe otherwise: modern). */
extern "C" {
int pc_ui_menus = 1;
}

/* The classic flavour (hud.h pc_hud_classic_cmd): with the classic look a claim is honoured only with
 * hud_classic_override, and then draws at the game's hook into the classic commands (record 2,
 * pc_hud_classic_draw), never in the presented frames' pass; the classic-only primitives refuse in
 * the modern flavour. */
static void classic_flavour()
{
    std::string root = scratch + "/plugins";
    write_text(root + "/probe.classic/plugin.lua", "return { id = 'probe.classic', api_version = 1 }\n");
    write_text(root + "/probe.classic/main.lua",
        "local w = rood.draw.style{ font = 'menu', align = 'right', anchor = 'middle' }\n"
        "flavours, refused = {}, nil\n"
        "rood.hud.claim('status', function(e, d)\n"
        "  flavours[#flavours + 1] = e.flavour\n"
        "  if e.flavour ~= 'classic' then refused = select(2, pcall(d.window, 1, 2, 30, 20)) return end\n"
        "  d.window(10, 20, 100, 30, 0.5)\n"
        "  d.gradient(12, 22, 20, 6, 0xFF0000, '#0000ff', true)\n"
        "  d.rect(1, 2, 3, 4, 0x00FF00, 0.5)\n"
        "  glyph_w = d.glyph('circle', 30, 40, 12)\n"
        "  d.cursor(4, 5)\n"
        "  d.bar(50, 60, 70, 140, 'mp')\n"
        "  d.sprite(70, 80, { page_x = 768, page_y = 0, bits = 4, u = 16, v = 128, w = 16, h = 16, clut_x = 944,"
        " clut_y = 223 })\n"
        "  d.text(w, e.text, e.x, e.y, e.rgb)\n"
        "end)\n");
    rl::config.watch_vsyncs = 2;
    pc_lua_tick();
    pc_lua_tick();
    rl::Plugin* p = rl::find("probe.classic");
    CHECK(p && p->state == rl::PLUGIN_LOADED);
    if (!p || p->state != rl::PLUGIN_LOADED)
        return;
    CHECK(contains(eval_error(p, "rood.draw.window(1, 2, 3, 4)"), "only inside a HUD draw function"));
    CHECK(contains(eval_error(p, "rood.draw.gradient(1, 2, 3, 4, 'red', 0)"), "must be 0xRRGGBB"));
    pc_ui_menus = 0;
    pc_hud_classic_override = 0;
    CHECK(record_status() == 0 && !pc_hud_honoured(PC_HUD_STATUS)); // the classic look: the game's drawing
    pc_hud_classic_override = 1;
    CHECK(record_status() == 2); // drawn at the hook, in the classic flavour
    const pc_hud_classic_cmd* cmds = nullptr;
    int n = pc_hud_classic_draw(&cmds);
    CHECK(n == 7); // (no button sprites without the game: d.glyph draws nothing, width 0)
    if (n == 7) {
        CHECK(cmds[0].type == PC_HUD_CMD_WINDOW && cmds[0].x == 10 && cmds[0].w == 100 && cmds[0].a == 64);
        CHECK(cmds[1].type == PC_HUD_CMD_GRADIENT && cmds[1].color == 0xFF0000 && cmds[1].color2 == 0x0000FF
            && cmds[1].a == 1);
        CHECK(cmds[2].type == PC_HUD_CMD_RECT && cmds[2].alpha == 0.5f);
        CHECK(cmds[3].type == PC_HUD_CMD_CURSOR && cmds[3].a == -1);
        CHECK(cmds[4].type == PC_HUD_CMD_BAR && cmds[4].a == 70 && cmds[4].b == 140 && cmds[4].c == 1);
        CHECK(cmds[5].type == PC_HUD_CMD_SPRITE && cmds[5].a == 12 && cmds[5].b == (59 | 223 << 6) && cmds[5].c == 16
            && cmds[5].d == 128);
        CHECK(cmds[6].type == PC_HUD_CMD_TEXT && std::string(cmds[6].text, cmds[6].length) == "SLOW!"
            && cmds[6].font == 1 && cmds[6].align == 2 && cmds[6].anchor == 1 && cmds[6].color == 0xC0FF40);
    }
    pc_hud_frame();
    CHECK(hud::command_count() == 0); // nothing in the presented frames' pass
    CHECK(eval_json(p, "flavours[#flavours], glyph_w") == "\"classic\",0");
    CHECK(contains(hud_rpc("{\"action\":\"stats\"}"), "\"classic_frames\":1"));
    pc_ui_menus = 1;
    pc_hud_classic_override = 0;
    CHECK(record_status() == 1);
    pc_hud_frame();
    CHECK(eval_json(p, "flavours[#flavours]") == "\"modern\"");
    CHECK(contains(eval_json(p, "refused"), "the classic flavour only"));
    // a classic draw that raises: -1, the game's packets stay (counted as its fallback)
    write_text(root + "/probe.classic/main.lua", "rood.hud.claim('status', function(e, d) error('classic boom') end)\n");
    pc_lua_tick();
    pc_lua_tick();
    pc_ui_menus = 0;
    pc_hud_classic_override = 1;
    unsigned long long fallback = hud::stats(PC_HUD_STATUS).fallback;
    CHECK(record_status() == 2 && pc_hud_classic_draw(&cmds) == -1);
    CHECK(hud::stats(PC_HUD_STATUS).fallback == fallback + 1 && record_status() == 0);
    pc_ui_menus = 1;
    pc_hud_classic_override = 0;
    std::filesystem::remove_all(root + "/probe.classic");
    pc_lua_tick();
    pc_lua_tick();
    rl::config.watch_vsyncs = 30;
}

/* Claims made for the classic flavour (rood.classic's: rood.hud.claim(kind, fn, {flavour = "classic"})):
 * in the classic look one is honoured without hud_classic_override when the kind's hud_classic_<kind> is
 * on (status by default; not buff), and it outranks a claim for both flavours there, never in the modern
 * look; d.text_raw is the game's raw printer as the game calls it (its string, place, colour word and a
 * typeset for ui_text); d.anchor places the draw's range; a classic-only claim of the Travel prompt and
 * a bad typeset raise. */
static void classic_claims()
{
    std::string root = scratch + "/plugins";
    write_text(root + "/probe.both/plugin.lua", "return { id = 'probe.both', api_version = 1 }\n");
    write_text(root + "/probe.both/main.lua",
        "rood.hud.claim('status', function(e, d) both_drew = e.flavour end)\n");
    write_text(root + "/probe.classic2/plugin.lua", "return { id = 'probe.classic2', api_version = 1 }\n");
    write_text(root + "/probe.classic2/main.lua",
        "look = { blanks = 'one', style = 'status', keep_on_screen = true, margin = 2.5 }\n"
        "rood.hud.claim('status', function(e, d)\n"
        "  d.anchor('right')\n"
        "  d.text_raw('$WELL   TIMED!', 44, 48, 0x408040, look)\n"
        "  d.text_raw('RISK  ZERO', 12, 22, 0x808080)\n"
        "  d.layer(-16)\n"
        "  pen = { d.value(1, 126, 9, 157) }\n"
        "  d.digit(2, 120, 12, 0)\n"
        "  d.layer()\n"
        "  d.bar(10, 18, 157, 253, 'hp')\n"
        "end, { flavour = 'classic' })\n"
        "packed = { rood.draw.xy(126, 9, 0xFFF9 | (0xFFFE << 16)) }\n"
        "borrow = { rood.draw.xy(3, 9, -5) }\n"
        "rood.hud.claim('buff', function(e, d) end, { flavour = 'classic' })\n");
    rl::config.watch_vsyncs = 2;
    pc_lua_tick();
    pc_lua_tick();
    rl::Plugin* p = rl::find("probe.classic2");
    CHECK(p && p->state == rl::PLUGIN_LOADED);
    if (!p || p->state != rl::PLUGIN_LOADED)
        return;
    CHECK(contains(eval_error(p, "rood.hud.claim('travel', function() end, { flavour = 'classic' })"),
        "no classic flavour"));
    CHECK(contains(eval_error(p, "rood.hud.claim('status', function() end, { flavour = 'retro' })"), "invalid option"));
    // (an older plugin's `at` is accepted, whatever it holds, and not used)
    CHECK(eval_error(p, "rood.hud.claim('buff', function(e, d) end, { flavour = 'classic', at = function() error('never') end })").empty());
    CHECK(eval_error(p, "rood.hud.claim('buff', function(e, d) end, { flavour = 'classic', at = 3 })").empty());
    pc_ui_menus = 0;
    pc_hud_classic_override = 0;
    CHECK(pc_hud_honoured(PC_HUD_STATUS) && hud::claimed_classic(PC_HUD_STATUS)); // on by default (status)
    CHECK(pc_hud_honoured(PC_HUD_BUFF));                                      // on by default (buff)
    pc_hud_classic_buff = 0;
    CHECK(!pc_hud_honoured(PC_HUD_BUFF));                                     // hud_classic_buff 0
    pc_hud_classic_buff = 1;
    pc_hud_classic_status = 0;
    CHECK(!pc_hud_honoured(PC_HUD_STATUS) && record_status() == 0);
    pc_hud_classic_status = 1;
    CHECK(record_status() == 2);
    const pc_hud_classic_cmd* cmds = nullptr;
    int n = pc_hud_classic_draw(&cmds);
    CHECK(n == 5 && pc_hud_classic_anchor() == PC_HUD_ANCHOR_RIGHT);
    if (n == 5) {
        CHECK(cmds[2].type == PC_HUD_CMD_VALUE && cmds[2].layer == -16 && cmds[2].a == 1 && cmds[2].b == 157
            && cmds[2].x == 126 && cmds[2].y == 9);
        CHECK(cmds[3].type == PC_HUD_CMD_DIGIT && cmds[3].layer == -16 && cmds[3].a == 2 && cmds[3].b == 0);
        CHECK(cmds[4].type == PC_HUD_CMD_BAR && cmds[4].layer == PC_HUD_LAYER_KIND && cmds[0].layer == PC_HUD_LAYER_KIND);
    }
    CHECK(eval_json(p, "pen[1], pen[2], packed[1], packed[2], borrow[1], borrow[2]") == "108,9,119,8,-2,8");
    CHECK(contains(eval_error(p, "rood.hud.claim('gauges', function() end)"), "classic look's only"));
    if (n == 5) {
        CHECK(cmds[0].type == PC_HUD_CMD_TEXT_RAW && std::string(cmds[0].text) == "$WELL   TIMED!" && cmds[0].x == 44
            && cmds[0].y == 48 && cmds[0].a == 0x408040 && cmds[0].font == 4);
        CHECK(cmds[0].typeset.set == (PC_TYPESET_BLANKS | PC_TYPESET_KEEP | PC_TYPESET_MARGIN)
            && cmds[0].typeset.blanks == 1 && cmds[0].typeset.keep_on_screen == 1 && cmds[0].typeset.margin == 2.5f);
        CHECK(cmds[1].type == PC_HUD_CMD_TEXT_RAW && cmds[1].font == 2 && cmds[1].typeset.set == 0);
    }
    CHECK(eval_json(rl::find("probe.both"), "both_drew") == "null"); // the classic-only claim drew, not the one for both
    write_text(root + "/probe.classic2/main.lua",
        "rood.hud.claim('status', function(e, d) d.text_raw('X', 1, 2, 3, { margin = 1 }) end, "
        "{ flavour = 'classic' })\n");
    pc_lua_tick();
    pc_lua_tick();
    CHECK(record_status() == 2 && pc_hud_classic_draw(&cmds) == -1); // typeset fields need style = "status"
    pc_ui_menus = 1;
    CHECK(record_status() == 1); // the modern look: the claim for both
    pc_hud_frame();
    CHECK(eval_json(rl::find("probe.both"), "both_drew") == "\"modern\"");
    std::filesystem::remove_all(root + "/probe.both");
    std::filesystem::remove_all(root + "/probe.classic2");
    pc_lua_tick();
    pc_lua_tick();
    rl::config.watch_vsyncs = 30;
}

/* hud.<kind> events (task 9): one per appearance, after the tick that saw it, with the element's
 * fields; the name window: an event and a show, never a claim. */
static void hud_events()
{
    setenv("ROOD_DEV", "1", 1);
    rl::Plugin* p = rl::console("@probe-events");
    CHECK(eval_json(p, "seen = {} for _, k in ipairs({ 'status', 'name_window' }) do rood.on('hud.' .. k,"
                       " function(e) seen[#seen + 1] = e.kind .. ':' .. e.text .. ':' .. tostring(e.index) end) end"
                       " return true") == "true");
    CHECK(contains(eval_error(p, "rood.hud.claim('name_window', function() end)"), "is an event"));
    CHECK(eval_json(p, "rood.dev.show('name_window', { text = 'Rending Gale', index = 184 })") == "true");
    pc_lua_tick();
    CHECK(eval_json(p, "#seen, seen[1]") == "1,\"name_window:Rending Gale:184\"");
    pc_lua_tick();
    CHECK(eval_json(p, "#seen") == "1"); // once per appearance
    CHECK(record_status(3) == 0); // (no claim: the game draws it) a new appearance of the status word
    record_status(4);
    pc_lua_tick();
    CHECK(eval_json(p, "#seen, seen[2]") == "2,\"status:SLOW!:nil\"");
    CHECK(contains(hud_rpc("{\"action\":\"list\"}"), "\"kind\":\"name_window\""));
    CHECK(contains(hud_rpc("{\"action\":\"show\",\"kind\":\"name_window\",\"text\":\"Heavy Shot\",\"hold\":false}"),
        "\"ok\":true"));
    pc_lua_tick();
    CHECK(eval_json(p, "#seen, seen[3]") == "3,\"name_window:Heavy Shot:184\"");
    CHECK(contains(hud_rpc("{\"action\":\"stats\"}"), "\"events\":"));
    // the gallery's listing (no save states in this probe: entries listed, not resumable)
    std::string bench = scratch + "/bench";
    setenv("ROOD_BENCH", bench.c_str(), 1);
    write_text(bench + "/held-word.lua", "-- a bench entry\nreturn { name = 'held-word', saved = '2026-10-19 10:00:00',"
                                         " zone = 9, room = 17, room_name = 'Wine Cellar', held = { { kind = 'status',"
                                         " timing = 3, age = 10 }, { kind = 'nope' } } }\n");
    write_text(bench + "/Not A Name.lua", "return {}\n");
    CHECK(eval_json(p, "local l = rood.dev.bench.list() return #l, l[1].name, l[1].room_name, #l[1].held, l[1].held[1],"
                       " l[1].valid") == "1,\"held-word\",\"Wine Cellar\",1,\"status\",false");
    CHECK(contains(eval_error(p, "rood.dev.bench.save('x y')"), "a name is"));
    CHECK(contains(eval_error(p, "rood.dev.bench.save('fine')"), "save states unavailable"));
    CHECK(contains(eval_error(p, "rood.dev.bench.load('held-word')"), "save states unavailable"));
    CHECK(eval_json(p, "rood.dev.bench.current()") == "null");
    CHECK(contains(hud_rpc("{\"action\":\"bench\",\"op\":\"list\"}"), "\"name\":\"held-word\""));
    unsetenv("ROOD_BENCH");
    hud::clear(0);
    unsetenv("ROOD_DEV");
}

/* RPC lua {action "repl"} (lua_repl.cpp): dev mode only; per-session bindings over a
 * sandbox's globals; printed values, JSON results, captured output, errors with
 * tracebacks, incomplete input; a plugin's sandbox (its globals, its module as M, the
 * upvalues of its functions) or a console's; inspection; a HUD draw redefined live (the
 * next frame draws it), then a reload: the file's again and the session starts over;
 * the eval budget, never a counted fault. */
static prefab::Json repl(const std::string& op, const std::string& session, const std::string& plugin,
    const std::string& code, const char* extra = "")
{
    std::string params = "{\"action\":\"repl\",\"op\":" + prefab::json_quote(op);
    if (!session.empty())
        params += ",\"session\":" + prefab::json_quote(session);
    if (!plugin.empty())
        params += ",\"plugin\":" + prefab::json_quote(plugin);
    if (!code.empty())
        params += ",\"code\":" + prefab::json_quote(code);
    params += std::string(extra) + "}";
    std::string reply = rpc(params.c_str());
    prefab::Json j;
    if (reply.rfind("error: ", 0) == 0) {
        j.type = prefab::Json::Object;
        j.set("rpc_error", prefab::Json::str(reply));
        return j;
    }
    CHECK(prefab::json_parse(reply.c_str(), j, nullptr));
    return j;
}
static std::string field(const prefab::Json& j, const char* key)
{
    const prefab::Json* v = j.get(key);
    if (!v)
        return "<none>";
    if (v->type == prefab::Json::String)
        return v->string;
    return prefab::json_write(*v);
}
static std::string first_value(const prefab::Json& j)
{
    const prefab::Json* v = j.get("values");
    return v && v->type == prefab::Json::Array && !v->items.empty() ? v->items[0].string : "<none>";
}
static bool drew(const std::string& text)
{
    for (int i = 0; i < hud::command_count(); ++i)
        if (command_text(i) == text)
            return true;
    return false;
}
static void repl_bridge()
{
    std::string root = scratch + "/plugins";
    unsetenv("ROOD_RPC");
    unsetenv("ROOD_DEV");
    CHECK(contains(field(repl("eval", "a", "", "1"), "rpc_error"), "dev mode only"));
    setenv("ROOD_DEV", "1", 1);
    // session state, printed values and JSON results, the console's sandbox untouched
    prefab::Json r = repl("eval", "a", "", "x = 41");
    CHECK(field(r, "ok") == "true" && field(r, "session") == "a" && field(r, "plugin") == "@console");
    r = repl("eval", "a", "", "x + 1, 'two', { 1, k = true }");
    CHECK(field(r, "values") == "[\"42\", \"\\\"two\\\"\", \"{1, k = true}\"]");
    CHECK(contains(field(r, "results"), "42") && contains(field(r, "results"), "\"two\""));
    CHECK(first_value(repl("eval", "a", "", "_")) == "42"); // the last eval's first value
    CHECK(first_value(repl("eval", "b", "", "x")) == "nil"); // another session
    CHECK(eval_json(rl::console(), "x") == "null");          // the console's own globals
    r = repl("eval", "", "", "1 + 1"); // no session: a new one, named in the reply
    CHECK(field(r, "ok") == "true" && field(r, "session").rfind("s", 0) == 0);
    // print captured, an error with its traceback (and _e), the session still there
    r = repl("eval", "a", "", "print('hello', x) error('boom')");
    CHECK(field(r, "ok") == "false" && contains(field(r, "output"), "hello\\t41"));
    CHECK(contains(field(r, "error"), "boom") && contains(field(r, "traceback"), "stack traceback"));
    CHECK(!contains(field(r, "output"), "boom"));
    CHECK(contains(first_value(repl("eval", "a", "", "_e")), "boom") && first_value(repl("eval", "a", "", "x")) == "41");
    // incomplete input: more lines wanted, nothing run
    r = repl("eval", "a", "", "function twice(n)");
    CHECK(field(r, "incomplete") == "true" && field(r, "ok") == "false");
    CHECK(field(repl("eval", "a", "", "function twice(n)\n  return 2 * n\nend"), "ok") == "true");
    CHECK(first_value(repl("eval", "a", "", "twice(21)")) == "42");
    CHECK(field(repl("eval", "a", "", "x = = 1"), "incomplete") == "<none>"); // a plain syntax error
    // the budget: stopped, never a counted fault, the session goes on
    r = repl("eval", "a", "", "while true do end");
    CHECK(field(r, "ok") == "false" && contains(field(r, "error"), "budget exceeded"));
    CHECK(first_value(repl("eval", "a", "", "x")) == "41");
    // a plugin's sandbox: its globals, its module (M), its locals through upvalues
    write_text(root + "/probe.repl/plugin.lua", "return { id = 'probe.repl', api_version = 1 }\n");
    write_text(root + "/probe.repl/main.lua",
        "local M = { draw = {} }\n"
        "secret = 'a global'\n"
        "local count = 0\n"
        "function bump() count = count + 1 return count end\n"
        "local word = rood.draw.style{ size = 9 }\n"
        "M.draw.status = function(e, d) d.text(word, e.text .. '/file', e.x, e.y) end\n"
        "rood.hud.claim('status', function(e, d) return M.draw.status(e, d) end)\n"
        "return M\n");
    rl::config.watch_vsyncs = 2;
    pc_lua_tick();
    pc_lua_tick();
    rl::Plugin* p = rl::find("probe.repl");
    CHECK(p && p->state == rl::PLUGIN_LOADED);
    if (!p || p->state != rl::PLUGIN_LOADED)
        return;
    unsigned faults = (unsigned)p->stats.faults;
    CHECK(first_value(repl("eval", "p", "probe.repl", "secret")) == "\"a global\"");
    CHECK(first_value(repl("eval", "a", "", "secret")) == "nil");
    CHECK(contains(field(repl("eval", "a", "probe.repl", "1"), "rpc_error"), "evaluates in @console"));
    CHECK(contains(field(repl("eval", "q", "probe.nope", "1"), "rpc_error"), "no loaded plugin"));
    CHECK(contains(first_value(repl("eval", "p", "", "M.draw.status")), "function<probe.repl/main.lua:6>"));
    CHECK(first_value(repl("eval", "p", "", "repl.getupvalue(bump, 'count')")) == "0");
    CHECK(first_value(repl("eval", "p", "", "bump(), repl.getupvalue(bump, 'count')")) == "1");
    CHECK(first_value(repl("eval", "p", "", "repl.setupvalue(bump, 'count', 10) and bump()")) == "11");
    CHECK(repl("eval", "p", "", "mine = 1 function bump() return -1 end").get("ok")->boolean);
    CHECK(eval_json(p, "mine, bump()") == "null,-1"); // a new name the session's; the plugin's own redefined
    p->stats.faults = faults;
    r = repl("eval", "p", "", "while true do end");
    CHECK(p->state == rl::PLUGIN_LOADED && p->fault_times.empty() && contains(field(r, "error"), "budget"));
    // inspection
    r = repl("inspect", "p", "", "", ",\"what\":\"plugins\"");
    CHECK(contains(field(r, "result"), "\"id\": \"probe.repl\"") && contains(field(r, "result"), "\"name\": \"draw\""));
    r = repl("inspect", "p", "", "", ",\"what\":\"claims\"");
    CHECK(contains(field(r, "result"), "\"owner\": \"probe.repl\"") && contains(field(r, "result"), "probe.repl/main.lua:7"));
    CHECK(contains(field(repl("inspect", "p", "", "", ",\"what\":\"exports\""), "result"), "\"name\": \"draw\""));
    CHECK(contains(field(repl("inspect", "p", "", "", ",\"what\":\"queries\""), "result"), "rood.game.mode()"));
    CHECK(contains(field(repl("inspect", "p", "", "", ",\"what\":\"complete\",\"arg\":\"x = rood.hud.cl\""), "result"),
        "\"x = rood.hud.claim\""));
    CHECK(contains(field(repl("inspect", "p", "", "", ",\"what\":\"upvalues\",\"arg\":\"M.draw.status\""), "result"),
        "\"word\""));
    r = repl("describe", "p", "", "rood.hud");
    CHECK(contains(field(r, "result"), "\"key\": \"claim\"") && contains(field(r, "result"), "\"metatable\": \"locked\""));
    r = repl("describe", "p", "", "M.draw.status");
    CHECK(contains(field(r, "result"), "\"line\": 6") && contains(field(r, "result"), "\"source\": \"probe.repl/main.lua\""));
    CHECK(contains(field(repl("inspect", "p", "", "", ",\"what\":\"nope\""), "error"), "no inspection"));
    // a draw redefined live: the next frame draws it (through the module, then a claim of its own)
    CHECK(record_status() == 1);
    pc_hud_frame();
    CHECK(drew("SLOW!/file"));
    CHECK(field(repl("eval", "p", "", "M.draw.status = function(e, d) d.text(repl.getupvalue(repl.claim('status'), 'M')"
                                      " and rood.draw.style{ size = 9 }, e.text .. '/repl', e.x, e.y) end"), "ok") == "true");
    CHECK(record_status() == 1);
    pc_hud_frame();
    CHECK(drew("SLOW!/repl") && !drew("SLOW!/file"));
    CHECK(field(repl("eval", "p", "", "s9 = rood.draw.style{ size = 9 } rood.hud.claim('status', function(e, d)"
                                      " d.text(s9, e.text .. '/claim', e.x, e.y) end)"), "ok") == "true");
    CHECK(record_status() == 1);
    pc_hud_frame();
    CHECK(drew("SLOW!/claim"));
    // the file reloaded: its draw again, the session starts over (said once)
    CHECK(field(repl("eval", "p", "", "repl.reload()"), "ok") == "true");
    CHECK(record_status() == 1);
    pc_hud_frame();
    CHECK(drew("SLOW!/file") && !drew("SLOW!/claim") && !drew("SLOW!/repl"));
    r = repl("eval", "p", "", "s9, mine, secret");
    CHECK(contains(field(r, "reset"), "probe.repl reloaded") && field(r, "values") == "[\"nil\", \"nil\", \"\\\"a global\\\"\"]");
    CHECK(field(repl("eval", "p", "", "1"), "reset") == "<none>");
    // sessions listed and closed
    CHECK(contains(field(repl("sessions", "", "", ""), "sessions"), "\"session\": \"p\""));
    r = repl("close", "a", "", "");
    CHECK(!contains(field(r, "sessions"), "\"session\": \"a\""));
    CHECK(first_value(repl("eval", "a", "", "x")) == "nil"); // a new session of that name
    CHECK(contains(field(repl("close", "zz", "", ""), "rpc_error"), "no session"));
    std::filesystem::remove_all(root + "/probe.repl");
    rl::scan();
    pc_lua_tick();
    pc_lua_tick();
    rl::config.watch_vsyncs = 30;
    unsetenv("ROOD_DEV");
}

/* rood.game's source in this probe (the game's is hud/query_bridge.c): a record the
 * cases fill, and how often it was read. */
static pc_game_query fake_game;
static int fake_fills;
extern "C" void pc_game_query_fill(pc_game_query* out)
{
    ++fake_fills;
    *out = fake_game;
}
extern "C" int pc_game_query_room_names(int zone, int room, char* area, int area_size, char* name, int name_size)
{
    std::snprintf(area, (size_t)area_size, "Wine Cellar %d", zone);
    std::snprintf(name, (size_t)name_size, "Room %d", room);
    return 1;
}

/* rood.game (lua_api_game.cpp): read-only tables, one per query per vsync, the game read
 * at most once a vsync; the modes from the record's flags. */
static void game_queries()
{
    rl::Plugin* p = rl::console("@probe-game");
    fake_game = pc_game_query();
    fake_game.zone = fake_game.room = -1;
    pc_lua_tick();
    CHECK(eval_json(p, "rood.game.ashley(), rood.game.room(), rood.game.mode(), rood.game.first_person()")
        == "null,null,\"none\",false");
    fake_game.field = fake_game.ashley = 1;
    fake_game.hp = 120, fake_game.max_hp = 150, fake_game.mp = 40, fake_game.max_mp = 60, fake_game.risk = 33;
    fake_game.str = 101, fake_game.intel = 99, fake_game.agl = 98;
    fake_game.x = 10, fake_game.y = -20, fake_game.z = 30, fake_game.facing = 1024;
    fake_game.zone = 9, fake_game.room = 17;
    fake_game.status_count = 2;
    std::snprintf(fake_game.statuses[0].name, sizeof fake_game.statuses[0].name, "Poison");
    fake_game.statuses[0].seconds = -1;
    std::snprintf(fake_game.statuses[1].name, sizeof fake_game.statuses[1].name, "STR Up");
    fake_game.statuses[1].buff = 1, fake_game.statuses[1].seconds = 40;
    pc_lua_tick();
    int fills = fake_fills;
    CHECK(eval_json(p, "local a = rood.game.ashley() return a.hp, a.max_hp, a.mp, a.risk, a.str, a.int, a.agl,"
                       " a.position.x, a.position.y, a.facing, a.battle")
        == "120,150,40,33,101,99,98,10,-20,1024,false");
    CHECK(eval_json(p, "local s = rood.game.ashley().statuses return #s, s[1].name, s[1].buff, s[2].name, s[2].buff,"
                       " s[2].seconds") == "2,\"Poison\",false,\"STR Up\",true,40");
    CHECK(eval_json(p, "rood.game.ashley() == rood.game.ashley(), rood.game.room() == rood.game.room()")
        == "true,true"); // the same table within a vsync
    CHECK(fake_fills == fills + 1); // the game read once this vsync
    CHECK(contains(eval_error(p, "rood.game.ashley().hp = 1"), "read-only"));
    CHECK(contains(eval_error(p, "rood.game.ashley().position.x = 1"), "read-only"));
    CHECK(contains(eval_error(p, "rood.game.ashley().statuses[1] = 1"), "read-only"));
    CHECK(eval_json(p, "local r = rood.game.room() return r.zone, r.room, r.area, r.name")
        == "9,17,\"Wine Cellar 9\",\"Room 17\"");
    CHECK(eval_json(p, "rood.game.mode()") == "\"field\"");
    eval_json(p, "kept = rood.game.ashley()");
    fake_game.hp = 7, fake_game.battle = 1, fake_game.first_person = 1;
    CHECK(eval_json(p, "rood.game.ashley().hp") == "120"); // until the next vsync
    pc_lua_tick();
    CHECK(eval_json(p, "rood.game.ashley().hp, kept.hp, kept ~= rood.game.ashley(), rood.game.mode(),"
                       " rood.game.first_person()") == "7,120,true,\"battle\",true");
    fake_game.menu = 1;
    pc_lua_tick();
    CHECK(eval_json(p, "rood.game.mode()") == "\"menu\"");
    fake_game.event = 1;
    pc_lua_tick();
    CHECK(eval_json(p, "rood.game.mode()") == "\"cutscene\"");
    fake_game.ashley = 0;
    pc_lua_tick();
    CHECK(eval_json(p, "rood.game.ashley()") == "null");
    fake_game = pc_game_query();
    pc_lua_tick();
}


/* The photo mode foundation in Lua (lua_api_photo.cpp; pc/docs/Extensions.md "Photo mode foundation")
 * over a fake host (photo.h, post.h's overrides): each function exists only with its grant (no master
 * switch: they are not elevated), calls reach the host as the plugin, values convert both ways, a
 * capture path needs fs.write, input events reach the handler (a raising one gives the input back),
 * what the host took back is told to the plugin, and an unload gives everything back. */
namespace fake_photo {
std::vector<std::string> calls;
std::string paused_by, camera_owner, input_owner, refuse;
int hidden;
float format;
std::vector<pc_photo_event> queue;
std::map<std::string, std::string> post; /* key -> the override's text */
pc_photo_pose pose;
struct Notice {
    std::string owner, what, reason;
};
std::vector<Notice> notices;
int capture_id;
void call(const std::string& c) { calls.push_back(c); }
bool called(const std::string& c) { return std::find(calls.begin(), calls.end(), c) != calls.end(); }
}
extern "C" {
/* The game's glyph advances (BATTLE.PRG; rood.classic's d.font_width in lua_api_hud.cpp): none in this probe. */
char vs_battle_characterWidths[512];
/* classic_parity.c's immediate-draw uploads and MENUF record (lua_api_hud.cpp's d.image_load, the menuf kinds):
 * none in this probe (the probe sees classic_parity.h through draw_items.h). */
const void* pc_classic_immediate_upload(int, int*, int*, int*, int*) { return nullptr; }
pc_classic_menuf* pc_classic_menuf_calls(void) { return nullptr; }
int pc_photo_pause(const char* owner, char* why, int size)
{
    if (!fake_photo::refuse.empty()) {
        snprintf(why, (size_t)size, "%s", fake_photo::refuse.c_str());
        return -1;
    }
    fake_photo::paused_by = owner;
    fake_photo::call(std::string("pause ") + owner);
    return 0;
}
void pc_photo_resume(const char* owner)
{
    if (fake_photo::paused_by == owner)
        fake_photo::paused_by.clear();
}
int pc_photo_paused(void) { return !fake_photo::paused_by.empty(); }
int pc_photo_camera_begin(const char* owner, char*, int)
{
    fake_photo::camera_owner = owner;
    fake_photo::pose = pc_photo_pose{};
    fake_photo::pose.fov = 25;
    return 0;
}
void pc_photo_camera_finish(const char* owner)
{
    if (fake_photo::camera_owner == owner)
        fake_photo::camera_owner.clear();
}
int pc_photo_camera_owner(char* out, int size)
{
    snprintf(out, (size_t)size, "%s", fake_photo::camera_owner.c_str());
    return !fake_photo::camera_owner.empty();
}
int pc_photo_camera_get(pc_photo_pose* out)
{
    *out = fake_photo::pose;
    return !fake_photo::camera_owner.empty();
}
int pc_photo_camera_set(const char* owner, const pc_photo_pose* pose, unsigned mask, char* why, int size)
{
    if (fake_photo::camera_owner != owner) {
        snprintf(why, (size_t)size, "the camera is not begun");
        return -1;
    }
    if (mask & PC_POSE_POSITION)
        memcpy(fake_photo::pose.position, pose->position, sizeof pose->position);
    if (mask & PC_POSE_TARGET)
        memcpy(fake_photo::pose.target, pose->target, sizeof pose->target);
    if (mask & PC_POSE_FOV)
        fake_photo::pose.fov = pose->fov;
    if (mask & PC_POSE_ROLL)
        fake_photo::pose.roll = pose->roll;
    if (mask & PC_POSE_COLLISION)
        fake_photo::pose.collision = pose->collision;
    fake_photo::call("set " + std::to_string(mask));
    return 0;
}
int pc_photo_camera_orbit(const char*, float yaw, float pitch, float zoom, char*, int)
{
    fake_photo::pose.yaw += yaw, fake_photo::pose.pitch += pitch;
    fake_photo::call("orbit " + std::to_string((int)zoom));
    return 0;
}
int pc_photo_camera_move(const char*, float right, float, float, char*, int)
{
    fake_photo::pose.position[0] += right;
    return 0;
}
void pc_photo_ui_hide(const char* owner, int flags)
{
    fake_photo::hidden = flags;
    fake_photo::call(std::string("hide ") + owner + " " + std::to_string(flags));
}
int pc_photo_ui_hidden(void) { return fake_photo::hidden; }
void pc_photo_format_set(const char*, float aspect) { fake_photo::format = aspect; }
float pc_photo_format(void) { return fake_photo::format; }
static int fake_format_colour;
void pc_photo_format_colour_set(const char*, int rgb) { fake_format_colour = rgb; }
int pc_photo_format_colour(void) { return fake_format_colour; }
const char* pc_photo_dir(void) { return "photos"; }
int pc_photo_capture(const char* owner, const char* path, int scale, char* path_out, int path_size, char*, int)
{
    snprintf(path_out, (size_t)path_size, "%s", path ? path : "photos/rood-boi-1.png");
    fake_photo::call(std::string("capture ") + owner + " " + std::to_string(scale));
    return ++fake_photo::capture_id;
}
int pc_photo_capture_result_get(int id, pc_photo_capture_result* out)
{
    memset(out, 0, sizeof *out);
    out->done = out->ok = 1;
    out->width = 640, out->height = 480, out->scale = 1;
    snprintf(out->path, sizeof out->path, "photos/rood-boi-%d.png", id);
    return id <= fake_photo::capture_id;
}
int pc_photo_input_capture(const char* owner, int on)
{
    if (on) {
        if (!fake_photo::input_owner.empty() && fake_photo::input_owner != owner)
            return -1;
        fake_photo::input_owner = owner;
    } else if (fake_photo::input_owner == owner)
        fake_photo::input_owner.clear();
    return 0;
}
int pc_photo_input_owner(char* out, int size)
{
    snprintf(out, (size_t)size, "%s", fake_photo::input_owner.c_str());
    return !fake_photo::input_owner.empty();
}
int pc_photo_input_events(pc_photo_event* out, int max)
{
    int n = 0;
    while (n < max && !fake_photo::queue.empty()) {
        out[n++] = fake_photo::queue.front();
        fake_photo::queue.erase(fake_photo::queue.begin());
    }
    return n;
}
void pc_photo_input_state_get(pc_photo_input_state* out)
{
    memset(out, 0, sizeof *out);
    out->buttons = 1u << 6; /* cross */
    out->left[0] = 0.5f;
}
void pc_photo_release(const char* owner)
{
    fake_photo::call(std::string("release ") + owner);
    pc_photo_resume(owner);
    pc_photo_camera_finish(owner);
    pc_photo_input_capture(owner, 0);
    fake_photo::hidden = 0;
    fake_photo::format = 0;
}
int pc_photo_notice_next(char* owner, int owner_size, char* what, int what_size, char* reason, int reason_size)
{
    if (fake_photo::notices.empty())
        return 0;
    snprintf(owner, (size_t)owner_size, "%s", fake_photo::notices[0].owner.c_str());
    snprintf(what, (size_t)what_size, "%s", fake_photo::notices[0].what.c_str());
    snprintf(reason, (size_t)reason_size, "%s", fake_photo::notices[0].reason.c_str());
    fake_photo::notices.erase(fake_photo::notices.begin());
    return 1;
}
int pc_post_field_count(void) { return 2; }
int pc_post_field_info(int index, pc_post_field_desc* out)
{
    static const char names[] = "ashley\0centre\0";
    memset(out, 0, sizeof *out);
    if (index == 0) {
        *out = { "dof_fstop", "float", "Lens|Depth of Field", "f-stop", "", nullptr, nullptr, 1, 1.2f, 22, { 2.8f },
            1, 0 };
        return 1;
    }
    if (index == 1) {
        *out = { "dof_focus", "enum", "Lens|Depth of Field", "Focus", "", names, names, 1, 0, 1, { 0 }, 0, 1 };
        return 1;
    }
    return 0;
}
int pc_post_field_find(const char* key) { return !strcmp(key, "dof_fstop") ? 0 : !strcmp(key, "dof_focus") ? 1 : -1; }
int pc_post_value_text(const char* key, char* out, int size)
{
    auto it = fake_photo::post.find(key);
    snprintf(out, (size_t)size, "%s", it != fake_photo::post.end() ? it->second.c_str()
            : !strcmp(key, "dof_fstop") ? "2.8" : "ashley");
    return pc_post_field_find(key) < 0 ? -1 : 0;
}
int pc_post_override_set(const char*, const char* key, const char* value, char* why, int size)
{
    if (pc_post_field_find(key) < 0) {
        snprintf(why, (size_t)size, "no post field '%s'", key);
        return -1;
    }
    fake_photo::post[key] = value;
    return 0;
}
void pc_post_override_clear(const char* owner, const char* key)
{
    fake_photo::call(std::string("post clear ") + owner + (key ? std::string(" ") + key : std::string()));
    if (key)
        fake_photo::post.erase(key);
    else
        fake_photo::post.clear();
}
}

static void photo_foundation()
{
    std::string root = scratch + "/plugins";
    write_text(root + "/probe.photo/plugin.lua",
        "return { id = 'probe.photo', api_version = 1, capabilities = { 'game.pause', 'camera', 'post', 'ui.hide', "
        "'capture', 'input.capture' } }\n");
    write_text(root + "/probe.photo/main.lua",
        "got, released = {}, nil\n"
        "rood.on('photo.released', function(e) released = e.what .. ' ' .. e.reason end)\n"
        "rood.on('photo.capture', function(e) shot = e.path end)\n");
    rl::scan();
    rl::config_changed();
    pc_lua_tick();
    rl::Plugin* p = rl::find("probe.photo");
    CHECK(p && p->state == rl::PLUGIN_LOADED);
    CHECK(eval_json(p, "rood.camera, rood.post, rood.ui, rood.capture, rood.input, rood.game.pause, "
                       "type(rood.game.paused)") == "null,null,null,null,null,null,\"function\"");
    std::string error;
    for (const char* cap : { "game.pause", "camera", "post", "ui.hide", "capture", "input.capture" })
        CHECK(rl::grant("probe.photo", cap, false, &error));
    CHECK(!rl::config.elevated);
    pc_lua_tick(); /* not elevated: no master switch */
    p = rl::find("probe.photo");
    CHECK(p->granted.size() == 6);
    CHECK(eval_json(p, "type(rood.camera.orbit), type(rood.post.set), type(rood.ui.hide), type(rood.capture.photo), "
                       "type(rood.input.capture), type(rood.game.pause), rood.plugin.elevated")
        == "\"function\",\"function\",\"function\",\"function\",\"function\",\"function\",false");
    /* pause */
    fake_photo::refuse = "cannot pause now: loading (no room)";
    CHECK(eval_json(p, "rood.game.pause()") == "null,\"cannot pause now: loading (no room)\"");
    fake_photo::refuse.clear();
    CHECK(eval_json(p, "rood.game.pause(), rood.game.paused()") == "true,true" && fake_photo::paused_by == "probe.photo");
    /* camera */
    CHECK(eval_json(p, "rood.camera.get()") == "null");
    CHECK(eval_json(p, "rood.camera.set{ fov = 30 }") == "null,\"the camera is not begun\"");
    CHECK(eval_json(p, "rood.camera.begin(), rood.camera.active()") == "true,true");
    CHECK(eval_json(p, "rood.camera.set{ position = { 1, 2, 3 }, target = { x = 4, y = 5, z = 6 }, fov = 30, "
                       "roll = 5, collision = true }")
        == "true");
    CHECK(fake_photo::called("set " + std::to_string(PC_POSE_POSITION | PC_POSE_TARGET | PC_POSE_FOV | PC_POSE_ROLL
                                  | PC_POSE_COLLISION)));
    CHECK(eval_json(p, "local c = rood.camera.get() return c.position.y, c.target.z, c.fov, c.roll, c.collision")
        == "2,6,30,5,true");
    CHECK(contains(eval_error(p, "rood.camera.set{ position = { 1, 'x', 3 } }"), "position"));
    CHECK(eval_json(p, "rood.camera.orbit(10, 5, 2)") == "true" && fake_photo::called("orbit 2"));
    /* post */
    CHECK(eval_json(p, "local l = rood.post.list() return #l, l[1].key, l[1].min, l[2].choices[2], l[3].key, l[4].key, "
                       "l[5].key")
        == "5,\"dof_fstop\",1.2000000476837158,\"centre\",\"preset\",\"format\",\"format_color\"");
    CHECK(eval_json(p, "rood.post.set('format_color', 0xFFFFFF), rood.post.get('format_color'), "
                       "rood.post.set('format_color', -1)")
        == "true,16777215,null,\"format_color: 0xRRGGBB (0 to 16777215)\"");
    CHECK(eval_json(p, "rood.post.reset('format_color') return rood.post.get('format_color')") == "0");
    CHECK(eval_json(p, "rood.post.set('dof_fstop', 1.5), rood.post.get('dof_fstop')") == "true,1.5");
    CHECK(eval_json(p, "rood.post.set('dof_focus', 'centre'), rood.post.get('dof_focus')") == "true,\"centre\"");
    CHECK(eval_json(p, "rood.post.set('nope', 1)") == "null,\"no post field 'nope'\"");
    CHECK(eval_json(p, "rood.post.set('format', 2.39), rood.post.get('format') > 2.38, rood.post.set('format', 9)")
        == "true,true,null,\"format: an aspect ratio 0..5 (0: the whole picture)\"");
    CHECK(eval_json(p, "local o = rood.post.overrides() return o.dof_fstop, o.dof_focus, o.format")
        == "\"1.5\",\"centre\",\"2.39\"");
    /* ui */
    CHECK(eval_json(p, "rood.ui.hide{ hud = true }, rood.ui.hidden().hud, rood.ui.hidden().overlay") == "true,true,false");
    CHECK(fake_photo::hidden == PC_PHOTO_HIDE_HUD);
    CHECK(eval_json(p, "rood.ui.hide()") == "true" && fake_photo::hidden == 7);
    CHECK(contains(eval_error(p, "rood.ui.hide{ menus = true }"), "unknown layer"));
    /* capture */
    CHECK(eval_json(p, "rood.capture.photo{ scale = 2 }")
        == "\"photos/rood-boi-1.png\",1,\"scale > 1 is not supported yet: the photo is the window's picture (scale 1), "
           "nothing upscaled\"");
    CHECK(contains(eval_json(p, "rood.capture.photo{ path = 'out/x.png' }"), "fs.write"));
    CHECK(contains(eval_error(p, "rood.capture.photo{ scale = 9 }"), "scale"));
    CHECK(eval_json(p, "rood.capture.status(1).ok, rood.capture.status(1).width") == "true,640");
    pc_lua_tick(); /* the finished capture told */
    CHECK(eval_json(p, "shot") == "\"photos/rood-boi-1.png\"");
    /* input */
    CHECK(eval_json(p, "rood.input.capture(function(e) got[#got + 1] = e end), rood.input.captured()") == "true,true");
    pc_photo_event e;
    memset(&e, 0, sizeof e);
    e.type = PC_PHOTO_EVENT_BUTTON, e.down = 1;
    snprintf(e.name, sizeof e.name, "circle");
    snprintf(e.device, sizeof e.device, "pad");
    fake_photo::queue.push_back(e);
    pc_lua_tick();
    CHECK(eval_json(p, "#got >= 1, got[1].type, got[1].name, got[1].down, got[1].device, got[1].held.cross, "
                       "got[1].left.x")
        == "true,\"button\",\"circle\",true,\"pad\",true,0.5");
    CHECK(eval_json(p, "rood.input.state().held.cross") == "true");
    CHECK(eval_json(p, "rood.input.capture(function(e) error('boom') end)") == "true");
    fake_photo::queue.push_back(e);
    pc_lua_tick();
    CHECK(fake_photo::input_owner.empty()); /* a raising handler gave the input back */
    /* what the host took back, told */
    fake_photo::notices.push_back({ "probe.photo", "everything", "the safety" });
    pc_lua_tick();
    CHECK(eval_json(p, "released") == "\"everything the safety\"");
    /* an unload (a reload) gives everything back */
    CHECK(eval_json(p, "rood.game.pause(), rood.camera.begin(), rood.ui.hide(), rood.post.set('dof_fstop', 2)")
        == "true,true,true,true");
    fake_photo::calls.clear();
    p->reload_requested = true;
    pc_lua_tick();
    CHECK(fake_photo::called("release probe.photo") && fake_photo::called("post clear probe.photo"));
    CHECK(fake_photo::paused_by.empty() && fake_photo::camera_owner.empty() && fake_photo::hidden == 0
        && fake_photo::post.empty());
    /* revoked: the functions go at once (the plugin reloads) */
    CHECK(rl::grant("probe.photo", "camera", true, &error));
    pc_lua_tick();
    CHECK(eval_json(rl::find("probe.photo"), "rood.camera, type(rood.post)") == "null,\"table\"");
    rl::set_enabled("probe.photo", false);
    pc_lua_tick();
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::printf("usage: lua_probe <scratch directory>\n");
        return 2;
    }
    scratch = argv[1];
    std::filesystem::remove_all(scratch);
    std::filesystem::create_directories(scratch + "/plugins");
    setenv("ROOD_PLUGINS", (scratch + "/plugins").c_str(), 1);
    setenv("ROOD_PLUGIN_DATA", (scratch + "/data").c_str(), 1);
    setenv("ROOD_PLUGINS_SHIPPED", "", 1);
    lua_core();
    allocator_cap();
    budgets();
    values_and_calls();
    sandbox();
    core_api();
    events();
    timers();
    registry();
    files_and_hash();
    plugins_on_disk();
    storage();
    capabilities();
    links();
    hash_coverage();
    host_memory();
    hot_reload();
    test_harness();
    rpc_actions();
    hud_layer();
    classic_flavour();
    classic_claims();
    hud_events();
    game_queries();
    repl_bridge();
    photo_foundation();
    if (failures) {
        std::printf("lua_probe: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("lua_probe: ok\n");
    return 0;
}
