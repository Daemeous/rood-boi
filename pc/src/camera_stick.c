/* Right-stick camera: the right stick's X turns the game's follow camera
 * around Ashley at a speed proportional to the deflection, its Y zooms in
 * and out; R3 turns back to the game's 45-degree grid and zoom.
 *
 * How the game's camera works (BATTLE 146C.c): the follow camera is a
 * spherical camera around a look-at point above Ashley,
 * vs_battle_cameraCurrentSpherical (yaw 0..4095 = 360 degrees, pitch -384,
 * distance 0x600 or 0x900 by the Select toggle). vs_field_updateCameraOrbitInput is its input:
 * L1/R1 start a turn to the next multiple of 0x200 (45 degrees) that the
 * following frames animate (delta.yaw the direction, delta.pitch the target,
 * delta.distance the step, up to 40 units a frame); Select eases the
 * distance between the two. _setCameraPositionFromAngles places the camera
 * from those values, vs_field_updateCameraFacingState derives scratch camera.angles.vy (yaw,
 * 0x1F800058) back from the placed camera, and scene_submit.inc picks the
 * cutaway walls (facing mask) from that yaw. Ashley's movement is relative
 * to the same spherical yaw.
 *
 * So the stick's yaw goes into the spherical yaw itself, in
 * vs_field_updateCameraOrbitInput (pc_camera_stick_tick), only where the game would start an
 * L1/R1 turn (not CAMERA_INPUT_LOCKED: events, combat camera modes 4 and
 * 11) and never during one: the facing mask, movement directions, the
 * targeting sphere and room entries (which take delta.pitch as the yaw) all
 * see the same continuous yaw, and L1/R1 still turn to the next 45 degrees.
 * The zoom is not written into the game's state: it scales the distance of
 * a copy each time the camera is placed from the current spherical values
 * (pc_camera_stick_place), with a slight pitch change and a pull-in before
 * room geometry beyond the game's own distance, so the Select toggle, room
 * entries and scripted cameras keep their own distances, and while the game
 * holds the camera (no unlocked turn input for a few frames) the zoom eases
 * back to 1. A fight's action (field modes 2 and 12) is not such a hold: the
 * stick's zoom stays through it (zoom_holds). With the stick untouched and
 * the zoom at 1 nothing changes: the game runs exactly as the original.
 *
 * The first-person view (BATTLE vs_field_updateFirstPersonCamera, field mode 7) has no follow
 * camera (vs_field_updateCameraOrbitInput does not run there) and ignores the right stick of
 * a digital pad: pc_camera_stick_first_person turns the stick into yaw and
 * pitch steps on top of the D-pad's, always (not behind the camera_stick
 * switch, which is about the follow camera), with this camera's dead zone,
 * curve and speed. While that view runs, R3 is the game's again (it leaves
 * the view).
 *
 * Menus: vs_field_updateCameraOrbitInput runs only while the field (or a fight's targeting)
 * takes camera input, and the menus' field modes (vs_battle_exec: 5 the
 * Triangle menu and its screens, 6 the L2 shortcut cross, 11 a message, 9
 * a chest's loot, 2 with camera mode 12 the loot after a fight) never call
 * it, nor (5, 6, 11) place the camera at all. A ROOD_PC hook just before
 * the frame's camera is derived (vs_field_updateCameraFacingState) calls pc_camera_stick_menu
 * with the field mode, the camera mode and vs_battle_menuState.currentMenu:
 * in a menu context listed in camera_stick_menus (the menus that leave the
 * scene in view; by default not the full-screen ones: items, status, map,
 * data, options, score, manual, setup, storage) the stick turns and zooms as
 * in the field (no L1/R1 turn runs there, an R3 reset waits for the field)
 * and the hook places the camera again from the spherical values when they
 * moved. The modern menus' shell runs inside the top level: its tab decides
 * (Abilities, Magick and the Lea Monde rows over the scene; Ashley, Equipment,
 * Items and System full screen: ui_shell.cpp pc_ui_shell_camera_context). Only the camera's own values change; the game's are untouched, and
 * the menus never see the stick (a digital pad: 0x41). Closing the menu
 * leaves the yaw and zoom where the stick put them, as the field does. */
#include "camera_stick.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "scene_capture.h"
#include "gte_value_core.h" /* vs_gte_screen: the lens's report */
/* (weak: the probes link this file alone) */
extern vs_gte_screen vs_gte_screen_game(void) __attribute__((weak));
extern vs_gte_screen vs_gte_screen_current(void) __attribute__((weak));

int pc_camera_stick = 1;
float pc_camera_stick_speed = 120.0f;
float pc_camera_stick_deadzone = 0.15f;
float pc_camera_stick_curve = 1.6f;
int pc_camera_stick_invert_x, pc_camera_stick_invert_y;
int pc_camera_stick_zoom = 1;
float pc_camera_stick_zoom_speed = 1.0f;
float pc_camera_stick_zoom_min = 0.6f, pc_camera_stick_zoom_max = 1.5f;
float pc_camera_stick_zoom_pitch = 5.0f;
int pc_camera_stick_collision = 1;
int pc_camera_stick_r3 = 1;
float pc_camera_stick_idle_reset;
int pc_camera_stick_keys = 1;
#define MENUS_DEFAULT "command magic arts abilities loot chest shortcut message"
char pc_camera_stick_menus[256] = MENUS_DEFAULT;
float pc_camera_stick_action_speed = 120.0f;
float pc_camera_stick_action_zoom_min = 0.6f, pc_camera_stick_action_zoom_max = 1.5f;
float pc_camera_stick_action_release = 0.35f;
float pc_camera_stick_action_edge_inset = 0.95f; /* where the samples of the view's border sit (1: on the screen's edge) */
int pc_camera_stick_action_edge_slack = 0; /* samples past the room's built geometry beyond the game's own view's */
const char* const pc_camera_stick_menus_default = MENUS_DEFAULT;

/* The menu contexts (pc_camera_stick_context): vs_battle_menuState's menus
 * 0-15 by currentMenu & 0x3F (MAINMENU's submenus: MENU0.PRG magic, MENU1
 * break arts, MENU2 abilities, MENU3 items, MENU4 status, MENU5 map, MENU7
 * data, MENU9 score, MENUE the manual, MENUB the loot, 13 an equipment
 * setup, MENUD the storage container), then the field modes'. */
static const char* const menu_names[16] = { "command", "magic", "arts", "abilities", "items", "status", "map",
    "data", "options", "score", "manual", "menu11", "loot", "setup", "storage", "menu15" };
static const char* const other_names[] = { "chest", "shortcut", "message", "equip" };
/* The modern menus' shell (ui/ui_shell.cpp, ui_menus 1) runs inside the
 * top level (currentMenu 0): its tab's context, NULL while it is not up. */
extern const char* pc_ui_shell_camera_context(void) __attribute__((weak));

/* Inputs and the scene, weak so the CTest probe links this file alone. */
extern unsigned pc_vsync_count(void) __attribute__((weak));
extern int pc_window_stick(float out[2]) __attribute__((weak)); /* gamepad right stick and keys */
extern int pc_rpc_stick(float out[2]) __attribute__((weak)); /* RPC input {right_stick} */
extern const scene_triangle* pc_scene_triangle_data(int* count) __attribute__((weak));
extern unsigned pc_scene_facing(void) __attribute__((weak));
extern int pc_scene_serial(void) __attribute__((weak));

#define GAME_FAR 0x900 /* the game's own farthest follow distance (Select) */
#define ACTIVE_VSYNCS 8 /* turn input this recent: the stick has the camera */
#define R3_BIT (1u << 10)
#define L3_BIT (1u << 9)
#define PI 3.14159265358979f

static struct {
    unsigned last_tick, last_place, last_input, r3_vsync;
    int ticked, placed, r3_down, r3_latched, reset, offset, locked;
    float rate, fraction; /* yaw: smoothed units per second, sub-unit carry */
    float zoom, zoom_applied, arm; /* the stick's zoom; the zoom placed; spring arm distance */
    float stick[2], shaped[2];
    int room_serial;
    float room_extent, room_zoom_max;
    /* The last placement (RPC). */
    int game_distance, placed_distance, placed_pitch, placed_yaw;
    float desired, hit;
    int ticks, turns, resets;
    int stick_yaw, stick_yaw_valid; /* the yaw the stick last wrote */
    /* Menus (pc_camera_stick_menu): the last context seen, whether it was
     * listed, ticks and placements there. */
    const char* menu_context;
    int menu_allowed, menu_ticks, menu_places;
    unsigned menu_vsync;
    unsigned menu_seen; /* the vsync the game last ran a menu's field mode (pc_camera_stick_menu), the stick's menus listed or not */
    unsigned fight_seen; /* the vsync a fight's action last held the zoom (zoom_holds) */
    /* First-person look (pc_camera_stick_first_person). */
    unsigned fp_vsync;
    int fp_ticked, fp_looks, fp_yaw, fp_pitch;
    float fp_fraction[2];
    /* The free view during an action (pc_camera_stick_view): the orbit about the look-at (radians, the game's yaw sense)
     * and the arm's scale; the spring arm (world units, 0: none yet) and the last hit; the vsync it last stepped and the last
     * vsync of an action; a release easing from (from_yaw, from_zoom) over camera_stick_action_release. */
    unsigned act_vsync, act_last, act_arm_vsync;
    int act_seen, act_drawn, act_releasing, act_handovers, act_releases, act_steps;
    float act_yaw, act_zoom, act_arm, act_hit, act_from_yaw, act_from_zoom, act_progress;
    int act_edge, act_edge_game, act_edge_holds;
    /* The shoulder view (camera_stick.c "the shoulder view"): its weight (linear and eased) and the vsync it last stepped;
     * whether it holds the follow camera's yaw, the yaw it drives (units, fractional), the yaw it last wrote and the
     * player's camera it hands back (yaw, offset, the stick's yaw); the return's progress and start; the stick's orbit
     * (degrees) and its last input; the collision arm (world units, 0: none yet), its hit and pull-ins; the last view. */
    float sh_w, sh_weight;
    unsigned sh_vsync, sh_input, sh_arm_vsync, sh_check_vsync, sh_lift_vsync;
    int sh_seen, sh_held, sh_written, sh_saved_yaw, sh_saved_offset, sh_saved_stick_yaw, sh_saved_stick_valid;
    unsigned sh_moved_vsync; /* the vsync Ashley last moved (shoulder_tick: the recentre waits for it) */
    int sh_feet_set, sh_recentring, sh_settling, sh_l3_down, sh_swapped, sh_swaps;
    float sh_feet[3], sh_rate[2], sh_side; /* his feet last tick; the stick's damped turn (degrees/s); the eased side (-1..1) */
    int sh_arm_set;
    float sh_shift[3]; /* the shoulder view's look-at moved to Ashley (shoulder_view) */
    int sh_returning, sh_returns, sh_engages, sh_pulls, sh_drawn, sh_blocked, sh_checks, sh_inside;
    float sh_lift, sh_yaw, sh_return_from, sh_return_progress, sh_orbit[2], sh_arm, sh_hit, sh_wanted, sh_placed;
    float sh_eye[3], sh_target[3], sh_pivot[3], sh_body[5][3];
    int sh_body_blocked;
    /* The eye view (camera_stick.c "the eye view"): its weight (linear, eased), the vsync it stepped; whether it holds the
     * follow camera's yaw, the yaw (units) and pitch (degrees) it drives, the yaw written and the player's it hands back;
     * the head (its bones, the top one, the skeleton's bone count, its offset from the feet now, smoothed and averaged,
     * the vsync seen); the body's turn; the last view and its collision. */
    float ey_w, ey_weight, ey_yaw, ey_pitch, ey_return_from, ey_return_progress, ey_body_yaw;
    unsigned ey_vsync, ey_pose_vsync;
    unsigned long long ey_head_mask;
    int ey_bones, ey_seen, ey_held, ey_written, ey_saved_yaw, ey_saved_offset, ey_returning, ey_head, ey_head_valid, ey_drawn;
    int ey_engages, ey_returns, ey_inside, ey_checks, ey_blocked, ey_hidden_draws, ey_turns, ey_facing;
    float ey_mask_depth, ey_offset[3], ey_smooth[3], ey_rest[3], ey_feet[3], ey_last_feet[3], ey_eye[3], ey_target[3], ey_reach, ey_wanted;
    const char* ey_why;
    const char* sh_why;
} s = { .zoom = 1, .zoom_applied = 1, .room_zoom_max = 1.5f, .hit = -1, .act_zoom = 1, .act_hit = -1 };

/* An in-process rewind (state_rewind.c) puts the stick's state back with the game's: its easing (the yaw's rate and carry, the zoom, the
 * spring arm) places the camera each tick, so a lane replayed from a mark eased on from where the last lane left it otherwise. */
int pc_camera_stick_state_size(void) { return (int)sizeof s; }
void pc_camera_stick_state_save(void* out) { memcpy(out, &s, sizeof s); }
void pc_camera_stick_state_load(const void* in) { memcpy(&s, in, sizeof s); }

static unsigned now(void) { return pc_vsync_count ? pc_vsync_count() : 0; }

float pc_camera_stick_shape(float value, float deadzone, float curve)
{
    float a = fabsf(value);
    if (deadzone < 0)
        deadzone = 0;
    if (deadzone > 0.9f)
        deadzone = 0.9f;
    if (a <= deadzone)
        return 0;
    a = (a - deadzone) / (1 - deadzone);
    if (a > 1)
        a = 1;
    a = powf(a, curve > 0.1f ? curve : 0.1f);
    return value < 0 ? -a : a;
}

float pc_camera_stick_ray_triangle(const float o[3], const float d[3], const float a[3], const float b[3],
    const float c[3], float t0, float t1)
{
    float e1[3], e2[3], p[3], q[3], tv[3];
    for (int k = 0; k < 3; k++)
        e1[k] = b[k] - a[k], e2[k] = c[k] - a[k], tv[k] = o[k] - a[k];
    p[0] = d[1] * e2[2] - d[2] * e2[1];
    p[1] = d[2] * e2[0] - d[0] * e2[2];
    p[2] = d[0] * e2[1] - d[1] * e2[0];
    float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
    if (fabsf(det) < 1e-6f)
        return -1;
    float inv = 1 / det;
    float u = (tv[0] * p[0] + tv[1] * p[1] + tv[2] * p[2]) * inv;
    if (u < 0 || u > 1)
        return -1;
    q[0] = tv[1] * e1[2] - tv[2] * e1[1];
    q[1] = tv[2] * e1[0] - tv[0] * e1[2];
    q[2] = tv[0] * e1[1] - tv[1] * e1[0];
    float v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
    if (v < 0 || u + v > 1)
        return -1;
    float t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
    return t > t0 && t <= t1 ? t : -1;
}

/* A turn from between two lines may begin within 0x78 of its target (a tap
 * on L1/R1 near a line). The game's turn speeds up only while it is further
 * than that from the target and its step is 0 after a room entry, so it would
 * never move: the turn would never end, and an action waiting for the camera
 * to settle (a spell cast from the menu, combat camera phase 4) waits for ever.
 * A step of 8 is the one a turn ends with. */
static void turn_needs_a_step(pc_spherical_camera* camera)
{
    if (camera->delta.distance < 8)
        camera->delta.distance = 8;
}

int pc_camera_stick_reset_target(int yaw, int* direction)
{
    yaw &= 0xFFF;
    int below = yaw & ~0x1FF;
    if (yaw == below) {
        *direction = 0;
        return yaw;
    }
    if (yaw - below < 0x100) {
        *direction = 1; /* as R1: decreasing */
        return below;
    }
    *direction = 2; /* as L1: increasing (0x1000 wraps to 0 when the turn ends) */
    return below + 0x200;
}

void pc_camera_stick_reset(void) { s.reset = 1; }

/* The first-person view ran within the last game frame or two (it calls
 * pc_camera_stick_first_person every game frame). */
static int first_person(void) { return s.fp_ticked && now() - s.fp_vsync <= 3; }

static unsigned shoulder_buttons(unsigned buttons);
unsigned pc_camera_stick_buttons(unsigned buttons)
{
    buttons = shoulder_buttons(buttons);
    if (!pc_camera_stick || !pc_camera_stick_r3)
        return buttons;
    int down = (buttons & R3_BIT) != 0;
    if (first_person()) {
        /* In the first-person view R3 is the game's (it leaves the view, as
         * Start and Cross do): no follow camera to reset there. */
        s.r3_down = down;
        return buttons;
    }
    if (down && !s.r3_down) {
        s.r3_latched = 1;
        s.r3_vsync = now();
    }
    s.r3_down = down;
    return buttons & ~R3_BIT;
}

/* The room's horizontal size bounds how far out the zoom goes (the scene's
 * triangles, captured once per room). */
static void room_limits(void)
{
    int serial = pc_scene_serial ? pc_scene_serial() : 0;
    if (serial == s.room_serial && s.room_extent > 0)
        return;
    s.room_serial = serial;
    int count = 0;
    const scene_triangle* t = pc_scene_triangle_data ? pc_scene_triangle_data(&count) : NULL;
    float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
    for (int i = 0; t && i < count; i++)
        for (int v = 0; v < 3; v++)
            for (int k = 0; k < 2; k++) {
                float x = t[i].vertex[v].position[k * 2];
                lo[k] = x < lo[k] ? x : lo[k];
                hi[k] = x > hi[k] ? x : hi[k];
            }
    s.room_extent = count ? fmaxf(hi[0] - lo[0], hi[1] - lo[1]) : 0;
}

static float zoom_max(void)
{
    float configured = pc_camera_stick_zoom_max < 1 ? 1 : pc_camera_stick_zoom_max;
    /* Out to the game's far distance plus the room's size; rooms the
     * capture does not know: the setting. */
    float room = s.room_extent > 0 ? 1 + s.room_extent / GAME_FAR : configured;
    s.room_zoom_max = room < configured ? room : configured;
    return s.room_zoom_max;
}

static float zoom_min(void)
{
    float z = pc_camera_stick_zoom_min;
    return z < 0.3f ? 0.3f : z > 1 ? 1 : z;
}

static void read_stick(float out[2])
{
    out[0] = out[1] = 0;
    float v[2];
    if (pc_window_stick && pc_window_stick(v))
        out[0] += v[0], out[1] += v[1];
    /* pc_window_stick passes all live sources through input_record.c. The
     * fallback is for standalone probes without a window/input layer. */
    if (!pc_window_stick && pc_rpc_stick && pc_rpc_stick(v))
        out[0] += v[0], out[1] += v[1];
    for (int k = 0; k < 2; k++)
        out[k] = out[k] > 1 ? 1 : out[k] < -1 ? -1 : out[k];
}

static void release_begin(void);
/* The follow camera takes over the turn the stick gave an action's view, back in the field: its yaw turns by the orbit's
 * whole units (the view drawn the same), the rest of the orbit (under a unit) and the action's zoom ease back over
 * camera_stick_action_release. Not during an L1/R1 turn (it waits for the turn's end). */
static void hand_over(pc_spherical_camera* camera)
{
    if (s.act_yaw == 0 || s.act_releasing || camera->delta.yaw)
        return;
    int units = (int)lrintf(s.act_yaw * (4096.0f / (2 * PI)));
    if (units) {
        camera->values.yaw = (camera->values.yaw + units) & 0xFFF;
        camera->delta.pitch = camera->values.yaw; /* (a room entry takes the last turn's target as its yaw) */
        s.stick_yaw = camera->values.yaw;
        s.stick_yaw_valid = 1;
        s.offset = 1;
    }
    s.act_yaw -= (float)units * (2 * PI / 4096.0f);
    s.act_handovers++;
    release_begin();
}

/* ---- the shoulder view ----
 * A plugin's closer view behind and beside Ashley (rood.follow_camera.shoulder; the optional rood.ots_camera turns it on
 * whenever it is enabled). It is two parts:
 *   - the yaw: while the plugin has it engaged and the follow camera takes input, the follow camera's own spherical yaw is
 *     the view's, so movement (relative to it), the cutaway and room entries all see it (the stick's own turn and zoom
 *     pause, L1/R1 turn nothing). The right stick orbits it freely and it stays; once the stick is idle and Ashley moves
 *     it recentres toward the plugin's aim (his facing, or toward his target) at a limited speed (shoulder_tick).
 *     On release it eases back to the yaw the player had and hands back the stick's state; the zoom was never touched.
 *   - the view drawn (pc_camera_stick_view): over the game's camera, whatever moves it (the follow camera, an action's
 *     camera), the arm is shortened by distance / the follow camera's distance, raised to the shoulder's elevation, its
 *     pivot moved beside and above the look-at, and the view aimed level ahead of it; all weighted by the eased weight. The
 *     game's own camera and matrix stay its own (the free view's machinery: pc_camera_stick_game_view).
 * Camera collision keeps the eye out of the room: a sphere (radius) cast from above Ashley (shoulder_view) to the eye
 * against every enabled room triangle, cut by the cutaway or not; the eye is pulled in along that line at once and let out
 * at let_out. Menus, the shown targeting sphere, the loot, events, the first-person view and photo mode suspend the view
 * (the weight eases out; the yaw holds) and hand the camera back to them. Not engaged: nothing here runs. */
#define SHOULDER_DEFAULTS                                                                                          \
    { .engaged = 0, .aim = 0, .side = 70, .distance = 620, .height = 40, .pitch = 12, .look_ahead = 900,               \
        .ease_in = 0.45f, .ease_out = 0.45f, .turn_speed = 150, .turn_smoothing = 0.08f, .pitch_min = -20,             \
        .pitch_max = 55, .recentre = 1.5f, .recentre_speed = 90, .recentre_arc = 120, .lag = 0.35f, .hold_aim = 0,     \
        .swap_time = 0.3f, .frame_margin = 0.75f, .radius = 40, .let_out = 900, .lift = 60, .closest = 250, .fov = 0, .fov_fixed = 0,         \
        .keep_body = 1 }
const pc_camera_shoulder pc_camera_shoulder_defaults = SHOULDER_DEFAULTS;
static pc_camera_shoulder shoulder = SHOULDER_DEFAULTS;

void pc_camera_shoulder_set(const pc_camera_shoulder* settings)
{
    shoulder = settings ? *settings : pc_camera_shoulder_defaults;
}
void pc_camera_shoulder_get(pc_camera_shoulder* out) { *out = shoulder; }
/* L3 (the game reads none) swaps the shoulder view's side while it has the camera. */
static unsigned shoulder_buttons(unsigned buttons)
{
    int l3 = (buttons & L3_BIT) != 0;
    if (s.sh_held && shoulder.engaged && !s.sh_why) {
        if (l3 && !s.sh_l3_down)
            s.sh_swapped ^= 1, s.sh_swaps++;
        buttons &= ~L3_BIT;
    }
    s.sh_l3_down = l3;
    return buttons;
}

const pc_camera_eye pc_camera_eye_defaults = { .engaged = 0, .up = 0, .forward = 12, .fov = 60, .bob = 0.35f,
    .smoothing = 0.12f, .body_lag = 0.25f, .pitch_up = 70, .pitch_down = 80, .turn_speed = 150, .radius = 12,
    .near = 4, .ease_in = 0.35f, .ease_out = 0.35f, .hide_head = 1, .head_depth = 30 };
static pc_camera_eye eye = { .engaged = 0, .up = 0, .forward = 12, .fov = 60, .bob = 0.35f, .smoothing = 0.12f,
    .body_lag = 0.25f, .pitch_up = 70, .pitch_down = 80, .turn_speed = 150, .radius = 12, .near = 4, .ease_in = 0.35f,
    .ease_out = 0.35f, .hide_head = 1, .head_depth = 30 };
void pc_camera_eye_set(const pc_camera_eye* settings) { eye = settings ? *settings : pc_camera_eye_defaults; }
void pc_camera_eye_get(pc_camera_eye* out) { *out = eye; }

extern unsigned vs_battle_execMode __attribute__((weak));
extern unsigned _cameraMode __attribute__((weak));
extern int pc_battle_event_running(void) __attribute__((weak));
extern int pc_photo_holding(void) __attribute__((weak));
extern int pc_battle_target_info(int* action, int* hidden, int* selected, int* direct) __attribute__((weak));
extern int pc_live_camera_active(void) __attribute__((weak));
#include "dev_state.h" /* pc_dev_actors (weak): Ashley's feet for the shoulder view's body check */

/* Why a host view (the shoulder's, the eye's) is suspended now (NULL: it applies): the game's state, whoever has the
 * camera. */
static const char* view_suspended(void)
{
    if ((pc_photo_holding && pc_photo_holding()) || (pc_live_camera_active && pc_live_camera_active()))
        return "free_camera"; /* photo mode, the editor's free camera */
    if (pc_battle_event_running && pc_battle_event_running())
        return "event";
    if (first_person())
        return "first_person";
    if (!&vs_battle_execMode)
        return "no_game";
    unsigned mode = vs_battle_execMode, camera = &_cameraMode ? _cameraMode : 0;
    if (mode == 1 || mode == 12 || mode == 4)
        return NULL; /* the field, the wait before it, a standalone effect */
    if (mode == 2) {
        if (camera >= 4 && camera <= 11)
            return NULL; /* an action */
        if (camera == 12)
            return "loot";
        int hidden = 0;
        if (pc_battle_target_info && pc_battle_target_info(NULL, &hidden, NULL, NULL) && hidden)
            return NULL; /* action mode's hidden selection: no sphere shown */
        return "sphere";
    }
    return "menu";
}
static const char* shoulder_suspended(void)
{
    if (!shoulder.engaged)
        return "off";
    if (eye.engaged || s.ey_w > 0)
        return "eye"; /* the eye view has the camera */
    const char* why = view_suspended();
    if (why && !strcmp(why, "menu") && vs_battle_execMode == 10)
        return NULL; /* drawing or sheathing his weapon: the view on whether it is drawn or not stays on through it */
    return why;
}
static const char* eye_suspended(void)
{
    if (!eye.engaged)
        return "off";
    const char* why = view_suspended();
    if (why && !strcmp(why, "menu") && vs_battle_execMode == 10)
        return NULL; /* drawing or sheathing his weapon (vs_battle_beginAshleyWeaponToggle): seen from his eyes too */
    return why;
}

static float wrap_units(float a) { return a - 4096.0f * floorf(a / 4096.0f); }
static float units_between(float from, float to) { return remainderf(to - from, 4096.0f); }
static float smooth01(float x) { return x <= 0 ? 0 : x >= 1 ? 1 : x * x * (3 - 2 * x); }

static void shoulder_write(pc_spherical_camera* camera)
{
    camera->values.yaw = (int)lrintf(wrap_units(s.sh_yaw)) & 0xFFF;
    camera->delta.pitch = camera->values.yaw; /* (a room entry takes the last turn's target as its yaw) */
    s.sh_written = camera->values.yaw;
}

/* tick (the follow camera's input, unlocked, not a menu): 1 when the shoulder has the yaw this frame (the stick's own
 * turn and zoom wait). */
static int shoulder_tick(pc_spherical_camera* camera, float dt, unsigned t)
{
    const char* why = shoulder_suspended();
    if (!shoulder.engaged && !s.sh_held)
        return 0;
    if (shoulder.engaged && !s.sh_held) { /* engage: keep the player's camera to hand back */
        s.sh_held = 1;
        s.sh_engages++;
        s.sh_saved_yaw = camera->values.yaw;
        s.sh_saved_offset = s.offset;
        s.sh_saved_stick_yaw = s.stick_yaw;
        s.sh_saved_stick_valid = s.stick_yaw_valid;
        s.sh_yaw = (float)camera->values.yaw;
        s.sh_written = camera->values.yaw;
        s.sh_orbit[0] = s.sh_orbit[1] = 0;
        s.sh_rate[0] = s.sh_rate[1] = 0;
        s.sh_input = t;
        s.sh_settling = 1; /* the ease in swings the view behind him (the player's camera may face anywhere) */
        s.sh_recentring = 0;
    }
    if (camera->values.yaw != s.sh_written) /* the game set the yaw (a room entry): go on from it */
        s.sh_yaw = (float)camera->values.yaw;
    camera->delta.yaw = 0; /* L1/R1 turn nothing while the shoulder has the yaw */
    s.rate = s.fraction = 0;
    if (shoulder.engaged) {
        s.sh_returning = 0;
        /* The free view an action left: its turn goes into the orbit (the view drawn the same). */
        if (s.act_yaw != 0 && !s.act_releasing) {
            int units = (int)lrintf(s.act_yaw * (4096.0f / (2 * PI)));
            s.sh_yaw += (float)units;
            s.act_yaw -= (float)units * (2 * PI / 4096.0f);
            s.act_handovers++;
            release_begin();
        }
        if (why) { /* suspended (the sphere, a menu that ticks): the yaw holds */
            shoulder_write(camera);
            return 1;
        }
        /* Ashley moving (his feet this tick against the last; held a moment over the game's still frames). */
        {
            struct pc_dev_actor f[1];
            if (pc_dev_actors && pc_dev_actors(f, 1) >= 1 && f[0].slot == 0) {
                float dx = f[0].pos[0] - s.sh_feet[0], dz = f[0].pos[2] - s.sh_feet[2];
                if (s.sh_feet_set && dx * dx + dz * dz > 1)
                    s.sh_moved_vsync = t;
                memcpy(s.sh_feet, f[0].pos, sizeof s.sh_feet);
                s.sh_feet_set = 1;
            }
        }
        int moving = s.sh_feet_set && t - s.sh_moved_vsync <= 12;
        /* The right stick orbits the view freely round the shoulder: yaw all the way round, the elevation within
         * pitch_min..pitch_max; its rate is damped over turn_smoothing. The view stays where the player leaves it. */
        float x = s.shaped[0], y = s.shaped[1];
        if (s.r3_latched) { /* R3: back behind him now */
            s.r3_latched = 0;
            s.sh_recentring = 1;
        }
        float damp = shoulder.turn_smoothing > 0.001f ? 1 - expf(-dt / shoulder.turn_smoothing) : 1;
        float speed = fmaxf(0, shoulder.turn_speed);
        s.sh_rate[0] += (-x * speed - s.sh_rate[0]) * damp; /* right turns as R1 does */
        s.sh_rate[1] += (y * speed - s.sh_rate[1]) * damp; /* down: higher, looking down */
        for (int i = 0; i < 2; i++)
            if (!x && !y && fabsf(s.sh_rate[i]) < 0.5f)
                s.sh_rate[i] = 0;
        if (x || y) {
            s.sh_input = t;
            s.sh_settling = s.sh_recentring = 0; /* never against the player's turn */
        }
        s.sh_yaw += s.sh_rate[0] * dt * (4096.0f / 360.0f);
        float lo = fminf(shoulder.pitch_min, shoulder.pitch_max) - shoulder.pitch;
        float hi = fmaxf(shoulder.pitch_min, shoulder.pitch_max) - shoulder.pitch;
        s.sh_orbit[1] = fmaxf(lo, fminf(hi, s.sh_orbit[1] + s.sh_rate[1] * dt));
        /* The recentre: behind him (or toward his target, hold_aim) once the stick has been idle `recentre` seconds
         * and he moves; not while he faces round toward the view (beyond recentre_arc: running at the camera turns
         * nothing); at most recentre_speed, eased by lag. The ease in and R3 swing behind him whatever the stick's
         * idle time. */
        float aim = shoulder.aim * (4096.0f / 360.0f), off = units_between(s.sh_yaw, aim);
        float k = shoulder.lag > 0.001f ? 1 - expf(-dt / shoulder.lag) : 1;
        if (s.sh_settling && s.sh_w >= 1 && fabsf(off) < 4)
            s.sh_settling = 0;
        if (s.sh_recentring && fabsf(off) < 4 && fabsf(s.sh_orbit[1]) < 0.5f)
            s.sh_recentring = 0;
        int idle = shoulder.recentre > 0 && (t - s.sh_input) / 59.94f >= shoulder.recentre && (moving || shoulder.hold_aim);
        if (s.sh_settling || s.sh_recentring) {
            s.sh_yaw += off * k;
            s.sh_orbit[1] *= 1 - k;
        } else if (idle && fabsf(off) <= fmaxf(0, shoulder.recentre_arc) * (4096.0f / 360.0f)) {
            float most = fmaxf(0, shoulder.recentre_speed) * dt * (4096.0f / 360.0f);
            s.sh_yaw += fmaxf(-most, fminf(most, off * k));
            float tilt = fmaxf(0, shoulder.recentre_speed) * dt;
            s.sh_orbit[1] -= fmaxf(-tilt, fminf(tilt, s.sh_orbit[1] * k));
        }
        s.sh_orbit[0] = -units_between(s.sh_yaw, aim) * (360.0f / 4096.0f); /* (the view's turn from the aim: RPC) */
        /* L3's shoulder swap, eased over swap_time (0 the plugin's side, 1 the other). */
        float swap = shoulder.swap_time > 0.001f ? dt / shoulder.swap_time : 1;
        s.sh_side = s.sh_swapped ? fminf(1, s.sh_side + swap) : fmaxf(0, s.sh_side - swap);
        shoulder_write(camera);
        return 1;
    }
    /* Released: back to the player's yaw over ease_out, then the stick's state as it was. */
    if (!s.sh_returning) {
        s.sh_returning = 1;
        s.sh_returns++;
        s.sh_return_from = s.sh_yaw;
        s.sh_return_progress = 0;
    }
    float time = shoulder.ease_out;
    s.sh_return_progress = time > 0.001f ? s.sh_return_progress + dt / time : 1;
    if (s.sh_return_progress >= 1) {
        s.sh_held = s.sh_returning = 0;
        s.sh_yaw = (float)s.sh_saved_yaw;
        shoulder_write(camera);
        s.offset = s.sh_saved_offset;
        s.stick_yaw = s.sh_saved_stick_yaw;
        s.stick_yaw_valid = s.sh_saved_stick_valid;
        s.sh_orbit[0] = s.sh_orbit[1] = 0;
        return 1;
    }
    float k = smooth01(s.sh_return_progress);
    s.sh_yaw = s.sh_return_from + units_between(s.sh_return_from, (float)s.sh_saved_yaw) * k;
    shoulder_write(camera);
    return 1;
}

/* ---- the eye view ----
 * A plugin's first-person view from Ashley's head (rood.follow_camera.eye; the optional rood.fps_camera). Like the
 * shoulder view it is two parts:
 *   - the yaw: while engaged and not suspended the follow camera's spherical yaw is the view's, so walking goes where the
 *     view looks (the game moves relative to it) and the cutaway sees it; the right stick turns it (turn_speed; pitch
 *     within pitch_up / pitch_down); standing in the field, Ashley's body turns to it over body_lag (the game's own
 *     turn, as its first-person view turns him). On release the player's yaw and stick state come back.
 *   - the view drawn (pc_camera_stick_view): the eye at the head bone (actor_native.c hands its bones each game frame:
 *     the head is the bone whose vertices stand highest, chosen once per skeleton) followed through a stabiliser
 *     (smoothing; bob the share of its motion kept about its long average), up and forward along the view, kept out of
 *     the room by the shoulder's sphere cast from his body's middle; it replaces the game's camera (an action's camera
 *     too: the eye stays on his head), eased by its weight. Its lens is fixed (fov); his head is hidden from it
 *     (hide_head); the cutaway is off in it (pc_camera_stick_cutaway). Menus, the shown targeting sphere, the loot,
 *     events, the game's own first-person view and photo mode suspend it. Not engaged: nothing here runs. */
static void eye_write(pc_spherical_camera* camera)
{
    camera->values.yaw = (int)lrintf(wrap_units(s.ey_yaw)) & 0xFFF;
    camera->delta.pitch = camera->values.yaw;
    s.ey_written = camera->values.yaw;
}
extern void vs_actors_turnActorToOverTime(int slot, unsigned short angle, int frames) __attribute__((weak));
/* tick: 1 when the eye view has the yaw this frame. `stick`: the right stick's input applies. */
static int eye_tick(pc_spherical_camera* camera, float dt, unsigned t, int stick)
{
    const char* why = eye_suspended();
    (void)t;
    if (!eye.engaged && !s.ey_held)
        return 0;
    if (eye.engaged && !s.ey_held) { /* engage: keep the player's camera to hand back */
        s.ey_held = 1;
        s.ey_engages++;
        s.ey_saved_yaw = camera->values.yaw;
        s.ey_saved_offset = s.offset;
        s.ey_yaw = (float)camera->values.yaw;
        s.ey_written = camera->values.yaw;
        s.ey_pitch = 0;
        s.ey_body_yaw = s.ey_yaw;
    }
    if (camera->values.yaw != s.ey_written) /* the game set the yaw (a room entry): go on from it */
        s.ey_yaw = (float)camera->values.yaw;
    camera->delta.yaw = 0; /* L1/R1 turn nothing */
    s.rate = s.fraction = 0;
    if (eye.engaged) {
        s.ey_returning = 0;
        if (!why && stick) {
            float rate = fmaxf(0, eye.turn_speed) * dt, x = s.shaped[0], y = s.shaped[1];
            s.ey_yaw -= x * rate * (4096.0f / 360.0f); /* right turns right, as R1 does */
            s.ey_pitch = fmaxf(-fmaxf(0, eye.pitch_up), fminf(fmaxf(0, eye.pitch_down), s.ey_pitch + y * rate));
        }
        if (s.r3_latched) { /* R3: level again */
            s.r3_latched = 0;
            s.ey_pitch = 0;
        }
        /* Standing in the field: his body turns to the view (the game's turn, as its own first-person view turns him). */
        if (!why && &vs_battle_execMode && vs_battle_execMode == 1 && vs_actors_turnActorToOverTime) {
            int still = fabsf(s.ey_feet[0] - s.ey_last_feet[0]) + fabsf(s.ey_feet[2] - s.ey_last_feet[2]) < 0.5f;
            float k = eye.body_lag > 0.001f ? 1 - expf(-dt / eye.body_lag) : 1;
            s.ey_body_yaw += units_between(s.ey_body_yaw, s.ey_yaw) * k;
            if (still && fabsf(units_between(s.ey_body_yaw, s.ey_yaw)) < 2048) {
                vs_actors_turnActorToOverTime(0, (unsigned short)((int)lrintf(wrap_units(s.ey_body_yaw)) & 0xFFF), 0);
                s.ey_turns++;
            }
        } else
            s.ey_body_yaw = s.ey_yaw;
        eye_write(camera);
        return 1;
    }
    /* Released: back to the player's yaw over ease_out. */
    if (!s.ey_returning) {
        s.ey_returning = 1;
        s.ey_returns++;
        s.ey_return_from = s.ey_yaw;
        s.ey_return_progress = 0;
    }
    float time = eye.ease_out;
    s.ey_return_progress = time > 0.001f ? s.ey_return_progress + dt / time : 1;
    if (s.ey_return_progress >= 1) {
        s.ey_held = s.ey_returning = 0;
        s.ey_yaw = (float)s.ey_saved_yaw;
        eye_write(camera);
        s.offset = s.ey_saved_offset;
        return 1;
    }
    s.ey_yaw = s.ey_return_from + units_between(s.ey_return_from, (float)s.ey_saved_yaw) * smooth01(s.ey_return_progress);
    eye_write(camera);
    return 1;
}

static void tick(pc_spherical_camera* camera, int locked, int menu)
{
    unsigned t = now();
    unsigned gap = s.ticked ? t - s.last_tick : 2;
    s.ticked = 1;
    s.last_tick = t;
    s.locked = locked;
    s.ticks++;
    float dt = (gap < 1 ? 1 : gap > 8 ? 2 : gap) / 59.94f;
    read_stick(s.stick);
    float x = pc_camera_stick_shape(s.stick[0], pc_camera_stick_deadzone, pc_camera_stick_curve);
    float y = pc_camera_stick_shape(s.stick[1], pc_camera_stick_deadzone, pc_camera_stick_curve);
    if (pc_camera_stick_invert_x)
        x = -x;
    if (pc_camera_stick_invert_y)
        y = -y;
    if (!pc_camera_stick || locked) {
        s.rate = s.fraction = 0;
        s.shaped[0] = s.shaped[1] = 0;
        if (!locked && !menu && (eye.engaged || s.ey_held)) { /* the eye view looks round with the stick whatever its setting */
            s.shaped[0] = x, s.shaped[1] = y;
            eye_tick(camera, dt, t, 1);
            return;
        }
        if (!locked && !menu)
            shoulder_tick(camera, dt, t); /* (the shoulder's yaw without the stick's orbit) */
        return;
    }
    if (!s.last_input)
        s.last_input = t;
    s.shaped[0] = x, s.shaped[1] = y;
    if (x || y)
        s.last_input = t;
    if (menu && (s.sh_held || s.ey_held))
        return; /* the shoulder or the eye holds the yaw: the menus' stick waits for the field */
    if (!menu && eye_tick(camera, dt, t, 1))
        return;
    if (!menu && shoulder_tick(camera, dt, t))
        return;

    /* The free view an action left (pc_camera_stick_view): the follow camera takes its turn over. */
    if (!menu)
        hand_over(camera);

    /* R3, or the idle timer: back to the 45-degree grid and zoom 1. */
    if (s.r3_latched) {
        s.r3_latched = 0;
        if (t - s.r3_vsync <= 10)
            s.reset = 1;
    }
    if (pc_camera_stick_idle_reset > 0 && s.offset && !x && !y
        && (t - s.last_input) / 59.94f >= pc_camera_stick_idle_reset)
        s.reset = 1;
    if (s.reset && !menu) { /* (in a menu no L1/R1 animation runs: the reset waits for the field) */
        s.reset = 0;
        s.offset = 0;
        s.resets++;
        s.zoom = 1;
        s.rate = s.fraction = 0;
        int direction;
        int target = pc_camera_stick_reset_target(camera->values.yaw, &direction);
        if (direction && camera->delta.yaw == 0) {
            /* The game's own L1/R1 animation turns there (from a multiple of
             * 8: pc_camera_stick_turn). */
            camera->values.yaw &= 0xFF8;
            camera->delta.yaw = direction;
            camera->delta.pitch = target;
            turn_needs_a_step(camera);
        }
        return;
    }

    /* Yaw: continuous, between L1/R1 turns. Right turns as R1 does. */
    if (camera->delta.yaw == 0) {
        float target = -x * pc_camera_stick_speed * (4096.0f / 360.0f);
        float k = dt / 0.06f;
        s.rate += (target - s.rate) * (k > 1 ? 1 : k);
        if (!x && fabsf(s.rate) < 4)
            s.rate = 0;
        s.fraction += s.rate * dt;
        int step = (int)s.fraction;
        if (step) {
            s.fraction -= (float)step;
            camera->values.yaw = (camera->values.yaw + step) & 0xFFF;
            s.stick_yaw = camera->values.yaw;
            s.stick_yaw_valid = 1;
            /* A room entry takes the last turn's target as its yaw. */
            camera->delta.pitch = camera->values.yaw;
            s.offset = 1;
            s.turns++;
        }
    } else {
        s.rate = s.fraction = 0;
    }

    /* Zoom: stick down zooms out, within this room's limits. */
    room_limits();
    float z = s.zoom;
    if (pc_camera_stick_zoom && y) {
        z *= exp2f(y * pc_camera_stick_zoom_speed * dt);
        s.offset = 1;
    }
    float lo = zoom_min(), hi = zoom_max();
    s.zoom = z < lo ? lo : z > hi ? hi : z;
}

void pc_camera_stick_tick(void* spherical, int locked) { tick(spherical, locked, 0); }

const char* pc_camera_stick_context(int field_mode, int camera_mode, int current_menu)
{
    int m = current_menu & 0x3F;
    switch (field_mode) {
    case 5: /* the Triangle menu (and a loot list the RPC opens) */
        return m < 16 ? menu_names[m] : NULL; /* (0x1F closing, 0x3F closed) */
    case 2:
        return camera_mode == 12 ? "loot" : NULL; /* the drops after a fight (vs_items_openPendingEnemyLoot) */
    case 9:
        return camera_mode == 3 ? "chest" : NULL; /* framed on a chest, its loot or its key's message */
    case 6:
        return "shortcut"; /* the L2 shortcut cross */
    case 11:
        return "message"; /* a message at something examined (vs_field_beginObjectInteractionWait) */
    }
    return NULL;
}

int pc_camera_stick_menu_known(const char* name, int length)
{
    for (int i = 0; i < 16; i++)
        if ((int)strlen(menu_names[i]) == length && !strncmp(menu_names[i], name, (size_t)length))
            return 1;
    for (size_t i = 0; i < sizeof other_names / sizeof *other_names; i++)
        if ((int)strlen(other_names[i]) == length && !strncmp(other_names[i], name, (size_t)length))
            return 1;
    return 0;
}

int pc_camera_stick_menus_set(const char* list)
{
    char out[sizeof pc_camera_stick_menus] = "";
    int unknown = 0;
    size_t used = 0;
    for (const char* p = list; p && *p;) {
        while (*p == ' ' || *p == '\t' || *p == ',')
            ++p;
        int n = 0;
        while (p[n] && p[n] != ' ' && p[n] != '\t' && p[n] != ',' && p[n] != '\n' && p[n] != '\r')
            ++n;
        if (!n)
            break;
        if (!pc_camera_stick_menu_known(p, n) && !(n == 4 && !strncmp(p, "none", 4)))
            ++unknown, fprintf(stderr, "[camera_stick] camera_stick_menus: unknown menu '%.*s'\n", n, p);
        else if (!(n == 4 && !strncmp(p, "none", 4)) && used + (size_t)n + 2 < sizeof out)
            used += (size_t)snprintf(out + used, sizeof out - used, "%s%.*s", used ? " " : "", n, p);
        p += n;
    }
    snprintf(pc_camera_stick_menus, sizeof pc_camera_stick_menus, "%s", out);
    return unknown;
}

int pc_camera_stick_menu_listed(const char* name)
{
    size_t n = name ? strlen(name) : 0;
    for (const char* p = pc_camera_stick_menus; n && (p = strstr(p, name)); p += n)
        if ((p == pc_camera_stick_menus || p[-1] == ' ') && (p[n] == 0 || p[n] == ' '))
            return 1;
    return 0;
}

int pc_camera_stick_menu(void* spherical, int field_mode, int camera_mode, int current_menu)
{
    pc_spherical_camera* camera = spherical;
    /* The menus' field modes (5 the Triangle menu and its screens, 6 the L2 shortcut cross, 11 a message), whichever of their screens
     * or closing steps: the game is in a menu, not holding the camera. The zoom stays where the stick put it through them: the
     * closing frames tick nothing, and the first placement after them must not find the stick idle (pc_camera_stick_place). */
    if (field_mode == 5 || field_mode == 6 || field_mode == 11)
        s.menu_seen = now();
    const char* name = pc_camera_stick_context(field_mode, camera_mode, current_menu);
    if (name && !strcmp(name, "command") && pc_ui_shell_camera_context && pc_ui_shell_camera_context())
        name = pc_ui_shell_camera_context();
    s.menu_context = name;
    s.menu_allowed = name && pc_camera_stick_menu_listed(name);
    if (!s.menu_allowed || !pc_camera_stick)
        return 0;
    int yaw = camera->values.yaw;
    float zoom = s.zoom;
    s.menu_ticks++;
    s.menu_vsync = now();
    tick(camera, 0, 1);
    /* Placed again (the same placement the field makes) when the stick moved
     * the yaw or the zoom, or the zoom still eases there; else the game's
     * camera stays exactly as it was. */
    if (camera->values.yaw == yaw && s.zoom == zoom && s.zoom_applied == s.zoom)
        return 0;
    s.menu_places++;
    return 1;
}

void pc_camera_stick_turn(void* spherical)
{
    pc_spherical_camera* camera = spherical;
    if (!(camera->values.yaw & 0x1FF))
        return; /* on a line: the game's own turn, exactly */
    turn_needs_a_step(camera);
    /* The game aims R1 at (yaw - 0x200) & ~0x1FF: from between two lines
     * that is the second line down. Only for a yaw the stick set. */
    if (!s.stick_yaw_valid || camera->values.yaw != s.stick_yaw)
        return;
    if (camera->delta.yaw == 1)
        camera->delta.pitch = camera->values.yaw & ~0x1FF;
    /* The turn steps in multiples of 8 and ends with yaw &= 0xE00, which
     * rounds an overshoot below the line down to the line before it: start
     * on a multiple of 8, as the game's own yaws are. */
    camera->values.yaw &= ~7;
}

void pc_camera_stick_first_person(int* yaw, int* pitch)
{
    unsigned t = now();
    unsigned gap = t - s.fp_vsync;
    if (!s.fp_ticked || gap > 8) { /* entering the view: no carry from before */
        s.fp_fraction[0] = s.fp_fraction[1] = 0;
        gap = 2;
    }
    s.fp_ticked = 1;
    s.fp_vsync = t;
    float dt = (gap < 1 ? 1 : gap) / 59.94f;
    float v[2];
    read_stick(v);
    /* The follow camera's dead zone, curve and speed; not its inversions
     * (turning and zooming): right looks right, down looks down. */
    float rate = pc_camera_stick_speed * (4096.0f / 360.0f) * dt;
    s.fp_fraction[0] += pc_camera_stick_shape(v[0], pc_camera_stick_deadzone, pc_camera_stick_curve) * rate;
    s.fp_fraction[1] += pc_camera_stick_shape(v[1], pc_camera_stick_deadzone, pc_camera_stick_curve) * rate;
    *yaw = (int)s.fp_fraction[0];
    *pitch = (int)s.fp_fraction[1];
    s.fp_fraction[0] -= (float)*yaw;
    s.fp_fraction[1] -= (float)*pitch;
    s.fp_yaw = *yaw, s.fp_pitch = *pitch;
    if (*yaw || *pitch)
        s.fp_looks++;
}

/* Room triangles the camera may not pass beyond: drawn under this frame's
 * facing mask (the cutaway walls are not drawn, so passing them shows
 * nothing wrong), not disabled (0x1100) and not the alternate set. */
static int solid(const scene_triangle* t, unsigned facing)
{
    unsigned flags = t->flags;
    if (flags & 0x9100)
        return 0;
    return (facing >> 16) || !((flags ^ 255) & facing & 255);
}

/* The nearest room surface along the arm beyond `from`, -1 when none. */
static float arm_hit(const float origin[3], const float direction[3], float from, float to)
{
    int count = 0;
    const scene_triangle* t = pc_scene_triangle_data ? pc_scene_triangle_data(&count) : NULL;
    unsigned facing = pc_scene_facing ? pc_scene_facing() : 0x10000;
    float best = -1;
    for (int i = 0; t && i < count; i++) {
        if (!solid(&t[i], facing))
            continue;
        float hit = pc_camera_stick_ray_triangle(origin, direction, t[i].vertex[0].position,
            t[i].vertex[1].position, t[i].vertex[2].position, from, best > 0 ? best : to);
        if (hit > 0)
            best = hit;
    }
    return best;
}

/* Whether the stick's zoom holds the follow camera (else it eases back to the game's distance: a scripted camera's hold).
 * The stick holds it while it ticks unlocked (or a menu runs), and through a fight's action: field mode 2 (the sphere,
 * the strike, its effects, a kill's fall, the loot) and mode 12 (the wait before the field) are the player's own fight,
 * though the game locks the turn input (camera modes 4 and 11) or runs no tick at all there (modes 5-10, 12). Before,
 * they counted as a hold: the zoom eased to 1 at the action's close (camera mode 11) and back in the field, the view
 * passing well beyond the player's own distance and bouncing back (camera_return_smoke: 922 -> 1509 -> 922 units at
 * zoom 0.6, a kill's 1539 held through the fall). */
extern unsigned vs_battle_execMode __attribute__((weak));
static int zoom_holds(unsigned t)
{
    if (!pc_camera_stick || !s.ticked)
        return 0;
    if (&vs_battle_execMode && (vs_battle_execMode == 2 || vs_battle_execMode == 12)) {
        s.fight_seen = t;
        return 1;
    }
    /* The stick's last tick, the last frame of a menu or of a fight (the field's first frames place before they tick); a
     * lock the fight left (its last tick's, camera mode 11) is not one. */
    unsigned held = s.menu_seen > s.last_tick ? s.menu_seen : s.last_tick;
    held = s.fight_seen > held ? s.fight_seen : held;
    int locked = s.locked && s.last_tick > s.fight_seen;
    return !locked && t - held <= ACTIVE_VSYNCS;
}

void pc_camera_stick_place(void* spherical_values, const int* look_at)
{
    pc_spherical_values* values = spherical_values;
    unsigned t = now();
    unsigned gap = s.placed ? t - s.last_place : 0;
    s.placed = 1;
    s.last_place = t;
    float dt = (gap > 4 ? 4 : gap) / 59.94f;
    float target = zoom_holds(t) ? s.zoom : 1;
    float k = dt / 0.1f;
    s.zoom_applied += (target - s.zoom_applied) * (k > 1 ? 1 : k);
    if (fabsf(s.zoom_applied - target) < 0.002f)
        s.zoom_applied = target;
    s.game_distance = values->distance;
    s.desired = (float)values->distance;
    s.hit = -1;
    if (s.zoom_applied == 1) {
        /* The game's own camera, untouched. */
        s.arm = 0;
        s.placed_distance = values->distance;
        s.placed_pitch = values->pitch;
        s.placed_yaw = values->yaw;
        return;
    }
    float zoom = s.zoom_applied;
    float desired = values->distance * zoom;
    /* Slightly steeper zoomed out, flatter zoomed in (pitch < 0: above). */
    float lo = zoom_min(), hi = s.room_zoom_max > 1 ? s.room_zoom_max : 1.5f;
    float u = zoom >= 1 ? (zoom - 1) / (hi > 1.001f ? hi - 1 : 1) : -(1 - zoom) / (1 - lo > 0.001f ? 1 - lo : 1);
    u = u > 1 ? 1 : u < -1 ? -1 : u;
    int pitch = values->pitch - (int)lrintf(u * pc_camera_stick_zoom_pitch * (4096.0f / 360.0f));
    if (pitch < -896)
        pitch = -896;
    if (pitch > 0)
        pitch = 0;
    values->pitch = pitch;

    /* Spring arm: beyond the game's own distance, stop short of the first
     * solid room surface; pull in at once, let out gradually. */
    float placed = desired;
    float base = (float)values->distance;
    if (pc_camera_stick_collision && desired > base) {
        float yaw = values->yaw * (2 * PI / 4096), p = pitch * (2 * PI / 4096);
        float d[3] = { sinf(yaw), tanf(p), cosf(yaw) };
        float n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (int i = 0; i < 3; i++)
            d[i] /= n;
        float o[3] = { look_at[0] / 4096.0f, look_at[1] / 4096.0f, look_at[2] / 4096.0f };
        const float margin = 64;
        s.hit = arm_hit(o, d, base, desired + margin);
        float limit = s.hit > 0 ? fmaxf(base, s.hit - margin) : desired;
        if (s.arm <= 0 || limit < s.arm)
            s.arm = limit;
        else
            s.arm = fminf(limit, s.arm + 1500 * dt);
        placed = fminf(desired, s.arm);
    } else {
        s.arm = desired;
    }
    s.desired = desired;
    values->distance = (int)lrintf(placed);
    s.placed_distance = values->distance;
    s.placed_pitch = values->pitch;
    s.placed_yaw = values->yaw;
}

/* ---- the free view during an action ----
 * During an action (field mode 2 with camera modes 4-11: an attack, a chain, a defence, a break art, a spell, an item, the
 * enemies' alike; mode 4, a standalone effect) the game holds its camera and reads no turn input (CAMERA_INPUT_LOCKED): the
 * stick then turns and zooms the view drawn instead. Every view the game builds then (vs_render_buildCameraViewMatrix: the
 * battle's placement and the effect scripts' cameras) is orbited about its own look-at and its arm scaled, pulled in before
 * the room surfaces drawn; the game's camera values and the matrix the game reads (pc_camera_stick_game_view) stay its own.
 * The cutaway walls, the MPD view triggers and the sky's scroll take the free view's yaw (pc_camera_stick_view_yaw).
 * When the action ends the field's first tick hands the turn to the follow camera (hand_over): the view goes on from where the
 * stick left it. Where no field tick comes (a cutscene, a menu, the loot after a fight) the view eases back to the game's over
 * camera_stick_action_release; a cut of the game's own camera is a cut of the view too (the orbit is about its look-at). With
 * the stick untouched the orbit is 0 and the zoom 1: nothing changes. */
#define HANDOVER_WAIT 16 /* vsyncs after an action the orbit waits for the field's tick before it eases back */

static void release_begin(void)
{
    s.act_releasing = 1;
    s.act_from_yaw = s.act_yaw;
    s.act_from_zoom = s.act_zoom;
    s.act_progress = 0;
    s.act_releases++;
}

static float action_zoom_limit(int high)
{
    float lo = pc_camera_stick_action_zoom_min, hi = pc_camera_stick_action_zoom_max;
    lo = lo < 0.3f ? 0.3f : lo > 1 ? 1 : lo;
    hi = hi < 1 ? 1 : hi > 4 ? 4 : hi;
    return high ? hi : lo;
}

static void action_step(int action, unsigned t)
{
    unsigned gap = s.act_seen ? t - s.act_vsync : 1;
    s.act_seen = 1;
    s.act_vsync = t;
    float dt = (gap < 1 ? 1 : gap > 8 ? 2 : gap) / 59.94f;
    if (action)
        s.act_last = t;
    if (action && pc_camera_stick) {
        if (s.r3_latched) { /* R3: back to the game's view */
            s.r3_latched = 0;
            if (s.act_yaw != 0 || s.act_zoom != 1)
                release_begin();
        }
        float v[2];
        read_stick(v);
        float x = pc_camera_stick_shape(v[0], pc_camera_stick_deadzone, pc_camera_stick_curve);
        float y = pc_camera_stick_shape(v[1], pc_camera_stick_deadzone, pc_camera_stick_curve);
        if (pc_camera_stick_invert_x)
            x = -x;
        if (pc_camera_stick_invert_y)
            y = -y;
        if (x || (y && pc_camera_stick_zoom))
            s.act_releasing = 0; /* the stick takes the view again */
        if (!s.act_releasing) {
            /* Right turns as the follow camera's stick does (its yaw falls). */
            s.act_yaw = remainderf(s.act_yaw - x * pc_camera_stick_action_speed * (PI / 180) * dt, 2 * PI);
            if (pc_camera_stick_zoom && y) {
                float z = s.act_zoom * exp2f(y * pc_camera_stick_zoom_speed * dt), lo = action_zoom_limit(0),
                      hi = action_zoom_limit(1);
                s.act_zoom = z < lo ? lo : z > hi ? hi : z;
            }
            s.act_steps++;
            return;
        }
    } else if (!s.act_releasing && (s.act_yaw != 0 || s.act_zoom != 1)
        && (!pc_camera_stick || t - s.act_last > HANDOVER_WAIT || s.act_yaw == 0)) {
        release_begin(); /* no field tick takes it over (or only the zoom is left) */
    }
    if (s.act_releasing) {
        float time = pc_camera_stick_action_release;
        s.act_progress = time > 0.001f ? s.act_progress + dt / time : 1;
        if (s.act_progress >= 1) {
            s.act_yaw = 0, s.act_zoom = 1, s.act_releasing = 0;
        } else {
            float k = 0.5f - 0.5f * cosf(s.act_progress * PI); /* eased in and out */
            s.act_yaw = s.act_from_yaw * (1 - k);
            s.act_zoom = s.act_from_zoom + (1 - s.act_from_zoom) * k;
        }
    }
}

/* Room triangles the free view's arm may not pass: the groups drawn in the last frame (under its own cutaway) that the
 * game's mask keeps. A group the mask cuts that is drawn is a wall piece out of the way (gameplay_walls.c): once the eye
 * passes behind it, it is in the way and cut, as the game camera's walls are. */
extern int pc_room_drawn_groups(unsigned char* out, int max, unsigned* facing) __attribute__((weak));
static float free_arm_hit(const float origin[3], const float direction[3], float from, float to)
{
    static unsigned char drawn[4096];
    unsigned facing;
    int groups = pc_room_drawn_groups ? pc_room_drawn_groups(drawn, 4096, &facing) : 0;
    int count = 0;
    const scene_triangle* t = pc_scene_triangle_data ? pc_scene_triangle_data(&count) : NULL;
    float best = -1;
    for (int i = 0; t && i < count; i++) {
        unsigned g = t[i].group;
        if ((t[i].flags & 0x9100) || (int)g >= groups || !drawn[g])
            continue;
        if (!(facing >> 16) && ((t[i].flags ^ 255) & facing & 255)) /* the mask cuts it */
            continue;
        float hit = pc_camera_stick_ray_triangle(origin, direction, t[i].vertex[0].position, t[i].vertex[1].position,
            t[i].vertex[2].position, from, best > 0 ? best : to);
        if (hit > 0)
            best = hit;
    }
    return best;
}

/* The orbit's eye (VECTOR, 20.12, before the arm) about `look_at` from the game's `position`, as doubles. */
static void orbit_eye(const int* position, const int* look_at, float yaw, float zoom, double out[3])
{
    double dx = (double)position[0] - look_at[0], dy = (double)position[1] - look_at[1], dz = (double)position[2] - look_at[2];
    double c = cos(yaw), sn = sin(yaw);
    out[0] = look_at[0] + (dx * c + dz * sn) * zoom;
    out[1] = look_at[1] + dy * zoom;
    out[2] = look_at[2] + (dz * c - dx * sn) * zoom;
}

/* ---- the view's border against the room's built geometry ----
 * Past the room's own triangles there is nothing drawn (the clear colour): an orbit that would show more of that than the
 * game's own view does is not taken. Samples on the view's border (corners and two more along each side, inset by
 * camera_stick_action_edge_inset) are cast from the eye against the groups drawn last frame; one that meets no triangle
 * sees past the room. A room with a sky behind it (the tiled background) shows the sky there: no limit. */
extern int vs_main_projectionDistance __attribute__((weak));
extern unsigned char vs_field_isTiledBackgroundEnabled __attribute__((weak));
extern void* vs_field_loadedBackgroundLayout __attribute__((weak));
extern int pc_view_n(void) __attribute__((weak));
#define EDGE_SAMPLES 12
static int has_sky(void)
{
    return &vs_field_isTiledBackgroundEnabled && &vs_field_loadedBackgroundLayout && vs_field_isTiledBackgroundEnabled
        && vs_field_loadedBackgroundLayout;
}
static int past_room(const double eye[3], const int* look_at)
{
    double f[3] = { (look_at[0] - eye[0]) / 4096, (look_at[1] - eye[1]) / 4096, (look_at[2] - eye[2]) / 4096 };
    double n = sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (n < 1)
        return 0;
    for (int i = 0; i < 3; i++)
        f[i] /= n;
    /* right = forward x down (the game's y is down), up = right x forward */
    double r[3] = { -f[2], 0, f[0] };
    double rn = sqrt(r[0] * r[0] + r[2] * r[2]);
    if (rn < 1e-6)
        return 0;
    r[0] /= rn, r[2] /= rn;
    double u[3] = { r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0] };
    /* The lens drawn (the lens below): the projection distance, the screen 320 x 224 (wider by the narrowing) and the x stretch 4608/4096. */
    double h = &vs_main_projectionDistance && vs_main_projectionDistance > 0 ? pc_camera_lens_h(vs_main_projectionDistance) : 512;
    double k = pc_view_n ? (4096.0 - pc_view_n()) / 4096.0 : 1;
    double inset = pc_camera_stick_action_edge_inset < 0.5f ? 0.5f : pc_camera_stick_action_edge_inset > 1 ? 1 : pc_camera_stick_action_edge_inset;
    double tx = 160 / (k > 0.1 ? k : 1) / (h * 1.125) * inset, ty = 112 / h * inset;
    static const signed char at[EDGE_SAMPLES][2] = { { -2, -2 }, { 2, -2 }, { -2, 2 }, { 2, 2 }, { -1, -2 }, { 1, -2 }, { -1, 2 },
        { 1, 2 }, { -2, -1 }, { -2, 1 }, { 2, -1 }, { 2, 1 } };
    float o[3] = { (float)(eye[0] / 4096), (float)(eye[1] / 4096), (float)(eye[2] / 4096) };
    int past = 0;
    for (int i = 0; i < EDGE_SAMPLES; i++) {
        double sx = at[i][0] * 0.5 * tx, sy = at[i][1] * 0.5 * ty, d[3];
        for (int a = 0; a < 3; a++)
            d[a] = f[a] + r[a] * sx + u[a] * sy;
        double dn = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        float dir[3] = { (float)(d[0] / dn), (float)(d[1] / dn), (float)(d[2] / dn) };
        if (free_arm_hit(o, dir, 1, 65536) < 0)
            past++;
    }
    return past;
}
/* After the vsync's step: an orbit that sees past the room more than the game's view does goes back to the last one; one the
 * game's camera has since carried past it eases back toward the game's view. */
static void hold_to_room(const int* position, const int* look_at, float yaw, float zoom, float dt)
{
    s.act_edge = s.act_edge_game = 0;
    if (s.act_releasing || (s.act_yaw == 0 && s.act_zoom == 1) || has_sky() || !pc_scene_triangle_data)
        return;
    double eye[3], game[3] = { position[0], position[1], position[2] };
    s.act_edge_game = past_room(game, look_at);
    int allowed = s.act_edge_game + (pc_camera_stick_action_edge_slack < 0 ? 0 : pc_camera_stick_action_edge_slack);
    orbit_eye(position, look_at, s.act_yaw, s.act_zoom, eye);
    s.act_edge = past_room(eye, look_at);
    if (s.act_edge <= allowed)
        return;
    s.act_edge_holds++;
    if (yaw != s.act_yaw || zoom != s.act_zoom) {
        s.act_yaw = yaw, s.act_zoom = zoom;
        orbit_eye(position, look_at, yaw, zoom, eye);
        s.act_edge = past_room(eye, look_at);
        if (s.act_edge <= allowed)
            return;
    }
    /* Back toward the game's view at a quarter of the orbit's speed (the view keeps moving as smoothly as the game's camera). */
    float turn = pc_camera_stick_action_speed * 0.25f * (PI / 180) * dt;
    s.act_yaw = fabsf(s.act_yaw) <= turn ? 0 : s.act_yaw - copysignf(turn, s.act_yaw);
    float zoom_step = s.act_zoom * (exp2f(0.25f * pc_camera_stick_zoom_speed * dt) - 1);
    s.act_zoom = fabsf(s.act_zoom - 1) <= zoom_step ? 1 : s.act_zoom + copysignf(zoom_step, 1 - s.act_zoom);
}

/* ---- the shoulder view drawn ---- */
/* Camera collision: the nearest enabled room triangle (any group: cut walls too) along origin + t * direction, t in
 * (from, to]; -1 when none. */
static float room_hit(const float origin[3], const float direction[3], float from, float to)
{
    int count = 0;
    const scene_triangle* t = pc_scene_triangle_data ? pc_scene_triangle_data(&count) : NULL;
    float best = -1;
    for (int i = 0; t && i < count; i++) {
        if (t[i].flags & 0x9100) /* disabled, the void's shells, the alternate set */
            continue;
        float hit = pc_camera_stick_ray_triangle(origin, direction, t[i].vertex[0].position, t[i].vertex[1].position,
            t[i].vertex[2].position, from, best > 0 ? best : to);
        if (hit > 0)
            best = hit;
    }
    return best;
}

/* How far from `pivot` toward `eye` (world units) a sphere of `radius` can go: rays to the eye and to four points
 * `radius` about it (a cone from the pivot), each hit stopping `radius` short. */
static float sphere_reach(const float pivot[3], const float eye[3], float radius)
{
    float d[3] = { eye[0] - pivot[0], eye[1] - pivot[1], eye[2] - pivot[2] };
    float length = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (length < 1)
        return length;
    float u[3] = { d[0] / length, d[1] / length, d[2] / length };
    /* Two axes across the line: level, and the one across both. */
    float a[3] = { -u[2], 0, u[0] }, an = sqrtf(a[0] * a[0] + a[2] * a[2]);
    if (an < 1e-4f)
        a[0] = 1, a[2] = 0, an = 1;
    a[0] /= an, a[2] /= an;
    float b[3] = { u[1] * a[2] - u[2] * a[1], u[2] * a[0] - u[0] * a[2], u[0] * a[1] - u[1] * a[0] };
    static const float at[5][2] = { { 0, 0 }, { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    float reach = length;
    for (int i = 0; i < 5; i++) {
        float q[3], dir[3];
        for (int k = 0; k < 3; k++)
            q[k] = eye[k] + (a[k] * at[i][0] + b[k] * at[i][1]) * radius - pivot[k];
        float ql = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
        for (int k = 0; k < 3; k++)
            dir[k] = q[k] / ql;
        float hit = room_hit(pivot, dir, 1, ql + radius);
        if (hit > 0) {
            float along = hit * (length / ql) - radius; /* back on the line to the eye */
            reach = fminf(reach, along);
        }
    }
    return reach < 0 ? 0 : reach;
}

/* Ashley's body as occlusion.c looks at it (its rays: his middle, head, knees and sides; HEIGHT 150, BODY 28): 0 when
 * there is no Ashley. `side` is the view's level right. */
#define BODY_HEIGHT 150.0f
#define BODY_HALF 28.0f
#define LIFT_STEPS 7
#define FIELD_LOOK_AT 90.0f /* the follow camera's look-at above Ashley's feet in the field (y up) */
static int body_points(float out[5][3], const float side[3])
{
    struct pc_dev_actor a[1];
    if (!pc_dev_actors || pc_dev_actors(a, 1) < 1 || a[0].slot != 0)
        return 0;
    for (int r = 0; r < 5; r++)
        for (int k = 0; k < 3; k++)
            out[r][k] = a[0].pos[k];
    out[0][1] -= BODY_HEIGHT * 0.5f; /* the middle (y is down) */
    out[1][1] -= BODY_HEIGHT * 0.9f; /* the head */
    out[2][1] -= BODY_HEIGHT * 0.25f; /* the knees */
    for (int k = 0; k < 3; k++) {
        out[3][k] = out[0][k] + side[k] * BODY_HALF;
        out[4][k] = out[0][k] - side[k] * BODY_HALF;
    }
    out[3][1] = out[4][1] = out[0][1];
    return 1;
}
/* Whether every one of the body's points is seen from `eye` (no room surface before its last stretch, as occlusion.c's
 * rays skip). */
static int body_seen(const float eye[3], float body[5][3])
{
    for (int r = 0; r < 5; r++) {
        float d[3] = { body[r][0] - eye[0], body[r][1] - eye[1], body[r][2] - eye[2] };
        float n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), skip = BODY_HALF * 1.5f;
        if (n <= skip + 16)
            continue;
        for (int k = 0; k < 3; k++)
            d[k] /= n;
        if (room_hit(eye, d, 16, n - skip) > 0)
            return 0;
    }
    return 1;
}

/* Once per vsync: the weight eases toward 1 while the view applies, toward 0 when suspended or released. */
static void shoulder_step(unsigned t)
{
    unsigned gap = s.sh_seen ? t - s.sh_vsync : 1;
    s.sh_seen = 1;
    s.sh_vsync = t;
    float dt = (gap < 1 ? 1 : gap > 8 ? 2 : gap) / 59.94f;
    s.sh_why = shoulder_suspended();
    float target = s.sh_why ? 0 : 1;
    float time = target > s.sh_w ? shoulder.ease_in : shoulder.ease_out;
    float step = time > 0.001f ? dt / time : 1;
    s.sh_w = target > s.sh_w ? fminf(target, s.sh_w + step) : fmaxf(target, s.sh_w - step);
    s.sh_weight = smooth01(s.sh_w);
    if (s.sh_weight == 0)
        s.sh_arm_set = 0, s.sh_lift = 0; /* (no arm yet: 0 is an arm pulled all the way in) */
}

/* The view drawn over the game's camera (position, look_at: VECTOR, 20.12): 1 when moved. */
static int shoulder_view(int* position, int* look_at, unsigned t)
{
    s.sh_drawn = 0;
    float w = s.sh_weight;
    if (w <= 0)
        return 0;
    float L[3] = { look_at[0] / 4096.0f, look_at[1] / 4096.0f, look_at[2] / 4096.0f };
    float d[3] = { position[0] / 4096.0f - L[0], position[1] / 4096.0f - L[1], position[2] / 4096.0f - L[2] };
    float flat = sqrtf(d[0] * d[0] + d[2] * d[2]), length = sqrtf(flat * flat + d[1] * d[1]);
    if (length < 1)
        return 0;
    /* In the field the rig hangs from Ashley, not the game's look-at: that stops at the room's camera bounds (zone 9
     * room 18: 186 units short of him near its east wall, Ashley out of the frame) and follows him up a step late. The
     * look-at is his place at the game's own height above his feet; an action's camera keeps its own (the targeting
     * sphere before it has eased the view out). */
    {
        struct pc_dev_actor a[1];
        int field = &vs_battle_execMode && (vs_battle_execMode == 1 || vs_battle_execMode == 12) && pc_dev_actors
            && pc_dev_actors(a, 1) >= 1 && a[0].slot == 0;
        s.sh_shift[0] = field ? a[0].pos[0] - L[0] : 0;
        s.sh_shift[1] = field ? a[0].pos[1] - FIELD_LOOK_AT - L[1] : 0;
        s.sh_shift[2] = field ? a[0].pos[2] - L[2] : 0;
    }
    for (int i = 0; i < 3; i++)
        L[i] += s.sh_shift[i] * w;
    float hx, hz;
    if (flat > 1e-3f) {
        hx = d[0] / flat, hz = d[2] / flat;
    } else {
        float yaw = (float)s.placed_yaw * (2 * PI / 4096);
        hx = sinf(yaw), hz = cosf(yaw);
    }
    /* The arm: shortened by distance / the follow camera's, raised to the shoulder's elevation (y is down). */
    float elevation = atan2f(-d[1], flat);
    float follow = s.placed_distance > 0 ? (float)s.placed_distance : length;
    float ratio = length / follow;
    ratio = ratio < 0.25f ? 0.25f : ratio > 4 ? 4 : ratio;
    float arm = length + w * (shoulder.distance * ratio - length);
    float raise = (shoulder.pitch + s.sh_orbit[1]) - 33.75f; /* the follow camera's own elevation (pitch -384) */
    float e = elevation + w * raise * (PI / 180);
    e = e < -1.0f ? -1.0f : e > 1.45f ? 1.45f : e;
    /* The shoulder point: beside (screen right is +side) and above the look-at. */
    float right[3] = { -hz, 0, hx };
    float pivot[3], eye[3], target[3];
    for (int k = 0; k < 3; k++)
        pivot[k] = L[k] + right[k] * shoulder.side * (1 - 2 * smooth01(s.sh_side)) * w;
    pivot[1] -= shoulder.height * w;
    /* The arm's collision is cast from above the look-at by the shoulder's height (origin), not from the look-at: that
     * is at Ashley's hips, below a step's riser or a raised block's edge right behind him, and a cast from there met that
     * face whatever the lift (zone 9 room 18: a 128-high riser 60 units behind him held the eye 30 units from his hips).
     * The eye is pulled in along the line to the origin, so Ashley (below the origin) keeps his place in the frame,
     * the view's direction unchanged. The origin itself is reached from the look-at, or from Ashley's middle where the
     * look-at is below it: the game's look-at follows him up a step late, and meanwhile is inside the step (zone 9 room
     * 18, sheathed: every cast from it met the step's top from inside, the eye held at the look-at). */
    float base[3] = { L[0], L[1], L[2] };
    {
        struct pc_dev_actor a[1];
        if (pc_dev_actors && pc_dev_actors(a, 1) >= 1 && a[0].slot == 0)
            base[1] = fminf(base[1], a[0].pos[1] - BODY_HEIGHT * 0.5f); /* (y is down) */
    }
    float origin[3] = { base[0], base[1] - shoulder.height * w, base[2] };
    {
        float reach = sphere_reach(base, origin, fmaxf(0, shoulder.radius));
        float rise = fabsf(origin[1] - base[1]);
        if (rise > 1e-3f && reach < rise)
            origin[1] = base[1] + (origin[1] - base[1]) * (reach / rise);
    }
    /* Collision lift: where a surface cuts the arm short, or (keep_body) stands between the eye and Ashley's body (a
     * raised floor or a block between a low eye and him: occlusion would show him through it), a steeper arm (up to
     * `lift` degrees more) is eased to (over ease_in), so the view looks down over his shoulder rather than into his back
     * or at the step in front of him. The smallest lift whose arm reaches `closest` and whose eye sees all of the body is
     * taken; else the smallest that reaches `closest` (closer, Ashley fills the view: a wall right behind him); else one
     * that sees the body; else the one that reaches clearly furthest. */
    if (s.sh_lift_vsync != t) {
        unsigned gap = s.sh_lift_vsync ? t - s.sh_lift_vsync : 1;
        s.sh_lift_vsync = t;
        float best = 0, best_reach = -1, most = fmaxf(0, shoulder.lift) * (PI / 180) * w;
        int best_tier = -1, body = shoulder.keep_body && body_points(s.sh_body, right);
        s.sh_body_blocked = 0;
        for (int i = 0; i < LIFT_STEPS; i++) {
            float l = most * (float)i / (LIFT_STEPS - 1), el = fminf(1.45f, e + l), probe[3];
            probe[0] = pivot[0] + hx * cosf(el) * arm;
            probe[1] = pivot[1] - sinf(el) * arm;
            probe[2] = pivot[2] + hz * cosf(el) * arm;
            float r = sphere_reach(origin, probe, fmaxf(0, shoulder.radius)), span = 0;
            for (int k = 0; k < 3; k++)
                span += (probe[k] - origin[k]) * (probe[k] - origin[k]);
            span = sqrtf(span);
            int clear = 1;
            if (body) {
                float at[3];
                for (int k = 0; k < 3; k++)
                    at[k] = origin[k] + (probe[k] - origin[k]) * (span > 1e-3f ? fminf(1, r / span) : 1);
                clear = body_seen(at, s.sh_body);
                if (i == 0)
                    s.sh_body_blocked = !clear;
            }
            int roomy = r >= fminf(fmaxf(0, shoulder.closest), span * 0.9f), tier = roomy * 2 + clear;
            if (tier > best_tier || (tier == best_tier && !roomy && r > best_reach * 1.1f + 1))
                best = l, best_reach = r, best_tier = tier;
            if (most <= 0)
                break;
        }
        /* A wall that cuts the arm short of `closest` all at once (the arm was clear) takes the arm's lift at once
         * too: the eye is pulled in at once either way, and here not into his back. */
        if (best_tier >= 2 && best > s.sh_lift && s.sh_arm_set && s.sh_arm >= shoulder.closest) {
            float el = fminf(1.45f, e + s.sh_lift), probe[3] = { pivot[0] + hx * cosf(el) * arm,
                pivot[1] - sinf(el) * arm, pivot[2] + hz * cosf(el) * arm };
            float span = 0;
            for (int k = 0; k < 3; k++)
                span += (probe[k] - origin[k]) * (probe[k] - origin[k]);
            if (sphere_reach(origin, probe, fmaxf(0, shoulder.radius)) < fminf(shoulder.closest, sqrtf(span) * 0.9f))
                s.sh_lift = best, s.sh_pulls++;
        }
        float time = shoulder.ease_in, dt = (gap > 4 ? 4 : gap) / 59.94f;
        float k = time > 0.001f ? 1 - expf(-dt / (time * 0.5f)) : 1, step = (best - s.sh_lift) * k;
        /* An arm cut short of `closest` (Ashley filling the view) rises at least as fast as the arm lets out: the eye
         * moves let_out units a second (eased, a wall right behind him held the eye 50 units off him for a third of a
         * second). */
        if (s.sh_arm_set && s.sh_arm < shoulder.closest && best > s.sh_lift) {
            float rate = fmaxf(1, shoulder.let_out) / fmaxf(s.sh_arm, fmaxf(1, shoulder.radius)); /* radians a second */
            step = fmaxf(step, fminf(best - s.sh_lift, rate * dt));
        }
        s.sh_lift += step;
    }
    e = fminf(1.45f, e + s.sh_lift);
    eye[0] = pivot[0] + hx * cosf(e) * arm;
    eye[1] = pivot[1] - sinf(e) * arm;
    eye[2] = pivot[2] + hz * cosf(e) * arm;
    /* Aimed through the shoulder point at a point look_ahead beyond it along the arm. When collision pulls the eye in
     * (toward the origin, above Ashley) the aim moves with it: the view's direction stays, and Ashley keeps his angle
     * from its centre (aimed at the far point from the pulled-in eye, the view turned away from him: zone 9 room 18,
     * against the west wall, him 18 degrees off the centre at 90 units, out of the frame). */
    {
        float u[3] = { pivot[0] - eye[0], pivot[1] - eye[1], pivot[2] - eye[2] };
        float n = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
        for (int k = 0; k < 3; k++)
            target[k] = pivot[k] + (n > 1e-3f ? u[k] / n : 0) * shoulder.look_ahead * w;
    }

    /* Camera collision: from the origin out to the eye; pulled in at once, let out at let_out. */
    float reach = sphere_reach(origin, eye, fmaxf(0, shoulder.radius));
    float span[3] = { eye[0] - origin[0], eye[1] - origin[1], eye[2] - origin[2] };
    float wanted = sqrtf(span[0] * span[0] + span[1] * span[1] + span[2] * span[2]);
    if (!s.sh_arm_set || reach < s.sh_arm) {
        if (s.sh_arm_set && reach < wanted - 0.5f && reach < s.sh_arm - 0.5f)
            s.sh_pulls++;
        s.sh_arm = reach, s.sh_arm_set = 1;
    } else if (s.sh_arm_vsync != t) {
        s.sh_arm = fminf(reach, s.sh_arm + fmaxf(1, shoulder.let_out) * (float)(t - s.sh_arm_vsync > 4 ? 4 : t - s.sh_arm_vsync) / 59.94f);
    }
    s.sh_arm_vsync = t;
    float placed = fminf(wanted, s.sh_arm);
    s.sh_hit = reach < wanted - 0.5f ? reach : -1;
    s.sh_wanted = wanted, s.sh_placed = placed;
    if (wanted > 1e-3f)
        for (int k = 0; k < 3; k++) {
            float moved = origin[k] + span[k] * (placed / wanted);
            target[k] += moved - eye[k];
            eye[k] = moved;
        }
    /* Ashley kept in the frame: where the eye has come in close (a wall behind him) or the stick has turned it round
     * him, his middle may fall outside the game's narrow lens (26.4 degrees high) beside or below the view; the view
     * turns toward him just enough to hold him within frame_margin of its half-angles (4:3, the narrowest). */
    {
        struct pc_dev_actor a[1];
        if (pc_dev_actors && pc_dev_actors(a, 1) >= 1 && a[0].slot == 0) {
            float m[3] = { a[0].pos[0] - eye[0], a[0].pos[1] - BODY_HEIGHT * 0.5f - eye[1], a[0].pos[2] - eye[2] };
            float f[3] = { target[0] - eye[0], target[1] - eye[1], target[2] - eye[2] };
            float far = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]), mn = sqrtf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
            float half_v = (shoulder.fov > 0 ? fminf(170, shoulder.fov) : 26.4f) * (PI / 360);
            float half_h = atanf(tanf(half_v) * 4 / 3), margin = fmaxf(0.1f, fminf(1, shoulder.frame_margin));
            if (far > 1e-3f && mn > 1) {
                float lo = 0, hi = 1, best[3];
                for (int k = 0; k < 3; k++)
                    f[k] /= far, m[k] /= mn;
                for (int pass = 0; pass < 12; pass++) {
                    float k = pass ? (lo + hi) / 2 : 0, g[3];
                    for (int i = 0; i < 3; i++)
                        g[i] = f[i] + k * (m[i] - f[i]);
                    float gn = sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
                    for (int i = 0; i < 3; i++)
                        g[i] /= gn > 1e-6f ? gn : 1;
                    float r[3] = { -g[2], 0, g[0] }, rn = sqrtf(r[0] * r[0] + r[2] * r[2]);
                    r[0] /= rn > 1e-6f ? rn : 1, r[2] /= rn > 1e-6f ? rn : 1;
                    float u[3] = { r[1] * g[2] - r[2] * g[1], r[2] * g[0] - r[0] * g[2], r[0] * g[1] - r[1] * g[0] };
                    float z = m[0] * g[0] + m[1] * g[1] + m[2] * g[2];
                    float x = m[0] * r[0] + m[2] * r[2], y = m[0] * u[0] + m[1] * u[1] + m[2] * u[2];
                    int fits = z > 1e-3f && fabsf(x / z) <= tanf(half_h) * margin && fabsf(y / z) <= tanf(half_v) * margin;
                    if (fits) {
                        memcpy(best, g, sizeof best);
                        if (!pass)
                            break;
                        hi = k;
                    } else if (pass) {
                        lo = k;
                    } else {
                        best[0] = m[0], best[1] = m[1], best[2] = m[2]; /* (k = 1: on him) */
                    }
                }
                for (int i = 0; i < 3; i++)
                    target[i] = eye[i] + (f[i] + w * (best[i] - f[i])) * far;
            }
        }
    }
    /* The check (RPC: ots_camera_smoke): once a vsync, whether a room surface stands between the look-at and the
     * origin or between it and the eye. */
    if (s.sh_check_vsync != t) {
        s.sh_check_vsync = t;
        float u[3] = { span[0] / wanted, span[1] / wanted, span[2] / wanted };
        float v[3] = { origin[0] - base[0], origin[1] - base[1], origin[2] - base[2] };
        float n = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        for (int k = 0; k < 3; k++)
            v[k] /= n > 1e-3f ? n : 1;
        s.sh_inside = (placed > 1 && room_hit(origin, u, 1, placed) > 0) || (n > 1 && room_hit(base, v, 1, n) > 0);
        s.sh_checks++;
        s.sh_blocked += s.sh_inside;
    }
    for (int k = 0; k < 3; k++) {
        position[k] = (int)lrintf(eye[k] * 4096);
        look_at[k] = (int)lrintf(target[k] * 4096);
        s.sh_eye[k] = eye[k], s.sh_target[k] = target[k], s.sh_pivot[k] = pivot[k];
    }
    s.sh_drawn = 1;
    return 1;
}

/* ---- the lens ----
 * A view here may draw with its own field of view (pc_camera_shoulder fov): the projection distance the view is drawn
 * with, H, becomes 120 / tan(fov / 2) (fov the vertical angle of the game's 240 lines), weighted by the view's eased
 * weight. The game's own projection distance (vs_main_projectionDistance, SetGeomScreen's record) is game state: an
 * action's zoom changes it, and its own questions (whether the camera has centred its target) keep it
 * (vs_gte_screen_game). fov_fixed 0: the game's lens changes scale the view's (an action's zoom still zooms, relative to
 * the field's own lens, 512); 1: they are not applied. No view, or fov 0: the game's own, exactly. */
#define FIELD_LENS 512.0f /* the field's projection distance (vs_field_finishRoomLoad: 4096 / 8) */
int pc_camera_lens_h(int game_h)
{
    if (s.ey_weight > 0 && eye.fov > 0) { /* the eye view's: fixed */
        float h = 120.0f / tanf(fminf(170, eye.fov) * (PI / 180) / 2);
        return (int)lrintf((float)game_h + s.ey_weight * (h - (float)game_h));
    }
    float w = s.sh_weight;
    if (w <= 0 || shoulder.fov <= 0)
        return game_h;
    float fov = fminf(170, shoulder.fov) * (PI / 180);
    float h = 120.0f / tanf(fov / 2);
    if (!shoulder.fov_fixed)
        h *= (float)game_h / FIELD_LENS;
    return (int)lrintf((float)game_h + w * (h - (float)game_h));
}

/* ---- the eye view drawn ---- */
/* Once per vsync: the weight eases toward 1 while the eye view applies; the head's stabiliser steps. */
static void eye_step(unsigned t)
{
    unsigned gap = s.ey_seen ? t - s.ey_vsync : 1;
    s.ey_seen = 1;
    s.ey_vsync = t;
    float dt = (gap < 1 ? 1 : gap > 8 ? 2 : gap) / 59.94f;
    s.ey_why = eye_suspended();
    float target = s.ey_why || !s.ey_head_valid ? 0 : 1;
    float time = target > s.ey_w ? eye.ease_in : eye.ease_out;
    float step = time > 0.001f ? dt / time : 1;
    s.ey_w = target > s.ey_w ? fminf(target, s.ey_w + step) : fmaxf(target, s.ey_w - step);
    s.ey_weight = smooth01(s.ey_w);
    /* Ashley's feet now (the eye goes with them at display rate; the head's offset from them is the bone's). */
    struct pc_dev_actor a[1];
    memcpy(s.ey_last_feet, s.ey_feet, sizeof s.ey_feet);
    if (pc_dev_actors && pc_dev_actors(a, 1) >= 1 && a[0].slot == 0) {
        memcpy(s.ey_feet, a[0].pos, sizeof s.ey_feet);
        s.ey_facing = a[0].facing;
    }
    /* The stabiliser: the head followed over `smoothing`, its long average over a second. */
    float k = eye.smoothing > 0.001f ? 1 - expf(-dt / eye.smoothing) : 1, slow = 1 - expf(-dt / 1.0f);
    for (int i = 0; i < 3; i++) {
        s.ey_smooth[i] += (s.ey_offset[i] - s.ey_smooth[i]) * k;
        s.ey_rest[i] += (s.ey_offset[i] - s.ey_rest[i]) * slow;
    }
}

unsigned long long pc_camera_eye_pose(const float* bones, int count)
{
    if (!eye.engaged && s.ey_w <= 0 && !s.ey_head_valid)
        return 0;
    if (count < 2 || count > 64 || !pc_dev_actors)
        return 0;
    struct pc_dev_actor a[1];
    if (pc_dev_actors(a, 1) < 1 || a[0].slot != 0)
        return 0;
    /* His head: the bones whose vertices' middles stand within head_depth of the highest (y is down: his hair, head,
     * neck), chosen when his skeleton first shows (another mesh with as many bones, new equipment, keeps them: a raised
     * arm mid-swing never becomes his head). */
    if (count != s.ey_bones || !s.ey_head_mask || eye.head_depth != s.ey_mask_depth) {
        int top = -1;
        for (int b = 0; b < count; b++)
            if (!isnan(bones[b * 3]) && (top < 0 || bones[b * 3 + 1] < bones[top * 3 + 1]))
                top = b;
        if (top < 0)
            return 0;
        unsigned long long mask = 0;
        for (int b = 0; b < count; b++)
            if (!isnan(bones[b * 3]) && bones[b * 3 + 1] <= bones[top * 3 + 1] + fmaxf(0, eye.head_depth))
                mask |= 1ull << b;
        s.ey_bones = count, s.ey_head_mask = mask, s.ey_head = top, s.ey_mask_depth = eye.head_depth;
    }
    /* The head's place: the middle of those bones' middles. */
    float head[3] = { 0, 0, 0 };
    int n = 0;
    for (int b = 0; b < count; b++)
        if ((s.ey_head_mask >> b & 1) && !isnan(bones[b * 3])) {
            for (int i = 0; i < 3; i++)
                head[i] += bones[b * 3 + i];
            n++;
        }
    if (!n)
        return 0;
    int fresh = !s.ey_head_valid;
    for (int i = 0; i < 3; i++)
        s.ey_offset[i] = head[i] / (float)n - a[0].pos[i];
    if (fresh)
        for (int i = 0; i < 3; i++)
            s.ey_smooth[i] = s.ey_rest[i] = s.ey_offset[i];
    s.ey_head_valid = 1;
    s.ey_pose_vsync = now();
    if (eye.hide_head && s.ey_weight >= 0.5f) {
        s.ey_hidden_draws++;
        return s.ey_head_mask;
    }
    return 0;
}

int pc_camera_stick_cutaway(void) { return pc_camera_eye_drawn() ? 0 : 1; }
int pc_camera_eye_drawn(void) { return s.ey_weight >= 0.5f; }

/* room_render.c: the room's nearest ordering-table bucket (a quarter of the view depth) while the eye view is drawn: its
 * own near plane, nearer than the game's. */
int pc_camera_stick_near_bucket(int game_bucket)
{
    if (!pc_camera_eye_drawn() || eye.near <= 0)
        return game_bucket;
    int b = (int)(eye.near / 4);
    return b < game_bucket ? b : game_bucket;
}

/* The view drawn over the game's camera: 1 when moved. */
static int eye_view(int* position, int* look_at)
{
    s.ey_drawn = 0;
    float w = s.ey_weight;
    if (w <= 0 || !s.ey_head_valid)
        return 0;
    float yaw = wrap_units(s.ey_yaw) * (2 * PI / 4096), pitch = s.ey_pitch * (PI / 180);
    float f[3] = { -sinf(yaw), 0, -cosf(yaw) }; /* the view's level forward (the follow camera's arm is behind) */
    float bob = fmaxf(0, fminf(1, eye.bob)), head[3];
    for (int i = 0; i < 3; i++)
        head[i] = s.ey_feet[i] + s.ey_rest[i] + (s.ey_smooth[i] - s.ey_rest[i]) * bob;
    float e[3] = { head[0] + f[0] * eye.forward, head[1] - eye.up, head[2] + f[2] * eye.forward };
    /* Collision: a sphere from his body's middle to the eye. */
    float middle[3] = { s.ey_feet[0], s.ey_feet[1] - BODY_HEIGHT * 0.5f, s.ey_feet[2] };
    float span[3] = { e[0] - middle[0], e[1] - middle[1], e[2] - middle[2] };
    float wanted = sqrtf(span[0] * span[0] + span[1] * span[1] + span[2] * span[2]);
    float reach = sphere_reach(middle, e, fmaxf(0, eye.radius));
    s.ey_reach = reach, s.ey_wanted = wanted;
    if (wanted > 1e-3f && reach < wanted)
        for (int i = 0; i < 3; i++)
            e[i] = middle[i] + span[i] * (reach / wanted);
    float d[3] = { f[0] * cosf(pitch), sinf(pitch), f[2] * cosf(pitch) }; /* y is down: + pitch looks down */
    float target[3] = { e[0] + d[0] * 1024, e[1] + d[1] * 1024, e[2] + d[2] * 1024 };
    if (wanted > 1) { /* the check (fps_camera_smoke): whether a room surface stands between his middle and the eye */
        float u[3] = { span[0] / wanted, span[1] / wanted, span[2] / wanted };
        float placed = fminf(wanted, reach);
        s.ey_inside = placed > 2 && room_hit(middle, u, 1, placed) > 0;
        s.ey_checks++;
        s.ey_blocked += s.ey_inside;
    }
    for (int k = 0; k < 3; k++) {
        float gp = position[k] / 4096.0f, gl = look_at[k] / 4096.0f;
        position[k] = (int)lrintf((gp + w * (e[k] - gp)) * 4096);
        look_at[k] = (int)lrintf((gl + w * (target[k] - gl)) * 4096);
        s.ey_eye[k] = e[k], s.ey_target[k] = target[k];
    }
    s.ey_drawn = 1;
    return 1;
}

int pc_camera_eye_json(char* out, int size)
{
    const pc_camera_eye* c = &eye;
    unsigned t = now();
    return snprintf(out, (size_t)size,
        "{\"engaged\":%d,\"up\":%g,\"forward\":%g,\"fov\":%g,\"bob\":%g,\"smoothing\":%g,\"body_lag\":%g,"
        "\"pitch_up\":%g,\"pitch_down\":%g,\"turn_speed\":%g,\"radius\":%g,\"near\":%g,\"ease_in\":%g,"
        "\"ease_out\":%g,\"hide_head\":%d,\"head_depth\":%g,\"head_bones\":%u,\"head_mask\":%llu,\"weight\":%g,\"suspended\":%s%s%s,\"held\":%d,\"returning\":%d,"
        "\"yaw\":%g,\"pitch\":%g,\"saved_yaw\":%d,\"head_bone\":%d,\"head_valid\":%d,\"head\":[%g,%g,%g],"
        "\"feet\":[%g,%g,%g],\"drawn\":%d,\"eye\":[%g,%g,%g],\"target\":[%g,%g,%g],\"reach\":%g,\"wanted\":%g,"
        "\"checks\":%d,\"blocked\":%d,\"inside\":%d,\"hidden_draws\":%d,\"turns\":%d,\"engages\":%d,"
        "\"returns\":%d,\"cutaway\":%d,\"near_bucket\":%d,\"vsyncs_since_pose\":%u,\"facing\":%d,\"view_from_facing\":%g}",
        c->engaged, c->up, c->forward, c->fov, c->bob, c->smoothing, c->body_lag, c->pitch_up, c->pitch_down,
        c->turn_speed, c->radius, c->near, c->ease_in, c->ease_out, c->hide_head, c->head_depth,
        (unsigned)__builtin_popcountll(s.ey_head_mask), s.ey_head_mask, s.ey_weight, s.ey_why ? "\"" : "",
        s.ey_why ? s.ey_why : "null", s.ey_why ? "\"" : "", s.ey_held, s.ey_returning, wrap_units(s.ey_yaw), s.ey_pitch,
        s.ey_saved_yaw, s.ey_head, s.ey_head_valid, s.ey_feet[0] + s.ey_offset[0], s.ey_feet[1] + s.ey_offset[1],
        s.ey_feet[2] + s.ey_offset[2], s.ey_feet[0], s.ey_feet[1], s.ey_feet[2], s.ey_drawn, s.ey_eye[0], s.ey_eye[1],
        s.ey_eye[2], s.ey_target[0], s.ey_target[1], s.ey_target[2], s.ey_reach, s.ey_wanted, s.ey_checks,
        s.ey_blocked, s.ey_inside, s.ey_hidden_draws, s.ey_turns, s.ey_engages, s.ey_returns, pc_camera_stick_cutaway(),
        pc_camera_stick_near_bucket(8), s.ey_pose_vsync ? t - s.ey_pose_vsync : 0, s.ey_facing,
        units_between((float)s.ey_facing, wrap_units(s.ey_yaw)) * (360.0f / 4096));
}

int pc_camera_stick_view(int action, int* position, int* look_at)
{
    unsigned t = now();
    if ((eye.engaged || s.ey_w > 0) && (!s.ey_seen || t != s.ey_vsync))
        eye_step(t);
    if (s.ey_weight > 0) { /* the eye view replaces the game's camera (an action's too): no shoulder, no free view */
        if (s.sh_w > 0 && (!s.sh_seen || t != s.sh_vsync))
            shoulder_step(t);
        s.sh_drawn = s.act_drawn = 0;
        return eye_view(position, look_at);
    }
    if ((shoulder.engaged || s.sh_w > 0) && (!s.sh_seen || t != s.sh_vsync))
        shoulder_step(t);
    int moved = shoulder_view(position, look_at, t);
    if (!s.act_seen || t != s.act_vsync) {
        float yaw = s.act_yaw, zoom = s.act_zoom;
        unsigned gap = s.act_seen ? t - s.act_vsync : 1;
        action_step(action, t);
        if (action)
            hold_to_room(position, look_at, yaw, zoom, (gap < 1 ? 1 : gap > 8 ? 2 : gap) / 59.94f);
    }
    s.act_drawn = 0;
    /* Back at the game's view, the arm (pulled in before a surface) still lets out to its length. */
    int settled = s.act_yaw == 0 && s.act_zoom == 1;
    if (settled && (s.act_arm <= 0 || s.act_arm >= 1)) {
        s.act_arm = 0;
        return moved;
    }
    double dx = (double)position[0] - look_at[0], dy = (double)position[1] - look_at[1],
           dz = (double)position[2] - look_at[2];
    /* The yaw sense of vs_battle_syncCameraAnglesFromPosition (atan2 of x over z): the orbit adds act_yaw to it. */
    double c = cos(s.act_yaw), sn = sin(s.act_yaw);
    double d[3] = { (dx * c + dz * sn) * s.act_zoom, dy * s.act_zoom, (dz * c - dx * sn) * s.act_zoom };
    double length = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / 4096;
    double placed = length;
    s.act_hit = -1;
    if (pc_camera_stick_collision && length > 1) {
        float o[3] = { look_at[0] / 4096.0f, look_at[1] / 4096.0f, look_at[2] / 4096.0f };
        float dir[3] = { (float)(d[0] / 4096 / length), (float)(d[1] / 4096 / length), (float)(d[2] / 4096 / length) };
        const float margin = 48;
        s.act_hit = settled ? -1 : free_arm_hit(o, dir, 64, (float)length + margin);
        /* The arm as a share of its length (the game's own arm changes under it): in at once, out gradually. */
        float limit = s.act_hit > 0 ? fmaxf(0.25f, (s.act_hit - margin) / (float)length) : 1;
        limit = limit > 1 ? 1 : limit;
        if (s.act_arm <= 0 || limit < s.act_arm)
            s.act_arm = limit;
        else if (s.act_arm_vsync != t)
            s.act_arm = fminf(limit, s.act_arm + 1500 / (float)length * (float)(t - s.act_arm_vsync > 4 ? 4 : t - s.act_arm_vsync) / 59.94f);
        s.act_arm_vsync = t;
        placed = length * s.act_arm;
    } else {
        s.act_arm = 1;
    }
    double scale = length > 0 ? placed / length : 1;
    for (int k = 0; k < 3; k++)
        position[k] = look_at[k] + (int)lrint(d[k] * scale);
    s.act_drawn = 1;
    return 1;
}

/* The game's own view matrix of the last build that drew the free view (the game composes with it: its reads of the view,
 * the actors' poses), and the matrix drawn then (the free view); NULL otherwise. */
typedef struct {
    short m[3][3];
    short pad;
    int t[3];
} view_matrix;
static view_matrix game_view, drawn_view;
static int game_view_valid;
void pc_camera_stick_keep_game_view(const void* game, const void* drawn)
{
    game_view_valid = game != NULL && drawn != NULL;
    if (game_view_valid) {
        memcpy(&game_view, game, sizeof game_view);
        memcpy(&drawn_view, drawn, sizeof drawn_view);
    }
}
const void* pc_camera_stick_game_view(void) { return game_view_valid ? &game_view : NULL; }
const void* pc_camera_stick_drawn_view(void) { return game_view_valid ? &drawn_view : NULL; }
int pc_camera_stick_free_view(void) { return game_view_valid; }
/* A matrix composed on the game's view (the actors' bones) taken to the view drawn: the drawn rotation times the game's
 * inverse, through the cameras' translations. 0 (out untouched) unless the free view is drawn and `current` (the view in
 * force) is the drawn one: while the actors are posed the game's own is in force, and its screen places are its own. */
int pc_camera_stick_to_drawn(const void* in, void* out, const void* current)
{
    if (!game_view_valid || memcmp(current, &drawn_view, sizeof drawn_view))
        return 0;
    const view_matrix* a = in;
    view_matrix* b = out;
    double g[3][3], inv[3][3], map[3][3];
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            g[r][c] = game_view.m[r][c] / 4096.0;
    double det = g[0][0] * (g[1][1] * g[2][2] - g[1][2] * g[2][1]) - g[0][1] * (g[1][0] * g[2][2] - g[1][2] * g[2][0])
               + g[0][2] * (g[1][0] * g[2][1] - g[1][1] * g[2][0]);
    if (fabs(det) < 1e-12)
        return 0;
    inv[0][0] = (g[1][1] * g[2][2] - g[1][2] * g[2][1]) / det, inv[0][1] = (g[0][2] * g[2][1] - g[0][1] * g[2][2]) / det;
    inv[0][2] = (g[0][1] * g[1][2] - g[0][2] * g[1][1]) / det, inv[1][0] = (g[1][2] * g[2][0] - g[1][0] * g[2][2]) / det;
    inv[1][1] = (g[0][0] * g[2][2] - g[0][2] * g[2][0]) / det, inv[1][2] = (g[0][2] * g[1][0] - g[0][0] * g[1][2]) / det;
    inv[2][0] = (g[1][0] * g[2][1] - g[1][1] * g[2][0]) / det, inv[2][1] = (g[0][1] * g[2][0] - g[0][0] * g[2][1]) / det;
    inv[2][2] = (g[0][0] * g[1][1] - g[0][1] * g[1][0]) / det;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) {
            map[r][c] = 0;
            for (int k = 0; k < 3; k++)
                map[r][c] += drawn_view.m[r][k] / 4096.0 * inv[k][c];
        }
    view_matrix o;
    memset(&o, 0, sizeof o);
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            double sum = 0;
            for (int k = 0; k < 3; k++)
                sum += map[r][k] * a->m[k][c];
            o.m[r][c] = (short)lrint(fmax(-32768.0, fmin(32767.0, sum)));
        }
        double t = drawn_view.t[r];
        for (int k = 0; k < 3; k++)
            t += map[r][k] * ((double)a->t[k] - game_view.t[k]);
        o.t[r] = (int)lrint(t);
    }
    *b = o;
    return 1;
}
int pc_camera_stick_view_yaw(void) { return game_view_valid ? (int)lrintf(s.act_yaw * (4096.0f / (2 * PI))) : 0; }

int pc_camera_stick_json(char* out, int size)
{
    unsigned t = now();
    int active = zoom_holds(t);
    return snprintf(out, (size_t)size,
        "{\"enabled\":%d,\"speed\":%g,\"deadzone\":%g,\"curve\":%g,\"invert_x\":%d,\"invert_y\":%d,"
        "\"zoom\":%d,\"zoom_speed\":%g,\"zoom_min\":%g,\"zoom_max\":%g,\"zoom_pitch\":%g,\"collision\":%d,"
        "\"r3_reset\":%d,\"idle_reset\":%g,\"keys\":%d,"
        "\"active\":%d,\"locked\":%d,\"stick\":[%g,%g],\"shaped\":[%g,%g],\"rate\":%g,"
        "\"zoom_target\":%g,\"zoom_applied\":%g,\"room_zoom_max\":%g,\"room_extent\":%g,"
        "\"game_distance\":%d,\"desired\":%g,\"hit\":%g,\"arm\":%g,\"distance\":%d,\"pitch\":%d,\"yaw\":%d,"
        "\"offset\":%d,\"ticks\":%d,\"turns\":%d,\"resets\":%d,\"vsyncs_since_tick\":%u,\"stick_yaw\":%d,"
        "\"first_person\":%d,\"fp_looks\":%d,\"fp_step\":[%d,%d],\"menus\":\"%s\",\"menu\":%s%s%s,"
        "\"menu_allowed\":%d,\"menu_ticks\":%d,\"menu_places\":%d,\"vsyncs_since_menu\":%u,"
        "\"action_speed\":%g,\"action_zoom_min\":%g,\"action_zoom_max\":%g,\"action_release\":%g,"
        "\"action_edge_inset\":%g,\"action_edge_slack\":%d,"
        "\"action\":{\"yaw\":%g,\"zoom\":%g,\"drawn\":%d,\"releasing\":%d,\"arm\":%g,\"hit\":%g,\"handovers\":%d,"
        "\"releases\":%d,\"steps\":%d,\"vsyncs_since_action\":%u,\"edge\":%d,\"edge_game\":%d,\"edge_holds\":%d}}",
        pc_camera_stick, pc_camera_stick_speed, pc_camera_stick_deadzone, pc_camera_stick_curve,
        pc_camera_stick_invert_x, pc_camera_stick_invert_y, pc_camera_stick_zoom, pc_camera_stick_zoom_speed,
        pc_camera_stick_zoom_min, pc_camera_stick_zoom_max, pc_camera_stick_zoom_pitch, pc_camera_stick_collision,
        pc_camera_stick_r3, pc_camera_stick_idle_reset, pc_camera_stick_keys, active, s.locked, s.stick[0],
        s.stick[1], s.shaped[0], s.shaped[1], s.rate, s.zoom, s.zoom_applied, s.room_zoom_max, s.room_extent,
        s.game_distance, s.desired, s.hit, s.arm, s.placed_distance, s.placed_pitch, s.placed_yaw, s.offset,
        s.ticks, s.turns, s.resets, s.ticked ? t - s.last_tick : 0, s.stick_yaw_valid ? s.stick_yaw : -1,
        first_person(), s.fp_looks, s.fp_yaw, s.fp_pitch, pc_camera_stick_menus, s.menu_context ? "\"" : "",
        s.menu_context ? s.menu_context : "null", s.menu_context ? "\"" : "", s.menu_allowed, s.menu_ticks,
        s.menu_places, s.menu_ticks ? t - s.menu_vsync : 0, pc_camera_stick_action_speed,
        pc_camera_stick_action_zoom_min, pc_camera_stick_action_zoom_max, pc_camera_stick_action_release,
        pc_camera_stick_action_edge_inset, pc_camera_stick_action_edge_slack, s.act_yaw * (180 / PI), s.act_zoom, s.act_drawn, s.act_releasing, s.act_arm, s.act_hit, s.act_handovers,
        s.act_releases, s.act_steps, s.act_last ? t - s.act_last : 0, s.act_edge, s.act_edge_game, s.act_edge_holds);
}

int pc_camera_shoulder_json(char* out, int size)
{
    const pc_camera_shoulder* c = &shoulder;
    unsigned t = now();
    vs_gte_screen game = { 0 }, drawn = { 0 };
    if (vs_gte_screen_game && vs_gte_screen_current)
        game = vs_gte_screen_game(), drawn = vs_gte_screen_current();
    return snprintf(out, (size_t)size,
        "{\"engaged\":%d,\"aim\":%g,\"side\":%g,\"distance\":%g,\"height\":%g,\"pitch\":%g,\"look_ahead\":%g,"
        "\"ease_in\":%g,\"ease_out\":%g,\"turn_speed\":%g,\"turn_smoothing\":%g,\"pitch_min\":%g,\"pitch_max\":%g,"
        "\"recentre\":%g,\"recentre_speed\":%g,\"recentre_arc\":%g,\"lag\":%g,\"hold_aim\":%d,\"swap_time\":%g,\"frame_margin\":%g,"
        "\"swapped\":%d,\"swaps\":%d,\"side_now\":%g,\"moving\":%d,\"recentring\":%d,\"settling\":%d,\"radius\":%g,"
        "\"let_out\":%g,\"lift\":%g,\"closest\":%g,\"lifted\":%g,\"weight\":%g,\"linear\":%g,\"suspended\":%s%s%s,\"held\":%d,\"returning\":%d,\"yaw\":%g,"
        "\"saved_yaw\":%d,\"orbit\":[%g,%g],\"drawn\":%d,\"arm\":%g,\"wanted\":%g,\"placed\":%g,\"hit\":%g,"
        "\"pulls\":%d,\"checks\":%d,\"blocked\":%d,\"inside\":%d,\"engages\":%d,\"returns\":%d,\"eye\":[%g,%g,%g],\"target\":[%g,%g,%g],\"pivot\":[%g,%g,%g],"
        "\"shift\":[%g,%g,%g],\"keep_body\":%d,\"body_blocked\":%d,\"fov\":%g,\"fov_fixed\":%d,\"lens\":{\"game\":%d,\"drawn\":%d},\"vsyncs_since_step\":%u}",
        c->engaged, c->aim, c->side, c->distance, c->height, c->pitch, c->look_ahead, c->ease_in, c->ease_out, c->turn_speed,
        c->turn_smoothing, c->pitch_min, c->pitch_max, c->recentre, c->recentre_speed, c->recentre_arc, c->lag, c->hold_aim,
        c->swap_time, c->frame_margin, s.sh_swapped, s.sh_swaps, c->side * (1 - 2 * smooth01(s.sh_side)),
        s.sh_feet_set && t - s.sh_moved_vsync <= 12, s.sh_recentring, s.sh_settling, c->radius, c->let_out, c->lift, c->closest, s.sh_lift * (180 / PI), s.sh_weight, s.sh_w, s.sh_why ? "\"" : "",
        s.sh_why ? s.sh_why : "null", s.sh_why ? "\"" : "", s.sh_held, s.sh_returning, wrap_units(s.sh_yaw),
        s.sh_saved_yaw, s.sh_orbit[0], s.sh_orbit[1], s.sh_drawn, s.sh_arm, s.sh_wanted, s.sh_placed, s.sh_hit,
        s.sh_pulls, s.sh_checks, s.sh_blocked, s.sh_inside, s.sh_engages, s.sh_returns, s.sh_eye[0], s.sh_eye[1], s.sh_eye[2], s.sh_target[0], s.sh_target[1],
        s.sh_target[2], s.sh_pivot[0], s.sh_pivot[1], s.sh_pivot[2], s.sh_shift[0], s.sh_shift[1], s.sh_shift[2],
        c->keep_body, s.sh_body_blocked, c->fov, c->fov_fixed, game.h, drawn.h,
        s.sh_seen ? t - s.sh_vsync : 0);
}
