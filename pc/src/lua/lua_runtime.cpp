// The extension system's runtime (pc/docs/Extensions.md): each plugin's own
// Lua state, protected calls with budgets and tracebacks, faults (a plugin
// that keeps failing is disabled at the next safe point, lua_plugins.cpp
// settle), the log the console and the RPC read, console sandboxes and
// eval, and the Lua helpers the API files share. Everything runs on the
// game thread (pc/docs/Extensions.md "Where Lua runs") but the plugins' ticks,
// on the plugin thread (lua_pipeline.cpp); run() refuses any other thread, and
// lets one thread at a time into a plugin's state (its gate).
#include "rl_internal.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#ifndef _WIN32
#include <pthread.h>
#endif

namespace rl {
namespace {
std::atomic<int> in_progress; /* calls into any plugin, on either thread */
unsigned long long next_seq = 1;
unsigned long long owner_thread;
bool owner_known;

unsigned long long thread_id()
{
#ifdef _WIN32
    return (unsigned long long)GetCurrentThreadId();
#else
    return (unsigned long long)pthread_self();
#endif
}

std::deque<LogLine>& log_buffer()
{
    static auto* lines = new std::deque<LogLine>();
    return *lines;
}

struct Job {
    const std::function<void(lua_State*)>* body;
};

int trampoline(lua_State* L)
{
    Job* job = (Job*)lua_touserdata(L, 1);
    lua_settop(L, 0);
    Plugin* p = plugin_of(L);
    std::vector<int> unrefs;
    {
        std::lock_guard<std::mutex> hold(host_lock()); /* (a Value's function reference goes on either thread) */
        unrefs.swap(p->pending_unrefs);
    }
    for (int ref : unrefs)
        luaL_unref(L, LUA_REGISTRYINDEX, ref);
    try {
        (*job->body)(L);
    } catch (const std::exception& e) {
        return luaL_error(L, "internal error: %s", e.what());
    }
    return 0;
}

/* ROOD_LUA_SLOW_MS=N (diagnostic): every rood call that took longer than N ms is logged, with its name. */
void slow_call(lua_State* L, double spent)
{
    static double limit = [] {
        const char* env = getenv("ROOD_LUA_SLOW_MS");
        return env ? atof(env) / 1000.0 : 0.0;
    }();
    if (limit <= 0 || spent < limit)
        return;
    lua_Debug ar;
    const char* name = "?";
    if (lua_getstack(L, 0, &ar) && lua_getinfo(L, "n", &ar) && ar.name)
        name = ar.name;
    std::fprintf(stderr, "[lua] %s: slow rood call '%s': %.2f ms\n", plugin_of(L)->id().c_str(), name, spent * 1000);
}

int traceback(lua_State* L)
{
    plugin_of(L)->mem.grace = 256 * 1024; /* room for the text when the cap is what failed */
    const char* message = lua_tostring(L, 1);
    if (!message)
        message = lua_pushfstring(L, "(error object is a %s value)", luaL_typename(L, 1));
    luaL_traceback(L, L, message, 1);
    return 1;
}

/* Tests: host work made slow (config.slow_call_*): CPU spent, as host work would. */
static void spin_cpu(double ms)
{
    double until = budget_now() + ms / 1000.0, wall = now_seconds() + 1;
    volatile unsigned spin = 0;
    while (budget_now() < until && now_seconds() < wall)
        spin = spin + 1;
    (void)spin;
}
void test_slow_call(lua_State* L)
{
    if (!config.slow_call_plugin.empty() && plugin_of(L)->id() != config.slow_call_plugin)
        return;
    lua_Debug ar;
    if (!lua_getstack(L, 0, &ar) || !lua_getinfo(L, "n", &ar) || !ar.name || config.slow_call_name != ar.name)
        return;
    spin_cpu(config.slow_call_ms);
}

/* Every rood function: the budget checked on the way in; the time inside it is the host's (host_time),
 * the outermost call's only (a call that runs Lua, a draw callback, times its own calls once). Lua is
 * built as C++ (its errors are exceptions), so the timer's destructor runs when a call raises too. */
struct HostTimer {
    lua_State* L;
    Plugin* p;
    bool counted, outer;
    double start, wall;
    explicit HostTimer(lua_State* l) : L(l), p(plugin_of(l))
    {
        counted = p && p->budget.active;
        outer = counted && p->budget.host_depth++ == 0;
        start = outer ? budget_now() : 0;
        wall = outer ? now_seconds() : 0;
    }
    ~HostTimer()
    {
        if (!counted || !p->budget.active || p->budget.host_depth <= 0)
            return;
        --p->budget.host_depth;
        if (outer) {
            double spent = budget_now() - start;
            host_time(p, spent);
            if (!std::uncaught_exceptions())
                slow_call(L, now_seconds() - wall); /* (the wall clock: a call that waits shows too) */
        }
    }
};
/* The immediate functions a tick runs on the plugin thread itself: the log (host_lock) and the clocks. */
bool thread_safe(const char* name)
{
    static const char* const names[] = { "rood.log", "rood.warn", "rood.error", "rood.clock.game", "rood.clock.real", "rood.clock.budget" };
    if (!name)
        return false;
    for (const char* n : names)
        if (!std::strcmp(n, name))
            return true;
    return false;
}

/* Upvalues: the function, its class (lua_api_table.cpp; API_UNKNOWN until open_rood's walk names it) and its name. */
int guarded_call(lua_State* L)
{
    lua_CFunction f = lua_tocfunction(L, lua_upvalueindex(1));
    check_budget(L);
    int results;
    try {
        HostTimer timer(L);
        if (config.slow_call_ms > 0)
            test_slow_call(L);
        int cls = (int)lua_tointeger(L, lua_upvalueindex(2));
        if (cls > API_IMMEDIATE && (view_active() || plugin_of(L)->view.pending))
            results = view_call(L, f, cls); /* a tick: its reads from the cut's view, its writes queued */
        else if (on_plugin_thread() && !thread_safe(lua_tostring(L, lua_upvalueindex(3))))
            results = game_call(L, f, false); /* a tick's other immediate function (a handler, a timer, storage) */
        else
            results = f(L);
    } catch (const std::exception& e) {
        return luaL_error(L, "internal error: %s", e.what());
    }
    return results;
}

int locked_newindex(lua_State* L)
{
    return luaL_error(L, "rood is read-only (cannot set '%s')", luaL_tolstring(L, 2, nullptr));
}
/* # of a read-only view: its table's (rood.game's lists). */
int locked_len(lua_State* L)
{
    lua_pushinteger(L, (lua_Integer)lua_rawlen(L, lua_upvalueindex(1)));
    return 1;
}
int raw_next(lua_State* L)
{
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_settop(L, 2);
    if (lua_next(L, 1))
        return 2;
    lua_pushnil(L);
    return 1;
}
int locked_pairs(lua_State* L)
{
    lua_pushcfunction(L, raw_next);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_pushnil(L);
    return 3;
}

void warn_to_log(void* ud, const char* message, int tocont)
{
    static std::string pending;
    Plugin* p = (Plugin*)ud;
    if (pending.empty() && !tocont && message[0] == '@')
        return; /* a control message ("@on") */
    pending += message;
    if (!tocont) {
        log(LOG_WARN, p->id(), pending);
        pending.clear();
    }
}

std::string clipped(const std::string& text)
{
    if (text.size() <= RL_MAX_LOG_LINE)
        return text;
    return text.substr(0, RL_MAX_LOG_LINE) + "... (" + std::to_string(text.size()) + " bytes)";
}
} // namespace

/* The element a hud draw is given, marshalled before its Lua runs (slow_call name "element"). */
void test_slow_marshal(Plugin* p)
{
    if (config.slow_call_ms > 0 && config.slow_call_name == "element"
        && (config.slow_call_plugin.empty() || p->id() == config.slow_call_plugin))
        spin_cpu(config.slow_call_ms);
}

void log(int level, const std::string& plugin, const std::string& full)
{
    static const char* const levels[] = { "info", "warn", "error" };
    std::string text = clipped(full);
    std::lock_guard<std::mutex> hold(host_lock());
    std::fprintf(stderr, "[lua] %s%s%s: %s\n", plugin.c_str(), plugin.empty() ? "" : " ", levels[level], text.c_str());
    log_buffer().push_back({ next_seq++, level, plugin, text });
    while (log_buffer().size() > 2000)
        log_buffer().pop_front();
}
std::deque<LogLine> log_lines()
{
    std::lock_guard<std::mutex> hold(host_lock());
    return log_buffer();
}
unsigned long long log_last_seq()
{
    std::lock_guard<std::mutex> hold(host_lock());
    return next_seq - 1;
}

const char* state_name(int state)
{
    switch (state) {
    case PLUGIN_LOADED:
        return "loaded";
    case PLUGIN_FAILED:
        return "failed";
    case PLUGIN_DISABLED:
        return "disabled";
    default:
        return "off";
    }
}

std::vector<std::unique_ptr<Plugin>>& all()
{
    static auto* list = new std::vector<std::unique_ptr<Plugin>>();
    return *list;
}
Plugin* find(const std::string& id)
{
    for (auto& p : all())
        if (p->id() == id)
            return p.get();
    return nullptr;
}

std::vector<ApiOpener>& api_openers()
{
    static auto* list = new std::vector<ApiOpener>();
    return *list;
}
std::vector<PluginHook>& unload_hooks()
{
    static auto* list = new std::vector<PluginHook>();
    return *list;
}
std::vector<Hook>& poll_hooks()
{
    static auto* list = new std::vector<Hook>();
    return *list;
}
std::vector<Hook>& tick_hooks()
{
    static auto* list = new std::vector<Hook>();
    return *list;
}
std::vector<Hook>& flush_hooks()
{
    static auto* list = new std::vector<Hook>();
    return *list;
}
std::vector<ApiOpener>& dev_openers()
{
    static auto* list = new std::vector<ApiOpener>();
    return *list;
}
std::vector<RpcAction>& rpc_actions()
{
    static auto* list = new std::vector<RpcAction>();
    return *list;
}

bool on_game_thread()
{
    if (!owner_known) {
        owner_thread = thread_id();
        owner_known = true;
    }
    return thread_id() == owner_thread;
}
int calls_in_progress() { return in_progress; }
void count_call(int delta) { in_progress += delta; }

void push_cfunction(lua_State* L, lua_CFunction f)
{
    lua_pushcfunction(L, f);
    lua_pushinteger(L, API_UNKNOWN);
    lua_pushnil(L);
    lua_pushcclosure(L, guarded_call, 3);
}
void annotate(lua_State* L, int idx, ApiClass cls, const std::string& name)
{
    idx = lua_absindex(L, idx);
    if (lua_tocfunction(L, idx) != guarded_call)
        return; /* a Lua function (rood.test's), or a capability's stub */
    lua_pushinteger(L, cls);
    lua_setupvalue(L, idx, 2);
    lua_pushlstring(L, name.data(), name.size());
    lua_setupvalue(L, idx, 3);
}
void set_cfunction(lua_State* L, int table, const char* name, lua_CFunction f)
{
    table = lua_absindex(L, table);
    push_cfunction(L, f);
    lua_setfield(L, table, name);
}
void lock_table(lua_State* L)
{
    lua_newtable(L);          /* the view */
    lua_createtable(L, 0, 5); /* its metatable */
    lua_pushvalue(L, -3);
    lua_setfield(L, -2, "__index");
    lua_pushvalue(L, -3);
    lua_pushcclosure(L, locked_pairs, 1);
    lua_setfield(L, -2, "__pairs");
    lua_pushcfunction(L, locked_newindex);
    lua_setfield(L, -2, "__newindex");
    lua_pushvalue(L, -3);
    lua_pushcclosure(L, locked_len, 1);
    lua_setfield(L, -2, "__len");
    lua_pushliteral(L, "locked");
    lua_setfield(L, -2, "__metatable");
    lua_setmetatable(L, -2);
    lua_remove(L, -2);
}

bool open_state(Plugin* p, std::string* error)
{
    p->mem = Memory();
    p->mem.cap = (size_t)(config.memory_mb * 1048576.0);
    p->budget = Budget();
    p->pending_unrefs.clear();
    p->L = new_state(p);
    if (!p->L) {
        if (error)
            *error = "cannot create a Lua state (is the memory cap too small?)";
        return false;
    }
    lua_setwarnf(p->L, warn_to_log, p);
    bool ok = run(p, "open", BUDGET_LOAD, [p](lua_State* L) {
        open_sandbox(L, p);
        open_rood(L, p);
    }, error);
    if (!ok)
        close_state(p);
    return ok;
}

void close_state(Plugin* p)
{
    if (!p->L)
        return;
    begin_budget(p, BUDGET_LOAD); /* finalizers run under a budget too */
    ++in_progress;
    lua_close(p->L);
    --in_progress;
    end_budget(p);
    p->L = nullptr;
    p->pending_unrefs.clear();
}

bool run(Plugin* p, const char* what, BudgetKind kind, const std::function<void(lua_State*)>& body, std::string* error)
{
    if (!p || !p->L) {
        if (error)
            *error = "not loaded";
        return false;
    }
    if (!on_game_thread() && !on_plugin_thread()) {
        log(LOG_ERROR, p->id(), std::string(what) + ": called off the game thread; refused");
        if (error)
            *error = "called off the game thread";
        return false;
    }
    bool newly = gate_take(p); /* a tick of it on the other thread: this waits for it, or for its call to the game */
    struct Give {
        Plugin* p;
        bool newly;
        ~Give() { gate_give(p, newly); }
    } give{ p, newly };
    if (!p->L) { /* (closed meanwhile) */
        if (error)
            *error = "not loaded";
        return false;
    }
    lua_State* L = p->L;
    if (!lua_checkstack(L, 4)) {
        if (error)
            *error = "Lua stack exhausted";
        return false;
    }
    /* The outermost call on this thread: a call the game thread makes while the plugin's tick waits for one of its own
     * has its own budget (on this thread's clock); the tick's comes back after it. */
    bool top = p->depth == 0 || (newly && p->depth > 0);
    Budget parked = p->budget;
    bool nested_top = top && p->depth > 0;
    if (top)
        begin_budget(p, kind);
    ++p->depth;
    ++in_progress;
    Job job{ &body };
    int base = lua_gettop(L);
    lua_pushcfunction(L, traceback);
    lua_pushcfunction(L, trampoline);
    lua_pushlightuserdata(L, &job);
    int status = lua_pcall(L, 1, 0, base + 1);
    std::string message;
    if (status == LUA_OK && top && p->budget.killed) {
        /* killed where the error was caught (a coroutine's resume) and returned before the
         * next check: still a runaway, for the fault policy too */
        status = LUA_ERRRUN;
        lua_pushfstring(L, "budget exceeded (caught and returned from: %s)", what);
    }
    if (status != LUA_OK) {
        const char* text = lua_tostring(L, -1);
        message = clipped(text ? text : "(error without a message)");
    }
    lua_settop(L, base);
    --p->depth;
    --in_progress;
    bool killed = p->budget.killed;
    bool wall_timeout = p->budget.wall_timeout;
    if (top && kind == BUDGET_VIEW) {
        end_budget(p);
    } else if (top) {
        double ms = end_budget(p);
        p->stats.calls++;
        p->stats.total_ms += ms;
        if (ms > p->stats.max_ms)
            p->stats.max_ms = ms;
    }
    if (nested_top)
        resume_budget(p, parked);
    if (status == LUA_OK)
        return true;
    // A wall-clock cutoff bounds the call but cannot tell execution from preemption.
    fault(p, what, message, killed, (kind == BUDGET_CALL || kind == BUDGET_LOAD) && !wall_timeout);
    if (error)
        *error = message;
    return false;
}

void fault(Plugin* p, const char* what, const std::string& message, bool killed, bool counted)
{
    p->stats.faults++;
    if (killed)
        p->stats.kills++;
    log(LOG_ERROR, p->id(), std::string(what) + ": " + message);
    if (!counted || p->console || p->state != PLUGIN_LOADED || !p->disable_reason.empty())
        return;
    double now = now_seconds();
    p->fault_times.push_back(now);
    while (!p->fault_times.empty() && now - p->fault_times.front() > config.fault_window_s)
        p->fault_times.erase(p->fault_times.begin());
    if ((int)p->fault_times.size() >= config.fault_limit) {
        char window[32];
        std::snprintf(window, sizeof window, "%g", config.fault_window_s);
        p->disable_reason = std::to_string(p->fault_times.size()) + " faults within " + window + " s (last: "
            + message.substr(0, message.find('\n')) + ")";
    }
}

bool eval(Plugin* p, const std::string& code, std::vector<Value>* results, std::string* error)
{
    return run(p, "eval", BUDGET_TEST, [&](lua_State* L) {
        std::string expression = "return " + code;
        if (luaL_loadbufferx(L, expression.data(), expression.size(), "=eval", "t") != LUA_OK) {
            lua_pop(L, 1);
            if (luaL_loadbufferx(L, code.data(), code.size(), "=eval", "t") != LUA_OK)
                lua_error(L);
        }
        lua_call(L, 0, LUA_MULTRET);
        if (results)
            for (int k = 1; k <= lua_gettop(L); k++)
                results->push_back(Value::from_lua(L, k));
    }, error);
}

Plugin* console(const std::string& name)
{
    if (Plugin* p = find(name))
        return p;
    auto made = std::make_unique<Plugin>();
    Plugin* p = made.get();
    p->manifest.id = p->manifest.name = name;
    p->console = true;
    all().push_back(std::move(made));
    ++p->generation;
    std::string error;
    if (open_state(p, &error)) {
        p->state = PLUGIN_LOADED;
        p->status = "loaded";
    } else {
        p->state = PLUGIN_FAILED;
        p->status = error;
    }
    return p;
}

} // namespace rl
