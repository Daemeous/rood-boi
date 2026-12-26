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
 * entries and scripted cameras keep their own distances. The zoom holds
 * wherever the game places the follow camera (the field, menus, chests,
 * messages, a door's fade, a fight's action and loot) and in its resets and
 * the events' returns to it (vs_battle_initialiseCameraFromSpherical:
 * pc_camera_stick_frame); only while an event's own camera owns the view
 * (event_owned) does it ease back to 1 (zoom_holds). With the stick untouched
 * and the zoom at 1 nothing changes: the game runs exactly as the original.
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
#include "game_clock.h" /* game time: pc_clock_seconds_f */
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
#define R3_BIT (1u << 10)
#define PI 3.14159265358979f

static struct {
    unsigned last_tick, last_place, last_input, r3_vsync;
    int ticked, placed, r3_down, r3_latched, reset, offset, locked;
    float rate, fraction; /* yaw: smoothed units per second, sub-unit carry */
    float zoom, zoom_applied, arm; /* the stick's zoom; the zoom placed; spring arm distance */
    /* An event's camera frame to frame (event_track): the last one read, the vsync, whether
     * it changed the view in a step since the eye last looked (and how many times). The last read is kept whether the
     * script had commanded the camera yet or not (the view a first command moves on from). */
    pc_event_camera ev_prev;
    unsigned ev_vsync;
    int ev_seen, ev_prev_read, ev_prev_owned, ev_step, ev_steps;
    int ev_caught[2][3]; /* the view the event caught (pc_camera_stick_event_caught; world units) */
    int arm_yaw, arm_pitch, arm_look[3], arm_dir; /* the view the arm was last stepped along (arm_dir: one is known) */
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

unsigned pc_camera_stick_buttons(unsigned buttons)
{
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
extern int pc_photo_holding(void) __attribute__((weak));
extern int pc_battle_target_info(int* action, int* hidden, int* selected, int* direct) __attribute__((weak));
extern int pc_live_camera_active(void) __attribute__((weak));
#include "dev_state.h" /* pc_dev_actors (weak): Ashley's feet for the eye view */

/* Who owns the camera (one detector for the zoom and the eye view): an event's own camera, once its script has given it
 * a command (BATTLE pc_battle_event_camera_state `commanded`: a move under way or done, a cut, a lens, a roll, a
 * shake; read from the game's event camera block, so a save state or a rewind carries it and it holds from the very
 * command, at any display rate), while its script runs in field mode 3 (not its follow camera's mode 1), through a
 * chain to the next event file too. A script that never moves the camera (a room's entry script, a fight's rewards, a
 * message) leaves the view to the follow camera. */
extern int pc_battle_event_camera_state(pc_event_camera* out) __attribute__((weak));
static int event_read(pc_event_camera* e)
{
    if (!pc_battle_event_camera_state || !&vs_battle_execMode || vs_battle_execMode != 3 || (&_cameraMode && _cameraMode == 1))
        return 0;
    return pc_battle_event_camera_state(e);
}
static int event_owned(void)
{
    pc_event_camera e;
    return event_read(&e) && e.commanded;
}

/* Once a vsync (pc_camera_stick_view): whether the event's camera changed the view in a step this frame, not carried
 * by a move (a glide, an orbit, a follow: they ease the eye view out): it took the view without a move, a point jumped
 * (a set), a move began somewhere else than the point was (a set and a move in the same script frame: the orbit
 * return's, opcode 1 then 2), the origin, a lens, a roll or a screen scale set at once, a shake started. The eye view
 * then goes at once (eye_step): eased, the view would glide from his head through the room to the event's shot. */
#define EVENT_JUMP 24 /* world units a frame */
/* BATTLE vs_event_startEventCamera: the game's view (eye, look-at; 20.12) as an event catches it. Host state: a save
 * state taken mid-event comes after that event's first frame, the only one that reads it. */
void pc_camera_stick_event_caught(const int* eye, const int* look)
{
    for (int k = 0; k < 3; k++) {
        s.ev_caught[0][k] = eye[k] >> 12;
        s.ev_caught[1][k] = look[k] >> 12;
    }
}

static float event_gap(const int* a, const int* b)
{
    float d = 0;
    for (int k = 0; k < 3; k++)
        d += (float)(a[k] - b[k]) * (float)(a[k] - b[k]);
    return sqrtf(d);
}
static void event_track(unsigned t)
{
    if (s.ev_seen && t == s.ev_vsync)
        return;
    int consecutive = s.ev_seen && t - s.ev_vsync <= 2;
    s.ev_seen = 1;
    s.ev_vsync = t;
    pc_event_camera e;
    int read = event_read(&e), owned = read && e.commanded;
    /* The view before this frame: the last read's (the event's, commanded or not), else the view the event caught. */
    int known = s.ev_prev_read && consecutive;
    const int* was_eye = known ? s.ev_prev.eye : s.ev_caught[0];
    const int* was_look = known ? s.ev_prev.look : s.ev_caught[1];
    if (owned) {
        const pc_event_camera* p = &s.ev_prev;
        int began = e.moving && !(s.ev_prev_owned && consecutive && p->moving);
        int step = began && fmaxf(event_gap(e.eye_from, was_eye), event_gap(e.look_from, was_look)) > EVENT_JUMP;
        if (!s.ev_prev_owned || !consecutive)
            step |= !e.moving;
        else
            step |= (!e.moving && !p->moving && fmaxf(event_gap(e.eye, p->eye), event_gap(e.look, p->look)) > EVENT_JUMP)
                || e.origin != p->origin
                || (e.projection != p->projection && !e.projection_frames && !p->projection_frames)
                || (e.roll != p->roll && !e.roll_frames && !p->roll_frames)
                || (e.screen_roll != p->screen_roll && !e.screen_roll_frames && !p->screen_roll_frames)
                || ((e.scale[0] != p->scale[0] || e.scale[1] != p->scale[1]) && !e.scale_frames && !p->scale_frames)
                || (e.shakes && !p->shakes);
        if (step) {
            s.ev_step = 1;
            s.ev_steps++;
        }
    }
    if (read)
        s.ev_prev = e;
    s.ev_prev_read = read;
    s.ev_prev_owned = owned;
}

/* Why a host view (the eye's) is suspended now (NULL: it applies): the game's state, whoever has the
 * camera. */
static const char* view_suspended(void)
{
    if ((pc_photo_holding && pc_photo_holding()) || (pc_live_camera_active && pc_live_camera_active()))
        return "free_camera"; /* photo mode, the editor's free camera */
    if (event_owned())
        return "event"; /* an event's own camera has the view */
    if (first_person())
        return "first_person";
    if (!&vs_battle_execMode)
        return "no_game";
    unsigned mode = vs_battle_execMode, camera = &_cameraMode ? _cameraMode : 0;
    if (mode == 1 || mode == 12 || mode == 4 || mode == 3)
        return NULL; /* the field, the wait before it, a standalone effect, an event that leaves the camera alone */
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

/* ---- the eye view ----
 * A plugin's first-person view from Ashley's head (rood.follow_camera.eye; the optional rood.fps_camera). It is two
 * parts:
 *   - the yaw: while engaged and not suspended the follow camera's spherical yaw is the view's, so walking goes where the
 *     view looks (the game moves relative to it) and the cutaway sees it; the right stick turns it (turn_speed; pitch
 *     within pitch_up / pitch_down); standing in the field, Ashley's body turns to it over body_lag (the game's own
 *     turn, as its first-person view turns him). On release the player's yaw and stick state come back.
 *   - the view drawn (pc_camera_stick_view): the eye at the head bone (actor_native.c hands its bones each game frame:
 *     the head is the bone whose vertices stand highest, chosen once per skeleton) followed through a stabiliser
 *     (smoothing; bob the share of its motion kept about its long average), up and forward along the view, kept out of
 *     the room by a sphere cast from his body's middle; it replaces the game's camera (an action's camera
 *     too: the eye stays on his head), eased by its weight. Its lens is fixed (fov); his head is hidden from it
 *     (hide_head); the cutaway is off in it (pc_camera_stick_cutaway). Menus, the shown targeting sphere, the loot,
 *     an event whose own camera has the view (event_owned: a script that leaves the camera alone keeps the eye), the
 *     game's own first-person view and photo mode suspend it. Not engaged: nothing here runs. */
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
    float dt = pc_clock_seconds_f((float)(gap < 1 ? 1 : gap > 8 ? 2 : gap));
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
        return;
    }
    if (!s.last_input)
        s.last_input = t;
    s.shaped[0] = x, s.shaped[1] = y;
    if (x || y)
        s.last_input = t;
    if (menu && s.ey_held)
        return; /* the eye holds the yaw: the menus' stick waits for the field */
    if (!menu && eye_tick(camera, dt, t, 1))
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
        && pc_clock_seconds_f((float)(t - s.last_input)) >= pc_camera_stick_idle_reset)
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
    float dt = pc_clock_seconds_f((float)(gap < 1 ? 1 : gap));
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

/* Whether the stick's zoom applies to the follow camera's placements: always, unless an event's own camera owns the view
 * (event_owned; the zoom then eases to 1, though nothing places the follow camera while it does). The menus, a chest, a
 * message, drawing the weapon, a door's fade and a room's load, a fight's action and its loot all keep the player's zoom:
 * before, a stretch of more than 8 vsyncs without the stick's tick counted as a scripted camera, and the view pulled out to
 * the game's distance and back (a chest: twice). */
static int zoom_holds(void) { return pc_camera_stick && !event_owned(); }

/* The stick's zoom on the follow camera's values: the distance scaled by `zoom`, the pitch a little steeper zoomed out
 * (flatter in), and beyond the game's own distance the arm stopped short of the first solid room surface. `arm` is the
 * spring arm, pulled in at once and let out gradually over dt (0: none yet, the surface's limit at once). */
static float zoom_values(pc_spherical_values* values, const int* look_at, float zoom, float* arm, float dt, float* hit)
{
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

    float placed = desired;
    float base = (float)values->distance;
    *hit = -1;
    if (pc_camera_stick_collision && desired > base) {
        float yaw = values->yaw * (2 * PI / 4096), p = pitch * (2 * PI / 4096);
        float d[3] = { sinf(yaw), tanf(p), cosf(yaw) };
        float n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (int i = 0; i < 3; i++)
            d[i] /= n;
        float o[3] = { look_at[0] / 4096.0f, look_at[1] / 4096.0f, look_at[2] / 4096.0f };
        const float margin = 64;
        *hit = arm_hit(o, d, base, desired + margin);
        float limit = *hit > 0 ? fmaxf(base, *hit - margin) : desired;
        if (*arm <= 0 || limit < *arm)
            *arm = limit;
        else
            *arm = fminf(limit, *arm + 1500 * dt);
        placed = fminf(desired, *arm);
    } else {
        *arm = desired;
    }
    values->distance = (int)lrintf(placed);
    return desired;
}

/* The time since the follow camera was last placed or framed (capped at 4 vsyncs): the spring arm's and the zoom's
 * step, shared by both so one game frame lets the arm out once. */
static float place_dt(void)
{
    unsigned t = now();
    unsigned gap = s.placed ? t - s.last_place : 0;
    s.placed = 1;
    s.last_place = t;
    return pc_clock_seconds_f((float)(gap > 4 ? 4 : gap));
}

/* The spring arm belongs to one view: the game's yaw and pitch and look-at it was last stepped along. A framing along
 * another (an event's return framing its start and then its end in one vsync) starts its own arm at that view's limit
 * instead of inheriting a wall only the other direction faces. */
static void arm_view(int yaw, int pitch, const int* look_at)
{
    s.arm_dir = 1, s.arm_yaw = yaw, s.arm_pitch = pitch;
    for (int k = 0; k < 3; k++)
        s.arm_look[k] = look_at[k];
}
static int same_view(const pc_spherical_values* values, const int* look_at)
{
    if (!s.arm_dir)
        return 0;
    int dy = ((values->yaw - s.arm_yaw + 2048) & 0xFFF) - 2048, dp = values->pitch - s.arm_pitch;
    float dl = 0;
    for (int k = 0; k < 3; k++)
        dl += ((look_at[k] - s.arm_look[k]) / 4096.0f) * ((look_at[k] - s.arm_look[k]) / 4096.0f);
    return dy >= -64 && dy <= 64 && dp >= -64 && dp <= 64 && dl <= 256.0f * 256.0f; /* 5.6 degrees, 256 units */
}

void pc_camera_stick_place(void* spherical_values, const int* look_at)
{
    pc_spherical_values* values = spherical_values;
    int yaw = values->yaw, pitch = values->pitch;
    float dt = place_dt();
    float target = zoom_holds() ? s.zoom : 1;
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
    } else {
        s.desired = zoom_values(values, look_at, s.zoom_applied, &s.arm, dt, &s.hit);
    }
    arm_view(yaw, pitch, look_at);
    s.placed_distance = values->distance;
    s.placed_pitch = values->pitch;
    s.placed_yaw = values->yaw;
}

void pc_camera_stick_frame(void* spherical_values, const int* look_at)
{
    /* Along the view the spring arm was last stepped on, the arm stepped as a placement steps it (pulled in at once, let
     * out over the time since the last placement or framing): framed every frame (an event's return held,
     * vs_battle_applyCameraState) it lets out as gradually as placed. Along another view (an orbit's return framing its
     * start and end in one vsync), that view's own limit. The next placement goes on from the last framing. */
    pc_spherical_values* values = spherical_values;
    float hit, dt = place_dt();
    if (s.zoom_applied == 1)
        return;
    if (!same_view(values, look_at))
        s.arm = 0; /* another view: its own limit at once */
    arm_view(values->yaw, values->pitch, look_at);
    zoom_values(values, look_at, s.zoom_applied, &s.arm, dt, &hit);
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
    float dt = pc_clock_seconds_f((float)(gap < 1 ? 1 : gap > 8 ? 2 : gap));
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

/* ---- camera collision (the eye view) ---- */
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

/* ---- the lens ----
 * The eye view may draw with its own field of view (pc_camera_eye fov): the projection distance the view is drawn with,
 * H, becomes 120 / tan(fov / 2) (fov the vertical angle of the game's 240 lines), weighted by the view's eased weight.
 * The game's own projection distance (vs_main_projectionDistance, SetGeomScreen's record) is game state: an action's
 * zoom changes it, and its own questions (whether the camera has centred its target) keep it (vs_gte_screen_game). No
 * view, or fov 0: the game's own, exactly. */
int pc_camera_lens_h(int game_h)
{
    if (s.ey_weight > 0 && eye.fov > 0) { /* the eye view's: fixed */
        float h = 120.0f / tanf(fminf(170, eye.fov) * (PI / 180) / 2);
        return (int)lrintf((float)game_h + s.ey_weight * (h - (float)game_h));
    }
    return game_h;
}

/* ---- the eye view drawn ---- */
/* Once per vsync: the weight eases toward 1 while the eye view applies; the head's stabiliser steps. */
static void eye_step(unsigned t)
{
    unsigned gap = s.ey_seen ? t - s.ey_vsync : 1;
    s.ey_seen = 1;
    s.ey_vsync = t;
    float dt = pc_clock_seconds_f((float)(gap < 1 ? 1 : gap > 8 ? 2 : gap));
    s.ey_why = eye_suspended();
    /* An event's camera that changed the view in a step (event_track) takes it at once. */
    if (s.ev_step && s.ey_why && !strcmp(s.ey_why, "event"))
        s.ey_w = 0;
    s.ev_step = 0;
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

#define BODY_HEIGHT 150.0f /* Ashley's height (occlusion.c's HEIGHT): the collision's origin is his body's middle */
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
    vs_gte_screen game = { 0 }, drawn = { 0 }; /* the lens: the game's own and the one drawn */
    if (vs_gte_screen_game && vs_gte_screen_current)
        game = vs_gte_screen_game(), drawn = vs_gte_screen_current();
    return snprintf(out, (size_t)size,
        "{\"engaged\":%d,\"up\":%g,\"forward\":%g,\"fov\":%g,\"bob\":%g,\"smoothing\":%g,\"body_lag\":%g,"
        "\"pitch_up\":%g,\"pitch_down\":%g,\"turn_speed\":%g,\"radius\":%g,\"near\":%g,\"ease_in\":%g,"
        "\"ease_out\":%g,\"hide_head\":%d,\"head_depth\":%g,\"head_bones\":%u,\"head_mask\":%llu,\"weight\":%g,\"suspended\":%s%s%s,\"held\":%d,\"returning\":%d,"
        "\"yaw\":%g,\"pitch\":%g,\"saved_yaw\":%d,\"head_bone\":%d,\"head_valid\":%d,\"head\":[%g,%g,%g],"
        "\"feet\":[%g,%g,%g],\"drawn\":%d,\"eye\":[%g,%g,%g],\"target\":[%g,%g,%g],\"reach\":%g,\"wanted\":%g,"
        "\"checks\":%d,\"blocked\":%d,\"inside\":%d,\"hidden_draws\":%d,\"turns\":%d,\"engages\":%d,"
        "\"returns\":%d,\"cutaway\":%d,\"near_bucket\":%d,\"vsyncs_since_pose\":%u,\"facing\":%d,\"view_from_facing\":%g,"
        "\"lens\":{\"game\":%d,\"drawn\":%d}}",
        c->engaged, c->up, c->forward, c->fov, c->bob, c->smoothing, c->body_lag, c->pitch_up, c->pitch_down,
        c->turn_speed, c->radius, c->near, c->ease_in, c->ease_out, c->hide_head, c->head_depth,
        (unsigned)__builtin_popcountll(s.ey_head_mask), s.ey_head_mask, s.ey_weight, s.ey_why ? "\"" : "",
        s.ey_why ? s.ey_why : "null", s.ey_why ? "\"" : "", s.ey_held, s.ey_returning, wrap_units(s.ey_yaw), s.ey_pitch,
        s.ey_saved_yaw, s.ey_head, s.ey_head_valid, s.ey_feet[0] + s.ey_offset[0], s.ey_feet[1] + s.ey_offset[1],
        s.ey_feet[2] + s.ey_offset[2], s.ey_feet[0], s.ey_feet[1], s.ey_feet[2], s.ey_drawn, s.ey_eye[0], s.ey_eye[1],
        s.ey_eye[2], s.ey_target[0], s.ey_target[1], s.ey_target[2], s.ey_reach, s.ey_wanted, s.ey_checks,
        s.ey_blocked, s.ey_inside, s.ey_hidden_draws, s.ey_turns, s.ey_engages, s.ey_returns, pc_camera_stick_cutaway(),
        pc_camera_stick_near_bucket(8), s.ey_pose_vsync ? t - s.ey_pose_vsync : 0, s.ey_facing,
        units_between((float)s.ey_facing, wrap_units(s.ey_yaw)) * (360.0f / 4096), game.h, drawn.h);
}

int pc_camera_stick_view(int action, int* position, int* look_at)
{
    unsigned t = now();
    event_track(t);
    if ((eye.engaged || s.ey_w > 0) && (!s.ey_seen || t != s.ey_vsync))
        eye_step(t);
    if (s.ey_weight > 0) { /* the eye view replaces the game's camera (an action's too): no free view */
        s.act_drawn = 0;
        return eye_view(position, look_at);
    }
    if (!s.act_seen || t != s.act_vsync) {
        float yaw = s.act_yaw, zoom = s.act_zoom;
        unsigned gap = s.act_seen ? t - s.act_vsync : 1;
        action_step(action, t);
        if (action)
            hold_to_room(position, look_at, yaw, zoom, pc_clock_seconds_f((float)(gap < 1 ? 1 : gap > 8 ? 2 : gap)));
    }
    s.act_drawn = 0;
    /* Back at the game's view, the arm (pulled in before a surface) still lets out to its length. */
    int settled = s.act_yaw == 0 && s.act_zoom == 1;
    if (settled && (s.act_arm <= 0 || s.act_arm >= 1)) {
        s.act_arm = 0;
        return 0;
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
            s.act_arm = fminf(limit, s.act_arm + 1500 / (float)length * (float)(t - s.act_arm_vsync > 4 ? 4 : t - s.act_arm_vsync) / (float)pc_clock_field_rate());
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
    int active = zoom_holds();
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
        "\"event\":{\"owned\":%d,\"steps\":%d},"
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
        pc_camera_stick_action_edge_inset, pc_camera_stick_action_edge_slack, event_owned(), s.ev_steps, s.act_yaw * (180 / PI), s.act_zoom, s.act_drawn, s.act_releasing, s.act_arm, s.act_hit, s.act_handovers,
        s.act_releases, s.act_steps, s.act_last ? t - s.act_last : 0, s.act_edge, s.act_edge_game, s.act_edge_holds);
}
