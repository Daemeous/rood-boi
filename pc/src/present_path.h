/* A presenter's path (T2, pc/docs/plans/2026-12-01-t2-display-rate.md, "the presenter seam"): what the renderer needs to place a
 * piece of the classic UI at the image's own time. The game decides at its tick (the game frame); the host copies what it decided
 * (the label, its age, the curve the game follows by age, the actor's place) into one of these; the renderer evaluates it for every
 * presented image from the image's phase t (0: the previous game frame, 1: this one). At t = 1 it is exactly the game's picture.
 *
 * The curve: the game moves the piece by a table of its age (a number's bounce, a word's squash, a drift): samples at whole ages. The
 * path carries four samples of it for each of the piece's two edges (top, bottom: a squashed word's differ, a number's are alike): at
 * the ages before the previous game frame, the previous, this one and the next. The image's age is previous + (this - previous) * t,
 * and the offset is the Catmull-Rom curve through the samples (it passes through each, so at whole ages it is the game's own value, and
 * between them it follows the curve rather than a line), relative to the sample at this frame, which is where the items were built.
 *
 * The anchor: a piece placed over an actor follows the actor through the 3D in-between: its world position at the previous frame and at
 * this one (the point the game projected), lerped by t and projected by the image's camera, less the same point projected by this
 * frame's: the way the replay moves a character's triangles (gpu_hw.c replay_frame). */
#ifndef ROOD_PRESENT_PATH_H
#define ROOD_PRESENT_PATH_H
typedef struct {
    float top[4], bottom[4]; /* the curve's samples (game pixels, - up): ages previous - 1, previous, this, this + 1 */
    short world_prev[3], world_now[3]; /* the anchor's place in the world at the previous frame and this one */
    unsigned char has_world;
} pc_present_path;
#endif
