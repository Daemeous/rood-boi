/* The renderer thread (render_thread.h). */
#include "platform.h" /* pc_thread_name */
#include "render_thread.h"
#include "render_jitter.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stddef.h>
#ifndef _WIN32
#include <execinfo.h> /* (ROOD_RT_TRACE=2: where the first direct call of each hook came from) */
#endif

int pc_render_thread = 2; /* the default: async (settings render_thread 0 puts the renderer back on the game's thread; ROOD_RENDER_THREAD overrides at start) */
/* The mailbox: messages run in order on the thread. A message carries a function and either a pointer the caller keeps valid until it
 * returns (pc_rt_call, which waits) or a copy of the argument (pc_rt_post). */
enum { RING = 32, COPY_MAX = 512 };
typedef struct {
    void (*fn)(void*);
    void* arg;
    unsigned char copy[COPY_MAX];
} message;
static struct {
    pthread_mutex_t lock;
    pthread_cond_t wake, done, room;
    pthread_t thread;
    message ring[RING];
    unsigned long long pushed, completed; /* messages pushed, and run to their end */
    int started, quit, finished, exit_registered; /* finished: the process is ending (pc_rt_finish) */
} rt = { .lock = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER, .done = PTHREAD_COND_INITIALIZER,
         .room = PTHREAD_COND_INITIALIZER };
#ifdef _WIN32
/* On Windows the renderer is known by its thread id, not a __thread flag: MinGW's thread-local variables are emulated
 * (__emutls_get_address -> winpthreads' pthread_getspecific, which takes a spin lock), and pc_rt_on_thread is asked per
 * draw (pc_hwc_native_draw_settings): the save point's tinted room (every room polygon translucent) spent two thirds of
 * the renderer thread in that lock, 13 ms a frame of game thread waiting. GetCurrentThreadId reads the thread block. */
__declspec(dllimport) unsigned long __stdcall GetCurrentThreadId(void);
static volatile unsigned long renderer_id; /* 0: no renderer thread */
#define RENDERER_ENTER() (renderer_id = GetCurrentThreadId())
#define RENDERER_LEAVE() (renderer_id = 0)
#else
static __thread int is_renderer;
#define RENDERER_ENTER() (is_renderer = 1)
#define RENDERER_LEAVE() ((void)0)
#endif
static int env_override;
/* A wait spins a little before it sleeps: the walk hands the thread one draw item at a time and waits for it (item_end's
 * drain), and a condition variable's sleep and wake cost more than the item's work, most of all on Windows (winpthreads wakes through
 * the kernel): the classic map (some 3000 items a picture) spent over half the game thread waking up. ROOD_RT_SPIN_US (default 50, 0 off)
 * is how long a wait polls the counters first. The order, the messages and what runs are the same: only how soon a side sees the other's. */
static long long spin_ns = 50000;
#if defined(__x86_64__) || defined(__i386__)
#define SPIN_PAUSE() __builtin_ia32_pause()
#elif defined(__aarch64__)
#define SPIN_PAUSE() __asm__ __volatile__("yield")
#else
#define SPIN_PAUSE() ((void)0)
#endif
extern void pc_jitter(int) __attribute__((weak)); /* render_jitter.c (the R4 harness) */
extern int pc_vk_active __attribute__((weak)); /* vk_hooks.h: the Vulkan presenter is the one the thread serves (a GL context is bound to its thread) */
__attribute__((constructor)) static void env_init(void)
{
    const char* v = getenv("ROOD_RENDER_THREAD");
    if (v && (strcmp(v, "0") == 0 || strcmp(v, "1") == 0 || strcmp(v, "2") == 0)) {
        env_override = 1;
        pc_render_thread = v[0] - '0';
    }
    const char* spin = getenv("ROOD_RT_SPIN_US");
    if (spin)
        spin_ns = atoll(spin) * 1000;
}

static long long now_ns(void);
/* Spin (without the lock) until ready() holds or the spin time runs out. */
static void spin_until(int (*ready)(unsigned long long), unsigned long long arg)
{
    if (spin_ns <= 0 || ready(arg))
        return;
    long long until = now_ns() + spin_ns;
    for (;;) {
        for (int i = 0; i < 64; i++) {
            SPIN_PAUSE();
            if (ready(arg))
                return;
        }
        if (now_ns() >= until)
            return;
    }
}
static unsigned long long load_pushed(void) { return __atomic_load_n(&rt.pushed, __ATOMIC_ACQUIRE); }
static unsigned long long load_completed(void) { return __atomic_load_n(&rt.completed, __ATOMIC_ACQUIRE); }
static int work_or_quit(unsigned long long completed) { return load_pushed() != completed || __atomic_load_n(&rt.quit, __ATOMIC_ACQUIRE); }
static int completed_past(unsigned long long seq) { return load_completed() > seq; }
/* The message running is one the game thread waits for (pc_rt_call, or any message in lockstep): it does nothing meanwhile. The thread's own. */
static int caller_waits;
int pc_rt_caller_waits(void) { return pc_rt_on_thread() && caller_waits; }
static void* thread_main(void* unused)
{
    (void)unused;
    pc_thread_name("rood-render");
    RENDERER_ENTER();
    pthread_mutex_lock(&rt.lock);
    for (;;) {
        if (rt.completed == rt.pushed && !rt.quit) {
            unsigned long long completed = rt.completed; /* (only this thread moves it) */
            pthread_mutex_unlock(&rt.lock);
            spin_until(work_or_quit, completed);
            pthread_mutex_lock(&rt.lock);
        }
        while (rt.completed == rt.pushed && !rt.quit)
            pthread_cond_wait(&rt.wake, &rt.lock);
        if (rt.completed == rt.pushed) {
            pthread_mutex_unlock(&rt.lock); /* (quit, and nothing left to run) */
            RENDERER_LEAVE(); /* (a later thread may get the same id) */
            return NULL;
        }
        message* m = &rt.ring[rt.completed % RING];
        pthread_mutex_unlock(&rt.lock);
        if (pc_jitter)
            pc_jitter(PC_JITTER_MAILBOX_RUN);
        caller_waits = m->arg != m->copy || pc_render_thread < 2; /* (a call, or a lockstep post) */
        m->fn(m->arg);
        caller_waits = 0;
        pthread_mutex_lock(&rt.lock);
        __atomic_store_n(&rt.completed, rt.completed + 1, __ATOMIC_RELEASE);
        pthread_cond_broadcast(&rt.done);
        pthread_cond_signal(&rt.room);
    }
    return NULL;
}
static void trace_report(void);
static void exit_stop(void);
static int start(void)
{
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 16u << 20); /* (the walk's hooks ran on the game's own stack: room for the same frames) */
    int failed = pthread_create(&rt.thread, &attr, thread_main, NULL);
    pthread_attr_destroy(&attr);
    if (failed) {
        fprintf(stderr, "[render] cannot start the renderer thread; rendering on the game thread\n");
        pc_render_thread = 0;
        return 0;
    }
    rt.started = 1;
    if (!rt.exit_registered) {
        atexit(exit_stop);
        rt.exit_registered = 1;
    }
    fprintf(stderr, "[render] renderer thread started (%s)\n", pc_render_thread >= 2 ? "async" : "lockstep");
    return 1;
}
int pc_rt_active(void) { return pc_render_thread && rt.started; }
extern void pc_hwc_flush(void) __attribute__((weak)); /* absent in the mailbox test */
void pc_rt_set_mode(int mode)
{
    if (env_override || mode < 0 || mode > 2 || mode == pc_render_thread)
        return;
    if (rt.started) {
        if (pc_hwc_flush)
            pc_hwc_flush();
        if (!mode)
            pc_rt_stop();
        else
            pc_rt_drain();
    }
    pc_render_thread = mode;
}
/* The engine reload (engine_reload.c) unloads the library this thread runs in: everything posted runs, the thread ends and is joined; the library
 * loaded next starts its own at its first use (its statics are fresh). */
extern void pc_show_stop(void) __attribute__((weak)); /* boot_window.c: the thread that shows what this one drew */
void pc_rt_stop(void)
{
    if (!rt.started)
        return;
    pc_rt_drain();
    pthread_mutex_lock(&rt.lock);
    __atomic_store_n(&rt.quit, 1, __ATOMIC_RELEASE);
    pthread_cond_broadcast(&rt.wake);
    pthread_mutex_unlock(&rt.lock);
    pthread_join(rt.thread, NULL);
    rt.started = rt.quit = 0;
    if (pc_show_stop)
        pc_show_stop();
    fprintf(stderr, "[render] renderer thread stopped\n");
}
/* The process is ending (exit, or the quit that tears the Vulkan device down first): a frame the thread is still drawing must end before
 * anything is torn down under it. */
void pc_rt_finish(void)
{
    pc_rt_stop();
    rt.finished = 1;
}
static void exit_stop(void)
{
    pc_rt_finish();
    trace_report();
}
static _Thread_local unsigned renderer_vsync;
unsigned pc_rt_frame_vsync(void) { return renderer_vsync; }
void pc_rt_set_frame_vsync(unsigned vsync) { renderer_vsync = vsync; }
#ifdef _WIN32
int pc_rt_on_thread(void)
{
    unsigned long id = renderer_id;
    return id && id == GetCurrentThreadId();
}
#else
int pc_rt_on_thread(void) { return is_renderer; }
#endif
unsigned long long pc_rt_pushed(void) { return rt.pushed; }
static int usable(void)
{
    return pc_render_thread && !pc_rt_on_thread() && !rt.finished && &pc_vk_active && pc_vk_active && (rt.started || start());
}
/* Push a message (waiting for a free place); the caller holds no lock. Returns its sequence number. */
static unsigned long long push(void (*fn)(void*), void* arg, const void* copy, size_t size)
{
    pthread_mutex_lock(&rt.lock);
    while (rt.pushed - rt.completed >= RING)
        pthread_cond_wait(&rt.room, &rt.lock);
    message* m = &rt.ring[rt.pushed % RING];
    m->fn = fn;
    if (copy) {
        memcpy(m->copy, copy, size);
        m->arg = m->copy;
    } else {
        m->arg = arg;
    }
    unsigned long long seq = rt.pushed;
    __atomic_store_n(&rt.pushed, seq + 1, __ATOMIC_RELEASE);
    pthread_cond_signal(&rt.wake);
    pthread_mutex_unlock(&rt.lock);
    if (pc_jitter)
        pc_jitter(PC_JITTER_MAILBOX_POST);
    return seq;
}
/* ROOD_RT_TRACE: how long the game thread waited on the renderer (calls and posts in lockstep, drains), and how often. */
static long long waited_ns[3];
static unsigned long long waits[3];
static long long now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}
static void wait_for(unsigned long long seq)
{
    long long t0 = now_ns();
    spin_until(completed_past, seq);
    pthread_mutex_lock(&rt.lock);
    while (rt.completed <= seq)
        pthread_cond_wait(&rt.done, &rt.lock);
    pthread_mutex_unlock(&rt.lock);
    waited_ns[0] += now_ns() - t0, ++waits[0];
}
void pc_rt_call(void (*fn)(void*), void* arg)
{
    if (!usable()) {
        fn(arg);
        return;
    }
    wait_for(push(fn, arg, NULL, 0));
}
void pc_rt_post(void (*fn)(void*), const void* arg, size_t size)
{
    if (!usable()) {
        unsigned char local[COPY_MAX];
        memcpy(local, arg, size);
        fn(local);
        return;
    }
    unsigned long long seq = push(fn, NULL, arg, size);
    if (pc_render_thread < 2)
        wait_for(seq); /* lockstep: the game thread waits for each message */
}
void pc_rt_drain(void)
{
    if (!usable())
        return;
    long long t0 = now_ns();
    unsigned long long to = load_pushed(); /* (only the game thread pushes) */
    if (to)
        spin_until(completed_past, to - 1);
    pthread_mutex_lock(&rt.lock);
    to = rt.pushed;
    while (rt.completed < to)
        pthread_cond_wait(&rt.done, &rt.lock);
    pthread_mutex_unlock(&rt.lock);
    waited_ns[1] += now_ns() - t0, ++waits[1];
}

/* ---- the direct hooks ---- */
enum { MAX_HOOKS = 256 };
static int trace_level(void)
{
    static int level = -1;
    if (level < 0) {
        const char* v = getenv("ROOD_RT_TRACE");
        level = v ? (atoi(v) ? atoi(v) : 1) : 0;
    }
    return level;
}
static const char* hook_name[MAX_HOOKS];
static unsigned long long hook_count[MAX_HOOKS];
void pc_rt_note_hook(int hook, const char* name)
{
    if (pc_rt_on_thread() || !pc_rt_active() || hook < 0 || hook >= MAX_HOOKS)
        return;
    hook_name[hook] = name;
    if (!hook_count[hook]++ && trace_level() >= 2) {
#ifndef _WIN32
        void* frames[12];
        int n = backtrace(frames, 12);
        fprintf(stderr, "[render] first direct call of %s from:\n", name);
        backtrace_symbols_fd(frames, n, 2);
#endif
    }
}
/* The hooks the game thread called directly while the thread was on, as JSON (RPC render_thread: the test harness fails a run in mode 2 that has any). */
int pc_rt_direct_json(char* out, int size)
{
    int n = snprintf(out, (size_t)size, "{\"mode\":%d,\"active\":%s,\"direct\":[", pc_render_thread, pc_rt_active() ? "true" : "false");
    int first = 1;
    for (int i = 0; i < MAX_HOOKS && n < size - 80; i++)
        if (hook_count[i]) {
            n += snprintf(out + n, (size_t)(size - n), "%s{\"hook\":\"%s\",\"calls\":%llu}", first ? "" : ",", hook_name[i], hook_count[i]);
            first = 0;
        }
    return n + snprintf(out + n, (size_t)(size - n), "]}");
}
extern void pc_hwc_flush_report(void) __attribute__((weak));
extern const unsigned long long* pc_rq_counts_get(void) __attribute__((weak)); /* renderer_rq.c */
static void trace_report(void)
{
    if (!getenv("ROOD_RT_TRACE"))
        return;
    if (trace_level() >= 3 && pc_hwc_flush_report)
        pc_hwc_flush_report();
    if (trace_level() >= 3 && pc_rq_counts_get)
        for (int k = 0; k < 16; k++)
            if (pc_rq_counts_get()[k])
                fprintf(stderr, "[render]   requests of kind %d: %llu\n", k, pc_rq_counts_get()[k]);
    fprintf(stderr, "[render] the game thread waited: %llu calls/posts %.1f ms, %llu drains %.1f ms\n", waits[0], waited_ns[0] / 1e6, waits[1],
        waited_ns[1] / 1e6);
    fprintf(stderr, "[render] hooks the game thread called directly while the renderer thread was on:\n");
    for (int i = 0; i < MAX_HOOKS; i++)
        if (hook_count[i])
            fprintf(stderr, "[render]   %-28s %llu\n", hook_name[i], hook_count[i]);
}
