/* The window thread and the game thread (host_thread.c; T1 W1). */
#ifndef ROOD_HOST_THREAD_H
#define ROOD_HOST_THREAD_H
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

union SDL_Event;
/* main(): start the game (entry: the rest of the start, then the game's fields) on its own thread; this thread becomes the window
 * thread and never returns (the process exits from the game's side). */
void pc_host_run_game(void (*entry)(void));
/* The game thread: the window's events, oldest first, up to max (0: none waiting). */
int pc_host_events_take(union SDL_Event* out, int max);
/* An event as if the window system sent it (RPC input injection): after the ones already waiting. */
void pc_host_events_inject(const union SDL_Event* e);
/* An SDL window call (the mode, the cursor, text input, the mouse grab) run on the window thread: _call waits for it, _post copies
 * size bytes of arg and returns at once. Run on the caller where there is no window thread (before it starts, at exit). */
void pc_host_window_call(void (*fn)(void*), void* arg);
void pc_host_window_post(void (*fn)(void*), const void* arg, size_t size);
/* Every window call posted so far has run (an engine reload: none may run in the library being unloaded). */
void pc_host_window_settle(void);
/* The window as the window thread last read it (after every pump and every window call): what the other threads ask instead of
 * calling SDL's video functions. */
struct SDL_Window;
typedef struct {
    unsigned long long generation, flags; /* flags: SDL_WindowFlags */
    unsigned window_id, display;          /* display: SDL_DisplayID the window is on */
    int x, y, w, h, pixel_w, pixel_h;
    float pixel_density, content_scale, refresh_hz; /* refresh: the window's display's current mode */
    int exclusive;                                  /* fullscreen in an exclusive mode */
    int keyboard_focus, keys_held;                  /* the keyboard's focus is this window; a key is held */
    float mouse_x, mouse_y;                         /* the pointer in the window */
    const char* video_driver;                       /* (SDL's static string) */
} pc_window_state;
void pc_host_window_watch(struct SDL_Window* window); /* the window to describe (boot_window.c, on the window thread) */
void pc_host_window_state(pc_window_state* out);
/* The clipboard's text as last seen (the window thread follows its updates): its length, copied into out. Set: posted. */
size_t pc_host_clipboard(char* out, size_t size);
void pc_host_clipboard_set(const char* text);
/* The scancode of an SDL keycode in the current layout (RPC's injected keys): asked of the window thread, the caller waiting. */
int pc_host_scancode(int key);
int pc_host_is_game_thread(void);
/* A signal for the game's thread (SIGUSR1's stack dump) sent there; 0 when the caller is that thread (or there is none). */
int pc_host_signal_to_game(int sig);

#ifdef __cplusplus
}
#endif
#endif
