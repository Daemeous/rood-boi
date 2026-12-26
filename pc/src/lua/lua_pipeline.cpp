// The plugin thread (T1 W4 step 3: pc/docs/plans/2026-12-20-t1-host-off-the-game-thread.md sections 4 and 11).
//
// A fixed pipeline: the tick of cut N (every plugin's "tick" handlers and game-time timers, tick_work) runs on the
// thread rood-plugin while the game runs field N+1; at cut N+1 the game thread waits for it if it has not finished
// (tick_join), then applies its queued writes and publishes the views (lua_view.cpp) and hands over the tick of N+1
// (tick_start). Where its writes land never depends on how long it took: a tick longer than a field makes the game
// wait instead, and that is counted for the plugin it waited for (its tick's cost, the waits and their total: RPC lua
// stats, the console's plugin list) and logged (config.wait_warn_ms, once in 10 s a plugin).
//
// One thread at a time in a plugin's state: its gate (gate_take/gate_give, taken by run()). A call the game thread
// makes into a plugin while that plugin's tick runs waits for it; other plugins' calls do not. What a tick may do on
// the plugin thread: its own Lua, reads served from its view, writes queued, the log and the clocks. Everything else
// (a game function, a read not in the view, another immediate function, a call into another plugin) is a game call
// (game_call): the tick lets go of its gate and waits, and the game thread runs the call at the next cut, in the
// plugin's state, its queue applied first when it has one.
#include "rl_internal.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#ifndef _WIN32
#include <pthread.h>
#endif

namespace rl {
namespace {
thread_local bool plugin_thread;
thread_local double parked_s; /* the tick's time waiting for its game calls (not its cost) */
thread_local int gates_held; /* gates this thread holds */
std::atomic<bool> tick_parked{ false };     /* the tick out waits for a game call: it goes no further before the cut */
std::atomic<Plugin*> game_waits{ nullptr };  /* the plugin whose tick a call of the game thread's waits for */

struct Call {
    lua_State* L;
    Plugin* p;
    lua_CFunction f;
    bool apply;
    int nargs;
    bool done = false, ok = false;
};
/* One item of a tick, as it ran (wall clock). */
struct Ran {
    Plugin* p;
    double start, end, cost;
};
struct Pipe {
    std::mutex m;
    std::condition_variable cv;
    std::thread thread; /* started (joined at shutdown) */
    bool job = false;    /* a tick is out (handed over, not finished) */
    bool fresh = false;  /* handed over, not picked up yet */
    bool closing = false;
    std::vector<TickItem> items;
    Value payload;
    std::vector<Ran> ran;
    Call* call = nullptr; /* the tick's call waiting for the game thread */
};
Pipe& pipe()
{
    static auto* p = new Pipe(); /* (never destroyed: the thread outlives static destructors) */
    return *p;
}

void loop()
{
    plugin_thread = true;
#if !defined(_WIN32) && defined(__linux__)
    pthread_setname_np(pthread_self(), "rood-plugin");
#endif
    Pipe& q = pipe();
    for (;;) {
        std::vector<TickItem> items;
        Value payload;
        {
            std::unique_lock<std::mutex> lk(q.m);
            q.cv.wait(lk, [&] { return q.fresh || q.closing; });
            if (!q.fresh)
                return; /* closing, no tick out: the thread ends (tick_shutdown joins it) */
            q.fresh = false;
            items.swap(q.items);
            payload = q.payload;
        }
        std::vector<Ran> ran;
        view_tick(true);
        for (size_t k = 0; k < items.size(); k++) {
            const TickItem& item = items[k];
            double start = now_seconds(), parked = parked_s;
            run_tick_item(item, payload);
            double end = now_seconds();
            ran.push_back({ item.plugin, start, end, (end - start) - (parked_s - parked) });
            bool last = true; /* its last item: its tick is over, the game thread's calls into it go on */
            for (size_t j = k + 1; j < items.size() && last; j++)
                last = items[j].plugin != item.plugin;
            if (last) {
                std::lock_guard<std::mutex> lk(item.plugin->gate_mutex);
                item.plugin->tick_due = false;
                item.plugin->gate_cv.notify_all();
            }
        }
        view_tick(false);
        std::lock_guard<std::mutex> lk(q.m);
        q.ran.swap(ran);
        q.job = false;
        q.cv.notify_all();
    }
}

/* The game thread, at the cut: one call of the tick's. Its arguments are the parked function's (the plugin's state's
 * current frame); the results are left above them, or the error. */
int serve_body(lua_State* L)
{
    Call* c = (Call*)lua_touserdata(L, 1);
    lua_remove(L, 1);
    if (c->apply)
        view_apply_queue(L, c->p, true);
    return c->f(L);
}
void serve(Call* c)
{
    Plugin* p = c->p;
    bool newly = gate_take(p); /* (let go by the parked tick) */
    lua_State* L = c->L;
    Budget parked = p->budget;
    begin_budget(p, BUDGET_CALL); /* the call's own, on this thread's clock; the tick's comes back after */
    ++p->depth;
    count_call(1);
    lua_checkstack(L, c->nargs + 4);
    lua_pushcfunction(L, serve_body);
    lua_pushlightuserdata(L, c);
    for (int k = 1; k <= c->nargs; k++)
        lua_pushvalue(L, k);
    c->ok = lua_pcall(L, c->nargs + 1, LUA_MULTRET, 0) == LUA_OK;
    count_call(-1);
    --p->depth;
    end_budget(p);
    resume_budget(p, parked);
    ++p->stats.game_calls;
    gate_give(p, newly);
}

std::string num(double v)
{
    char text[32];
    std::snprintf(text, sizeof text, "%.4f", v);
    return text;
}
} // namespace

bool on_plugin_thread() { return plugin_thread; }

std::mutex& host_lock()
{
    static auto* m = new std::mutex();
    return *m;
}

bool gate_take(Plugin* p)
{
    std::thread::id me = std::this_thread::get_id();
    std::unique_lock<std::mutex> lk(p->gate_mutex);
    if (p->gate_owner == me) {
        ++p->gate_depth;
        return false;
    }
    bool waits_tick = !plugin_thread && gates_held == 0; /* (holding another's, it might be the one the tick needs) */
    /* Its tick waits for a game call (or another plugin's, ahead of it, does): it gets no further before the cut, so
     * the call goes first, as it would at that point every time. */
    auto free = [&] {
        return p->gate_owner == std::thread::id() && (!waits_tick || !p->tick_due || p->parked || tick_parked);
    };
    if (waits_tick)
        game_waits = p;
    double start = free() ? 0 : now_seconds();
    p->gate_cv.wait(lk, free);
    if (waits_tick)
        game_waits = nullptr;
    p->gate_owner = me;
    p->gate_depth = 1;
    ++gates_held;
    if (start > 0 && !plugin_thread) { /* a call of the game's during the field waited for its tick (its own now) */
        ++p->stats.held;
        p->stats.held_ms += (now_seconds() - start) * 1000.0;
    }
    return true;
}

void gate_give(Plugin* p, bool)
{
    std::lock_guard<std::mutex> lk(p->gate_mutex);
    if (--p->gate_depth <= 0) {
        p->gate_depth = 0;
        p->gate_owner = std::thread::id();
        --gates_held;
        p->gate_cv.notify_all();
    }
}

int game_call(lua_State* L, lua_CFunction f, bool apply_first)
{
    Plugin* p = plugin_of(L);
    Call c{ L, p, f, apply_first, lua_gettop(L) };
    int depth;
    {
        std::lock_guard<std::mutex> lk(p->gate_mutex); /* the game thread's calls into this plugin may run meanwhile */
        depth = p->gate_depth;
        p->gate_depth = 0;
        p->gate_owner = std::thread::id();
        p->parked = true;
        p->gate_cv.notify_all();
    }
    tick_parked = true;
    if (Plugin* w = game_waits.load(); w && w != p) {
        std::lock_guard<std::mutex> lk(w->gate_mutex);
        w->gate_cv.notify_all();
    }
    double start = now_seconds();
    Pipe& q = pipe();
    bool refused;
    {
        std::unique_lock<std::mutex> lk(q.m);
        refused = q.closing;
        if (!refused) {
            q.call = &c;
            q.cv.notify_all();
            q.cv.wait(lk, [&] { return c.done || q.closing; });
            if (!c.done) {
                q.call = nullptr;
                refused = true;
            }
        }
    }
    tick_parked = false;
    parked_s += now_seconds() - start;
    {
        std::unique_lock<std::mutex> lk(p->gate_mutex);
        p->gate_cv.wait(lk, [&] { return p->gate_owner == std::thread::id(); });
        p->gate_owner = std::this_thread::get_id();
        p->gate_depth = depth;
        p->parked = false;
    }
    if (refused)
        return luaL_error(L, "the game is closing");
    if (!c.ok)
        return lua_error(L);
    return lua_gettop(L) - c.nargs;
}

void tick_start(std::vector<TickItem> items, const Value& payload)
{
    if (items.empty())
        return;
    Pipe& q = pipe();
    std::lock_guard<std::mutex> lk(q.m);
    if (q.closing)
        return;
    if (!q.thread.joinable())
        q.thread = std::thread(loop);
    for (const TickItem& item : items) {
        std::lock_guard<std::mutex> gate(item.plugin->gate_mutex);
        item.plugin->tick_due = true;
    }
    q.items = std::move(items);
    q.payload = payload;
    q.ran.clear();
    q.job = true;
    q.fresh = true;
    q.cv.notify_all();
}

bool tick_running()
{
    Pipe& q = pipe();
    std::lock_guard<std::mutex> lk(q.m);
    return q.job;
}

void tick_join()
{
    Pipe& q = pipe();
    std::unique_lock<std::mutex> lk(q.m);
    if (!q.job && q.ran.empty())
        return;
    double waited_from = now_seconds();
    bool waited = q.job;
    std::vector<std::pair<Plugin*, double>> served; /* the game thread's own work for a tick: not a wait for it */
    while (q.job) {
        if (q.call && !q.call->done) {
            Call* c = q.call;
            lk.unlock();
            double start = now_seconds();
            serve(c);
            served.push_back({ c->p, now_seconds() - start });
            lk.lock();
            c->done = true;
            q.call = nullptr;
            q.cv.notify_all();
            continue;
        }
        q.cv.wait(lk);
    }
    double waited_to = now_seconds();
    std::vector<Ran> ran;
    ran.swap(q.ran);
    lk.unlock();
    /* Each plugin's cost this cut, and the share of the wait its items were running in. */
    std::vector<Plugin*> seen;
    for (const Ran& r : ran)
        if (std::find(seen.begin(), seen.end(), r.p) == seen.end())
            seen.push_back(r.p);
    for (Plugin* p : seen) {
        double cost = 0, wait = 0;
        for (const Ran& r : ran)
            if (r.p == p) {
                cost += r.cost;
                if (waited)
                    wait += std::max(0.0, std::min(r.end, waited_to) - std::max(r.start, waited_from));
            }
        for (const auto& s : served)
            if (s.first == p)
                wait = std::max(0.0, wait - s.second);
        Stats& s = p->stats;
        s.ticks++;
        s.tick_ms = cost * 1000.0;
        s.tick_max_ms = std::max(s.tick_max_ms, s.tick_ms);
        s.tick_total_ms += s.tick_ms;
        s.wait_ms = wait * 1000.0;
        if (wait > 0) {
            s.waits++;
            s.wait_max_ms = std::max(s.wait_max_ms, s.wait_ms);
            s.wait_total_ms += s.wait_ms;
        }
        double now = now_seconds();
        if (s.wait_ms >= config.wait_warn_ms && now - s.warned_at >= 10) {
            s.warned_at = now;
            char text[200];
            std::snprintf(text, sizeof text,
                "its tick made the game wait %.1f ms at a cut (the tick took %.1f ms; %llu waits, %.0f ms in all)",
                s.wait_ms, s.tick_ms, (unsigned long long)s.waits, s.wait_total_ms);
            log(LOG_WARN, p->id(), text);
        }
    }
}

void tick_shutdown()
{
    Pipe& q = pipe();
    std::unique_lock<std::mutex> lk(q.m);
    q.closing = true;
    q.cv.notify_all();
    bool ended = q.cv.wait_for(lk, std::chrono::seconds(1), [&] { return !q.job; });
    std::thread t = std::move(q.thread);
    lk.unlock();
    if (!t.joinable())
        return;
    if (ended)
        t.join(); /* (no tick out: the thread returns from its wait; none is left in this library's code) */
    else {
        std::fprintf(stderr, "[lua] shutdown: a plugin tick is still running after 1 s; its thread is left running\n");
        t.detach();
    }
}

std::string pipeline_json(const Plugin& p)
{
    const Stats& s = p.stats;
    return ",\"tick\":{\"ticks\":" + std::to_string(s.ticks) + ",\"ms\":" + num(s.tick_ms) + ",\"max_ms\":"
        + num(s.tick_max_ms) + ",\"total_ms\":" + num(s.tick_total_ms) + ",\"waits\":" + std::to_string(s.waits)
        + ",\"wait_ms\":" + num(s.wait_ms) + ",\"wait_max_ms\":" + num(s.wait_max_ms) + ",\"wait_total_ms\":"
        + num(s.wait_total_ms) + ",\"game_calls\":" + std::to_string(s.game_calls) + ",\"held\":" + std::to_string(s.held)
        + ",\"held_ms\":" + num(s.held_ms) + "}";
}

} // namespace rl
