/* The window thread and the game thread (T1 W1: pc/docs/plans/2026-12-20-t1-host-off-the-game-thread.md).
 *
 * SDL pumps the window system's events only on the thread that started its video (the process's main thread), and a pump can
 * stall: a compositor round trip, a Windows modal loop while the title bar is dragged. The game does not run there. main()
 * (boot_runtime.c) hands the rest of the start and the game to pc_host_run_game: the game, with its host loop (pc_snapshot_run_fields
 * and every step of the field), runs on a thread of its own, and the main thread becomes the window thread. It pumps the events into
 * a queue that the game thread drains at its field (pc_window_poll_events, boot_window.c: every handler runs there, at the same point
 * of the field as before), and it runs the SDL window calls posted to it (pc_host_window_call: the mode switch, the cursor, the title,
 * text input, the mouse grab).
 *
 * At exit (any thread but this one calling exit) the window thread is parked at the top of its loop, outside SDL, before the process
 * tears down; window calls made after that run on the caller.
 *
 * A host unit (build_boot.py HOST_UNITS): an engine reload never unloads the code the window thread runs. Nothing here is game state. */
#include "platform.h" /* pc_thread_name */
#include "host_thread.h"
#include "input_latency.h"
#include <SDL3/SDL.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static pthread_t game_thread, window_thread;
static int started; /* the game thread exists (and this process's main thread is the window thread) */

/* ---- the event queue: window thread -> game thread ---- */
enum { QUEUE_MAX = 1 << 16 };
static pthread_mutex_t queue_lock = PTHREAD_MUTEX_INITIALIZER;
static SDL_Event* queue;
static size_t queue_head, queue_len, queue_cap;
static unsigned long long queue_dropped;
static void queue_push(const SDL_Event* e)
{
    pthread_mutex_lock(&queue_lock);
    if (queue_len == queue_cap && queue_head) { /* (taken ones at the front: reuse their room) */
        memmove(queue, queue + queue_head, (queue_len - queue_head) * sizeof *queue);
        queue_len -= queue_head;
        queue_head = 0;
    }
    if (queue_len == queue_cap && queue_cap < QUEUE_MAX) {
        size_t cap = queue_cap ? queue_cap * 2 : 256;
        SDL_Event* grown = realloc(queue, cap * sizeof *queue);
        if (grown)
            queue = grown, queue_cap = cap;
    }
    if (queue_len < queue_cap)
        queue[queue_len++] = *e;
    else if (!queue_dropped++) /* the game thread has not taken events for a long while (a debugger, a hang) */
        fprintf(stderr, "[window] the game has not taken its events: %d are waiting, later ones are dropped\n", QUEUE_MAX);
    pthread_mutex_unlock(&queue_lock);
    pc_latency_queued(e); /* (a probe's press: input_latency.h) */
}
int pc_host_events_take(SDL_Event* out, int max)
{
    pthread_mutex_lock(&queue_lock);
    size_t n = queue_len - queue_head;
    if (n > (size_t)max)
        n = (size_t)max;
    memcpy(out, queue + queue_head, n * sizeof *queue);
    queue_head += n;
    if (queue_head == queue_len)
        queue_head = queue_len = 0;
    pthread_mutex_unlock(&queue_lock);
    return (int)n;
}
void pc_host_events_inject(const SDL_Event* e) { queue_push(e); }

/* ---- the exit park ---- */
static pthread_mutex_t park_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t park_cond = PTHREAD_COND_INITIALIZER;
static volatile int park_asked, parked;
static Uint32 wake_type; /* an event only to wake the window thread's wait (not passed on) */
static void park_here(void)
{
    pthread_mutex_lock(&park_lock);
    parked = 1;
    pthread_cond_broadcast(&park_cond);
    for (;;)
        pthread_cond_wait(&park_cond, &park_lock); /* the process ends around it */
}
static void park_at_exit(void)
{
    if (!started || pthread_equal(pthread_self(), window_thread))
        return;
    pthread_mutex_lock(&park_lock);
    park_asked = 1;
    pthread_mutex_unlock(&park_lock);
    if (wake_type) {
        SDL_Event wake;
        memset(&wake, 0, sizeof wake);
        wake.type = wake_type;
        SDL_PushEvent(&wake);
    }
    /* Bounded: a window thread held in the window system (a modal loop) does not hold the exit. */
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += 2;
    pthread_mutex_lock(&park_lock);
    while (!parked)
        if (pthread_cond_timedwait(&park_cond, &park_lock, &until))
            break;
    pthread_mutex_unlock(&park_lock);
}

/* ---- the window's state, as the window thread last read it ---- */
static pthread_mutex_t state_lock = PTHREAD_MUTEX_INITIALIZER;
static SDL_Window* watched;
static pc_window_state state;
static char* clipboard; /* the clipboard's text (SDL_EVENT_CLIPBOARD_UPDATE), malloc'd */
static void refresh_state(void)
{
    pc_window_state s;
    memset(&s, 0, sizeof s);
    if (watched) {
        s.window_id = SDL_GetWindowID(watched);
        s.flags = SDL_GetWindowFlags(watched);
        SDL_GetWindowPosition(watched, &s.x, &s.y);
        SDL_GetWindowSize(watched, &s.w, &s.h);
        SDL_GetWindowSizeInPixels(watched, &s.pixel_w, &s.pixel_h);
        s.pixel_density = SDL_GetWindowPixelDensity(watched);
        s.display = SDL_GetDisplayForWindow(watched);
        s.content_scale = s.display ? SDL_GetDisplayContentScale(s.display) : 0;
        const SDL_DisplayMode* mode = s.display ? SDL_GetCurrentDisplayMode(s.display) : NULL;
        s.refresh_hz = mode ? mode->refresh_rate : 0;
        const SDL_DisplayMode* exclusive = SDL_GetWindowFullscreenMode(watched);
        s.exclusive = exclusive != NULL;
        s.keyboard_focus = SDL_GetKeyboardFocus() == watched;
        SDL_GetMouseState(&s.mouse_x, &s.mouse_y);
        int n = 0;
        const bool* keys = SDL_GetKeyboardState(&n);
        for (int i = 0; keys && i < n && !s.keys_held; i++)
            s.keys_held = keys[i];
        s.video_driver = SDL_GetCurrentVideoDriver();
    }
    pthread_mutex_lock(&state_lock);
    s.generation = state.generation + 1;
    state = s;
    pthread_mutex_unlock(&state_lock);
}
static void clipboard_refresh(void)
{
    char* text = SDL_HasClipboardText() ? SDL_GetClipboardText() : NULL;
    char* copy = text ? strdup(text) : NULL;
    SDL_free(text);
    pthread_mutex_lock(&state_lock);
    free(clipboard);
    clipboard = copy;
    pthread_mutex_unlock(&state_lock);
}

/* ---- window calls: posted to the window thread ---- */
typedef struct {
    void (*fn)(void*);
    unsigned char arg[];
} posted_call;
static void run_posted(void* p)
{
    posted_call* call = p;
    call->fn(call->arg);
    free(call);
    refresh_state(); /* (what the call changed is seen at once) */
}
typedef struct {
    void (*fn)(void*);
    void* arg;
} waited_call;
static void run_waited(void* p)
{
    waited_call* call = p;
    call->fn(call->arg);
    refresh_state();
}
static int window_thread_takes(void) { return started && !park_asked && !pthread_equal(pthread_self(), window_thread) && wake_type; }
void pc_host_window_call(void (*fn)(void*), void* arg)
{
    waited_call call = { fn, arg };
    if (!window_thread_takes() || !SDL_RunOnMainThread(run_waited, &call, true))
        run_waited(&call);
}
void pc_host_window_post(void (*fn)(void*), const void* arg, size_t size)
{
    if (!window_thread_takes()) {
        fn((void*)arg); /* (the caller's argument lives through this call) */
        return;
    }
    posted_call* call = malloc(sizeof *call + size);
    if (!call)
        return;
    call->fn = fn;
    memcpy(call->arg, arg, size);
    if (!SDL_RunOnMainThread(run_posted, call, false))
        run_posted(call); /* (SDL refused: here, as before the window thread existed) */
}
static void watch_now(void* window)
{
    watched = window;
    refresh_state();
    clipboard_refresh();
}
void pc_host_window_watch(SDL_Window* window) { pc_host_window_call(watch_now, window); }
void pc_host_window_state(pc_window_state* out)
{
    pthread_mutex_lock(&state_lock);
    *out = state;
    pthread_mutex_unlock(&state_lock);
}
size_t pc_host_clipboard(char* out, size_t size)
{
    pthread_mutex_lock(&state_lock);
    size_t n = clipboard ? strlen(clipboard) : 0;
    if (size)
        snprintf(out, size, "%s", clipboard ? clipboard : "");
    pthread_mutex_unlock(&state_lock);
    return n;
}
static void clipboard_set(void* text)
{
    SDL_SetClipboardText(text);
    clipboard_refresh();
}
void pc_host_clipboard_set(const char* text) { pc_host_window_post(clipboard_set, text, strlen(text) + 1); }
/* The keyboard layout is the window thread's (it changes with SDL_EVENT_KEYMAP_CHANGED there). */
typedef struct {
    int key, scancode;
} scancode_call;
static void scancode_now(void* arg)
{
    scancode_call* c = arg;
    c->scancode = (int)SDL_GetScancodeFromKey((SDL_Keycode)c->key, NULL);
}
int pc_host_scancode(int key)
{
    scancode_call c = { key, 0 };
    pc_host_window_call(scancode_now, &c);
    return c.scancode;
}
static void nothing(void* unused) { (void)unused; }
void pc_host_window_settle(void) { pc_host_window_call(nothing, NULL); }

/* ROOD_TEST_PUMP_STALL=ms:every (tests: host_pump_stall_smoke.py): the window system's event pump sleeps ms every that many pumps, as
 * a compositor round trip or a Windows modal loop (the title bar dragged) holds it. Each stall is logged. */
static void pump_stall(void)
{
    static int ms = -1, every, pumps, stalls;
    if (ms < 0) {
        const char* v = getenv("ROOD_TEST_PUMP_STALL");
        ms = v && sscanf(v, "%d:%d", &ms, &every) == 2 && ms > 0 && every > 0 ? ms : 0;
    }
    if (ms && ++pumps % every == 0) {
        struct timespec at = { ms / 1000, (long)(ms % 1000) * 1000000L };
        nanosleep(&at, NULL);
        fprintf(stderr, "[test] event pump stall %d (%d ms)\n", ++stalls, ms);
    }
}

/* ---- the two threads ---- */
static void (*game_entry)(void);
static void* game_main(void* unused)
{
    (void)unused;
    pc_thread_name("rood-game");
    game_entry();
    exit(0); /* (the game left its program) */
}
int pc_host_is_game_thread(void) { return started && pthread_equal(pthread_self(), game_thread); }
int pc_host_signal_to_game(int sig)
{
#ifdef _WIN32
    (void)sig;
    return 0;
#else
    if (!started || pthread_equal(pthread_self(), game_thread))
        return 0;
    pthread_kill(game_thread, sig);
    return 1;
#endif
}
void pc_host_run_game(void (*entry)(void))
{
    game_entry = entry;
    window_thread = pthread_self();
    if (SDL_WasInit(SDL_INIT_VIDEO))
        wake_type = SDL_RegisterEvents(1);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, (size_t)16 << 20); /* the host's own frames: Lua, Dear ImGui, the presenters (the game has its own stack) */
    started = 1;
    atexit(park_at_exit); /* (registered last: it runs before the handlers and destructors registered earlier) */
    if (pthread_create(&game_thread, &attr, game_main, NULL)) {
        fprintf(stderr, "[window] cannot start the game's thread; the game runs on this one\n");
        started = 0;
        entry();
        exit(0);
    }
    pthread_attr_destroy(&attr);
    if (!wake_type) /* no window: nothing to pump */
        for (;;) {
            pthread_mutex_lock(&park_lock);
            pthread_cond_wait(&park_cond, &park_lock);
            pthread_mutex_unlock(&park_lock);
        }
    for (;;) {
        if (park_asked)
            park_here();
        SDL_Event e;
        /* Waits for the window system (and runs the window calls posted meanwhile); 100 ms bounds a missed wake. */
        int got = SDL_WaitEventTimeout(&e, 100);
        pump_stall();
        while (got) {
            if (e.type == SDL_EVENT_CLIPBOARD_UPDATE)
                clipboard_refresh();
            if (e.type != wake_type)
                queue_push(&e);
            got = SDL_PollEvent(&e);
        }
        refresh_state();
    }
}
