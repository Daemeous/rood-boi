/* The input latency probe (C5 T20-1: pc/docs/plans/2026-12-22-off-the-ps1-remaining.md; RPC input_latency, input_latency_smoke).
 *
 * A probe is a key press pushed into SDL's own event queue (SDL_PushEvent), so it goes the way a player's key goes: the window thread's
 * pump (host_thread.c) puts it in the game thread's queue, the game thread takes it (boot_window.c pc_window_poll_events), the field's
 * pad snapshot holds its button (pc_window_sample_pad), the game runs that field, and the next field's present shows the frame. Each
 * step is stamped on the monotonic clock (pc_clock_now); the image's time is its vblank: the simulated display's (ROOD_PRESENT_SIM_HZ,
 * placed on the field's real start) or, on a real display, when the swap returned. One probe at a time.
 *
 * A host unit (build_boot.py HOST_UNITS): the window thread and the RPC thread reach it as well as the game thread and the presenter. */
#ifndef ROOD_INPUT_LATENCY_H
#define ROOD_INPUT_LATENCY_H
#include <SDL3/SDL_events.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    long long push, queued, taken, snapshot, shown; /* pc_clock_now; 0: not reached */
    /* What lies between `snapshot` and `shown`, a real display's only (0 where the driver or the way to the window does not tell): the game's frame was
     * posted to the renderer, drawing its first image began, the image was submitted, the graphics card was done with it, its present was called, and
     * the display showed it (VK_KHR_present_wait). `shown` is when the present returned: with pictures waiting before it, long before it is seen. */
    long long posted, drawing, submitted, drawn, presented, seen;
    long long taken_field_start;                    /* the start of the field the game thread took it in (pc_clock_field_start) */
    long long snapshot_field_start;                 /* the start of the field whose snapshot first held its button */
    long long field_ns;                             /* a field's length */
    int sim;                                        /* shown is a simulated display's vblank */
} pc_latency_record;

/* The RPC thread: press `key` (its pad button `bit`, pc_keyboard_bits) at `phase` (0 to 1) of a field after the next field start,
 * wait for the image (up to timeout_ns), hold it hold_ns from the press, release it. 1 when the image was seen, 0 on a timeout
 * (the record holds the steps reached), -1 when a probe is already running. */
int pc_latency_probe(SDL_Keycode key, unsigned bit, double phase, long long hold_ns, long long timeout_ns, pc_latency_record* out);

/* The steps, from the threads that see them: */
void pc_latency_queued(const SDL_Event* e);    /* the window thread: an event into the game thread's queue */
void pc_latency_taken(const SDL_Event* e);     /* the game thread: a key press it took (focused) */
void pc_latency_snapshot(unsigned buttons);    /* the game thread: the field's pad snapshot */
/* A step between: `step` is one of the record's, pc_latency_mark(offsetof(pc_latency_record, drawn), when). Nothing unless a probe waits for its image. */
void pc_latency_mark(int step, long long when);
int pc_latency_post(void);                     /* the game thread: 1 when the present it posts is the first after the snapshot */
void pc_latency_shown(long long when, int sim); /* the presenter: that present's first image reached the screen at `when` (sim: a
                                                 * simulated display's vblank) */

#ifdef __cplusplus
}
#endif
#endif
