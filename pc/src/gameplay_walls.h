/* Smart cutaway walls for gameplay (gameplay_walls.c; Native_Rendering.md
 * "Smart walls"). */
#ifndef ROOD_GAMEPLAY_WALLS_H
#define ROOD_GAMEPLAY_WALLS_H
#ifdef __cplusplus
extern "C" {
#endif

/* Settings keys and RPC graphics, same names. */
extern int pc_gameplay_walls; /* 0 original (the game's facing mask), 1 smart */
extern float pc_gameplay_walls_radius; /* smart: world units around Ashley's body that count as in the way */
/* Smart walls' timing, game frames: a group fades out over fade_out, in over fade_in, and stops occluding
 * after `clear` frames clear of the wide region (hysteresis). */
extern int pc_gameplay_walls_fade_out, pc_gameplay_walls_fade_in, pc_gameplay_walls_clear;

/* See-through cut walls (Native_Rendering.md "See-through cut walls"; Vulkan): a wall the game cuts (or smart
 * walls leave out) is drawn instead, solid but for a soft region around the line from the camera to Ashley (and
 * in battle the enemies near him) where only its nearest surface shows, at gameplay_walls_see_opacity; a wall
 * the cutaway angle keeps shows its back there too instead of the black outside. Off: the game's cut look. */
extern int pc_gameplay_walls_see_through; /* the switch (default 0) */
extern float pc_gameplay_walls_see_radius; /* the region's radius at the subject, world units */
extern float pc_gameplay_walls_see_softness; /* share of the radius the edge fades over */
extern float pc_gameplay_walls_see_opacity; /* the wall's opacity at the region's middle (0 a hole) */
enum { PC_WALLS_SEE_SOFT, PC_WALLS_SEE_DITHER };
extern int pc_gameplay_walls_see_style; /* soft: blended; dither: a share of the pixels kept */
extern const char* const pc_gameplay_walls_see_style_names[2]; /* "soft", "dither" */
extern float pc_gameplay_walls_see_dither_scale; /* the dither's cell, internal pixels (1..16) */
extern int pc_gameplay_walls_see_dither_noise; /* the dither's pattern: 0 Bayer 8 x 8, 1 interleaved gradient noise */
extern int pc_gameplay_walls_see_enemies; /* regions around the enemies near Ashley in battle too */
/* vs_render_drawRoomGeometry (draw_room_groups.zig), the current room, once per frame before its group walk: 1
 * when see-through cut walls apply this frame (the setting, the native room (native), Vulkan, the game's camera,
 * no event script). */
int pc_gameplay_walls_see_frame(int free_camera, int native);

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
 * ordered dither); see: RENDER_SEE_BOTH when it is drawn only as a
 * see-through wall instead (cut, cut_previous: how far the region applies). */
int pc_gameplay_walls_group(unsigned index, int kept, float* cut, float* cut_previous, int* see);
/* RPC room_groups: 0 off / unknown, 1 decided this frame, 2 stale. counts
 * (grid cells this frame): in the focus region nearer than the focus, seen
 * in front of the play area, over void, all its front-facing cells. */
int pc_gameplay_walls_info(unsigned index, float* shown, int* occluding, int counts[4]);

#ifdef __cplusplus
}
#endif
#endif
