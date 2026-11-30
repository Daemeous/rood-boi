#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "render_jitter.h"

static struct {
    int on; /* -1 unread */
    uint64_t state;
    volatile char lock; /* the renderer thread and the game thread both come here: the generator and the counters are taken under it */
    unsigned max_us, per_mille;
    unsigned long long calls[PC_JITTER_POINTS], sleeps[PC_JITTER_POINTS], slept_us;
} j __attribute__((section(".data.rood_host"))) = { -1 }; /* host state: not in snapshots */

static unsigned next(void)
{
    j.state ^= j.state << 13, j.state ^= j.state >> 7, j.state ^= j.state << 17;
    return (unsigned)(j.state >> 11);
}
static int enabled(void)
{
    /* the first call (from either thread) reads the variable under the lock; the others see the published flag */
    int on = __atomic_load_n(&j.on, __ATOMIC_ACQUIRE);
    if (on >= 0)
        return on;
    while (__atomic_test_and_set(&j.lock, __ATOMIC_ACQUIRE))
        ;
    if (j.on < 0) {
        const char* v = getenv("ROOD_RENDER_JITTER");
        if (v) {
            /* seed[:max_us[:per_mille]] */
            unsigned long long field[3] = { 0, 0, 0 };
            int k = 0;
            for (const char* p = v; *p && k < 3; p++) {
                if (*p == ':')
                    ++k;
                else if (*p >= '0' && *p <= '9')
                    field[k] = field[k] * 10 + (unsigned)(*p - '0');
            }
            j.state = field[0] * 0x9e3779b97f4a7c15ull + 0x1234567ull;
            j.max_us = k >= 1 ? (unsigned)field[1] : 3000, j.per_mille = k >= 2 ? (unsigned)field[2] : 300;
        }
        __atomic_store_n(&j.on, v != NULL, __ATOMIC_RELEASE);
    }
    on = j.on;
    __atomic_clear(&j.lock, __ATOMIC_RELEASE);
    return on;
}
void pc_jitter(int point)
{
    if (!enabled() || point < 0 || point >= PC_JITTER_POINTS)
        return;
    while (__atomic_test_and_set(&j.lock, __ATOMIC_ACQUIRE))
        ;
    /* (the mailbox points are hit for every message, hundreds of thousands in a run: a twentieth of the chance and a fifth of the length) */
    int mailbox = point == PC_JITTER_MAILBOX_POST || point == PC_JITTER_MAILBOX_RUN;
    ++j.calls[point];
    int sleep_now = next() % 20000 < (unsigned)j.per_mille * (mailbox ? 1 : 20);
    unsigned max_us = mailbox ? j.max_us / 5 : j.max_us;
    unsigned us = sleep_now && max_us ? next() % max_us + 1 : 0;
    if (sleep_now) {
        ++j.sleeps[point];
        j.slept_us += us;
    }
    __atomic_clear(&j.lock, __ATOMIC_RELEASE);
    if (!sleep_now)
        return;
    struct timespec t = { 0, (long)us * 1000L };
    nanosleep(&t, NULL);
}
int pc_jitter_json(char* out, int size)
{
    if (!enabled())
        return 0;
    unsigned long long calls = 0, sleeps = 0, slept_us;
    while (__atomic_test_and_set(&j.lock, __ATOMIC_ACQUIRE))
        ;
    for (int i = 0; i < PC_JITTER_POINTS; i++)
        calls += j.calls[i], sleeps += j.sleeps[i];
    slept_us = j.slept_us;
    __atomic_clear(&j.lock, __ATOMIC_RELEASE);
    return snprintf(out, (size_t)size, ",\"jitter\":{\"calls\":%llu,\"sleeps\":%llu,\"slept_us\":%llu}", calls,
        sleeps, slept_us);
}
