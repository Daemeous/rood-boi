/* The game's clock (game_clock.h; T1 W6). */
#define _GNU_SOURCE
#include "game_clock.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define RESTART_LATE_NS 100000000LL /* a field this late starts the schedule again from itself */
#define PERF_FIELDS 300

/* The game thread's: the schedule, this field, the counts. */
static long long deadline_ns; /* this paced field's deadline; 0: none (the next paced field starts the schedule) */
static long long start_ns;    /* this field's start */
static pc_clock_lateness late;
/* ROOD_PERF: the game thread's work per field (from one field's start to the next one's pace), per PERF_FIELDS paced fields. */
static struct {
    int on, count, over;
    long long sum, max, woke; /* woke: when the last pace returned (0: none to measure from: the first field, a hold) */
} perf = { -1, 0, 0, 0, 0, 0 };

long long pc_clock_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}

static void sleep_until(long long ns)
{
    struct timespec at = { (time_t)(ns / 1000000000LL), (long)(ns % 1000000000LL) };
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &at, NULL);
}

static void late_note(long long behind)
{
    ++late.paced;
    if (behind <= 0)
        return;
    late.max_ns = behind > late.max_ns ? behind : late.max_ns;
    late.over4 += behind > 4000000LL;
    late.over20 += behind > 20000000LL;
    late.over40 += behind > 40000000LL;
}

static int perf_note(long long now)
{
    if (perf.on < 0)
        perf.on = getenv("ROOD_PERF") != NULL;
    if (!perf.on || !perf.woke)
        return 0;
    long long work = now - perf.woke;
    perf.sum += work;
    perf.max = work > perf.max ? work : perf.max;
    perf.over += work > PC_FIELD_NS;
    if (++perf.count < PERF_FIELDS)
        return 0;
    fprintf(stderr, "[perf] frame work avg %.2f ms, max %.2f ms, %d/%d over budget\n", perf.sum / PERF_FIELDS / 1e6, perf.max / 1e6,
        perf.over, PERF_FIELDS);
    perf.count = perf.over = 0;
    perf.sum = perf.max = 0;
    return 1;
}

int pc_clock_field(int fields)
{
    long long now = pc_clock_now();
    if (fields <= 0) {
        deadline_ns = 0;
        perf.woke = 0;
        start_ns = now;
        return 0;
    }
    int reported = perf_note(now);
    if (!deadline_ns) {
        deadline_ns = now; /* the schedule starts with this field */
        late_note(0);
    } else {
        deadline_ns += PC_FIELD_NS * fields;
        long long behind = now - deadline_ns;
        late_note(behind);
        if (behind > RESTART_LATE_NS)
            deadline_ns = now;
        else
            sleep_until(deadline_ns);
    }
    perf.woke = pc_clock_now();
    start_ns = deadline_ns; /* the field's ideal start, not when the sleep returned */
    return reported;
}

long long pc_clock_field_start(void) { return start_ns; }
long long pc_clock_deadline(void) { return deadline_ns; }

void pc_clock_hold(void)
{
    deadline_ns = 0;
    perf.woke = 0;
    start_ns = pc_clock_now(); /* a held redraw shows the field as of now */
}

/* The held wait: any thread wakes it; a wake that comes before the wait ends the next wait at once (none is lost). */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t woken = PTHREAD_COND_INITIALIZER;
static int wake_pending;

int pc_clock_wait(int ms)
{
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until); /* (the condition's clock) */
    if (ms > 0) {
        until.tv_sec += ms / 1000;
        until.tv_nsec += (long)(ms % 1000) * 1000000L;
        if (until.tv_nsec >= 1000000000L)
            until.tv_sec++, until.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&lock);
    while (!wake_pending && ms > 0)
        if (pthread_cond_timedwait(&woken, &lock, &until))
            break;
    int was = wake_pending;
    wake_pending = 0;
    pthread_mutex_unlock(&lock);
    return was;
}

void pc_clock_wake(void)
{
    pthread_mutex_lock(&lock);
    wake_pending = 1;
    pthread_cond_broadcast(&woken);
    pthread_mutex_unlock(&lock);
}

void pc_clock_lateness_get(pc_clock_lateness* out) { *out = late; }
void pc_clock_lateness_reset(void) { late = (pc_clock_lateness) { 0 }; }
