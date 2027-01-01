/* Right-stick camera (camera_stick.c): continuous yaw and zoom on top of the
 * game's own follow camera. See the file comment there. */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

/* The game's spherical camera (BATTLE 146C.h _sphericalCamera, all ints, the
 * same layout on every architecture). */
typedef struct {
    int yaw, pitch, distance, mode;
} pc_spherical_values;
/* BATTLE pc_battle_event_camera_state (apply_camera_state.zig EventCameraState): the event camera while an event's
 * script runs or chains. */
typedef struct {
    int commanded, moving; /* the script gave the camera a command; a move of a point under way */
    int eye[3], look[3]; /* the view's points (world units) */
    int origin, projection, projection_frames, roll, roll_frames, screen_roll, screen_roll_frames;
    int scale[2], scale_frames, shakes;
    int eye_from[3], look_from[3]; /* where each point's move started from (the point before its first step) */
} pc_event_camera;

/* BATTLE vs_event_startEventCamera tells the game's view as an event catches it (VECTORs, 20.12: x, y, z). */
void pc_camera_stick_event_caught(const int* eye, const int* look);

typedef struct {
    pc_spherical_values values;
    /* While L1/R1 turn: delta.yaw 1 (R1, decreasing) or 2 (L1, increasing),
     * delta.pitch the target yaw, delta.distance the step per frame;
     * delta.mode is the Select distance toggle's state. */
    pc_spherical_values delta;
    int initial_distance, unk24, speed;
} pc_spherical_camera;

/* Settings (project_settings.cpp keys camera_stick_*). */
extern int pc_camera_stick; /* master switch: the right stick turns and zooms */
/* The most each may be: the sliders' ends (dev_overlay.cpp), and where the stick uses them, whatever a settings file or an RPC says (the
 * view they lead to is saved with a state, which holds values in range only: camera_stick.c view_fields). */
#define PC_CAMERA_STICK_SPEED_MOST 360.0f
#define PC_CAMERA_STICK_ZOOM_SPEED_MOST 3.0f
#define PC_CAMERA_STICK_ZOOM_MOST 3.0f
#define PC_ACTION_CAMERA_ROOM_MOST 100.0f
extern float pc_camera_stick_speed; /* degrees per second at full deflection */
extern float pc_camera_stick_deadzone; /* 0..0.9 of the stick's travel */
extern float pc_camera_stick_curve; /* response exponent (1 linear) */
extern int pc_camera_stick_invert_x, pc_camera_stick_invert_y;
extern int pc_camera_stick_zoom; /* stick Y zooms */
extern float pc_camera_stick_zoom_speed; /* zoom factor doublings per second */
extern float pc_camera_stick_zoom_min, pc_camera_stick_zoom_max; /* x the game's distance */
extern float pc_camera_stick_zoom_pitch; /* degrees steeper fully out, flatter fully in */
extern int pc_camera_stick_collision; /* pull in before room geometry when zoomed out */
extern int pc_camera_stick_r3; /* R3 resets the camera (else the game's R3: first-person view) */
extern float pc_camera_stick_idle_reset; /* seconds without stick input, then reset (0 off) */
extern int pc_camera_stick_keys; /* keyboard J/L turn, I/K zoom, O resets */
/* camera_stick_menus: the menu contexts (pc_camera_stick_context) where the
 * stick turns the camera, space separated ("none": nowhere); the default
 * (the menus that leave the scene in view) is pc_camera_stick_menus_default. */
extern char pc_camera_stick_menus[256];
/* During an action (camera_stick.c "the free view during an action"): the release's time (seconds: the view easing back
 * to the game's where the follow camera does not take it over). The stick's speed and zoom range are the follow camera's. */
extern float pc_camera_stick_action_release;
extern const char* const pc_camera_stick_menus_default;
/* The camera during actions (camera_stick.c "the action camera"; settings action_camera*). */
enum { PC_ACTION_CAMERA_STAYS, PC_ACTION_CAMERA_ORIGINAL };
extern int pc_action_camera; /* stays put, moving only as far as it must to keep everyone in the picture; or the game's own framing */
extern float pc_action_camera_margin; /* the share of the picture kept clear at each edge */
extern float pc_action_camera_size; /* a standing body no smaller than this share of the picture's height */
extern float pc_action_camera_ease; /* seconds a move takes */
extern float pc_action_camera_room; /* world units about a body, for what it does during the action */
extern int pc_action_camera_effects; /* the four effects whose scripts move the camera show their own shots */

/* BATTLE vs_field_updateCameraOrbitInput (the L1/R1 handler), once per game frame wherever the
 * game turns its follow camera; locked: CAMERA_INPUT_LOCKED(). */
void pc_camera_stick_tick(void* spherical, int locked);
/* An L1/R1 turn just started (vs_field_updateCameraOrbitInput): from a yaw the stick left
 * between the 45-degree lines, R1 aims at the nearest line below. */
void pc_camera_stick_turn(void* spherical);
/* Before the follow camera is placed from its spherical values: the zoom,
 * the zoom's pitch and the collision pull-in applied to a copy. look_at: the
 * camera's look-at point (VECTOR, 20.12 fixed). */
void pc_camera_stick_place(void* values, const int* look_at);
/* BATTLE vs_battle_initialiseCameraFromSpherical (the follow camera's resets and the events' returns to it): the zoom
 * placed now applied to a copy of its values (no zoom easing). Along the view the spring arm was last stepped on it
 * steps the arm as a placement does; along another view it starts that view's own arm at its limit. The next
 * placement goes on from the last framing (look_at: VECTOR, 20.12). */
void pc_camera_stick_frame(void* values, const int* look_at);
/* The PS1 pad bits of this vsync (boot_window.c): R3 goes to the camera
 * when it resets with R3 (not in the first-person view: R3 leaves it). */
unsigned pc_camera_stick_buttons(unsigned buttons);
/* BATTLE vs_field_updateFirstPersonCamera (the first-person view), once per game frame: the
 * right stick's yaw and pitch steps for this frame, signed as the D-pad's
 * (Right: yaw up; Down: pitch up; the game applies qol_fp_invert_y). Not
 * behind the camera_stick switch: the stick has nothing else to do there. */
void pc_camera_stick_first_person(int* yaw, int* pitch);
/* vs_battle_exec, once per game frame before the camera is derived (ROOD_PC
 * hook): the field mode (vs_battle_execMode), the camera mode and
 * vs_battle_menuState.currentMenu. In a menu context camera_stick_menus
 * lists, the stick turns and zooms the camera; 1 when it moved, and the
 * caller places the camera again from its spherical values. */
int pc_camera_stick_menu(void* spherical, int field_mode, int camera_mode, int current_menu);
/* The menu context of those three, NULL when none: command (the Triangle
 * menu's top level), magic, arts, abilities, items, status, map, data,
 * options, score, manual, menu11, loot, setup, storage, menu15 (the menu
 * open in field mode 5); loot (mode 2, the drops and an ability won after a fight), chest (mode
 * 9: a chest's loot), shortcut (mode 6: the L2 cross), message (mode 11);
 * with the modern menus the shell's tab replaces command (equip: its
 * Equipment tab; pc_camera_stick_menu). */
const char* pc_camera_stick_context(int field_mode, int camera_mode, int current_menu);
/* Set camera_stick_menus from a list (spaces or commas; "none"); unknown
 * names are reported and left out: their count. */
int pc_camera_stick_menus_set(const char* list);
int pc_camera_stick_menu_known(const char* name, int length);
/* Whether context `name` is in camera_stick_menus. */
int pc_camera_stick_menu_listed(const char* name);
/* vs_render_buildCameraViewMatrix, each view the game builds: action 1 while an action runs (field mode 2, camera modes
 * 4-11; mode 4). 1 when the view drawn is not the game's (the stick's free view, the action camera's): position and look-at (VECTOR, 20.12) moved; then the
 * builder hands the game's own matrix and the one drawn to pc_camera_stick_keep_game_view (NULL, NULL when not). */
int pc_camera_stick_view(int action, int* position, int* look_at);
void pc_camera_stick_keep_game_view(const void* game, const void* drawn);
/* The game's own view matrix (MATRIX) of the last build when it drew the free view, NULL otherwise: what the game
 * composes with (its reads of its view, compute_step_and_displacement.zig; the actors' poses, battle_exec.zig). */
const void* pc_camera_stick_game_view(void);
/* The matrix drawn then (the free view), NULL otherwise: the camera the native renderers draw from (actor_native.c). */
const void* pc_camera_stick_drawn_view(void);
/* A MATRIX composed on the game's own view (an actor's bone) as the view drawn composes it, into `out`: 1 when the free
 * view is drawn and `current` (the view in force) is it (a bone's screen place, project_bone_point.zig), else 0. */
int pc_camera_stick_to_drawn(const void* in, void* out, const void* current);
/* The same when `current` is the game's own view instead (the actors being posed, battle_exec.zig): a model's place in the
 * view drawn, by which the host decides what the picture shows of it (actor_native.c, actor_shadow.c). */
int pc_camera_stick_posed_to_drawn(const void* in, void* out, const void* current);
/* The last build drew the free view; its yaw from the game's, 4096 to the turn (0 when not): the cutaway walls' facing
 * (scene_submit.zig), the MPD view triggers and the sky's scroll take it. */
int pc_camera_stick_free_view(void);
int pc_camera_stick_view_yaw(void);
/* The eye view (camera_stick.c "the eye view"): a plugin's (rood.follow_camera.eye, the optional rood.fps_camera)
 * first-person view from Ashley's head, his body drawn and his head hidden; eased in and out over the game's camera, which
 * it replaces whatever moves it (an action's camera too).
 * engaged 0 (the default): nothing changes. Lengths in world units, angles in degrees, times in seconds. */
typedef struct {
    int engaged; /* the plugin wants it; menus, the targeting sphere, an event camera, photo mode suspend it */
    float up, forward; /* the eye: from the middle of his head, up and ahead along the view */
    float fov; /* the lens drawn (fixed: an action's zoom is not applied); 0: the game's own */
    float bob; /* 0..1: how much of the head bone's motion the eye keeps (1 all, 0 none: its long average only) */
    float smoothing; /* the head's motion is followed with this time constant */
    float body_lag; /* standing, Ashley's body turns to the view's yaw with this time constant (0: at once) */
    float pitch_up, pitch_down; /* the view's pitch limits */
    float turn_speed; /* degrees per second at full right stick */
    float radius; /* collision: the sphere kept clear of room geometry from his body's middle to the eye */
    float near; /* the near plane drawn in this view (world units; 0: the game's own) */
    float ease_in, ease_out;
    int hide_head; /* his head's polygons hidden from this view (1, default) */
    float head_depth; /* his head: the bones whose vertices' middles stand within this of the highest (hair, head, neck) */
} pc_camera_eye;
void pc_camera_eye_set(const pc_camera_eye* settings); /* copied; NULL: the defaults, released */
void pc_camera_eye_get(pc_camera_eye* out);
extern const pc_camera_eye pc_camera_eye_defaults;
int pc_camera_eye_json(char* out, int size);
/* actor_native.c, Ashley's body draw: the world middle of each bone's vertices (x, y, z each; NAN: a bone with none)
 * this game frame; returns the bones to hide from the view drawn (bit b: bone b; his head's, while the eye view is
 * drawn), else 0. */
unsigned long long pc_camera_eye_pose(const float* bones, int count);
/* scene_submit.zig: 0 while the eye view is drawn (the view is from inside the room: no cutaway), else 1. */
int pc_camera_stick_cutaway(void);
/* 1 while the eye view is drawn (its weight at least half): the first-person views' rules apply (no cutaway, its near
 * plane, post_profile.cpp's first-person depth of field). */
int pc_camera_eye_drawn(void);
/* room_render.c: the room's nearest bucket, the eye view's near plane while it is drawn (else game_bucket). */
int pc_camera_stick_near_bucket(int game_bucket);
/* The lens drawn (camera_stick.c "the lens"): the projection distance the view is drawn with (vs_gte_screen_current)
 * for the game's own `game_h` (vs_gte_screen_game); `game_h` unless a view here sets a field of view. */
int pc_camera_lens_h(int game_h);
/* Reset now (R3, the editor's button, RPC). */
void pc_camera_stick_reset(void);
/* RPC camera_stick: the state as a JSON object. */
int pc_camera_stick_json(char* out, int size);

/* Pure helpers (camera_stick_probe). */
float pc_camera_stick_shape(float value, float deadzone, float curve);
/* Nearest hit of the ray origin + t * direction (unit) with triangle
 * (a, b, c) for t in (t0, t1], else -1. Two-sided. */
float pc_camera_stick_ray_triangle(const float origin[3], const float direction[3], const float a[3],
    const float b[3], const float c[3], float t0, float t1);
/* The yaw the reset turns to (the game's 45-degree grid, nearest) and the
 * L1/R1 animation that gets there: *direction 0 (already there), 1
 * (decreasing, as R1) or 2 (increasing, as L1). */
int pc_camera_stick_reset_target(int yaw, int* direction);
/* see_player.c (see_player.h): a camera that draws its own view and wants Ashley seen through what stands in front
 * of him (see_player auto) calls this each time it builds the view, with its weight in the view drawn (0..1). Weak:
 * the probes that link a camera without the renderer have none (`if (pc_see_player_camera) ...`). */
void pc_see_player_camera(float weight) __attribute__((weak));

#ifdef __cplusplus
}
#endif
