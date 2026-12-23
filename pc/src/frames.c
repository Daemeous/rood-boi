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

void pc_frames_size(int frame, int* w, int* h)
{
    int fw = 320, fh = 240;
    if ((frame == PC_FRAME_0 || frame == PC_FRAME_1) && vs_main_frames && vs_main_frames[0].w > 0)
        fw = vs_main_frames[0].w, fh = vs_main_frames[0].h;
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

int pc_frames_place(int frame, const int local[4], int out[4])
{
    int x, y;
    switch (frame) {
    case PC_FRAME_0:
    case PC_FRAME_1: { /* (side by side, as wide as they were made) */
        int w;
        pc_frames_size(frame, &w, 0);
        x = frame == PC_FRAME_1 ? w : 0, y = 0;
        break;
    }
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

int pc_frames_at(int x, int y, int place[4])
{
    for (int frame = 0; frame < PC_FRAME_COUNT; frame++) {
        int local[4] = { 0, 0, 0, 0 }, r[4];
        pc_frames_size(frame, &local[2], &local[3]);
        if (pc_frames_place(frame, local, r) && x >= r[0] && y >= r[1] && x < r[0] + r[2] && y < r[1] + r[3]) {
            if (place)
                place[0] = r[0], place[1] = r[1], place[2] = r[2], place[3] = r[3];
            return frame;
        }
    }
    return -1;
}

unsigned pc_frames_page(int frame, int x, int y, int abr)
{
    int at[4] = { x, y, 0, 0 }, r[4];
    if (!pc_frames_place(frame, at, r))
        return 0;
    return (2u << 7) | ((unsigned)abr & 3) << 5 | ((unsigned)r[1] & 0x100) >> 4 | ((unsigned)r[0] & 0x3ff) >> 6 | ((unsigned)r[1] & 0x200) << 2;
}

int pc_frames_capture(int frame, int x, int y, int w, int h, void* pixels)
{
    int at[4] = { x, y, w, h }, r[4];
    if (!pc_frames_place(frame, at, r) || !pc_frame_read_area)
        return 0;
    return pc_frame_read_area(r[0], r[1], r[2], r[3], pixels);
}

int pc_frames_xy(int frame, int x, int y)
{
    int at[4] = { x, y, 0, 0 }, r[4];
    if (!pc_frames_place(frame, at, r))
        return 0;
    return (r[0] & 0xffff) | r[1] << 16;
}
