#pragma once
/* Frames: what the game draws into and samples, by id (A3, T5 slice 7: pc/docs/plans/2026-12-22-t5-texture-space.md).
 *
 * A frame is a render target the game names, not a place in the texture space: the game's two buffers and the off-screen frames it draws
 * into to sample again. Its coordinates are logical: the frame's own units, from 0, at the size it was created with. Where a frame lies
 * is the renderer's (pc_frames_place, the one mapping); nothing in the game knows it, nor the target's scale. */
enum {
    PC_FRAME_0,      /* the game's buffer 0 (vs_main_frameBuf 0 draws into it) */
    PC_FRAME_1,      /* buffer 1 */
    PC_FRAME_EFFECT, /* the screen effect's copy of the display (GIM SCREFF2: drawn into it, then drawn back blurred) */
    PC_FRAME_TITLE_COPYRIGHT, /* the title's copyright line, as the title last put it (its menu's fade composes it again from it) */
    PC_FRAME_SAVE_0, /* the title's save screen: its two buffers (320 x 240), each drawn into while the other is shown */
    PC_FRAME_SAVE_1,
    PC_FRAME_LOGO_0, /* the title's logos: their two buffers (320 x 240) */
    PC_FRAME_LOGO_1,
    PC_FRAME_TITLE_MENU, /* the title's menu (512 x 480, interlaced) */
    PC_FRAME_COUNT
};
/* The frame's logical size (the buffers: as vs_main_setFrames made them, 320 x 240 before it). */
void pc_frames_size(int frame, int* w, int* h);
/* Where the frame's logical rectangle (x, y, w, h) lies in the renderer's target (out: x, y, w, h). The one mapping from frames to
 * places: a renderer that gives each frame a target of its own changes this alone. 0: no such frame. */
int pc_frames_place(int frame, const int local[4], int out[4]);
/* The inverse of pc_frames_place: the frame the target's point (x, y) lies in, and in `place` (if not NULL) where that whole frame lies
 * (x, y, w, h). -1: no frame there. */
int pc_frames_at(int x, int y, int place[4]);
/* The texture page word (direct colour, semi-transparency `abr`) a draw samples `frame` through from its logical column x (a multiple
 * of 64) and row y on: the draw's texels are logical pixels from there. */
unsigned pc_frames_page(int frame, int x, int y, int abr);
/* The frame's pixels of the logical rectangle, 15-bit, row by row (the game composes them and puts them back: pc_frames_xy). */
int pc_frames_capture(int frame, int x, int y, int w, int h, void* pixels);
/* The packed position (x | y << 16) of the frame's logical point (x, y), for a write into the frame (an image drawn into it). */
int pc_frames_xy(int frame, int x, int y);
