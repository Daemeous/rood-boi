// The safety nets every plugin state has (pc/docs/Extensions.md, "Budgets"):
// an allocator that counts a plugin's memory and refuses past its cap; an
// instruction and CPU-time budget per call (a count hook every
// RL_HOOK_STEP instructions; once exceeded, every following instruction
// fails, so pcall cannot swallow it); the same clock inside the C loops a
// plugin can make long: the string pattern matcher, plain find,
// table.insert / remove / move / sort (lstrlib.c, ltablib.c: luai_patternstep,
// luai_cwork; pc/third_party/lua/ROOD-NOTES.md).
#include "rl_internal.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <x86intrin.h>
#endif

namespace rl {

Config config;
thread_local unsigned long long pattern_steps; /* (each thread's: the plugin thread runs ticks) */

double now_seconds()
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

#ifdef _WIN32
/* Windows: the cycles the calling thread ran (GetThreadTimes ticks in 15.6 ms steps, too coarse for a 4 ms budget). They come
 * without a unit, so they are used only where they prove to be the time stamp counter's, which runs at one rate: a short spin
 * counts as many of one as of the other. A spin the system interrupted counts fewer: another try. Seconds a cycle; 0: no such
 * clock (Wine has none). */
static double thread_cycle_seconds()
{
    for (int i = 0; i < 8; ++i) {
        ULONG64 ran = 0, ran_end = 0;
        const double start = now_seconds();
        const unsigned long long stamp = __rdtsc();
        if (!QueryThreadCycleTime(GetCurrentThread(), &ran))
            return 0;
        double end;
        do
            end = now_seconds();
        while (end - start < 0.0005);
        QueryThreadCycleTime(GetCurrentThread(), &ran_end);
        const double stamps = (double)(__rdtsc() - stamp), cycles = (double)(ran_end - ran);
        if (cycles > 0.98 * stamps && cycles < 1.02 * stamps)
            return (end - start) / cycles;
    }
    return 0;
}
static double cycle_seconds()
{
    static const double seconds = thread_cycle_seconds();
    return seconds;
}
bool budget_clock_is_thread() { return cycle_seconds() > 0; }
#elif defined(CLOCK_THREAD_CPUTIME_ID)
bool budget_clock_is_thread() { return true; }
#else
bool budget_clock_is_thread() { return false; }
#endif

/* The budgets' clock: the calling thread's own CPU time (the game's, or the plugin thread's for a tick), so that time the thread did not run (the OS gave the
 * core to another process or the thread waited on the GPU) is never a plugin's: a
 * runaway loop burns CPU and still stops at the same budget. Without such a clock (budget_clock_is_thread) it is the
 * monotonic one, and a call it stops is not counted toward disabling the plugin (wall_timeout). */
double budget_now()
{
#ifdef _WIN32
    ULONG64 ran;
    const double unit = cycle_seconds();
    return unit > 0 && QueryThreadCycleTime(GetCurrentThread(), &ran) ? (double)ran * unit : now_seconds();
#elif !defined(CLOCK_THREAD_CPUTIME_ID)
    return now_seconds();
#else
    struct timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
#endif
}

void* alloc(void* ud, void* ptr, size_t osize, size_t nsize)
{
    Memory* m = (Memory*)ud;
    size_t old = ptr ? osize : 0; /* without ptr, osize is a type tag */
    if (nsize == 0) {
        free(ptr);
        m->used -= old;
        return nullptr;
    }
    if (nsize > old && m->cap && m->used - old + nsize > m->cap + m->grace) {
        ++m->refusals;
        return nullptr; /* Lua raises "not enough memory" */
    }
    void* p = realloc(ptr, nsize);
    if (!p)
        return nsize <= old ? ptr : nullptr; /* Lua assumes shrinking never fails */
    m->used = m->used - old + nsize;
    if (nsize > old)
        ++m->allocations;
    if (m->used > m->peak)
        m->peak = m->used;
    return p;
}

lua_State* new_state(Plugin* p)
{
    lua_State* L = lua_newstate(alloc, &p->mem);
    if (L) {
        *(Plugin**)lua_getextraspace(L) = p; /* threads created later copy it */
        /* The collector never runs by itself: its steps inside a handler would be the handler's time. The
         * host collects between calls (collect_garbage); an allocation the cap refuses still collects
         * in full before it fails (lua's emergency collection ignores this stop). */
        lua_gc(L, LUA_GCSTOP);
        /* (a reload's new state too: its collector's steps the host's size, collect_garbage keeps it in step after) */
        p->gc_step = config.gc_step_log2;
        lua_gc(L, LUA_GCINC, 0, 0, p->gc_step);
    }
    return L;
}

Plugin* plugin_of(lua_State* L) { return *(Plugin**)lua_getextraspace(L); }

void budget_error(lua_State* L, const Budget& b, const char* where)
{
    char text[240];
    double elapsed = (budget_now() - b.start) * 1000.0;
    std::snprintf(text, sizeof text,
        "budget exceeded%s: %.1f ms and %lld instructions (limits %.1f ms, %lld; host work excluded: %.1f ms)",
        where, elapsed - b.host * 1000.0, b.instructions, b.limit_ms, b.max_instructions, b.host * 1000.0);
    luaL_error(L, "%s", text);
}

void host_time(Plugin* p, double seconds)
{
    if (!p || !p->budget.active || seconds <= 0)
        return;
    Budget& b = p->budget;
    double excluded = std::min(seconds, std::max(0.0, b.host_limit - b.host));
    b.host += excluded;
    b.deadline += excluded;
}

static bool stop_budget(Budget& b)
{
    if (!b.killed) {
        const bool out_of_instructions = b.instructions > b.max_instructions;
        b.killed = out_of_instructions || budget_now() > b.deadline;
        b.wall_timeout = b.killed && !out_of_instructions && !budget_clock_is_thread();
    }
    return b.killed;
}

void check_budget(lua_State* L)
{
    Plugin* p = plugin_of(L);
    if (!p || !p->budget.active)
        return;
    Budget& b = p->budget;
    if (stop_budget(b))
        budget_error(L, b, "");
}

/* Every RL_HOOK_STEP instructions (every instruction once a call is over
 * budget, so that pcall cannot swallow the error and go on). */
static void hook(lua_State* L, lua_Debug*)
{
    Plugin* p = plugin_of(L);
    if (!p)
        return;
    Budget& b = p->budget;
    int count = lua_gethookcount(L);
    b.instructions += count;
    if (!b.active)
        return;
    if (stop_budget(b)) {
        if (count != 1)
            lua_sethook(L, hook, LUA_MASKCOUNT, 1);
        if (p->L && p->L != L) /* killed in a coroutine: its resumer stops at once too */
            lua_sethook(p->L, hook, LUA_MASKCOUNT, 1);
        budget_error(L, b, "");
    }
    if (count != RL_HOOK_STEP) /* a coroutine left at 1 by an earlier call's kill */
        lua_sethook(L, hook, LUA_MASKCOUNT, RL_HOOK_STEP);
}

void begin_budget(Plugin* p, BudgetKind kind)
{
    Budget& b = p->budget;
    bool load = kind == BUDGET_LOAD || kind == BUDGET_TEST; /* a view's publish is call-sized */
    b.active = true;
    b.killed = false;
    b.wall_timeout = false;
    b.instructions = 0;
    b.limit_ms = load ? config.load_budget_ms : config.budget_ms;
    b.max_instructions = load ? config.load_budget_instructions : config.budget_instructions;
    b.wall_start = now_seconds();
    b.start = budget_now();
    b.deadline = b.start + b.limit_ms / 1000.0;
    b.host = 0;
    b.host_limit = load ? 0 : config.host_budget_ms / 1000.0; /* a load's budget is already generous */
    b.host_depth = 0;
    lua_sethook(p->L, hook, LUA_MASKCOUNT, RL_HOOK_STEP);
}

void resume_budget(Plugin* p, const Budget& parked)
{
    p->budget = parked;
    if (p->L)
        lua_sethook(p->L, hook, LUA_MASKCOUNT, parked.killed ? 1 : RL_HOOK_STEP);
}

double end_budget(Plugin* p)
{
    p->budget.active = false;
    p->mem.grace = 0;
    return (now_seconds() - p->budget.wall_start) * 1000.0; /* (the stats: the wall clock's) */
}

/* The host's collection, once per frame per plugin, outside every handler: steps of the incremental collector
 * while the heap is past its pause and the frame's gc_budget_ms lasts (the next frame goes on), a full
 * collection at once when the heap nears its cap. */
void collect_garbage()
{
    for (auto& up : all()) {
        Plugin* p = up.get();
        if (!p->L || p->depth > 0 || p->budget.active || !on_game_thread())
            continue;
        size_t used = p->mem.used;
        bool full = p->mem.cap && (double)used > config.gc_full_fraction * (double)p->mem.cap;
        if (!full && !p->gc_cycle && used < p->gc_next)
            continue;
        double start = budget_now();
        begin_budget(p, BUDGET_CALL); /* a finalizer is plugin code: it is budgeted like a handler */
        ++p->depth;
        count_call(1);
        bool done = full;
        if (full) {
            lua_gc(p->L, LUA_GCCOLLECT);
        } else {
            if (p->gc_step != config.gc_step_log2) { /* (a step a small part of the frame's budget: the loop below keeps it) */
                p->gc_step = config.gc_step_log2;
                lua_gc(p->L, LUA_GCINC, 0, 0, p->gc_step);
            }
            p->gc_cycle = true;
            double limit = start + config.gc_budget_ms / 1000.0;
            do
                done = lua_gc(p->L, LUA_GCSTEP, 0) != 0;
            while (!done && budget_now() < limit);
        }
        count_call(-1);
        --p->depth;
        end_budget(p);
        if (done) {
            p->gc_cycle = false;
            p->gc_next = (size_t)((double)p->mem.used * std::max(config.gc_pause, 1.1));
            /* (a big heap's next cycle starts while the frame's steps can still finish it: its pause past the full
             * collection's threshold would make every collection a full one, a frame's hitch) */
            if (p->mem.cap) {
                size_t early = (size_t)(config.gc_full_fraction * 0.8 * (double)p->mem.cap);
                if (p->gc_next > early)
                    p->gc_next = std::max(early, p->mem.used + 1);
            }
            ++p->stats.gc_cycles;
        }
        double ms = (budget_now() - start) * 1000.0;
        p->stats.gc_total_ms += ms;
        p->stats.gc_max_ms = std::max(p->stats.gc_max_ms, ms);
    }
}

} // namespace rl

/* lstrlib.c and ltablib.c (luai_patternstep, luai_cwork): C loops where the
 * instruction hook never fires (the pattern matcher's steps, plain find's
 * compares weighted by their length, table.insert / remove / move / sort):
 * the clock is read every 1024 units of work. */
void rood_lua_work(lua_State* L, size_t units)
{
    static thread_local unsigned long long next_check = 1024;
    rl::pattern_steps += units;
    if (rl::pattern_steps < next_check)
        return;
    next_check = rl::pattern_steps + 1024;
    rl::Plugin* p = rl::plugin_of(L);
    if (!p || !p->budget.active)
        return;
    rl::Budget& b = p->budget;
    if (rl::stop_budget(b))
        rl::budget_error(L, b, " in a C loop (a string pattern, find, or table.insert/remove/move/sort)");
}
