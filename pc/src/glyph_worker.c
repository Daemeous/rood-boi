/* The glyph worker (glyph_worker.h): one thread, a list of glyphs to make and the results made, under one lock. The
 * lock is held only to take an item or hand a result back, never while a glyph is made. */
#define _GNU_SOURCE
#include "glyph_worker.h"
#include "platform.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sched.h>
#endif

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static pthread_t thread;
static int started, stopping;
static pc_glyph_item* items; /* the list posted last */
static int item_count, next_item, making; /* making: an item taken and not handed back yet */
static unsigned serial;
static pc_glyph_make_fn make_fn;
static pc_glyph_drop_fn drop_fn;
static pc_glyph_made* done; /* made under `serial`, not taken yet */
static int done_count, done_size;

static void idle_priority(void)
{
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_IDLE);
#elif defined(__linux__)
    struct sched_param none = { 0 };
    sched_setscheduler(0, SCHED_IDLE, &none); /* (0: this thread) only when no other thread wants the core */
#endif
}

static void* worker_main(void* unused)
{
    (void)unused;
    pc_thread_name("rood-glyphs");
    idle_priority();
    pthread_mutex_lock(&lock);
    for (;;) {
        while (!stopping && next_item >= item_count)
            pthread_cond_wait(&wake, &lock);
        if (stopping)
            break;
        const pc_glyph_item item = items[next_item++];
        const unsigned of = serial;
        const pc_glyph_make_fn make = make_fn;
        making = 1;
        pthread_mutex_unlock(&lock);
        double ms = 0;
        void* made = make(&item, &ms);
        pthread_mutex_lock(&lock);
        making = 0;
        if (of != serial || stopping) { /* (its list was replaced meanwhile) */
            if (made)
                drop_fn(made);
            continue;
        }
        if (done_count == done_size) {
            int size = done_size ? done_size * 2 : 256;
            pc_glyph_made* grown = realloc(done, (size_t)size * sizeof *done);
            if (!grown) {
                if (made)
                    drop_fn(made);
                continue;
            }
            done = grown, done_size = size;
        }
        done[done_count++] = (pc_glyph_made) { item.key, made, ms };
    }
    pthread_mutex_unlock(&lock);
    return NULL;
}

static void drop_done(void)
{
    for (int i = 0; i < done_count; i++)
        if (done[i].made)
            drop_fn(done[i].made);
    done_count = 0;
}

void pc_glyph_worker_stop(void)
{
    pthread_mutex_lock(&lock);
    if (!started) {
        pthread_mutex_unlock(&lock);
        return;
    }
    stopping = 1;
    pthread_cond_broadcast(&wake);
    pthread_mutex_unlock(&lock);
    pthread_join(thread, NULL);
    pthread_mutex_lock(&lock);
    started = 0;
    drop_done();
    free(items), items = NULL, item_count = next_item = 0;
    free(done), done = NULL, done_size = 0;
    pthread_mutex_unlock(&lock);
}

static void stop_at_exit(void) { pc_glyph_worker_stop(); }

void pc_glyph_worker_post(const pc_glyph_item* list, int count, unsigned list_serial, pc_glyph_make_fn make, pc_glyph_drop_fn drop)
{
    pc_glyph_item* copy = count > 0 ? malloc((size_t)count * sizeof *copy) : NULL;
    if (count > 0 && !copy)
        return;
    if (count > 0)
        memcpy(copy, list, (size_t)count * sizeof *copy);
    pthread_mutex_lock(&lock);
    if (stopping) { /* (after the exit's stop: nothing more is made) */
        pthread_mutex_unlock(&lock);
        free(copy);
        return;
    }
    if (drop_fn)
        drop_done();
    free(items);
    items = copy, item_count = count, next_item = 0;
    serial = list_serial, make_fn = make, drop_fn = drop;
    if (!started) {
        if (pthread_create(&thread, NULL, worker_main, NULL)) {
            free(items), items = NULL, item_count = 0;
            pthread_mutex_unlock(&lock);
            return;
        }
        started = 1;
        static int registered;
        if (!registered++)
            atexit(stop_at_exit);
    }
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
}

int pc_glyph_worker_take(pc_glyph_made* out, int max, unsigned want)
{
    pthread_mutex_lock(&lock);
    int n = 0;
    if (want == serial) {
        n = done_count < max ? done_count : max;
        memcpy(out, done, (size_t)n * sizeof *out);
        memmove(done, done + n, (size_t)(done_count - n) * sizeof *done);
        done_count -= n;
    }
    pthread_mutex_unlock(&lock);
    return n;
}

int pc_glyph_worker_busy(void)
{
    pthread_mutex_lock(&lock);
    int busy = started && (next_item < item_count || making);
    pthread_mutex_unlock(&lock);
    return busy;
}
