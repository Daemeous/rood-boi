/* Cutaway walls in gameplay: wall pieces (gameplay_walls.c; Native_Rendering.md "Wall pieces"). */
#ifndef ROOD_GAMEPLAY_WALLS_H
#define ROOD_GAMEPLAY_WALLS_H
#ifdef __cplusplus
extern "C" {
#endif

/* gameplay_walls: how walls between the camera and Ashley are kept out of the way (Native_Rendering.md "Walls").
 * classic (the default): the game's own cutaway, by camera direction, narrowed by gameplay_walls_angle; cut: wall
 * pieces cut whole, only while in the way; fade: those pieces fade instead (see-through cut walls, Vulkan); hole: a
 * soft hole around Ashley (see_player.c, Vulkan); circle: what hides a character fades in a soft circle
 * (occlusion.c). One at a time: every choice but classic starts from the game's cutaway and replaces nothing else. */
enum { PC_WALLS_CLASSIC, PC_WALLS_CUT, PC_WALLS_FADE, PC_WALLS_HOLE, PC_WALLS_CIRCLE, PC_WALLS_MODES };
extern int pc_gameplay_walls;
extern const char* const pc_gameplay_walls_names[PC_WALLS_MODES]; /* "classic", "cut", "fade", "hole", "circle" */
/* A gameplay_walls value (a name or its number; the retired original / smart: classic / fade); -1 none. */
int pc_gameplay_walls_mode(const char* word);

/* Settings keys and RPC graphics, same names (the wall pieces' tunables: gameplay_walls cut and fade). */
extern float pc_gameplay_walls_radius; /* world units around Ashley's body that count as in the way */
/* World units from the eye: a piece the mask cuts but the angle keeps is in the way too while a face of it this
 * near covers the subject's region or the screen's middle (zoomed in: a wall top or beam over the view). */
extern float pc_gameplay_walls_near;
/* The play space: the floor within play_radius world units of Ashley's feet (0 off). A piece the mask cuts is in
 * the way too while its faces, nearer than that floor, hide more than play_share (0..1) of it in view. */
extern float pc_gameplay_walls_play_radius, pc_gameplay_walls_play_share;
/* RPC room_groups: this frame's play floor in view, grid cells (0 when the pieces do not decide). */
int pc_gameplay_walls_play_cells(void);
/* Timing, game frames: a piece fades out over fade_out, in over fade_in, and stops being in the way after
 * `clear` frames clear of the wide region (hysteresis). */
extern int pc_gameplay_walls_fade_out, pc_gameplay_walls_fade_in, pc_gameplay_walls_clear;
/* A wall's outside, which the rooms bake near black: polygons of a wall the mask cuts (drawn because it is out of
 * the way, or see-through) whose every vertex colour channel is at most this are never drawn (0..255, default 15:
 * the rooms' exterior shade, 12..15). pc_gameplay_walls_outside: it clamped, for render_instance.see_faces. */
extern int pc_gameplay_walls_outside_shade;
int pc_gameplay_walls_outside(void);
/* The shade (0..255) the faces of such a wall drawn from behind are capped at: the current room's wall shade, the
 * median of its maskable polygons' brightest vertex colour channel (their baked light is their front's). For
 * render_instance.see_faces bits 16-23. */
int pc_gameplay_walls_back(void);
/* Mounts (Native_Rendering.md "Wall pieces"): a piece no larger than mount_size world units across, standing on no
 * surface within mount_gap below it, within mount_distance of a larger wall is mounted on it: it joins that wall's
 * piece, or (a wall the mask never cuts) goes while the eye is behind that wall's face. Changing them rebuilds the
 * pieces. mount_size 0: no mounts. */
extern float pc_gameplay_walls_mount_distance, pc_gameplay_walls_mount_size, pc_gameplay_walls_mount_gap;
/* RPC graphics only (never saved): 1 draws the game's mask, narrowed by the angle, without pieces: what the game
 * itself cuts, for tests to compare with. */
extern int pc_gameplay_walls_reference;

/* See-through cut walls (gameplay_walls fade; Native_Rendering.md "See-through cut walls"; Vulkan): a wall piece in
 * the way is drawn instead of left out, solid but for a soft region around the line from the camera to Ashley (and
 * in battle the enemies near him) where only its nearest surface shows, at gameplay_walls_see_opacity; a wall
 * the cutaway angle keeps shows its back there too instead of the black outside. */
extern float pc_gameplay_walls_see_radius; /* the region's radius at the subject, world units */
extern float pc_gameplay_walls_see_softness; /* share of the radius the edge fades over */
extern float pc_gameplay_walls_see_opacity; /* the wall's opacity at the region's middle (0 a hole) */
/* The whole of a piece in the way fades to this opacity as it fades out (the window takes it further down near the
 * subjects); 1: only the window (the wall solid elsewhere). The room behind shows through, never the void alone. */
extern float pc_gameplay_walls_see_whole;
enum { PC_WALLS_SEE_SOFT, PC_WALLS_SEE_DITHER };
extern int pc_gameplay_walls_see_style; /* soft: blended; dither: a share of the pixels kept */
extern const char* const pc_gameplay_walls_see_style_names[2]; /* "soft", "dither" */
extern float pc_gameplay_walls_see_dither_scale; /* the dither's cell, internal pixels (1..16) */
extern int pc_gameplay_walls_see_dither_noise; /* the dither's pattern: 0 Bayer 8 x 8, 1 interleaved gradient noise */
extern int pc_gameplay_walls_see_enemies; /* regions around the enemies near Ashley in battle too */
/* vs_render_drawRoomGeometry (draw_room_groups.zig), the current room, once per frame before its group walk: 1
 * when see-through cut walls apply this frame (gameplay_walls fade, the native room (native), Vulkan, the game's
 * camera, no event script). */
int pc_gameplay_walls_see_frame(int free_camera, int native);

/* The cutaway angle, degrees (0..45): the original mask cuts a wall only while the camera looks within this
 * share of the game's cut arc about head-on (gameplay_walls.c); 45 the game's arcs. Pieces the angle cuts are
 * cut while they are in the way (with gameplay_walls_radius's clearance); the others the mask cuts only while
 * they hide Ashley's body itself or cover the view near the camera (0: only those). */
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

/* vs_render_drawRoomGeometry (draw_room_groups.zig), the current room: once per frame before its group walk
 * (facing: the mask it tests; yaw: pc_gameplay_walls_yaw's, -1 none). Returns 1 when the wall pieces decide this
 * frame's groups the mask can cut (0: the game's mask alone, at the angle: gameplay_walls classic, hole or circle,
 * the free camera, an event script, a first-person view). */
int pc_gameplay_walls_frame(const void* data, unsigned facing, int yaw);
/* For group `index` of a deciding frame (game_kept: the game's own test keeps it): -1 when no piece holds it (the
 * caller's own test decides), else 1 to draw it, with the share of its pixels left out now and in the frame
 * before (an ordered dither); see: RENDER_SEE_BOTH when it is drawn only as a see-through wall instead (cut,
 * cut_previous then the region's strength), RENDER_SEE_BACK when drawn solid with its back see-through. */
int pc_gameplay_walls_group(unsigned index, int game_kept, float* cut, float* cut_previous, int* see);
/* RPC room_groups: 0 none, 1 decided this frame, 2 stale. piece: the group's piece (-1 none); anchor: the wall group
 * it is mounted on (-1 none); for a piece: its drawn share, state (1 the angle cuts it, 2 the mask cuts it, 4 in the
 * way after hysteresis, 8 the group is a mount joined into its wall's piece, 16 the piece is mounted on a never-cut
 * wall whose face looks away from the eye: gone) and this frame's grid cells in the way, near the eye and of the play
 * floor it hides. */
int pc_gameplay_walls_info(unsigned index, int* piece, float* shown, int* state, int cells[3], int* anchor);

#ifdef __cplusplus
}
#endif
#endif
