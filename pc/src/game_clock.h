/* The game's clock (T1 W6: pc/docs/plans/2026-12-20-t1-host-off-the-game-thread.md).
 *
 * The game runs on NTSC fields (59.94 Hz). This is where its thread waits, and the only place: each field's pace to its deadline
 * (pc_clock_field, from boot_window.c's pc_window_pace_field) and, while the game is held (paused by the RPC, the window without the
 * focus, a photo mode pause), the wait between the held loop's redraws, which a queued RPC request ends early (pc_clock_wait,
 * pc_clock_wake). The other things the game thread can block on are hand-offs to another thread's work, not time: the renderer's
 * queue (pc_rt_drain) and the fog's worker (fog_sim.h).
 *
 * A held game has no fields: holding stops the schedule, and the first field after it starts the schedule again from its own time,
 * so a pause leaves nothing to catch up on and the lateness below counts every paced field.
 *
 * A host unit (build_boot.py HOST_UNITS): an engine reload keeps the schedule and the counts, and the RPC thread can wake it at any time. */
#ifndef ROOD_GAME_CLOCK_H
#define ROOD_GAME_CLOCK_H
#ifdef __cplusplus
extern "C" {
#endif

#define PC_FIELD_NS 16683350LL /* an NTSC field (59.94 Hz) */

long long pc_clock_now(void); /* monotonic nanoseconds */

/* The game thread, at its field's pace: `fields` field times after the last field's start (1; 2 or 4 in slow motion), slept to on
 * the schedule; 0 for an unpaced field (fast mode, fast-forward, a hidden charge, the cutscene player going to a frame), after which
 * the schedule starts again. A field more than 100 ms late (a load, a hitch) is counted, then the schedule starts again from it.
 * Returns 1 when it printed ROOD_PERF's line (every 300 paced fields). */
int pc_clock_field(int fields);
long long pc_clock_field_start(void); /* this field's start: its deadline when paced, else when its pace ran */
long long pc_clock_deadline(void);    /* this paced field's deadline (0: unpaced) */

/* The game is held (it runs no fields): the schedule stops until the next field, which starts it again. */
void pc_clock_hold(void);
/* The held game thread's wait: up to `ms`, or until pc_clock_wake (any thread: an RPC request was queued). 1 when woken. */
int pc_clock_wait(int ms);
void pc_clock_wake(void);

/* How late the game reached its paced fields' deadlines (RPC present_stats field_start_late_ms): the game's step and the host's work
 * on the game's thread together past the field's time. */
typedef struct {
    unsigned long long paced, over4, over20, over40;
    long long max_ns;
} pc_clock_lateness;
void pc_clock_lateness_get(pc_clock_lateness* out);
void pc_clock_lateness_reset(void);

#ifdef __cplusplus
}
#endif
#endif
