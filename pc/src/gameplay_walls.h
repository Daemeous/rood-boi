/* Smart cutaway walls for gameplay (gameplay_walls.c; Native_Rendering.md
 * "Smart walls"). */
#ifndef ROOD_GAMEPLAY_WALLS_H
#define ROOD_GAMEPLAY_WALLS_H
#ifdef __cplusplus
extern "C" {
#endif

/* Settings keys and RPC graphics, same names. */
extern int pc_gameplay_walls; /* 0 original (the game's facing mask), 1 smart */
extern int pc_gameplay_walls_ghost; /* smart: occluding groups drawn as ghosts instead of left out */
extern float pc_gameplay_walls_opacity; /* a ghost's share of pixels kept */
extern float pc_gameplay_walls_radius; /* world units around Ashley's body that count as in the way */
/* Smart walls' timing, game frames: a group fades out over fade_out, in over fade_in, and stops occluding
 * after `clear` frames clear of the wide region (hysteresis). */
extern int pc_gameplay_walls_fade_out, pc_gameplay_walls_fade_in, pc_gameplay_walls_clear;

/* The cutaway angle, degrees (0..45): the original mask cuts a wall only while the camera looks within this
 * share of the game's cut arc about head-on (gameplay_walls.c); 45 is the game's mask exactly, 0 never cuts.
 * Original mode only (smart walls decide on their own). */
extern float pc_gameplay_walls_angle;
/* vs_field_drawRoomScene (scene_submit.zig): the yaw the frame's facing bits were made from (4096 to the
 * turn), after any change to the view's yaw (a save picture's camera, a free view). */
void pc_gameplay_walls_view_yaw(int yaw);
/* That yaw while `facing` holds its bits (else -1: someone else's mask, first-person view, an event script). */
int pc_gameplay_walls_yaw(unsigned facing);
/* 1 when a camera at `yaw` cuts a group with these flags at `degrees` (only for a group the game's mask
 * cuts; at 45 every one of those). */
int pc_gameplay_walls_angle_cuts(unsigned flags, int yaw, float degrees);
/* vs_render_drawRoomGeometry: 1 to draw a group the game's mask cuts, at the setting (yaw from
 * pc_gameplay_walls_yaw; -1: no). */
int pc_gameplay_walls_angle_keeps(unsigned flags, int yaw);

/* vs_render_drawRoomGeometry (room_geometry.c), the current room: once per frame before
 * its group walk (data NULL while the editor's free camera flies; facing:
 * the mask it tests; mode: its mode argument, which picks the alternate
 * set). Returns 1 when smart walls decide this frame's groups (0: the
 * game's mask alone, as with gameplay_walls original). */
int pc_gameplay_walls_frame(const void* data, unsigned facing, unsigned mode);
/* For group `index` (kept: the game's own test keeps it): 1 to draw it,
 * with the share of its pixels left out now and in the frame before (an
 * ordered dither) and whether it is a ghost (edges kept). */
int pc_gameplay_walls_group(unsigned index, int kept, float* cut, float* cut_previous, int* ghost);
/* RPC room_groups: 0 off / unknown, 1 decided this frame, 2 stale. counts
 * (grid cells this frame): in the focus region nearer than the focus, seen
 * in front of the play area, over void, all its front-facing cells. */
int pc_gameplay_walls_info(unsigned index, float* shown, int* occluding, int counts[4]);

#ifdef __cplusplus
}
#endif
#endif
