/* The input latency probe (input_latency.h). */
#include "input_latency.h"
#include "game_clock.h"
#include <SDL3/SDL.h>
#include <time.h>

enum { IDLE, PUSHED, QUEUED, TAKEN, SNAPSHOT, POSTED, SHOWN };
#define PROBE_WHICH 0x524F4F44u /* the probe's key event (SDL_KeyboardEvent.which): no keyboard has this id */

static int stage; /* (atomic) the step the probe reached */
static int busy;  /* (atomic) a probe is running */
static unsigned probe_bit;
static pc_latency_record rec;

static int at(int s) { return __atomic_load_n(&stage, __ATOMIC_ACQUIRE) == s; }
static void reach(int s) { __atomic_store_n(&stage, s, __ATOMIC_RELEASE); }
static int is_probe(const SDL_Event* e) { return e->type == SDL_EVENT_KEY_DOWN && e->key.which == PROBE_WHICH; }

void pc_latency_queued(const SDL_Event* e)
{
    if (is_probe(e) && at(PUSHED)) {
        rec.queued = pc_clock_now();
        reach(QUEUED);
    }
}
void pc_latency_taken(const SDL_Event* e)
{
    if (is_probe(e) && at(QUEUED)) {
        rec.taken = pc_clock_now();
        rec.taken_field_start = pc_clock_field_start();
        reach(TAKEN);
    }
}
void pc_latency_snapshot(unsigned buttons)
{
    if (at(TAKEN) && (buttons & probe_bit)) {
        rec.snapshot = pc_clock_now();
        rec.snapshot_field_start = pc_clock_field_start();
        reach(SNAPSHOT);
    }
}
void pc_latency_mark(int step, long long when)
{
    if (at(POSTED))
        *(long long*)((char*)&rec + step) = when;
}
int pc_latency_post(void)
{
    if (!at(SNAPSHOT))
        return 0;
    rec.posted = pc_clock_now();
    reach(POSTED);
    return 1;
}
void pc_latency_shown(long long when, int sim)
{
    if (at(POSTED)) {
        rec.shown = when;
        rec.sim = sim;
        reach(SHOWN);
    }
}

static void sleep_until(long long ns)
{
    struct timespec t = { (time_t)(ns / 1000000000LL), (long)(ns % 1000000000LL) };
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL);
}
static void push_key(SDL_EventType type, SDL_Keycode key)
{
    SDL_Event e;
    SDL_zero(e);
    e.type = type;
    e.key.timestamp = SDL_GetTicksNS();
    e.key.which = PROBE_WHICH;
    e.key.key = key;
    e.key.scancode = SDL_GetScancodeFromKey(key, NULL);
    e.key.down = type == SDL_EVENT_KEY_DOWN;
    SDL_PushEvent(&e);
}

int pc_latency_probe(SDL_Keycode key, unsigned bit, double phase, long long hold_ns, long long timeout_ns, pc_latency_record* out)
{
    int expected = 0;
    if (!__atomic_compare_exchange_n(&busy, &expected, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return -1;
    long long field = pc_clock_field_ns(), now = pc_clock_now();
    /* The game thread's field start (an aligned 64-bit word it writes once a field): the press goes at `phase` of a field after it,
     * at least 0.2 ms from now. A held game (no fields: start 0 or long past) takes it at once. */
    long long start = pc_clock_field_start(), when = now;
    if (start > 0 && now - start < 10 * field) {
        when = start + (long long)(phase * (double)field);
        while (when < now + 200000)
            when += field;
    }
    SDL_zero(rec);
    rec.field_ns = field;
    probe_bit = bit;
    reach(PUSHED);
    sleep_until(when);
    rec.push = pc_clock_now();
    push_key(SDL_EVENT_KEY_DOWN, key);
    long long limit = rec.push + timeout_ns;
    while (!at(SHOWN) && pc_clock_now() < limit)
        sleep_until(pc_clock_now() + 250000);
    int seen = at(SHOWN);
    reach(IDLE);
    *out = rec;
    if (pc_clock_now() < rec.push + hold_ns)
        sleep_until(rec.push + hold_ns);
    push_key(SDL_EVENT_KEY_UP, key);
    __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
    return seen;
}
