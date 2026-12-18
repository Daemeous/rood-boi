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
/* During an action (camera_stick.c "the free view during an action"): the orbit's speed (degrees per second at full
 * deflection), the zoom's range (x the action camera's own arm) and the release's time (seconds: the view easing back to
 * the game's where the follow camera does not take it over). */
extern float pc_camera_stick_action_speed;
extern float pc_camera_stick_action_zoom_min, pc_camera_stick_action_zoom_max;
extern float pc_camera_stick_action_release;
/* The orbit and zoom stop where the view would see past the room's built geometry more than the game's own view does:
 * the border samples' place (1 the screen's edge) and how many more of the 12 may see past. */
extern float pc_camera_stick_action_edge_inset;
extern int pc_camera_stick_action_edge_slack;
extern const char* const pc_camera_stick_menus_default;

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
 * open in field mode 5); loot (mode 2, the drops after a fight), chest (mode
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
 * 4-11; mode 4). 1 when the view drawn is the stick's free view: position and look-at (VECTOR, 20.12) moved; then the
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
/* The last build drew the free view; its yaw from the game's, 4096 to the turn (0 when not): the cutaway walls' facing
 * (scene_submit.zig), the MPD view triggers and the sky's scroll take it. */
int pc_camera_stick_free_view(void);
int pc_camera_stick_view_yaw(void);
/* The shoulder view (camera_stick.c "the shoulder view"): a plugin's (rood.follow_camera.shoulder, the optional
 * rood.ots_camera) closer view behind and beside Ashley, eased in and out over the follow camera and the action views.
 * engaged 0 (the default): nothing changes. Lengths in world units, angles in degrees, times in seconds. */
typedef struct {
    int engaged; /* the plugin wants it (its battle mode); menus, the sphere, events, photo mode suspend it here */
    float aim; /* the yaw to follow, the follow camera's sense (degrees: Ashley's facing, or toward his target) */
    float side; /* + right of the look-at, - left */
    float distance; /* the arm from the shoulder point, at the follow camera's own distance */
    float height; /* the shoulder point above the game's look-at */
    float pitch; /* the arm's elevation in the field (the game's is 33.75) */
    float look_ahead; /* the view aims at a point this far beyond the shoulder point, along the arm */
    float ease_in, ease_out;
    float turn_speed; /* the right stick turns the view this many degrees a second (yaw; pitch at the same rate) */
    float turn_smoothing; /* seconds the stick's turn rate takes to build and to settle (damped, no snaps) */
    float pitch_min, pitch_max; /* the view's elevation (pitch with the stick's tilt) stays within these degrees */
    float recentre; /* the view swings back behind Ashley after the stick is this many seconds idle, while he moves (0: never) */
    float recentre_speed; /* degrees a second the recentre turns the view at most */
    float recentre_arc; /* degrees: Ashley facing further round than this from the view (toward it) does not recentre it */
    float lag; /* the recentre's (and the ease-in's swing behind him) time constant, seconds */
    int hold_aim; /* the aim is a target: the recentre also applies standing */
    float swap_time; /* seconds L3's shoulder swap takes */
    float frame_margin; /* Ashley's middle is held within this share of the view's half-angles (the view turns to him) */
    float radius; /* collision: the sphere kept clear of room geometry along the line from the look-at to the eye */
    float let_out; /* collision: world units per second the arm lets out again after a pull-in */
    float lift; /* collision: degrees the arm may steepen where that reaches clearly further (0: never) */
    float closest; /* collision: an arm cut shorter than this (world units) is steepened (within lift) until it is not */
    float fov; /* the lens drawn (pc_camera_lens_h): vertical degrees at the game's field lens; 0: the game's own */
    int fov_fixed; /* 1: the game's own lens changes (an action's zoom) are not applied to it; 0: they scale it */
    int keep_body; /* collision lift: also where room geometry stands between the eye and Ashley's body (1, default) */
} pc_camera_shoulder;
/* Set it (copied); NULL: the defaults, released. */
void pc_camera_shoulder_set(const pc_camera_shoulder* settings);
void pc_camera_shoulder_get(pc_camera_shoulder* out);
/* The yaw Ashley's pad directions are taken from (`yaw` the follow camera's; `moving`: a direction held): the shoulder
 * view keeps the one they were pushed under while they are held. */
extern const pc_camera_shoulder pc_camera_shoulder_defaults;
/* The eye view (camera_stick.c "the eye view"): a plugin's (rood.follow_camera.eye, the optional rood.fps_camera)
 * first-person view from Ashley's head, his body drawn and his head hidden; eased in and out over the game's camera, which
 * it replaces whatever moves it (an action's camera too). While engaged it takes precedence over the shoulder view.
 * engaged 0 (the default): nothing changes. Lengths in world units, angles in degrees, times in seconds. */
typedef struct {
    int engaged; /* the plugin wants it; menus, the targeting sphere, events, photo mode suspend it here */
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
/* RPC camera_stick "shoulder": its state as a JSON object. */
int pc_camera_shoulder_json(char* out, int size);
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

#ifdef __cplusplus
}
#endif
