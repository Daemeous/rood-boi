/* The anchor of a classic UI element drawn over an actor (T2, pc/docs/plans/2026-12-01-t2-display-rate.md, "phase lists"): the point in the world the
 * game placed it over, at the previous game frame and at this one. The element's own lists (draw_items.h pc_frame_variants_begin) are drawn at the
 * place the game put it at this frame; for an image between the two frames the renderer follows the actor through the 3D in-between: the point's
 * world position lerped by the image's t and projected by the image's camera, less the same point projected by this frame's camera, is how far every
 * triangle of the element moves (the way the replay moves a character's triangles: gpu_hw.c replay_frame). At t = 1 it is zero. */
#ifndef ROOD_PRESENT_PATH_H
#define ROOD_PRESENT_PATH_H
typedef struct {
    short world_prev[3], world_now[3];
    unsigned char has_world;
} pc_present_path;
#endif
