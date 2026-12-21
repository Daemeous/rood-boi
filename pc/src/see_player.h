/* Seeing Ashley through what stands in front of him (see_player.c; Native_Rendering.md "Seeing Ashley through
 * walls"; Vulkan): room geometry inside a tube from the eye to his chest, nearer the eye than he is and above the
 * floor he stands on, is left out with a soft edge (or a dither), so he stays in the picture whatever the camera.
 * Presentation only: the ray-traced scene, shadows and collision keep every surface. */
#ifndef ROOD_SEE_PLAYER_H
#define ROOD_SEE_PLAYER_H
#ifdef __cplusplus
extern "C" {
#endif

/* Settings keys and RPC graphics (and RPC see_player), same names; the dev tools' Details; Lua rood.settings. */
enum { PC_SEE_PLAYER_OFF, PC_SEE_PLAYER_AUTO };
/* The hole is drawn with every camera in play while gameplay_walls is hole (gameplay_walls.h). see_player: off | auto,
 * whether a camera that asks for it (the third-person camera: pc_see_player_camera) gets it otherwise (auto, the
 * default). The retired on is gameplay_walls hole. */
extern int pc_see_player;
extern const char* const pc_see_player_names[2]; /* "off", "auto" */
extern float pc_see_player_radius; /* the tube's radius at his chest, world units */
/* How the tube narrows toward the eye (0..1): 0 the same radius all the way (a cylinder), 1 a cone from the eye (a
 * circle of the same size on the screen whatever stands in the way, as near as it is). */
extern float pc_see_player_taper;
/* World units his chest must stand behind a surface's plane for it to be cut (a wall he leans on or walks along, the
 * floor, a side seen beside him are never cut: what is behind them is outside the room, or nothing of him). */
extern float pc_see_player_behind;
extern float pc_see_player_softness; /* share of the radius the edge fades over (also the cut's end in front of him) */
extern float pc_see_player_opacity; /* what is left of a surface in the middle of the tube (0: a hole) */
extern float pc_see_player_height; /* the tube's far end above his feet, world units (his chest) */
extern float pc_see_player_floor; /* nothing below this height above his feet is cut (the floor), world units */
extern float pc_see_player_stop; /* the cut ends this far in front of his chest along the tube, world units */
enum { PC_SEE_PLAYER_SOFT, PC_SEE_PLAYER_DITHER };
extern int pc_see_player_style; /* soft: blended over what is behind; dither: a share of the pixels kept */
extern const char* const pc_see_player_style_names[2]; /* "soft", "dither" */
extern float pc_see_player_dither_scale; /* the dither's cell, internal pixels (1..16) */
extern int pc_see_player_dither_noise; /* the dither's pattern: 0 Bayer 8 x 8, 1 interleaved gradient noise */

/* A camera that wants the hole (see_player auto) calls this every time it builds the view it draws, with how much
 * of the drawn view is its own (0..1: the hole fades with it); the request lapses two game frames after the last
 * call. (third_person.c pc_third_person_view.) */
void pc_see_player_camera(float weight);
/* room_native.c, the current room's list as it begins (free_camera: the editor's camera flies): the hole's strength
 * this game frame (0: none; the list is then drawn as without it). */
float pc_see_player_frame(int free_camera);

/* render.c: Ashley's chest and feet (world units; interpolated between the last two game frames by t) for the hole;
 * returns 0 without him (no room drawn lately, a plugin's free camera, an event script). */
int pc_see_player_body(float t, float chest[3], float feet[3]);

/* Settings: a key of the settings file (see_player, see_player_*) with its value text (also a JSON value); returns
 * 1 when the key is the hole's. pc_see_player_key(i): the keys, NULL past the last. */
int pc_see_player_setting(const char* key, const char* value);
const char* pc_see_player_key(int index);
/* The settings as JSON members (no braces): RPC graphics. pc_see_player_json: them and this frame's state (RPC
 * see_player). */
int pc_see_player_json_fields(char* out, int size);
int pc_see_player_json(char* out, int size);
#ifdef EOF
void pc_see_player_settings_write(FILE* f);
#endif

#ifdef __cplusplus
}
#endif
#endif
