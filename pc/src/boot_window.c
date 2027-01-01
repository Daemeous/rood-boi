/* SDL3 frontend for the native boot: the window (Vulkan in vk_present.c, or
 * OpenGL in gl_present.c), keyboard and gamepad input and frame pacing. SDL
 * picks the display backend: native Wayland where the compositor supports
 * it, else X11 (SDL_VIDEO_DRIVER=wayland or x11 chooses explicitly). */
#define _POSIX_C_SOURCE 200809L
#include <SDL3/SDL.h>
#include <math.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "boot_controller.h"
#include "present_guard.h"
#include "pad_input.h"
#include "frame_cost.h"
#include "present_service.h"
#include "platform.h" /* pc_thread_name */
#include "present_pace.h"
#include <pthread.h>
#include "present_header.h"
#include "render_thread.h"
#include "hw_cmd.h"
#include "render_jitter.h"
extern void pc_jitter(int) __attribute__((weak)); /* render_jitter.c (the R4 harness) */
#include "camera_stick.h"
#include "button_prompts.h"
#include "cursor_autohide.h"
#include "ui/ui_settings.h" /* binding capture: PC_UI_CAPTURE_* */
#ifdef ROOD_VULKAN
#include "antialias.h"
#include "vk_hooks.h" /* ROOD_RENDERER=vulkan: vk_present.c */
#include "shader_reload.h"
#endif
#include "host_thread.h" /* the window thread: events pumped there, window calls run there (T1 W1) */
#include "game_clock.h" /* the field's pace (T1 W6) */
#include "input_latency.h" /* the input latency probe (C5 T20-1) */
static int focused = 1;
static SDL_Window* window;
static unsigned buttons;
static int travel_key; /* a key bound to the Travel action held (fast travel) */
static unsigned camera_keys; /* J L I K O held (camera_stick.c keyboard fallback) */
static int fast;
/* Fast-forward while held: ` (backtick) or L3 + R3 (boot_gamepad.c). The game
 * runs unpaced, as with --fast; audio drops what it cannot play. */
static int fast_forward_key;
static int fast_forward_held(void) { return focused && (fast_forward_key || pc_controller_fast_forward()); }
/* Battle charging skip (charge_skip.c): the vsyncs of a skipped wind-up
 * that still run (its effect's loading) are not presented and not paced.
 * The sound is not tied to them: the audio thread keeps its own clock. */
extern int pc_charge_skip_hidden(void) __attribute__((weak));
extern int pc_take_pace(void) __attribute__((weak)); /* cutscene.cpp */
static int charge_hidden; /* this vsync's */
static void charge_update(void)
{
    charge_hidden = pc_charge_skip_hidden && pc_charge_skip_hidden();
}
extern int pc_gl_active;
extern void pc_gl_resize(int, int);
extern void pc_gl_present(const pc_present_display* display);
extern int pc_overlay_event(const SDL_Event*);
extern void pc_ui_settings_flush(void) __attribute__((weak)); /* ui_settings.cpp */
extern void pc_quit(void); /* dev_rpc.c */
extern void pc_savestate_actions(unsigned bits) __attribute__((weak)); /* savestate_slots.c */
int pc_window_enabled;
static void window_mode_apply(void); /* window_mode, below */
#ifdef ROOD_VULKAN
static void resize_swapchain(void* arg)
{
    const int* size = arg;
    pc_vk_resize(size[0], size[1]);
}
#endif
void pc_window_place(SDL_PropertiesID props, int width, int height); /* below */
static void window_moved(void);                                      /* remember_window, below */
static int capture_filter(const SDL_Event* event); /* binding capture, below */
static void capture_tick(void);
static unsigned keybit(SDL_Keycode key);
static unsigned camera_keybit(SDL_Keycode key);
#ifdef ROOD_VULKAN
#define PC_VK_ACTIVE pc_vk_on()
#else
#define PC_VK_ACTIVE 0
#endif
#define FIELD_NS pc_clock_field_ns() /* the field (vsync) the game's clock paces to (game_clock.h; its rate is data) */
/* Extra presents (pc_present_rate): wait until k/n of the way from this vsync's deadline to the next (no wait in fast mode: the request says
 * whether this vsync is paced). */
static void wait_fraction(const pc_present_request* r, int k, int n)
{
    if (!r->pace.paced || !r->pace.deadline_ns || n <= 0)
        return;
    long long at_ns = r->pace.deadline_ns + FIELD_NS * k / n;
    struct timespec at = { (time_t)(at_ns / 1000000000LL), (long)(at_ns % 1000000000LL) };
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (now.tv_sec > at.tv_sec || (now.tv_sec == at.tv_sec && now.tv_nsec >= at.tv_nsec))
        return; /* late already: present now */
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &at, NULL);
}
/* Fast mode (no vsync pacing; tests): the GI cadence budget (ptgi.c). */
int pc_window_fast(void) { return fast; }
/* The window an engine reload keeps (engine_reload.c): the next library's
 * presenter takes it instead of creating one (pc_window_create). */
static SDL_Window* adopted;
SDL_Window* pc_window_create(SDL_PropertiesID props)
{
    if (adopted) {
        SDL_Window* kept = adopted;
        adopted = NULL;
        return kept;
    }
    return SDL_CreateWindowWithProperties(props);
}
static void cursors_free(void);
static int displays_stale = 1; /* a display event came: the display and mode lists are read again when next asked for (below) */
static void window_release(void* kept)
{
    SDL_SetWindowRelativeMouseMode(kept, false);
    if (SDL_TextInputActive(kept))
        SDL_StopTextInput(kept);
    SDL_SetCursor(SDL_GetDefaultCursor());
    cursors_free(); /* (this library's) */
}
/* Before an engine reload: the window (left open), and the run's options. */
SDL_Window* pc_window_unload(int* enabled, int* run_fast)
{
    *enabled = pc_window_enabled;
    *run_fast = fast;
    SDL_Window* kept = window;
    if (kept)
        pc_host_window_call(window_release, kept); /* the free camera's grab and text input are the old engine's */
    pc_host_window_settle(); /* no window call posted by this library runs after it is gone */
    window = NULL;
    /* SDL's video stays initialised (quitting it would close the window): the
     * next library's SDL_Init only counts it once more. */
    return kept;
}
/* After a reload: pc_window_init takes `kept` as the window. */
void pc_window_adopt(SDL_Window* kept) { adopted = kept; }
static void keys_held_now(void* unused)
{
    (void)unused;
    int count = 0;
    const bool* keys = SDL_GetKeyboardState(&count);
    for (int i = 0; keys && i < count; i++)
        if (keys[i]) {
            SDL_Keycode key = SDL_GetKeyFromScancode((SDL_Scancode)i, SDL_KMOD_NONE, false);
            buttons |= keybit(key);
            camera_keys |= camera_keybit(key);
        }
}
/* The window as the window thread last saw it (host_thread.c): the game's and the renderer's threads make no SDL video call. */
static pc_window_state window_state(void)
{
    pc_window_state s;
    pc_host_window_state(&s);
    return s;
}
void pc_window_init(int enabled, int run_fast)
{
    fast = run_fast;
    pc_window_enabled = enabled;
    const char* backend = getenv("ROOD_RENDERER");
    if (backend && !strcmp(backend, "null")) {
        /* Logical pad presence is independent of a window: boot_sdk still
         * delivers RPC/recorded input. Native VRAM stays CPU-owned; never
         * initialize a video driver, hardware target or overlay here. */
        pc_window_enabled = 1;
        /* Settings normally load from the graphical overlay. The loader
         * itself is CPU-only (hardware scale changes guard pc_hw_active). */
        extern void pc_settings_load(void);
        extern void pc_view_set_env(const char*);
        const char* widescreen = getenv("ROOD_WIDESCREEN");
        if (widescreen)
            pc_view_set_env(widescreen);
        pc_settings_load();
        extern void pc_hw_init(void);
        pc_hw_init(); /* (the renderer's texture memory alone: gpu_hw.c pc_hw_store) */
        fprintf(stderr, "[window] null backend: no video initialization, no pixels; the renderer's texture memory is kept all the same\n");
        return;
    }
    if (!enabled)
        return;
    SDL_SetAppMetadata("Vagrant Story (rood-boi)", NULL, "rood-boi");
    /* The game installs its own crash and stack-dump signal handlers, and
     * Ctrl+C stops it at once. */
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    /* Window and mouse coordinates are pixels on every backend (Wayland
     * too), as the presenter, overlay and editor assume. */
    SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_SCALE_TO_DISPLAY, "1");
    /* Leave the X11 compositor on, like any other window. */
    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "Cannot open display: %s\n", SDL_GetError());
        exit(1);
    }
    pc_controller_init();
    /* Window size: ROOD_WINDOW=WIDTHxHEIGHT, else the largest 4:3 window
     * (in 240-line steps) within two thirds of the screen height, at least
     * 960 x 720: 1440 x 1080 on a 4K screen. */
    int width = 0, height = 0;
    const char* size = getenv("ROOD_WINDOW");
    if (!size || sscanf(size, "%dx%d", &width, &height) != 2 || width < 320 || height < 240) {
        const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
        int screen_h = mode ? (int)(mode->h * (mode->pixel_density > 0 ? mode->pixel_density : 1)) : 1080;
        int lines = screen_h * 2 / 3 / 240;
        height = 240 * (lines < 3 ? 3 : lines);
        width = height * 4 / 3;
    }
    static const char title[] = "rood-boi | native title diagnostic | arrows, Enter, Z; F1 overlay, F2 editor";
    const char* renderer = getenv("ROOD_RENDERER");
    /* Vulkan presentation (vk_present.c), the only renderer kept up. OpenGL (gl_present.c) is no longer maintained: its texture path
     * is gone (the draws read the texture resources, which only Vulkan has) and its shaders no longer compile, so it is refused here
     * with a reason rather than left to fail inside a draw. Its code still builds, for whoever brings it back. */
    if (renderer && !strcmp(renderer, "gl")) {
        fprintf(stderr, "[window] ROOD_RENDERER=gl: OpenGL is no longer supported (its texture path was removed); rood-boi needs Vulkan\n");
        exit(1);
    }
#ifdef ROOD_VULKAN
    window = pc_vk_create_window(title, width, height);
#endif
    if (!window) {
        /* (There is no software presenter: the renderer draws every pixel, T5-6; and no OpenGL fallback, above.) */
        fprintf(stderr, "[window] cannot create a Vulkan window (%s): rood-boi needs Vulkan; OpenGL is no longer supported\n", SDL_GetError());
        exit(1);
    }
    int version = SDL_GetVersion();
    fprintf(stderr, "[window] SDL %d.%d.%d, %s video\n", SDL_VERSIONNUM_MAJOR(version),
        SDL_VERSIONNUM_MINOR(version), SDL_VERSIONNUM_MICRO(version), SDL_GetCurrentVideoDriver());
    pc_host_window_watch(window); /* what the other threads read of the window (host_thread.c) */
    window_mode_apply(); /* a saved window_mode (settings, loaded while the presenter started) */
    window_moved();      /* where it opened: the place to remember from the start */
    /* Keys held through an engine reload stay held. */
    pc_host_window_call(keys_held_now, NULL);
}
/* The PS1 buttons a key presses (the bindings, boot_controller.c; defaults
 * in README "Controls"). */
static unsigned keybit(SDL_Keycode key) { return pc_keyboard_bits(key); }
/* The right-stick camera's keys: J/L turn, I/K zoom, O is R3 (reset). */
static unsigned camera_keybit(SDL_Keycode key)
{
    switch (key) {
    case SDLK_J:
        return 1;
    case SDLK_L:
        return 2;
    case SDLK_I:
        return 4;
    case SDLK_K:
        return 8;
    case SDLK_O:
        return 16;
    default:
        return 0;
    }
}
/* The editor opened (dev_overlay.cpp): keys held for the game now belong to
 * the editor, which takes their releases, so let go of them here. */
void pc_window_release_keys(void) { buttons = camera_keys = 0, travel_key = 0; }
extern unsigned pc_rpc_buttons(void);
/* input_record.c: ROOD_RECORD writes, ROOD_REPLAY replaces, the live input. */
extern unsigned pc_input_buttons(unsigned live, unsigned rpc);
extern int pc_input_stick(float out[2], int live_valid);
/* button_roles.c (battle builds): Circle and Cross exchanged where the
 * options qol_confirm_cross / qol_field_cross_attack cover the game's context. */
extern unsigned pc_button_roles_buttons(unsigned buttons) __attribute__((weak));
/* A plugin may capture input while it holds the game. */
extern int pc_photo_input_captured __attribute__((weak));
extern int pc_photo_input_event(const void* event) __attribute__((weak));
extern int pc_photo_input_escape(const void* event) __attribute__((weak));
extern unsigned pc_photo_input_swallowed __attribute__((weak));
extern void pc_photo_input_tick(void) __attribute__((weak));
extern unsigned pc_vsync_count(void);
extern void pc_photo_action(const char* name, const char* device) __attribute__((weak));
static int photo_blind(void)
{
    return &pc_photo_input_captured && pc_photo_input_captured;
}
/* Raw host camera controls must respect binding capture, including the element held
 * after capture completed (not merely whether the settings prompt is visible). */
int pc_window_pad_captured(void) { return capture_filter(NULL); }
unsigned pc_window_buttons(void);
/* The game's input for the next field, after host events and the present hand-off. */
extern vs_main_PadInput vs_main_padInput[2] __attribute__((weak));
void pc_window_sample_pad(void)
{
    if (!vs_main_padInput)
        return;
    vs_main_PadInput* pad = &vs_main_padInput[0];
    pad->connected = pc_window_enabled != 0;
    if (pad->connected) {
        pad->buttons = (unsigned short)pc_window_buttons();
        pad->lStickX = pad->lStickY = pad->rStickX = pad->rStickY = 128;
        pad->analog = 0;
        pc_latency_snapshot(pad->buttons);
    }
    pc_controller_rumble(pad->smallMotor, pad->largeMotor);
}
static unsigned pad_swallow; /* pad buttons held across a focus loss (bits of pc_controller_buttons) */
extern unsigned pc_setup_buttons(unsigned held) __attribute__((weak)); /* ui/ui_setup.h */
unsigned pc_window_buttons(void)
{
    if (photo_blind()) {
        pc_input_buttons(0, 0); /* (a recording's vsync still counted) */
        return 0;
    }
    /* Developer RPC input (dev_rpc.c) applies even while unfocused. */
    unsigned keys = buttons | (pc_camera_stick_keys && (camera_keys & 16) ? PAD_R3 : 0);
    unsigned pad = capture_filter(NULL) ? 0 : pc_controller_buttons(); /* a binding capture takes the pad */
    /* A pad button held while the focus was away is not the game's until it is let go (the press it began with came
     * before the pause). */
    pad_swallow &= pad;
    pad &= ~pad_swallow;
    unsigned result = pc_input_buttons(focused ? keys | pad : 0, pc_rpc_buttons());
    if (&pc_photo_input_swallowed)
        result &= ~pc_photo_input_swallowed; /* the photo mode's safety took it (photo.cpp) */
    if (pc_button_roles_buttons)
        result = pc_button_roles_buttons(result);
    if (pc_setup_buttons)
        result = pc_setup_buttons(result); /* (the setup screen's while it shows) */
    /* R3 resets the right-stick camera instead (camera_stick.c). */
    return pc_camera_stick_buttons(result);
}
/* The camera's stick: the gamepad's right stick and the keys (focused). */
int pc_window_stick(float out[2])
{
    int valid = focused && !photo_blind();
    out[0] = out[1] = 0;
    if (valid) {
        pc_controller_right_stick(out);
        if (pc_camera_stick_keys) {
            out[0] += (camera_keys & 2 ? 1.0f : 0) - (camera_keys & 1 ? 1.0f : 0);
            out[1] += (camera_keys & 8 ? 1.0f : 0) - (camera_keys & 4 ? 1.0f : 0);
        }
    }
    return pc_input_stick(out, valid);
}
static long long now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}
/* ROOD_TEST_STALL=ms:every (tests, benchmarks): the game thread sleeps ms every that many ticks, as a long stretch of game logic would
 * (what the renderer thread must absorb: present_stall_bench.py). */
static void test_stall(void)
{
    static int ms = -1, every, ticks;
    if (ms < 0) {
        const char* v = getenv("ROOD_TEST_STALL");
        ms = v && sscanf(v, "%d:%d", &ms, &every) == 2 && ms > 0 && every > 0 ? ms : 0;
    }
    if (ms && ++ticks % every == 0) {
        struct timespec at = { ms / 1000, (long)(ms % 1000) * 1000000L };
        nanosleep(&at, NULL);
    }
}
/* A lost graphics device (vk_core.c: a driver fault, a GPU reset) used to leave a frozen picture and a game that went on
 * unseen. Now, once: the aa value in use is put aside when it was not proven (antialias.h; the next start runs the previous
 * one), the window says so, a message is shown (not under test: no RPC), and the session is saved to the auto-snapshot and
 * the game runs again resuming it with a fresh device. A second loss in that run (ROOD_DEVICE_RESTARTS) does not loop: the
 * session is saved, the player told, the game closes. */
extern int pc_vk_device_lost(void) __attribute__((weak));
extern int pc_rpc_leave_saved(int restart);
extern void pc_settings_save(void) __attribute__((weak));
static void title_set(void* text) { SDL_SetWindowTitle(window, text); }
static void window_title(const char* text) { pc_host_window_post(title_set, text, strlen(text) + 1); }
/* A message the player must read: on the window thread, the game waiting for it. */
struct message_call {
    SDL_MessageBoxFlags flags;
    const char* text;
};
static void message_now(void* arg)
{
    struct message_call* m = arg;
    SDL_ShowSimpleMessageBox(m->flags, "rood-boi", m->text, window);
}
static void message_box(SDL_MessageBoxFlags flags, const char* text)
{
    struct message_call m = { flags, text };
    pc_host_window_call(message_now, &m);
}
/* A message box the player closes, the game waiting (boot_runtime.c pc_game_cannot_go_on). */
void pc_window_error_message(const char* text) { message_box(SDL_MESSAGEBOX_ERROR, text); }
void pc_window_warning_message(const char* text) { message_box(SDL_MESSAGEBOX_WARNING, text); }
static void device_lost_tick(void)
{
    static int handled, noted;
    pc_aa_track();
    if (!noted) {
        char lost[64];
        noted = 1;
        if (pc_aa_lost_note_take(lost, sizeof lost)) {
            char text[256];
            snprintf(text, sizeof text, "The graphics device was lost last time with aa '%s': this start uses aa '%s' instead (Options > Graphics).", lost, pc_aa_string());
            fprintf(stderr, "[aa] %s\n", text);
            window_title("rood-boi - the last session lost the graphics device; anti-aliasing was set back");
            if (!getenv("ROOD_RPC"))
                message_box(SDL_MESSAGEBOX_WARNING, text);
            if (pc_settings_save)
                pc_settings_save(); /* the note is said once: gone from the file */
        }
    }
    if (handled || !pc_vk_device_lost || !pc_vk_device_lost())
        return;
    handled = 1;
    int changed = pc_aa_device_lost();
    if (changed && pc_settings_save)
        pc_settings_save();
    const char* count = getenv("ROOD_DEVICE_RESTARTS");
    int again = count && atoi(count) > 0;
    fprintf(stderr, "[vk] the graphics device was lost%s; saving the session and %s\n",
        changed ? " (the anti-aliasing setting goes back to the last working one)" : "", again ? "closing" : "restarting");
    window_title(again ? "rood-boi - the graphics device was lost again: your session is saved, closing"
                       : "rood-boi - the graphics device was lost: saving your session and restarting");
    if (!getenv("ROOD_RPC"))
        message_box(SDL_MESSAGEBOX_ERROR,
            again ? "The graphics device was lost again. Your session is saved; the game closes now. Start it again to continue."
                  : "The graphics device was lost (a driver or GPU fault). Your session is being saved and the game restarts to continue where you were.");
#ifdef _WIN32
    _putenv_s("ROOD_DEVICE_RESTARTS", "1");
#else
    setenv("ROOD_DEVICE_RESTARTS", "1", 1);
#endif
    if (!pc_rpc_leave_saved(!again)) {
        fprintf(stderr, "[vk] the session could not be saved for the restart; the game goes on without rendering\n");
        pc_quit(); /* the auto-snapshot when ROOD_AUTOSNAP is set */
    }
}
/* cursor_autohide.h: the last device used decides whether the OS cursor shows. */
extern int pc_overlay_visible(void) __attribute__((weak));
/* The OS cursor has one owner: what shows is decided here, on the game's thread, from the last device used and the shape Dear
 * ImGui asks for (pc_window_cursor_want), and posted to the window thread when it changes. */
static int cursor_hidden, cursor_shape = SDL_SYSTEM_CURSOR_DEFAULT, cursor_posted = -2;
static SDL_Cursor* cursors[SDL_SYSTEM_CURSOR_COUNT]; /* (the window thread's) */
static void cursor_show(void* want)
{
    int shape = *(int*)want;
    if (shape < 0) {
        SDL_HideCursor();
        return;
    }
    if (!cursors[shape])
        cursors[shape] = SDL_CreateSystemCursor((SDL_SystemCursor)shape);
    if (cursors[shape])
        SDL_SetCursor(cursors[shape]);
    SDL_ShowCursor();
}
static void cursors_free(void)
{
    for (int i = 0; i < SDL_SYSTEM_CURSOR_COUNT; i++)
        if (cursors[i]) {
            SDL_DestroyCursor(cursors[i]);
            cursors[i] = NULL;
        }
}
static void cursor_note(const SDL_Event* e)
{
    switch (e->type) {
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        pc_cursor_note_pad(0);
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        pc_cursor_note_pad(e->gaxis.value);
        break;
    case SDL_EVENT_KEY_DOWN:
        pc_cursor_note_key();
        break;
    case SDL_EVENT_MOUSE_MOTION:
        pc_cursor_note_mouse(e->motion.x, e->motion.y, 1);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        pc_cursor_note_mouse(e->button.x, e->button.y, 0);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        pc_cursor_note_mouse(e->wheel.mouse_x, e->wheel.mouse_y, 0);
        break;
    default:
        break;
    }
}
static void cursor_apply(void)
{
    cursor_hidden = pc_cursor_hidden_wanted(pc_overlay_visible && pc_overlay_visible());
    int want = cursor_hidden ? -1 : cursor_shape;
    if (want == cursor_posted)
        return;
    cursor_posted = want;
    pc_host_window_post(cursor_show, &want, sizeof want);
}
/* The dev overlay's pointer shape (an SDL_SystemCursor; -1 none: Dear ImGui draws it, or wants none). */
void pc_window_cursor_want(int shape)
{
    cursor_shape = shape >= 0 && shape < SDL_SYSTEM_CURSOR_COUNT ? shape : -1;
    cursor_apply();
}
/* RPC (system): the cursor's state (cursor_autohide.h); "hidden" is what SDL shows, read on the window thread, so a
 * call that shows the cursor behind this file's back is seen. */
static void cursor_visible_read(void* out) { *(int*)out = SDL_CursorVisible(); }
int pc_cursor_state_json(char* out, int size)
{
    int visible = !cursor_hidden;
    if (window)
        pc_host_window_call(cursor_visible_read, &visible);
    return pc_cursor_json(out, size, !visible);
}
/* The window's real input focus, asked each tick: a missed focus event (the compositor moved the focus while the
 * window was busy, or sent one the loop never saw) never leaves the game deaf to the keyboard for good. Only where the
 * platform has sent a focus event at all: a display without a window manager (the tests' Xvfb) never does, and the
 * window counts as focused there. */
static int focus_events_seen;
static int test_focus = -1; /* pc_window_test_focus: the focus a test says the window has (-1: the real one) */
/* The focus went away: nothing held on the keyboard stays held, and the pad's held buttons are not the game's until
 * they are let go. */
static void focus_lost(void)
{
    buttons = camera_keys = travel_key = fast_forward_key = 0;
    pad_swallow = ~0u;
    focused = 0;
}
static void focus_recheck(void)
{
    if (!focus_events_seen)
        return;
    int real = test_focus >= 0 ? test_focus : (window_state().flags & SDL_WINDOW_INPUT_FOCUS) != 0;
    if (real == focused)
        return;
    if (!real)
        focus_lost();
    else
        focused = 1;
}
/* A test or benchmark window (ROOD_WINDOW_NOFOCUS; rood_rpc.py Game.launch window=True sets it) is deliberately never
 * focused. */
static int nofocus_window(void)
{
    const char* value = getenv("ROOD_WINDOW_NOFOCUS");
    return value && *value && strcmp(value, "0");
}
extern int pc_pause_unfocused __attribute__((weak)); /* project_settings.cpp: settings key pause_unfocused */
/* Whether the game is held: its window has lost the focus (and pause_unfocused is on). dev_rpc.c holds the game at
 * its vsync boundary while this is 1, the window still presenting the last frame and serving events and the RPC.
 * Never for a test or benchmark window, or where the platform sends no focus events (a bare Xvfb). */
int pc_window_focus_hold(void)
{
    return window && !focused && &pc_pause_unfocused && pc_pause_unfocused && !nofocus_window();
}
/* RPC focus {focused}: a test's stand-in for the compositor moving the focus (the same events, the same path); -1
 * gives it back to the window's real focus. */
void pc_window_test_focus(int state)
{
    if (!window)
        return;
    test_focus = state;
    if (state < 0) { /* back to the platform's word: none yet, as at the start */
        focus_events_seen = 0;
        focused = 1;
        return;
    }
    focus_events_seen = 1;
    SDL_Event e = { 0 };
    e.type = state ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
    e.window.windowID = window_state().window_id;
    pc_host_events_inject(&e);
}
void pc_window_poll_events(void)
{
    if (!window)
        return;
    test_stall();
    device_lost_tick();
    window_mode_apply(); /* a switch asked for since the last tick (pc_window_mode_set) */
    focus_recheck();
    /* The window thread pumped them (host_thread.c): the window system never holds this thread. */
    SDL_Event event;
    while (pc_host_events_take(&event, 1)) {
        if (event.type >= SDL_EVENT_DISPLAY_FIRST && event.type <= SDL_EVENT_DISPLAY_LAST)
            displays_stale = 1;
        cursor_note(&event);
        /* A binding capture (System > Bindings) takes keys and pad buttons first. */
        if (capture_filter(&event))
            continue;
        /* The photo mode's safety (photo.cpp): Escape gives a plugin's input capture or pause back. */
        if (pc_photo_input_escape && pc_photo_input_escape(&event))
            continue;
        /* The developer overlay (F1) takes the events it uses. */
        if ((pc_gl_active || PC_VK_ACTIVE) && pc_overlay_event(&event))
            continue;
        /* The photo mode's key (bind_key_photo): a Lua event, captured or not (photo_input.cpp). */
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && pc_photo_action && pc_keyboard_photo(event.key.key))
            pc_photo_action("photo", "keyboard");
        /* The first-person camera's toggle (bind_key_fps_camera): a Lua event (the optional plugin rood.fps_camera). */
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && pc_photo_action && pc_keyboard_fps(event.key.key))
            pc_photo_action("fps_camera", "keyboard");
        /* A plugin's input capture takes the keys (photo.cpp; Escape gives them back). */
        if (pc_photo_input_event && pc_photo_input_event(&event))
            continue;
        switch (event.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            /* A settings change still waiting for its debounced save (System) is saved first. */
            if (pc_ui_settings_flush)
                pc_ui_settings_flush();
            fprintf(stderr, "[exit] %s: the window asked to quit\n",
                event.type == SDL_EVENT_QUIT ? "SDL_EVENT_QUIT" : "window close requested");
            pc_quit(); /* dev_rpc.c: the auto-snapshot first when ROOD_AUTOSNAP is set */
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            focus_events_seen = 1;
            focus_lost();
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            focus_events_seen = 1;
            focused = 1;
            break;
        case SDL_EVENT_WINDOW_MOVED:
        case SDL_EVENT_WINDOW_RESIZED:
            window_moved();
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            if (pc_gl_active)
                pc_gl_resize(event.window.data1, event.window.data2);
#ifdef ROOD_VULKAN
            if (pc_vk_on()) {
                int size[] = { event.window.data1, event.window.data2 };
                pc_rt_post(resize_swapchain, size, sizeof size);
            }
#endif
            break;
        case SDL_EVENT_KEY_DOWN:
            if (!focused)
                break; /* a key that reached the window while it had no focus (a press racing the focus away) is not the game's */
            pc_latency_taken(&event);
            /* The save state actions bound to it (savestate_slots.c; it may share a PS1 button). */
            if (pc_savestate_actions && !event.key.repeat)
                pc_savestate_actions(pc_keyboard_state_actions(event.key.key));
            buttons |= keybit(event.key.key);
            camera_keys |= camera_keybit(event.key.key);
            if (pc_keyboard_travel(event.key.key))
                travel_key = 1;
            /* The keyboard is the last device used (button prompts). */
            if (keybit(event.key.key) || camera_keybit(event.key.key) || pc_keyboard_travel(event.key.key))
                pc_button_prompts_device(PC_PROMPTS_KEYBOARD, 0);
            /* Unless ` is bound to a PS1 button (bind_key_*). */
            if (event.key.key == SDLK_GRAVE && !keybit(event.key.key))
                fast_forward_key = 1;
            break;
        case SDL_EVENT_KEY_UP:
            buttons &= ~keybit(event.key.key);
            camera_keys &= ~camera_keybit(event.key.key);
            if (pc_keyboard_travel(event.key.key))
                travel_key = 0;
            if (event.key.key == SDLK_GRAVE)
                fast_forward_key = 0;
            break;
        default:
            pc_controller_event(&event);
            break;
        }
    }
    cursor_apply();
    pc_controller_poll();
    if (pc_photo_input_tick)
        pc_photo_input_tick(); /* a plugin's input capture: the pad's and the RPC's buttons as events */
    capture_tick();
    charge_update();
}

/* The field's pace on the game's clock (game_clock.h), the game thread's only wait: to the field's deadline, from which the
 * field's frame is presented; none in fast mode, while fast-forward is held or a charge is skipped, or while the cutscene player goes to
 * a frame (2 or 4 fields in its slow motion). */
void pc_window_pace_field(void)
{
    if (!window)
        return;
    /* The cutscene player (cutscene.cpp): 0 while it goes to a frame (unpaced), 2 or 4 in slow motion. */
    int pace = pc_take_pace ? pc_take_pace() : 1;
    int fields = fast_forward_held() || charge_hidden || pace <= 0 || (fast && pace <= 1) ? 0 : pace > 1 ? pace : 1;
    extern int pc_vk_perf_objects(char*, int) __attribute__((weak)); /* vk_core.c */
    if (pc_clock_field(fields) && &pc_vk_perf_objects) { /* ROOD_PERF's line was printed: the presenter's objects follow it */
        char objects[768];
        pc_vk_perf_objects(objects, sizeof objects);
        fprintf(stderr, "%s\n", objects);
    }
}

/* The RPC's held loop (a paused game, the window without the focus) redraws: the window's events, and the game's clock held (a held
 * game has no fields: the schedule starts again with the next one). */
void pc_window_tick(void)
{
    pc_window_poll_events();
    pc_clock_hold();
}

/* The window's size in pixels (the presenter's copy is in the frame header). */
void pc_window_pixel_size(int* w, int* h)
{
    pc_window_state st = window_state();
    *w = window ? st.pixel_w : 0;
    *h = window ? st.pixel_h : 0;
}
extern int pc_display_movie;
/* One image of the frame the header (filled at the request: header_for_frame) describes. */
static void window_image(const pc_present_display* display)
{
    if (!window)
        return;
    if (pc_gl_active) {
        pc_gl_present(display);
        return;
    }
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        pc_cost_marks_begin();
        pc_present_enter();
        int reload = pc_ph()->shader_reload, poll_ms = pc_ph()->shader_reload_poll_ms;
        pc_vk_present(display);
        pc_present_leave();
        pc_cost_mark("present_done");
        pc_shader_reload_poll(reload, poll_ms); /* between frames: shader hot reload */
        pc_cost_mark("shader_reload_poll");
        pc_cost_marks_end();
        return;
    }
#endif
}
/* The game-owned values the presenter reads (present_header.h), copied once per frame request on the game thread: the images of the
 * frame (its interpolated fractions, the display-paced fields) all read this copy. */
/* Frames go through the Vulkan presenter to a window (a save's picture is drawn there: save_picture.cpp pc_save_picture_wanted). */
int pc_window_vulkan_frames(void)
{
#ifdef ROOD_VULKAN
    return window && !pc_gl_active && pc_vk_on();
#else
    return 0;
#endif
}
extern void pc_room_settings_tick(void) __attribute__((weak));
static int header_for_frame(void)
{
    /* Room settings: the defaults for the room's class and the GI method in use, on the game thread before the frame's header (Vulkan)
     * copies them, for either presenter (room_settings.cpp). */
    if (pc_room_settings_tick)
        pc_room_settings_tick();
#ifdef ROOD_VULKAN
    if (window && !pc_gl_active && pc_vk_on())
        return pc_present_header_fill();
#endif
    return -1;
}
static void show_none(void); /* what was drawn ahead is not shown any more (a picture made and shown at once comes) */
/* A frame drawn outside a request (the paused developer view's redraw): its own header. */
struct frame_args {
    pc_present_display display;
    int header;
};
static void frame_image(void* arg)
{
    struct frame_args* a = arg;
    show_none();
    pc_present_header_use(a->header);
    pc_cost_redrawing(1);
    window_image(&a->display);
    pc_cost_redrawing(0);
    pc_present_header_release(a->header);
}
void pc_window_frame(const pc_present_display* display)
{
    struct frame_args args = { *display, header_for_frame() };
    pc_rt_call(frame_image, &args);
}

/* ---- Window mode (settings window_mode windowed | borderless | fullscreen;
 * System > Display) ----
 * Borderless: fullscreen at the desktop's mode (SDL_SetWindowFullscreenMode
 * NULL). Fullscreen: exclusive, the display mode closest to the desktop's
 * resolution and refresh rate. On Wayland exclusive modes are emulated (the
 * compositor scales): it looks the same as borderless; on X11 it depends on
 * the window manager. Windowed: the size the window had before it went
 * fullscreen. Requested before the window exists (the settings load while
 * the presenter starts), the mode applies when it does. Otherwise a switch
 * applies at the next frame boundary (pc_window_tick, before the events are
 * read), never in the middle of a frame (the System menu sets it from the
 * game's frame). Size changes reach the presenters as
 * SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED (above); the Vulkan presenter
 * recreates its swapchain at the start of the frame after (vk_present.c
 * sync_swapchain). */
static const char* const window_mode_names[3] = { "windowed", "borderless", "fullscreen" };
static int window_mode, window_mode_applied, window_mode_failed; /* failed: the mode that did not apply + 1 */
static int windowed_w, windowed_h;
int pc_window_mode_get(void) { return window_mode; }
void pc_window_mode_set(int mode)
{
    window_mode = mode < 0 ? 0 : mode > 2 ? 2 : mode; /* applied by the next pc_window_tick */
}
static SDL_DisplayID display_target(void);                      /* settings display, below */
static int exclusive_mode(SDL_DisplayID display, SDL_DisplayMode* out); /* settings fullscreen_mode, below */
static int place_pending; /* the display or the exclusive mode changed: apply again at the next tick */
static void window_mode_switch(void* unused);
static void window_mode_apply(void)
{
    if (!window || (window_mode == window_mode_applied && !place_pending))
        return;
    if (pc_rt_active())
        pc_rt_drain(); /* SDL changes the surface used by the presenter. */
    place_pending = 0;
    pc_host_window_call(window_mode_switch, NULL); /* (on the window thread; this one waits: what it reads and sets stands still) */
}
static void window_mode_switch(void* unused)
{
    (void)unused;
    if (window_mode_applied == 0 && !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN))
        SDL_GetWindowSize(window, &windowed_w, &windowed_h);
    SDL_DisplayID display = display_target();
    int ok;
    if (window_mode == 0) {
        ok = SDL_SetWindowFullscreen(window, false);
        if (ok && windowed_w > 0 && windowed_h > 0)
            SDL_SetWindowSize(window, windowed_w, windowed_h);
        /* on the display the settings name: centred there when the window is on another */
        if (ok && display && SDL_GetDisplayForWindow(window) != display)
            SDL_SetWindowPosition(window, (int)SDL_WINDOWPOS_CENTERED_DISPLAY(display),
                (int)SDL_WINDOWPOS_CENTERED_DISPLAY(display));
    } else {
        SDL_DisplayMode exclusive;
        const SDL_DisplayMode* mode = NULL;
        /* to the display first (a fullscreen window fills the display it is on), then the mode */
        if (display && SDL_GetDisplayForWindow(window) != display) {
            if (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)
                SDL_SetWindowFullscreen(window, false);
            SDL_SetWindowPosition(window, (int)SDL_WINDOWPOS_CENTERED_DISPLAY(display),
                (int)SDL_WINDOWPOS_CENTERED_DISPLAY(display));
        }
        if (window_mode == 2 && exclusive_mode(display ? display : SDL_GetDisplayForWindow(window), &exclusive))
            mode = &exclusive;
        ok = SDL_SetWindowFullscreenMode(window, mode) && SDL_SetWindowFullscreen(window, true);
    }
    /* A failed switch keeps the mode the window has (what the settings
     * save); the RPC reports which mode failed. */
    window_mode_failed = ok ? 0 : window_mode + 1;
    if (!ok) {
        fprintf(stderr, "[window] cannot switch to %s: %s\n", window_mode_names[window_mode], SDL_GetError());
        window_mode = window_mode_applied;
        return;
    }
    window_mode_applied = window_mode;
}
/* The windowed size (the setup screen): now when windowed, else what leaving fullscreen goes back to. */
static void window_size_now(void* size)
{
    SDL_SetWindowSize(window, ((int*)size)[0], ((int*)size)[1]);
}
void pc_window_size_set(int w, int h)
{
    windowed_w = w, windowed_h = h;
    int size[2] = { w, h };
    if (window && window_mode_applied == 0)
        pc_host_window_call(window_size_now, size);
}
/* The room a window has on its display, 0 x 0 when unknown. */
static void window_screen_now(void* size)
{
    SDL_Rect r;
    if (window && SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &r))
        ((int*)size)[0] = r.w, ((int*)size)[1] = r.h;
}
void pc_window_screen_size(int* w, int* h)
{
    int size[2] = { 0, 0 };
    pc_host_window_call(window_screen_now, size);
    *w = size[0], *h = size[1];
}
/* RPC (system): the mode (the last that applied), the last failed switch and what the window reports. */
int pc_window_mode_json(char* out, int size)
{
    pc_window_state st = window_state();
    SDL_WindowFlags flags = window ? st.flags : 0;
    int exclusive = window && st.exclusive, w = window ? st.w : 0, h = window ? st.h : 0;
    return snprintf(out, size,
        "{\"mode\":\"%s\",\"failed\":%s,\"failed_mode\":\"%s\",\"fullscreen\":%s,\"exclusive\":%s,\"size\":[%d,%d],"
        "\"windowed_size\":[%d,%d],\"video\":\"%s\"}",
        window_mode_names[window_mode], window_mode_failed ? "true" : "false",
        window_mode_failed ? window_mode_names[window_mode_failed - 1] : "",
        flags & SDL_WINDOW_FULLSCREEN ? "true" : "false", exclusive ? "true" : "false", w, h, windowed_w, windowed_h,
        window && st.video_driver ? st.video_driver : "");
}

/* ---- The display, the exclusive mode, vsync and the window's place (System
 * > Display; settings display, fullscreen_mode, vsync, remember_window,
 * window_rect) ----
 * display "<index> <name>": the screen the window (centred) and fullscreen go
 * on, matched by name, then by index, then the primary ("primary": always
 * the primary). fullscreen_mode "WxH@Hz" | desktop: exclusive fullscreen's
 * mode on that display (desktop: the display's own; a mode it lacks: the
 * closest it has). Both apply at the next frame boundary, like window_mode.
 * vsync 0|1: presents wait for the display's refresh (OpenGL swap interval,
 * Vulkan FIFO; off: the frame loop's own field pacing only, the default).
 * remember_window 0|1 with window_rect x y w h: the window opens where and
 * as large as it was last left windowed (the presenters' create calls,
 * pc_window_place; only when a display still contains it). */
#define DISPLAYS 8
#define MODES 64
static char display_want[128]; /* "" or "primary": the primary display */
static char mode_want[48] = "desktop";
static int vsync_on, remember_on, rect_known, rect[4];
/* The lists are SDL's video state, read on the window thread (the caller waiting) when a display event has come since, and kept here:
 * the System menu's Display rows ask every frame and wait for nothing. */
static struct {
    SDL_DisplayID id;
    char label[96], value[128], name[128];
} displays[DISPLAYS];
static int display_count;
static SDL_DisplayID display_primary;
static struct {
    int w, h, hz;
    char label[48], value[32];
} modes[MODES];
static int mode_count;
static SDL_DisplayID modes_display;

static void refresh_displays_now(void* unused)
{
    (void)unused;
    int n = 0;
    displays_stale = 0;
    display_primary = SDL_WasInit(SDL_INIT_VIDEO) ? SDL_GetPrimaryDisplay() : 0;
    SDL_DisplayID* ids = SDL_WasInit(SDL_INIT_VIDEO) ? SDL_GetDisplays(&n) : NULL;
    display_count = 0;
    for (int i = 0; ids && i < n && display_count < DISPLAYS; i++) {
        const char* name = SDL_GetDisplayName(ids[i]);
        displays[display_count].id = ids[i];
        snprintf(displays[display_count].name, sizeof displays[0].name, "%s", name ? name : "");
        snprintf(displays[display_count].label, sizeof displays[0].label, "%d: %s", i + 1, name ? name : "Display");
        snprintf(displays[display_count].value, sizeof displays[0].value, "%d %s", i, name ? name : "");
        display_count++;
    }
    SDL_free(ids);
}
static void refresh_displays(void)
{
    if (displays_stale)
        pc_host_window_call(refresh_displays_now, NULL);
}
/* The output's connector in a display name: "Maker Model Serial (DP-1)" (SDL 3.4 under Wayland) gives "DP-1";
 * an older "DP-1 27\"" gives its first word. Empty when there is none. */
static void display_connector(const char* name, char* out, size_t size)
{
    out[0] = 0;
    const char* open = name ? strrchr(name, '(') : NULL;
    size_t len = name ? strlen(name) : 0;
    if (open && len && name[len - 1] == ')' && (size_t)(name + len - 1 - (open + 1)) < size) {
        snprintf(out, size, "%.*s", (int)(name + len - 1 - (open + 1)), open + 1);
        return;
    }
    if (name && sscanf(name, "%63s", out) != 1)
        out[0] = 0;
}
/* The display the setting names: by name, then by the name's connector (a name's other words change between SDL
 * versions), then by index; then the primary. A display with no name (a compositor's headless or virtual output)
 * is never taken by index or as the primary while a named one exists: its place in the list moves as outputs come
 * and go, and a window on it is off every screen (0: no video). */
static void display_index_now(void* result)
{
    *(int*)result = -1;
    refresh_displays();
    if (!display_count)
        return;
    int index = -1, primary = -1, named = -1;
    char name[128] = "", want[64] = "", have[64];
    for (int i = 0; i < display_count && named < 0; i++) {
        const char* n = displays[i].name;
        if (n && n[0])
            named = i;
    }
    if (display_want[0] && strcmp(display_want, "primary") && sscanf(display_want, "%d %127[^\n]", &index, name) >= 1) {
        for (int i = 0; name[0] && i < display_count; i++) {
            const char* n = displays[i].name;
            if (n && !strcmp(n, name)) {
                *(int*)result = i;
                return;
            }
        }
        display_connector(name, want, sizeof want);
        for (int i = 0; want[0] && i < display_count; i++) {
            display_connector(displays[i].name, have, sizeof have);
            if (!strcmp(have, want)) {
                *(int*)result = i;
                return;
            }
        }
        if (index >= 0 && index < display_count) {
            const char* n = displays[index].name;
            if ((n && n[0]) || named < 0) {
                *(int*)result = index;
                return;
            }
        }
    }
    SDL_DisplayID p = display_primary;
    for (int i = 0; i < display_count; i++)
        if (displays[i].id == p) {
            const char* n = displays[i].name;
            if ((n && n[0]) || named < 0)
                primary = i;
        }
    *(int*)result = primary >= 0 ? primary : named >= 0 ? named : 0;
}
static int display_index(void)
{
    int i;
    display_index_now(&i);
    return i;
}
static SDL_DisplayID display_target(void)
{
    if (!display_want[0] || !strcmp(display_want, "primary"))
        return 0; /* (where it is: the window manager's choice, as before) */
    int i = display_index();
    return i >= 0 ? displays[i].id : 0;
}
int pc_display_count(void)
{
    refresh_displays();
    return display_count;
}
const char* pc_display_label(int i) { return i >= 0 && i < display_count ? displays[i].label : NULL; }
const char* pc_display_value(int i) { return i >= 0 && i < display_count ? displays[i].value : NULL; }
int pc_display_current(void) { return display_index(); }
void pc_display_choose(const char* value)
{
    snprintf(display_want, sizeof display_want, "%s", value ? value : "");
    place_pending = 1;
    modes_display = 0; /* (the modes listed were another display's) */
}
const char* pc_display_setting(void) { return display_want[0] ? display_want : "primary"; }

/* ROOD_TEST_FULLSCREEN_MODES "WxH@Hz,WxH@Hz,...": tests' exclusive modes in place of the display's (a
 * headless SDL display has none, so Fullscreen mode and its "Keep these settings?" could not be
 * exercised). They are listed and chosen like real ones; going fullscreen with one takes the desktop's
 * mode (no real mode switch). Unset: the display's own. */
static const char* test_modes(void)
{
    const char* list = getenv("ROOD_TEST_FULLSCREEN_MODES");
    return list && *list ? list : NULL;
}
static void add_mode(int w, int h, int hz)
{
    int seen = 0;
    for (int j = 1; j < mode_count; j++)
        seen |= modes[j].w == w && modes[j].h == h && modes[j].hz == hz;
    if (seen || w <= 0 || h <= 0 || mode_count >= MODES)
        return;
    modes[mode_count].w = w, modes[mode_count].h = h, modes[mode_count].hz = hz;
    snprintf(modes[mode_count].label, sizeof modes[0].label, hz ? "%d x %d, %d Hz" : "%d x %d", w, h, hz);
    snprintf(modes[mode_count].value, sizeof modes[0].value, "%dx%d@%d", w, h, hz);
    mode_count++;
}
/* The exclusive modes of the target display: deduplicated (size and whole Hz), "Desktop" first. */
static int modes_stale = 1, current_known; /* current_known: pc_fullscreen_mode_current's answer is for the modes listed */
static void refresh_modes_now(void* id_arg)
{
    int n = 0;
    SDL_DisplayID id = *(SDL_DisplayID*)id_arg;
    const char* test = test_modes();
    mode_count = 0;
    modes_display = id;
    modes_stale = current_known = 0;
    snprintf(modes[0].label, sizeof modes[0].label, "Desktop");
    snprintf(modes[0].value, sizeof modes[0].value, "desktop");
    mode_count = 1;
    if (test) {
        for (const char* p = test; p; p = strchr(p, ',') ? strchr(p, ',') + 1 : NULL) {
            int w = 0, h = 0, hz = 0;
            if (sscanf(p, "%dx%d@%d", &w, &h, &hz) >= 2)
                add_mode(w, h, hz);
        }
        return;
    }
    SDL_DisplayMode** list = id ? SDL_GetFullscreenDisplayModes(id, &n) : NULL;
    for (int k = 0; list && k < n; k++)
        add_mode(list[k]->w, list[k]->h, (int)(list[k]->refresh_rate + 0.5f));
    SDL_free(list);
}
static void refresh_modes(void)
{
    int stale = displays_stale, i = display_index();
    SDL_DisplayID id = i >= 0 ? displays[i].id : 0;
    if (stale || modes_stale || id != modes_display)
        pc_host_window_call(refresh_modes_now, &id);
}
struct exclusive_call {
    SDL_DisplayID display;
    SDL_DisplayMode* out;
    int found;
};
static void exclusive_mode_now(void* arg);
static int exclusive_mode(SDL_DisplayID display, SDL_DisplayMode* out)
{
    struct exclusive_call call = { display, out, 0 };
    pc_host_window_call(exclusive_mode_now, &call);
    return call.found;
}
static int exclusive_mode_sdl(SDL_DisplayID display, SDL_DisplayMode* out)
{
    int w = 0, h = 0, hz = 0;
    if (test_modes())
        return 0; /* (the desktop's mode) */
    const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(display);
    if (!desktop)
        return 0;
    if (sscanf(mode_want, "%dx%d@%d", &w, &h, &hz) < 2 || w <= 0 || h <= 0)
        w = desktop->w, h = desktop->h, hz = (int)(desktop->refresh_rate + 0.5f);
    return SDL_GetClosestFullscreenDisplayMode(display, w, h, (float)hz, true, out);
}
static void exclusive_mode_now(void* arg)
{
    struct exclusive_call* call = arg;
    call->found = exclusive_mode_sdl(call->display, call->out);
}
int pc_fullscreen_mode_count(void)
{
    refresh_modes();
    return mode_count;
}
const char* pc_fullscreen_mode_label(int i) { return i >= 0 && i < mode_count ? modes[i].label : NULL; }
const char* pc_fullscreen_mode_value(int i) { return i >= 0 && i < mode_count ? modes[i].value : NULL; }
/* The listed mode the setting gives (the closest the display has), 0 Desktop. */
int pc_fullscreen_mode_current(void)
{
    SDL_DisplayMode m;
    refresh_modes();
    if (test_modes()) { /* the listed one the setting names */
        for (int i = 1; i < mode_count; i++)
            if (!strcmp(modes[i].value, mode_want))
                return i;
        return 0;
    }
    static char current_want[sizeof mode_want];
    static int current;
    if (current_known && !strcmp(current_want, mode_want))
        return current; /* (asked of SDL once for the setting and the modes listed) */
    current = 0;
    if (strcmp(mode_want, "desktop") && modes_display && exclusive_mode(modes_display, &m))
        for (int i = 1; i < mode_count && !current; i++)
            if (modes[i].w == m.w && modes[i].h == m.h && modes[i].hz == (int)(m.refresh_rate + 0.5f))
                current = i;
    snprintf(current_want, sizeof current_want, "%s", mode_want);
    current_known = 1;
    return current;
}
void pc_fullscreen_mode_choose(const char* value)
{
    snprintf(mode_want, sizeof mode_want, "%s", value && *value ? value : "desktop");
    if (window_mode == 2)
        place_pending = 1;
}
const char* pc_fullscreen_mode_setting(void) { return mode_want; }

/* settings present_pacing (default 1): 0 classic (the frame loop sleeps to the fields' deadlines, in-betweens at k/n of a field), 1 display (the
 * display's vblank paces the presents, the in-between's phase is the real time since the field began). The game's own stepping
 * is the same either way (deadlines). Display pacing needs the swap to wait for the refresh, so it turns the presenters' vsync
 * on; in fast mode (tests, no pacing) it does nothing. */
int pc_present_pacing = 1; /* display pacing by default (T1 R5); 0 classic */
static double sim_hz(void);
extern const char* pc_vk_present_mode_name(void) __attribute__((weak)); /* vk_present.c */
/* Display pacing is timed by the display's vblank, which only a swap that waits for the refresh (FIFO, swap interval 1) delivers: mailbox or
 * immediate would return at once and the loop would have no vblank to follow. So vsync cannot be off under display pacing (pc_vsync_held:
 * the Vertical sync row shows it held on, with Frame pacing next to it to change that); under classic pacing the setting is the truth. */
int pc_vsync_held(void) { return pc_present_pacing == 1 && !fast && sim_hz() <= 0; }
int pc_vsync_get(void) { return vsync_on || pc_vsync_held(); } /* what the presenters do */
int pc_vsync_wanted(void) { return vsync_on; }                 /* what the player chose (settings.cfg keeps this, not the held state) */
void pc_vsync_set(int on) { vsync_on = on != 0; }              /* the presenters follow at their next present */

/* Images per vsync (pc_present_rate): 0 "Match display" is the display's refresh over the field rate; with vsync on
 * never more than the display shows (more would wait a refresh each and slow the game). */
extern int pc_present_rate __attribute__((weak));
static float window_refresh_hz(void)
{
    return window ? window_state().refresh_hz : 0;
}
static int display_rate(void)
{
    float hz = window_refresh_hz();
    int rate = hz > 0 ? (int)(hz / (float)pc_clock_field_rate() + 0.5f) : 1;
    return rate < 1 ? 1 : rate > 8 ? 8 : rate;
}
/* The images a game frame's vsync can show at the display's refresh (or the simulated display's: ROOD_PRESENT_SIM_HZ), rounded up: what the modern
 * overlay's builds are sized by (project_settings.cpp ui_modern_phases). */
int pc_window_display_images(void)
{
    if (pc_present_inside)
        return pc_ph()->display_images;
    if (pc_rt_on_thread()) {
        pc_render_guard_refuse("[present] error: display refresh queried from the renderer thread (refused)\n");
        return 1;
    }
    double hz = sim_hz() > 0 ? (double)sim_hz() : 0;
    if (hz <= 0) {
        hz = window_refresh_hz();
        if (hz <= 0)
            hz = pc_clock_field_rate();
    }
    int n = (int)ceil(hz / pc_clock_field_rate() - 0.05);
    return n < 1 ? 1 : n > 8 ? 8 : n;
}
int pc_window_present_rate(void)
{
    int rate = &pc_present_rate ? pc_present_rate : 1;
    if (rate <= 0)
        rate = display_rate();
    if (vsync_on && rate > display_rate())
        rate = display_rate();
    return rate < 1 ? 1 : rate > 8 ? 8 : rate;
}
extern float pc_present_phase __attribute__((weak));
extern int pc_hw_pin_tick __attribute__((weak)); /* gpu_hw.c: the images at their game frame's tick (a test's reference) */
extern int pc_hw_interpolate __attribute__((weak));
extern int pc_hw_active __attribute__((weak));
/* Present statistics (RPC present_stats). An image is noted as (field, phase): it shows the game frame of that field blended to that
 * fraction of the field (0 up to 1), so its time on the game's clock is field + phase fields. Intervals between presents are real
 * time; spacing between images is that game-clock time, which is what motion follows (even spacing is even motion). */
#define STAT_RING 600
typedef struct {
    long long field;
    float phase;
} image_note;
static struct {
    long long at[STAT_RING], first, last;
    image_note note[STAT_RING];
    unsigned long long presents, fields, extras, violations, per_field[9];
    int in_field; /* images of the current field so far */
} stats;
/* The pictures drawn ahead, their schedule and the present statistics are shared with the thread that shows them (present_ahead, below). */
static pthread_mutex_t show_lock = PTHREAD_MUTEX_INITIALIZER;
static void show_enter(void) { pthread_mutex_lock(&show_lock); }
static void show_leave(void) { pthread_mutex_unlock(&show_lock); }
static void stat_present_now(long long field, float phase)
{
    long long t = now_ns();
    if (!stats.presents)
        stats.first = t;
    image_note* n = &stats.note[stats.presents % STAT_RING];
    if (stats.presents) {
        const image_note* was = &stats.note[(stats.presents - 1) % STAT_RING];
        if ((double)(field - was->field) + (double)(phase - was->phase) <= 0)
            ++stats.violations; /* an image shown no later than the one before it */
    }
    n->field = field, n->phase = phase;
    stats.at[stats.presents++ % STAT_RING] = stats.last = t;
}
static void stat_present(long long field, float phase)
{
    show_enter();
    stat_present_now(field, phase);
    ++stats.in_field;
    show_leave();
}
static long long field_counter; /* game fields presented since the start (the statistics' counts restart; this does not) */
/* The tests' simulated display (ROOD_PRESENT_SIM_HZ, below): */
static long long sim_next_ns; /* the next simulated vblank on the game's clock (field 0 starts at 0) */
static unsigned sim_rng = 12345;
static long long previous_sim_present; /* the simulated vblank the last image was shown at */
/* A process that starts by resuming a save state (snapshot.c) counts the fields a booted one would have presented by its vsync: the
 * tests' simulated display (ROOD_PRESENT_SIM_HZ) places its vblanks by this count, and a resumed run meets them where a booted one does. */
void pc_window_resumed(unsigned vsync) { field_counter = vsync ? (long long)vsync - 1 : 0; }
static void stat_field_begin(void)
{
    show_enter();
    ++field_counter;
    if (stats.fields)
        ++stats.per_field[stats.in_field > 8 ? 8 : stats.in_field];
    stats.in_field = 0;
    ++stats.fields;
    show_leave();
}
static double show_rest; /* a finished picture's copy to the window takes so long, averaged (ns) */
static pc_pace pace; /* the real display's (the presenting thread's) */
static int stats_json(char* out, int size)
{
    int n = stats.presents < STAT_RING ? (int)stats.presents : STAT_RING;
    double sum = 0, sq = 0, lo = 1e18, hi = 0, gsum = 0, gsq = 0, glo = 1e18, ghi = 0;
    int count = 0, over18 = 0, over25 = 0, over40 = 0, over100 = 0; /* intervals past a refresh (60 Hz: 16.7 ms) */
    for (int i = 1; i < n; i++) {
        unsigned long long a = stats.presents - (unsigned long long)n + (unsigned)i - 1, b = a + 1;
        double d = (double)(stats.at[b % STAT_RING] - stats.at[a % STAT_RING]) / 1e6;
        const image_note *na = &stats.note[a % STAT_RING], *nb = &stats.note[b % STAT_RING];
        double g = ((double)(nb->field - na->field) + (double)(nb->phase - na->phase)) * (double)FIELD_NS / 1e6;
        sum += d, sq += d * d, gsum += g, gsq += g * g, ++count;
        over18 += d > 18, over25 += d > 25, over40 += d > 40, over100 += d > 100;
        lo = d < lo ? d : lo, hi = d > hi ? d : hi, glo = g < glo ? g : glo, ghi = g > ghi ? g : ghi;
    }
    double mean = count ? sum / count : 0, var = count ? sq / count - mean * mean : 0;
    double gmean = count ? gsum / count : 0, gvar = count ? gsq / count - gmean * gmean : 0;
    double seconds = stats.presents > 1 ? (double)(stats.last - stats.first) / 1e9 : 0;
    unsigned long long closed = 0, images = 0;
    for (int k = 1; k <= 8; k++)
        closed += stats.per_field[k], images += stats.per_field[k] * (unsigned)k;
    int used = snprintf(out, (size_t)size,
        "{\"pacing\":%d,\"sim_hz\":%.2f,\"presents\":%llu,\"fields\":%llu,\"presents_per_second\":%.2f,\"fields_per_second\":%.2f,"
        "\"interval_ms\":{\"mean\":%.3f,\"stddev\":%.3f,\"min\":%.3f,\"max\":%.3f,\"over_18\":%d,\"over_25\":%d,\"over_40\":%d,\"over_100\":%d},"
        "\"image_spacing_ms\":{\"mean\":%.3f,\"stddev\":%.3f,\"min\":%.3f,\"max\":%.3f},\"order_violations\":%llu,"
        "\"images_per_field\":{\"mean\":%.3f,\"counts\":[%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu]},\"display_hz\":%.2f,"
        "\"sim_place\":[%lld,%lld,%u],\"recent\":[",
        pc_present_pacing, sim_hz(), stats.presents, stats.fields, seconds > 0 ? (double)stats.presents / seconds : 0,
        seconds > 0 ? (double)stats.fields / seconds : 0, mean, var > 0 ? sqrt(var) : 0, count ? lo : 0, hi, over18, over25, over40, over100, gmean,
        gvar > 0 ? sqrt(gvar) : 0, count ? glo : 0, ghi, stats.violations, closed ? (double)images / (double)closed : 0,
        stats.per_field[1], stats.per_field[2], stats.per_field[3], stats.per_field[4], stats.per_field[5], stats.per_field[6],
        stats.per_field[7], stats.per_field[8],
        window_refresh_hz(), field_counter, sim_next_ns, sim_rng);
    int recent = n < 48 ? n : 48;
    for (int i = 0; i < recent && used < size - 64; i++) {
        const image_note* k = &stats.note[(stats.presents - (unsigned long long)recent + (unsigned)i) % STAT_RING];
        used += snprintf(out + used, (size_t)(size - used), "%s[%lld,%.5f]", i ? "," : "", k->field, k->phase);
    }
    pc_clock_lateness late;
    pc_clock_lateness_get(&late);
    used += snprintf(out + used, (size_t)(size - used), "],\"field_start_late_ms\":{\"paced\":%llu,\"max\":%.3f,\"over_4\":%llu,\"over_20\":%llu,\"over_40\":%llu},"
        "\"pace\":{\"slower\":%d,\"slowed\":%u,\"slowed_late\":%u,\"image_ms\":%.3f,\"card_ms\":%.3f,\"behind_ms\":%.3f,\"refresh_ms\":%.3f,"
        "\"tells\":%d,\"room_ms\":%.3f,\"ready_ms\":%.3f,\"usual_ms\":%.3f,\"copy_ms\":%.3f,\"waiting\":%d,\"left_out\":%u,\"full\":%u}}",
        late.paced, (double)late.max_ns / 1e6, late.over4, late.over20, late.over40, pace.slower, pace.slowed, pace.slowed_late, pace.cost / 1e6, pace.card / 1e6,
        pace.lag / 1e6, pace.refresh_ns / 1e6, pace.tells, pace.room / 1e6, pace.ready / 1e6, pace.usual / 1e6, show_rest / 1e6, pace.behind, pace.left_out, pace.full);
    return used;
}
/* (on the renderer's side: after the fields posted) */
struct stats_args {
    char* out;
    int size, used;
};
static void stats_call(void* arg) { struct stats_args* a = arg; show_enter(), a->used = stats_json(a->out, a->size), show_leave(); }
int pc_present_stats_json(char* out, int size)
{
    struct stats_args args = { out, size, 0 };
    pc_rt_call(stats_call, &args);
    return args.used;
}
static void stats_reset(void* unused)
{
    (void)unused;
    show_enter();
    memset(&stats, 0, sizeof stats);
    show_leave();
}
void pc_present_stats_reset(void)
{
    pc_rt_call(stats_reset, NULL);
    pc_clock_lateness_reset();
}

/* The display's vblanks, as the presents see them (display pacing). Real: present_pace.h. Simulated (ROOD_PRESENT_SIM_HZ=hz[:variation], for tests): a fake clock steps vblank to vblank, nothing
 * waits; with a variation (a fraction) each interval is that much longer or shorter by a seeded random amount, as a VRR display's. */
static double sim_hz_value = -1, sim_variation;
/* The simulated display's place in the game's time goes back with a rewind (state_rewind.c keeps it in the mark): the fields
 * presented and the vblank grid, so the vsync the game runs again meets the same vblanks at the same phases as the first time. A run
 * that rewinds and plays the same vsyncs again (present_steps' lanes) then shows the same images at the same moments. */
typedef struct {
    long long field_counter, sim_next_ns, previous_sim_present;
    unsigned sim_rng;
} window_sim_state;
int pc_window_sim_state_size(void) { return (int)sizeof(window_sim_state); }
void pc_window_sim_state_save(void* out)
{
    if (pc_rt_active())
        pc_rt_drain(); /* (the presents run on the renderer thread when it is on) */
    window_sim_state s = { field_counter, sim_next_ns, previous_sim_present, sim_rng };
    memcpy(out, &s, sizeof s);
}
void pc_window_sim_state_load(const void* in)
{
    if (pc_rt_active())
        pc_rt_drain();
    window_sim_state s;
    memcpy(&s, in, sizeof s);
    field_counter = s.field_counter, sim_next_ns = s.sim_next_ns, previous_sim_present = s.previous_sim_present, sim_rng = s.sim_rng;
}
static double sim_hz(void)
{
    if (sim_hz_value < 0) {
        const char* v = getenv("ROOD_PRESENT_SIM_HZ");
        sim_hz_value = v ? atof(v) : 0;
        const char* c = v ? strchr(v, ':') : NULL;
        sim_variation = c ? atof(c + 1) : 0;
    }
    return sim_hz_value;
}
static double sim_random(void) /* -1 to 1 */
{
    sim_rng = sim_rng * 1664525u + 1013904223u;
    return (double)(sim_rng >> 8) / (double)(1 << 23) - 1.0;
}
static long long sim_step(void) { return (long long)(1e9 / sim_hz_value * (1.0 + sim_variation * sim_random())); }
static long long sim_vblank_after(long long t_ns) /* the first simulated vblank at or after t that is not spent */
{
    if (!sim_next_ns)
        sim_next_ns = sim_step();
    while (sim_next_ns < t_ns)
        sim_next_ns += sim_step();
    return sim_next_ns;
}
/* Display pacing's images for this game field (the frame just drawn is the field's): one for each vblank that falls inside it (at
 * least one), each blended to the real time its vblank puts it on screen over the field's length, so a refresh that is not a whole
 * multiple of the field (90 Hz: 1, 2, 1, 2 images; 144 Hz: 2, 3, 2, 3, 2) moves evenly. The first image is placed the same way
 * (its vblank follows the field's start by up to a refresh). `cap` (settings present_rate, 0: none) takes fewer vblanks, spread evenly
 * (present_pace.h, which also paces the real display; the simulated one below only counts its own vblanks). */
/* The UI's own clock for the image (seconds since the last image; 0: the real clock). Pinned to the game frame's tick (gpu_hw.c
 * pc_hw_pin_tick), the images after the tick (the first image of the vsync the newest frame arrived at) are held: inside the frame's interval
 * the presenter shows the tick's whole picture again (vk_present.c), while the UI's state moves on as it does at the display's rate. */
static _Thread_local double ui_present_delta;
static _Thread_local int ui_present_held;
static _Thread_local float ui_pinned_phase = -1.0f;
double pc_window_ui_present_delta(void) { return ui_present_delta; }
extern int pc_hw_pin_between __attribute__((weak)); /* gpu_hw.c: pinned, an image after the newest frame's tick */
int pc_window_ui_held(void) { return ui_pinned_phase >= 0 && (ui_present_held || (&pc_hw_pin_between && pc_hw_pin_between)); }
/* Pinned: the image's own phase in the field (as at the display's rate: the UI's state moves on by it); -1 not pinned. */
float pc_window_ui_pinned_phase(void) { return ui_pinned_phase; }
/* The game's field (seconds): the modern menus step by it a vsync, simulated display or not (dev_overlay.cpp), so their glides run with
 * the game, not the wall clock (a headless run steps fields far faster than real time; a paused game steps none). */
double pc_window_ui_field_delta(void) { return (double)FIELD_NS / 1e9; }
/* An input latency probe's image (input_latency.h): on a real display its steps are marked, and the wait for it to be seen follows its present. */
static void latency_begin(int sim)
{
    if (sim || !pc_window_vulkan_frames())
        return;
    pc_latency_mark(offsetof(pc_latency_record, drawing), now_ns());
#ifdef ROOD_VULKAN
    pc_vk_latency_image(1);
#endif
}
static void latency_end(long long vblank, int sim)
{
    const long long returned = now_ns();
#ifdef ROOD_VULKAN
    if (!sim && pc_window_vulkan_frames())
        pc_vk_latency_image(0), pc_vk_latency_wait();
#endif
    pc_latency_shown(sim ? vblank : returned, sim);
}
static int show_latency; /* the next field's first image shown answers the latency probe */
static pthread_cond_t show_wake = PTHREAD_COND_INITIALIZER, show_done = PTHREAD_COND_INITIALIZER;
static int show_running, show_quit;
static void show_none(void)
{
    if (!show_running)
        return;
    show_enter();
    pace.queued = 0;
    while (pace.showing) /* (one on its way: a refresh at most) */
        pthread_cond_wait(&show_done, &show_lock);
    show_leave();
}
/* The simulated display's vblank for image k of the field; 0: the field has no more. */
static long long sim_image(int k, int cap, long long start, long long end)
{
    double refresh = 1e9 / sim_hz();
    pc_pace_plan plan = pc_pace_plan_for(refresh, (double)FIELD_NS, cap);
    if (plan.images && k >= plan.images)
        return 0;
    long long from = start;
    if (plan.images)
        from += k * FIELD_NS / plan.images;
    else if (plan.every > 1 && previous_sim_present > 0 && previous_sim_present + (long long)((plan.every - 0.5) * refresh) > start)
        from = previous_sim_present + (long long)((plan.every - 0.5) * refresh);
    long long shown = sim_vblank_after(from);
    return shown >= end && k > 0 ? 0 : shown;
}
static void sleep_until(long long at_ns)
{
    struct timespec at = { (time_t)(at_ns / 1000000000LL), (long)(at_ns % 1000000000LL) };
    if (at_ns > now_ns())
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &at, NULL);
}
/* One of the field's images, drawn (and shown, unless a slot is set). `delta`: the time since the last one, for what moves by itself; 0: the clock's. */
static void draw_image(const pc_present_request* r, int k, float own, double delta)
{
    const int pinned = &pc_hw_pin_tick && pc_hw_pin_tick;
    ui_pinned_phase = pinned ? own : -1.0f;
    if (pc_jitter)
        pc_jitter(k ? PC_JITTER_FRACTION : PC_JITTER_PRESENT);
    if (&pc_present_phase)
        pc_present_phase = pinned ? 0.0f : own;
    uint64_t cost = pc_cost_begin();
    ui_present_delta = delta, ui_present_held = delta > 0 && k > 0 && pinned;
    window_image(&r->display);
    ui_present_delta = 0, ui_present_held = 0, ui_pinned_phase = -1.0f;
    if (!k)
        pc_cost_end(PC_COST_PRESENT, cost);
    else
        ++stats.extras;
    if (&pc_present_phase)
        pc_present_phase = 0;
}
#ifdef ROOD_VULKAN
/* The thread that shows the pictures drawn ahead, each when its time has come. It is the one that waits for the display. */
static pthread_t show_thread;
enum { UNSEEN_MOST = 3 }; /* pictures in a row the display did not tell of: it does not tell */
/* The latency probe's picture is presented, and seen (0: not told). */
static void show_answer(const struct pc_pace_show* show, const pc_vk_shown* shown, long long seen)
{
    pc_latency_mark(offsetof(pc_latency_record, drawn), shown->drawn ? shown->drawn : show->given);
    pc_latency_mark(offsetof(pc_latency_record, presented), shown->presented);
    pc_latency_mark(offsetof(pc_latency_record, seen), seen);
    show_latency = 0, pc_latency_shown(shown->returned ? shown->returned : now_ns(), 0);
}
static void* show_main(void* unused)
{
    (void)unused;
    struct { long long at, presented; unsigned long long id; } out[PC_PACE_QUEUE]; /* (presented, and not known to be seen) */
    int outs = 0, unseen = 0;
    pc_thread_name("rood-show");
    show_enter();
    while (!show_quit) {
        struct pc_pace_show show;
        long long next, now = now_ns();
        if (!pc_pace_next(&pace, now, &show, &next)) {
            if (!next) {
                pthread_cond_wait(&show_wake, &show_lock);
                continue;
            }
            struct timespec until;
            clock_gettime(CLOCK_REALTIME, &until);
            long long ns = until.tv_sec * 1000000000LL + until.tv_nsec + next - now;
            until = (struct timespec) { (time_t)(ns / 1000000000LL), (long)(ns % 1000000000LL) };
            pthread_cond_timedwait(&show_wake, &show_lock, &until);
            continue;
        }
        const int probe = show.first && show_latency;
        show_leave();
        pc_vk_shown shown;
        int presented = pc_vk_show_ready(show.slot, show.at, &shown);
        if (presented) {
            sleep_until(show.at);
            presented = pc_vk_show_present(&shown);
        }
        const int tells = pc_vk_show_tells();
        show_enter();
        if (presented)
            stat_present_now(show.field, show.phase);
        if (presented) {
            pc_pace_ready(&pace, &show, shown.drawn, shown.rest);
            show_rest += ((double)shown.rest - show_rest) / 16;
        }
        pc_pace_shown(&pace, shown.waited);
        pthread_cond_broadcast(&show_done);
        if (!tells || !presented) {
            pace.tells = tells && unseen < UNSEEN_MOST, outs = 0;
            if (probe)
                show_answer(&show, &shown, presented ? pc_vk_shown_seen(shown.id, 50000000) : 0);
            continue;
        }
        out[outs].at = show.at, out[outs].presented = shown.presented, out[outs++].id = shown.id;
        /* The next one is not presented before the display has taken this one (but for those a compositor always holds). */
        while (outs && (outs > pace.behind || probe || outs == PC_PACE_QUEUE)) {
            show_leave();
            const int asked = unseen == UNSEEN_MOST; /* (a window out of sight: the reported rate's grid goes on, and it is asked without a wait) */
            const long long seen = pc_vk_shown_seen(out[0].id, asked ? 0 : 50000000);
            show_enter();
            unseen = seen ? 0 : unseen < UNSEEN_MOST ? unseen + 1 : unseen;
            pace.tells = unseen < UNSEEN_MOST;
            if (seen && !asked)
                pc_pace_seen(&pace, out[0].at, out[0].presented, seen);
            --outs;
            memmove(out, out + 1, (size_t)outs * sizeof *out);
            if (probe && !outs)
                show_answer(&show, &shown, seen);
        }
    }
    show_leave();
    return NULL;
}
/* The renderer thread has ended (render_thread.c pc_rt_stop): nothing is drawn ahead any more, and the device may go. */
void pc_show_stop(void)
{
    if (!show_running)
        return;
    show_enter();
    show_quit = 1, pace.queued = 0;
    pthread_cond_broadcast(&show_wake);
    show_leave();
    pthread_join(show_thread, NULL);
    show_running = show_quit = 0;
}
/* The real display, the renderer on its own thread: the field's images are all drawn now, one after the other, each for its refresh, and another thread
 * shows them while the renderer goes on with the game's next frame. Drawn at their times, either the game would wait for the renderer the whole field, or
 * its next frame's records would come between the images and be seen half drawn. */
static int untimed[PC_PACE_SLOTS], untimed_count; /* the slots drawn whose time on the graphics card is not known yet, in order */
static int present_ahead(const pc_present_request* r, int cap, long long start)
{
    static long long previous_at;
    struct { long long at; float phase; } plan[PC_PACE_QUEUE];
    int n = 0, images = 0;
    if (!show_running && !(show_running = !pthread_create(&show_thread, NULL, show_main, NULL)))
        return 0;
    long long took[PC_PACE_SLOTS];
    int known = 0;
    while (known < untimed_count && (took[known] = pc_vk_slot_took(untimed[known])) != 0)
        ++known;
    memmove(untimed, untimed + known, (size_t)(untimed_count -= known) * sizeof *untimed);
    show_enter();
    const long long field = field_counter - 1, first = now_ns(), draw = (long long)pace.cost;
    for (int i = 0; i < known; i++)
        if (took[i] > 0)
            pc_pace_card(&pace, took[i]);
    if (r->latency_probe)
        show_latency = 1;
    pace.apart = pc_vk_show_apart();
    pc_pace_field(&pace, start, r->pace.posted_ns + draw, first, r->pace.refresh_hz, FIELD_NS, cap, 1);
    pthread_cond_signal(&show_wake); /* (it may have moved a present up to now) */
    while (n < PC_PACE_QUEUE && pc_pace_image(&pace, first + draw, &plan[n].at, &plan[n].phase))
        ++n;
    for (int i = 0; i < n; i++) {
        const float phase = plan[i].phase;
        const int pinned = &pc_hw_pin_tick && pc_hw_pin_tick;
        if (!pace.apart) { /* (one queue: an image is drawn once the one before it is presented, which would wait for its drawing) */
            struct timespec until;
            clock_gettime(CLOCK_REALTIME, &until);
            until.tv_nsec += FIELD_NS, until.tv_sec += until.tv_nsec / 1000000000, until.tv_nsec %= 1000000000;
            while ((pace.queued || pace.showing) && !pthread_cond_timedwait(&show_done, &show_lock, &until)) { }
        }
        const int slot = pc_pace_slot(&pace);
        long long at = plan[i].at + (long long)pace.moved;
        if (slot < 0)
            continue;
        show_leave();
        const long long from = now_ns(), step = at - previous_at;
        const int probe = r->latency_probe && !i;
        pc_vk_present_into(slot);
        if (probe)
            latency_begin(0);
        draw_image(r, images++, phase, previous_at && step > 0 && step < 100000000 ? (double)step / 1e9 : 0);
        if (probe)
            pc_vk_latency_image(0);
        pc_vk_present_into(-1);
        previous_at = at;
        const int filled = pc_vk_slot_filled(slot);
        if (filled) {
            if (untimed_count == PC_PACE_SLOTS)
                memmove(untimed, untimed + 1, (size_t)--untimed_count * sizeof *untimed);
            untimed[untimed_count++] = slot;
        }
        const long long done = now_ns();
        show_enter();
        at = plan[i].at + (long long)pace.moved;
        pc_pace_drawn(&pace, at, done - from, done);
        if (!filled)
            continue;
        pace.slot = slot;
        pc_pace_push(&pace, (struct pc_pace_show) { at, slot, images == 1, start, done, field, pinned ? 0.0f : phase });
        pthread_cond_signal(&show_wake);
    }
    stats.in_field = images;
    show_leave();
    return 1;
}
#else
void pc_show_stop(void) { }
#endif
static void present_display_images(const pc_present_request* r, int cap, int blend)
{
    int sim = sim_hz() > 0;
    long long field = field_counter - 1, start = sim ? field * FIELD_NS : r->pace.field_start_ns, end = start + FIELD_NS;
#ifdef ROOD_VULKAN
    if (!sim && blend && r->pace.refresh_hz * (double)FIELD_NS / 1e9 > 1.02 && pc_window_vulkan_frames() && pc_rt_on_thread() && !pc_rt_caller_waits()
        && present_ahead(r, cap, start))
        return;
#endif
    show_none();
    if (!sim)
        pc_pace_field(&pace, start, r->pace.posted_ns, now_ns(), r->pace.refresh_hz, FIELD_NS, cap, 0);
    for (int k = 0; blend || !k; k++) {
        long long shown = start;
        float own = 0;
        double delta = 0;
        if (sim) {
            shown = blend ? sim_image(k, cap, start, end) : sim_vblank_after(start);
            if (!shown)
                break;
            own = (float)((double)(shown - start) / (double)FIELD_NS);
            delta = previous_sim_present > 0 && shown > previous_sim_present ? (double)(shown - previous_sim_present) / 1e9 : 1.0 / sim_hz();
            previous_sim_present = shown;
        } else if (blend) { /* the game waits for this (the renderer on its thread, or GL): each image at its time */
            if (!pc_pace_image(&pace, now_ns(), &shown, &own))
                break;
            sleep_until(shown);
        }
        own = !blend || own < 0 ? 0 : own > 0.999f ? 0.999f : own;
        if (!k && r->latency_probe)
            latency_begin(sim);
        draw_image(r, k, own, delta);
        if (!k && r->latency_probe) /* a simulated vblank is on the game's clock: placed on the field's real start */
            latency_end(r->pace.field_start_ns + (shown - start), sim);
        stat_present(field, &pc_hw_pin_tick && pc_hw_pin_tick ? 0.0f : own);
        if (sim) {
            if (shown < end)
                sim_next_ns += sim_step(); /* (this vblank is spent) */
        }
    }
}
/* The present service (present_service.h): what a vsync's tick used to do itself. The request's images (pacing, the frame, its fractions)
 * run on the renderer thread when it is on (render_thread.h); the header they read was filled before, on this thread. */
static void present_images(void* arg)
{
    const pc_present_request* r = arg;
    stat_field_begin();
    pc_present_header_use(r->header);
    int interp = r->pace.interp;
    if (r->pace.pacing == 1 && (sim_hz() > 0 || r->pace.paced)) {
        present_display_images(r, r->pace.cap, interp);
        pc_present_header_release(r->header);
        return;
    }
    show_none();
    if (pc_jitter)
        pc_jitter(PC_JITTER_PRESENT);
    uint64_t cost = pc_cost_begin();
    if (r->latency_probe)
        latency_begin(0);
    window_image(&r->display);
    pc_cost_end(PC_COST_PRESENT, cost);
    if (r->latency_probe)
        latency_end(0, 0);
    stat_present(field_counter - 1, 0.0f);
    /* More images per vsync (frame interpolation at its fractions): present_rate, its "match display" and the vsync cap. */
    int rate = r->pace.rate;
    if (interp && rate > 1) {
        rate = rate > 8 ? 8 : rate;
        for (int k = 1; k < rate; k++) {
            wait_fraction(r, k, rate);
            if (pc_jitter)
                pc_jitter(PC_JITTER_FRACTION);
            pc_present_phase = &pc_hw_pin_tick && pc_hw_pin_tick ? 0.0f : (float)k / (float)rate;
            window_image(&r->display);
            stat_present(field_counter - 1, pc_present_phase);
            ++stats.extras;
        }
        pc_present_phase = 0;
    }
    pc_present_header_release(r->header);
}
void pc_present_post(const pc_present_request* in)
{
    pc_present_request r = *in;
    r.header = header_for_frame();
    r.pace.pacing = pc_present_pacing;
    r.pace.paced = !fast && !fast_forward_held() && !charge_hidden;
    r.pace.rate = pc_window_present_rate();
    r.pace.cap = &pc_present_rate && pc_present_rate > 0 ? pc_present_rate : 0;
    r.pace.interp = &pc_present_phase && &pc_hw_interpolate && &pc_hw_active && pc_hw_interpolate && pc_hw_active;
    r.pace.refresh_hz = r.pace.pacing == 1 && r.pace.paced ? window_refresh_hz() : 0;
    r.pace.deadline_ns = pc_clock_deadline();
    r.pace.field_start_ns = pc_clock_field_start();
    r.pace.posted_ns = now_ns();
    r.latency_probe = pc_latency_post();
    sim_hz(); /* (read once here: the environment, for the service that follows) */
    pc_hwc_post(); /* the walk's records go first (the frame is drawn from what they made) */
    pc_rt_post(present_images, &r, sizeof r);
}

int pc_window_remember_get(void) { return remember_on; }
void pc_window_remember_set(int on) { remember_on = on != 0; }
/* The window's place as last left windowed: 1 and x y w h when known. */
int pc_window_rect_get(int out[4])
{
    if (!rect_known)
        return 0;
    memcpy(out, rect, sizeof rect);
    return 1;
}
void pc_window_rect_set(const int r[4])
{
    if (r[2] < 160 || r[3] < 120)
        return;
    memcpy(rect, r, sizeof rect);
    rect_known = 1;
}
/* A rectangle a display contains (at least its top-left 64 x 64: the title bar is reachable). */
static int rect_visible(const int r[4])
{
    int n = 0, ok = 0;
    SDL_DisplayID* ids = SDL_GetDisplays(&n);
    for (int i = 0; ids && i < n && !ok; i++) {
        SDL_Rect b;
        if (SDL_GetDisplayBounds(ids[i], &b))
            ok = r[0] >= b.x && r[1] >= b.y && r[0] + 64 <= b.x + b.w && r[1] + 64 <= b.y + b.h;
    }
    SDL_free(ids);
    return ok;
}
extern int pc_settings_peek(const char* key, char* out, int size) __attribute__((weak)); /* project_settings.cpp */
/* The presenters' window: where and how large it opens (their create properties; one helper for the
 * three create sites). The remembered place when remember_window is on (read from the file: the settings
 * load after the window exists) and a display contains it; else (40, 40) at the size asked for. ROOD_WINDOW
 * (tests) always gives the size. */
void pc_window_place(SDL_PropertiesID props, int width, int height)
{
    int x = 40, y = 40, r[4];
    char line[96];
    if (!getenv("ROOD_WINDOW") && pc_settings_peek && pc_settings_peek("remember_window", line, sizeof line)
        && atoi(line) && pc_settings_peek("window_rect", line, sizeof line)
        && sscanf(line, "%d %d %d %d", &r[0], &r[1], &r[2], &r[3]) == 4 && r[2] >= 160 && r[3] >= 120
        && rect_visible(r)) {
        x = r[0], y = r[1], width = r[2], height = r[3];
        pc_window_rect_set(r);
        remember_on = 1;
    }
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, x);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, y);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, width);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, height);
    /* A test or benchmark window (rood_rpc.py Game.launch window=True sets this) never takes the keyboard focus from the
     * game someone is playing; its input is the RPC's. */
    if (nofocus_window())
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FOCUSABLE_BOOLEAN, false);
}
extern void pc_ui_settings_touch(void) __attribute__((weak)); /* ui_settings.cpp: something to save */
/* Moved or resized while windowed: the place to remember (saved debounced when remember_window is on). */
static void window_moved(void)
{
    pc_window_state st = window_state();
    if (!window || (st.flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED)))
        return;
    int r[4] = { st.x, st.y, st.w, st.h };
    if (rect_known && !memcmp(r, rect, sizeof rect))
        return;
    pc_window_rect_set(r);
    if (remember_on && pc_ui_settings_touch)
        pc_ui_settings_touch();
}

/* `text` as a JSON string's contents: a display's name is the monitor's own
 * (`27"`, a backslash), and the settings may hold any text. */
static void json_text(char* out, size_t size, const char* text)
{
    size_t n = 0;
    for (; *text && n + 7 < size; text++) {
        unsigned char c = (unsigned char)*text;
        if (c == '"' || c == '\\')
            out[n++] = '\\', out[n++] = (char)c;
        else if (c < 0x20)
            n += (size_t)snprintf(out + n, size - n, "\\u%04x", c);
        else
            out[n++] = (char)c;
    }
    out[n] = 0;
}

/* RPC (system): the display back-ends' state. */
int pc_window_display_json(char* out, int size)
{
    if (pc_rt_active())
        pc_rt_drain(); /* The swapchain mode below belongs to the presenter. */
    int i = display_index(), n = 0, r[4] = { 0, 0, 0, 0 };
    char display[256], mode[sizeof mode_want * 6];
    refresh_modes();
    pc_window_rect_get(r);
    json_text(display, sizeof display, pc_display_setting());
    json_text(mode, sizeof mode, mode_want);
    n += snprintf(out + n, (size_t)(size - n),
        "{\"display\":\"%s\",\"display_index\":%d,\"displays\":%d,\"fullscreen_mode\":\"%s\",\"modes\":%d,"
        "\"mode_index\":%d,\"vsync\":%s,\"vsync_effective\":%s,\"vsync_held\":%s,\"present_pacing\":%d,\"present_mode\":\"%s\",\"present_rate\":%d,\"display_rate\":%d,\"remember_window\":%s,"
        "\"window_rect\":[%d,%d,%d,%d]}",
        display, i, display_count, mode, mode_count, pc_fullscreen_mode_current(),
        vsync_on ? "true" : "false", pc_vsync_get() ? "true" : "false", pc_vsync_held() ? "true" : "false", pc_present_pacing,
        &pc_vk_present_mode_name ? pc_vk_present_mode_name() : "none", pc_window_present_rate(), display_rate(), remember_on ? "true" : "false", r[0],
        r[1], r[2], r[3]);
    return n;
}

/* ---- Binding capture (System > Bindings, ui_settings.cpp) ----
 * pc_ui_capture_begin: the next key press or gamepad button (or trigger past
 * half way) goes to pc_ui_settings_capture_done instead of the game and the
 * overlay. Keys without a settings name are ignored and reserved keys
 * (pc_ui_settings_key_reserved: the prompt says why) refused, and the
 * capture goes on; Escape cancels. A capture started from the gamepad (the
 * last device used) cancels after 5 s without gamepad input, as a pad has no
 * Escape. Releases pass through (keys held before the capture let go
 * normally). The input that ended the capture stays the capture's until it
 * is released: the captured (or Escape) key's auto-repeats and text, and the
 * captured pad element (now bound to a PS1 button, they would press it). */
extern int pc_ui_settings_capture_done(int kind, int code);
extern int pc_ui_settings_capture_button(void);
extern int pc_ui_settings_capture_refuse(int kind, int code);
extern const char* pc_ui_settings_capture_note(void);
static int capturing, capture_pad, last_input_pad, capture_last = -3;
static Uint64 capture_since;
static int pad_held = PC_PAD_NONE; /* the captured gamepad element, until released */
static SDL_Keycode key_held;      /* the key that ended the capture, until released */
int pc_ui_capture_begin(void)
{
    if (!window)
        return 0;
    capturing = 1;
    capture_pad = last_input_pad;
    capture_since = SDL_GetTicks();
    return 1;
}
static void capture_end(int kind, int code)
{
    capturing = 0;
    capture_last = pc_ui_settings_capture_done(kind, code);
}
static int is_trigger(int axis) { return axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER; }
/* With an event: 1 when the capture took it. Without: 1 while the gamepad
 * belongs to the capture (pc_window_buttons). */
static int capture_filter(const SDL_Event* e)
{
    /* The settings ended it (the menu closed, the shell cancelled). */
    if (capturing && pc_ui_settings_capture_button() < 0)
        capturing = 0;
    if (!e)
        return capturing || pad_held != PC_PAD_NONE;
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
        last_input_pad = 0;
        if (key_held && e->key.key == key_held)
            return 1; /* the captured key, still held: its repeats */
        if (!capturing)
            return 0;
        if (!e->key.repeat && e->key.key == SDLK_ESCAPE) {
            key_held = SDLK_ESCAPE;
            capture_end(-1, 0);
        } else if (!e->key.repeat && pc_key_name(e->key.key)
            && !pc_ui_settings_capture_refuse(PC_UI_CAPTURE_KEY, (int)e->key.key)) {
            key_held = e->key.key;
            capture_end(PC_UI_CAPTURE_KEY, (int)e->key.key);
        }
        return 1;
    case SDL_EVENT_KEY_UP:
        if (key_held && e->key.key == key_held)
            key_held = 0;
        return 0;
    case SDL_EVENT_TEXT_INPUT:
        return capturing || key_held;
    case SDL_EVENT_WINDOW_FOCUS_LOST: /* its release goes elsewhere */
        key_held = 0;
        return 0;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        last_input_pad = 1;
        if (!capturing)
            return 0;
        pad_held = e->gbutton.button;
        capture_end(PC_UI_CAPTURE_PAD, e->gbutton.button);
        return 1;
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (pad_held == e->gbutton.button)
            pad_held = PC_PAD_NONE;
        return 0;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (e->gaxis.value > 16000 || e->gaxis.value < -16000)
            last_input_pad = 1;
        /* Released where the game stops counting it pressed (boot_controller.c). */
        if (pad_held == PC_PAD_AXIS(e->gaxis.axis) && e->gaxis.value <= PC_TRIGGER_PRESSED)
            pad_held = PC_PAD_NONE;
        if (!capturing)
            return 0;
        if (is_trigger(e->gaxis.axis) && e->gaxis.value > PC_TRIGGER_CAPTURE) {
            pad_held = PC_PAD_AXIS(e->gaxis.axis);
            capture_end(PC_UI_CAPTURE_PAD, PC_PAD_AXIS(e->gaxis.axis));
        } else if (e->gaxis.value > 16000 || e->gaxis.value < -16000)
            capture_since = SDL_GetTicks(); /* the pad is in use: not idle */
        return 1;
    case SDL_EVENT_GAMEPAD_REMOVED:
        pad_held = PC_PAD_NONE;
        return 0;
    default:
        return 0;
    }
}
static void capture_tick(void)
{
    if (capturing && pc_ui_settings_capture_button() < 0)
        capturing = 0;
    if (capturing && capture_pad && SDL_GetTicks() - capture_since > 5000)
        capture_end(-1, 0);
}
/* RPC (system): the capture's state (key_held / pad_held: what ended it, still held; refused: why the last key
 * pressed was refused); the last result (pc_ui_settings_capture_done: the other button swapped, -1 none or
 * cancelled, -2 refused; -3 none yet). */
int pc_capture_json(char* out, int size)
{
    const char* refused = capturing ? pc_ui_settings_capture_note() : NULL; /* (its reasons have no quotes) */
    return snprintf(out, size,
        "{\"listening\":%s,\"button\":%d,\"pad_timeout\":%s,\"pad_held\":%d,\"key_held\":\"%s\",\"refused\":\"%s\","
        "\"last\":%d}",
        capturing ? "true" : "false", capturing ? pc_ui_settings_capture_button() : -1, capture_pad ? "true" : "false",
        pad_held, key_held && pc_key_name(key_held) ? pc_key_name(key_held) : "", refused ? refused : "",
        capture_last);
}
/* RPC (system): a key or gamepad event put in the window's event queue as if the
 * device sent it (tests; the capture and the game read it as real input). */
int pc_window_inject_key(const char* name, int down)
{
    SDL_Keycode key = pc_key_from_name(name);
    if (!window || !key)
        return -1;
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.windowID = window_state().window_id;
    e.key.key = key;
    e.key.scancode = (SDL_Scancode)pc_host_scancode((int)key);
    e.key.down = down != 0;
    /* the modifiers held by earlier injections (a Ctrl or Alt key event carries them, as a real keyboard's does: Dear Imgui reads them from it) */
    static SDL_Keymod held;
    SDL_Keymod bit = key == SDLK_LCTRL ? SDL_KMOD_LCTRL : key == SDLK_RCTRL ? SDL_KMOD_RCTRL : key == SDLK_LALT ? SDL_KMOD_LALT : key == SDLK_RALT ? SDL_KMOD_RALT
        : key == SDLK_LSHIFT ? SDL_KMOD_LSHIFT : key == SDLK_RSHIFT ? SDL_KMOD_RSHIFT : 0;
    held = down ? (SDL_Keymod)(held | bit) : (SDL_Keymod)(held & ~bit);
    e.key.mod = held;
    pc_host_events_inject(&e);
    return 0;
}
/* RPC (system mouse): the pointer moved to window pixel (x, y), then a
 * button (1 left, 2 middle, 3 right) pressed or released there, or with
 * button 0 a wheel step (`down` > 0 up, < 0 down), put in the window's event queue
 * as the mouse would send them (tests: the overlay's event filter and ImGui
 * see real input, unlike the ui_menu pointer RPC). */
int pc_window_inject_mouse(float x, float y, int button, int down)
{
    if (!window)
        return -1;
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.windowID = window_state().window_id;
    e.motion.x = x, e.motion.y = y;
    /* Synthetic absolute points also carry the relative movement between
     * injections, as a real SDL motion event does. The first point anchors
     * the synthetic pointer without turning a relative-mode camera. */
    static int injected_position_valid;
    static float injected_x, injected_y;
    if (injected_position_valid) {
        e.motion.xrel = x - injected_x;
        e.motion.yrel = y - injected_y;
    }
    injected_x = x, injected_y = y;
    injected_position_valid = 1;
    pc_host_events_inject(&e);
    memset(&e, 0, sizeof e);
    if (button == 0) {
        e.type = SDL_EVENT_MOUSE_WHEEL;
        e.wheel.windowID = window_state().window_id;
        e.wheel.y = (float)down;
        e.wheel.mouse_x = x, e.wheel.mouse_y = y;
    } else {
        e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        e.button.windowID = window_state().window_id;
        e.button.button = (Uint8)button;
        e.button.down = down != 0;
        e.button.clicks = 1;
        e.button.x = x, e.button.y = y;
    }
    pc_host_events_inject(&e);
    return 0;
}
int pc_window_inject_pad(const char* name, int down)
{
    int element = pc_pad_element_from_name(name);
    if (!window || element < 0)
        return -1;
    SDL_Event e;
    memset(&e, 0, sizeof e);
    if (element >= PC_PAD_AXIS(0)) {
        e.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
        e.gaxis.axis = (Uint8)(element - PC_PAD_AXIS(0));
        e.gaxis.value = down ? 32767 : 0;
    } else {
        e.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
        e.gbutton.button = (Uint8)element;
        e.gbutton.down = down != 0;
    }
    pc_host_events_inject(&e);
    return 0;
}

/* The Travel binding (fast travel, fast_travel.c): held now (focused; not
 * while a binding capture takes the pad), and the PS1 buttons sharing its key
 * or pad element (taken out of that frame when it fires). Recorded and replayed
 * (input_record.c). */
extern int pc_input_travel(int live); /* input_record.c: recorded, replayed */
int pc_window_travel_held(void)
{
    return pc_input_travel(focused && (travel_key || (!capture_filter(NULL) && pc_controller_travel())));
}
unsigned pc_window_travel_shared(void) { return pc_bind_shared_bits(PC_BIND_TRAVEL); }
