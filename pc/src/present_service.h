/* The present as a request (T1 R3): the game's tick posts what the window should show; the service performs it. Today the
 * service runs inline on the calling thread (boot_window.c: pc_present_post); a renderer thread (R4) takes the same
 * requests from a mailbox. A request is a value: the display travels in it and the presenter uses the renderer's target. */
#ifndef PC_PRESENT_SERVICE_H
#define PC_PRESENT_SERVICE_H
#include <stdint.h>
#include <string.h>
#include "frames.h"
/* What the frame loop owns that the images' pacing reads, as of the request (boot_window.c): the service never looks at the game thread's
 * variables. */
typedef struct {
    int pacing;               /* settings present_pacing: 0 classic, 1 display */
    int paced;                /* the loop paces this vsync (not fast, fast-forward held, or a charge-skipped one) */
    int rate;                 /* images per vsync (pc_window_present_rate) */
    int cap;                  /* display pacing's cap on them (the setting itself, 0: none) */
    int interp;               /* frame interpolation is on */
    float refresh_hz;         /* SDL display refresh sampled by the game thread */
    long long deadline_ns;    /* this vsync's deadline (CLOCK_MONOTONIC), 0: none */
    long long field_start_ns; /* when this field began, on the pacing clock */
    long long posted_ns;      /* when the game posted it */
} pc_present_pacing_in;
/* The display: the frame on show and the part of it shown (x, y, w, h), in the frame's logical units (frames.h; frame -1: the target's
 * units), with the frames as the game had them when it set the display. Where it lies is the presenter's (pc_present_display_place). */
typedef struct {
    int frame;
    int area[4];
    pc_frames_state frames;
} pc_present_display;
/* Where the display lies in the renderer's target (out: x, y, w, h). */
static inline void pc_present_display_place(const pc_present_display* d, int out[4])
{
    if (d->frame < 0 || !pc_frames_place_in(&d->frames, d->frame, d->area, out))
        memcpy(out, d->area, 4 * sizeof *out);
}
typedef struct {
    pc_present_display display;
    /* filled by the service's post: */
    int header;                  /* the slot of the frame header (present_header.h) the images read, -1: none */
    pc_present_pacing_in pace;
    int latency_probe; /* its first image ends an input latency probe (input_latency.h) */
} pc_present_request;
void pc_present_post(const pc_present_request* request);
#endif
