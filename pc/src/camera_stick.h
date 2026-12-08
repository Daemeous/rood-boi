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
