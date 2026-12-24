/* Frames by id (frames.h). */
#include "frames.h"

typedef struct { /* main.h vs_main_Frame */
    int draw, disp;
    short w, h;
    int bg, tpage;
    unsigned char r, g, b;
} game_frame;
extern game_frame vs_main_frames[2] __attribute__((weak)); /* main.c: the buffers as vs_main_setFrames made them */
extern int pc_frame_read_area(int x, int y, int w, int h, void* pixels) __attribute__((weak)); /* boot_sdk.c: the renderer's target over a rectangle */

/* Which frames the game uses now (a bit each, frames.h): game state, in a save state. A frame is live from when the game first names it
 * (its display, drawing area, a page or read of it) until vs_main_setFrames makes the game's buffers again (pc_frames_reset), so a
 * place that a title frame took holds texture pages again once the game is under way. */
static unsigned live;
extern void pc_hwc_frames(const pc_frames_state* state) __attribute__((weak)); /* hw_cmd.c: the renderer's copy (sent when it changed) */

void pc_frames_state_now(pc_frames_state* s)
{
    s->live = live;
    s->buffer_w = 320, s->buffer_h = 240;
    if (vs_main_frames && vs_main_frames[0].w > 0)
        s->buffer_w = vs_main_frames[0].w, s->buffer_h = vs_main_frames[0].h;
}
void pc_frames_sync(void)
{
    pc_frames_state now;
    pc_frames_state_now(&now);
    if (pc_hwc_frames)
        pc_hwc_frames(&now);
}
void pc_frames_use(int frame)
{
    if (frame >= 0 && frame < PC_FRAME_COUNT && !(live & 1u << frame)) {
        live |= 1u << frame;
        pc_frames_sync();
    }
}
void pc_frames_reset(void)
{
    live = 1u << PC_FRAME_0 | 1u << PC_FRAME_1;
    pc_frames_sync();
}

void pc_frames_size_in(const pc_frames_state* s, int frame, int* w, int* h)
{
    int fw = 320, fh = 240;
    if (frame == PC_FRAME_0 || frame == PC_FRAME_1)
        fw = s->buffer_w, fh = s->buffer_h;
    else if (frame == PC_FRAME_EFFECT)
        fw = 320, fh = 224;
    else if (frame == PC_FRAME_TITLE_COPYRIGHT)
        fw = 180, fh = 24;
    else if (frame == PC_FRAME_TITLE_MENU)
        fw = 512, fh = 480;
    if (w)
        *w = fw;
    if (h)
        *h = fh;
}
void pc_frames_size(int frame, int* w, int* h)
{
    pc_frames_state s;
    pc_frames_state_now(&s);
    pc_frames_size_in(&s, frame, w, h);
}

int pc_frames_place_in(const pc_frames_state* s, int frame, const int local[4], int out[4])
{
    int x, y;
    switch (frame) {
    case PC_FRAME_0:
    case PC_FRAME_1: /* (side by side, as wide as they were made) */
        x = frame == PC_FRAME_1 ? s->buffer_w : 0, y = 0;
        break;
    case PC_FRAME_SAVE_0:
    case PC_FRAME_SAVE_1:
        x = (frame - PC_FRAME_SAVE_0) * 320, y = 0;
        break;
    case PC_FRAME_LOGO_0:
    case PC_FRAME_LOGO_1:
        x = 0, y = (frame - PC_FRAME_LOGO_0) * 256;
        break;
    case PC_FRAME_TITLE_MENU:
        x = 512, y = 0;
        break;
    case PC_FRAME_EFFECT:
        x = 704, y = 256;
        break;
    case PC_FRAME_TITLE_COPYRIGHT:
        x = 678, y = 376;
        break;
    default:
        return 0;
    }
    out[0] = x + local[0], out[1] = y + local[1], out[2] = local[2], out[3] = local[3];
    return 1;
}
int pc_frames_place(int frame, const int local[4], int out[4])
{
    pc_frames_state s;
    pc_frames_state_now(&s);
    return pc_frames_place_in(&s, frame, local, out);
}

int pc_frames_at_in(const pc_frames_state* s, int x, int y, int place[4])
{
    for (int frame = 0; frame < PC_FRAME_COUNT; frame++) {
        int local[4] = { 0, 0, 0, 0 }, r[4];
        if (!(s->live & 1u << frame))
            continue;
        pc_frames_size_in(s, frame, &local[2], &local[3]);
        if (pc_frames_place_in(s, frame, local, r) && x >= r[0] && y >= r[1] && x < r[0] + r[2] && y < r[1] + r[3]) {
            if (place)
                place[0] = r[0], place[1] = r[1], place[2] = r[2], place[3] = r[3];
            return frame;
        }
    }
    return -1;
}

/* Whether `frame` is in use and holds r (x, y, w, h) whole; where the frame lies in `place`. */
static int frame_holds(const pc_frames_state* s, int frame, const int r[4], int place[4])
{
    int whole[4] = { 0, 0, 0, 0 };
    if (frame < 0 || frame >= PC_FRAME_COUNT || !(s->live & 1u << frame))
        return 0;
    pc_frames_size_in(s, frame, &whole[2], &whole[3]);
    return pc_frames_place_in(s, frame, whole, place) && r[0] >= place[0] && r[1] >= place[1] && r[0] + r[2] <= place[0] + place[2]
        && r[1] + r[3] <= place[1] + place[3];
}
int pc_frames_holding_in(const pc_frames_state* s, const int r[4], int prefer, int place[4])
{
    if (r[2] <= 0 || r[3] <= 0)
        return -1;
    if (frame_holds(s, prefer, r, place))
        return prefer;
    for (int frame = 0; frame < PC_FRAME_COUNT; frame++)
        if (frame_holds(s, frame, r, place))
            return frame;
    return -1;
}

unsigned pc_frames_page(int frame, int x, int y, int abr)
{
    int at[4] = { x, y, 0, 0 }, r[4];
    pc_frames_use(frame);
    if (!pc_frames_place(frame, at, r))
        return 0;
    return (2u << 7) | ((unsigned)abr & 3) << 5 | ((unsigned)r[1] & 0x100) >> 4 | ((unsigned)r[0] & 0x3ff) >> 6 | ((unsigned)r[1] & 0x200) << 2;
}

int pc_frames_capture(int frame, int x, int y, int w, int h, void* pixels)
{
    int at[4] = { x, y, w, h }, r[4];
    pc_frames_use(frame);
    if (!pc_frames_place(frame, at, r) || !pc_frame_read_area)
        return 0;
    return pc_frame_read_area(r[0], r[1], r[2], r[3], pixels);
}

int pc_frames_xy(int frame, int x, int y)
{
    int at[4] = { x, y, 0, 0 }, r[4];
    pc_frames_use(frame);
    if (!pc_frames_place(frame, at, r))
        return 0;
    return (r[0] & 0xffff) | r[1] << 16;
}
