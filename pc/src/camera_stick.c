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
 * a chest's loot, 2 with camera modes 12 to 14 the loot and the ability won after a fight) never call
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
 * leaves the yaw and zoom where the stick put them, as the field does.
 * The same hook turns the camera in the game frames that show it from the
 * follow camera, read no input and are no menu (his weapon drawn or put
 * away, the wait before the field, the frame that gives the field back, a
 * menu closing, the targeting's first frame): without it a held stick stands still there. */
#include "camera_stick.h"
#include "action_frame.h"
#include "game_clock.h" /* game time: pc_clock_seconds_f */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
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
float pc_camera_stick_action_release = 0.35f;
int pc_action_camera; /* PC_ACTION_CAMERA_STAYS */
float pc_action_camera_margin = 0.08f, pc_action_camera_size = 0.17f, pc_action_camera_ease = 0.4f, pc_action_camera_room = 25.0f;
int pc_action_camera_effects = 1;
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
    float fr_zoomed; /* how much the placements zoomed (pc_camera_stick_place), until the view's step takes it; 0: none */
    float act_moved; /* the orbit's turn in this vsync's step (action_step) */
    int frame_read; /* the game read the camera's input this game frame (pc_camera_stick_tick) */
    int frame_mode; /* the field mode at the last frame's end (pc_camera_stick_menu) */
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
    float act_yaw, act_zoom, act_arm, act_hit, act_from_yaw, act_from_zoom, act_to_zoom, act_progress, act_rate;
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
    /* The action camera (camera_stick.c "the action camera"): the last view drawn (20.12) and its vsync; the field's distance and
     * the same without the player's zoom, and its lens; the weight of the framed view over the game's (eased, from/to/progress); the
     * framed view: its directions (radians), where it moves from and to and where it is, its easing. */
    int last_position[3], last_look[3], last_valid, fr_on, fr_field_h, fr_still, fr_bodies, fr_own, fr_moved, fr_away;
    int blow_on; /* an action was committed and its view has not ended */
    int blow_aimed; /* a bit for each actor a stopped blow of this action was aimed at */
    int blow_spot[4]; /* where it was stopped (world units), and whether it was */
    int fr_solves, fr_again, fr_framed, fr_walled, fr_solved, fr_seen;
    unsigned last_vsync, fr_vsync;
    float fr_player, fr_base, fr_weight, fr_weight_from, fr_weight_to, fr_weight_progress;
    float fr_yaw, fr_pitch, fr_turn, fr_from[4], fr_to[4], fr_at[4], fr_progress, fr_arm, fr_far, fr_fit, fr_view_yaw, fr_shake[3];
    int fr_home[2][3]; /* the game's own view before an effect's script moved it (20.12) */
    /* The original framing's floor under the player's zoom: how much the view is let out, eased from/to. */
    float floor_at, floor_from, floor_to, floor_progress;
    int floor_look[3];
    unsigned floor_vsync;
    /* An effect's own shot let out (floor_step): on, the game's camera as the shot began (position, look-at), the stick's zoom from which
     * his own goes on in it; tight: the framing had to give its margin up. */
    int shot, shot_home[2][3], fr_tight, fr_script;
    float shot_zoom;
} s = { .zoom = 1, .zoom_applied = 1, .room_zoom_max = 1.5f, .hit = -1, .act_zoom = 1, .act_hit = -1, .floor_at = 1, .floor_from = 1, .floor_to = 1, .shot_zoom = 1 };

/* An in-process rewind (state_rewind.c) puts the stick's state back with the game's: its easing (the yaw's rate and carry, the zoom, the
 * spring arm) places the camera each tick, so a lane replayed from a mark eased on from where the last lane left it otherwise. */
/* The game's own view matrix of the last build that drew the free view (the game composes with it: its reads of the view,
 * the actors' poses), and the matrix drawn then (the free view); NULL otherwise. A rewind puts them
 * back too: the game reads the target's bones through them before the next build. */
typedef struct {
    short m[3][3];
    short pad;
    int t[3];
} view_matrix;
static struct {
    view_matrix game, drawn;
    int valid;
} views;
#define game_view views.game
#define drawn_view views.drawn
#define game_view_valid views.valid
_Static_assert(sizeof s + sizeof views <= 1280, "state_rewind.c mark.stick");
int pc_camera_stick_state_size(void) { return (int)(sizeof s + sizeof views); }
void pc_camera_stick_state_save(void* out) { memcpy(out, &s, sizeof s), memcpy((char*)out + sizeof s, &views, sizeof views); }
void pc_camera_stick_state_load(const void* in) { memcpy(&s, in, sizeof s), memcpy(&views, (const char*)in + sizeof s, sizeof views); }

/* The view in a state file (snapshot.c CHUNK_VIEW): what the view drawn goes on from (the stick's orbit, zoom and arm, the action's
 * framing, the two views above), field by field and bounded, so a file's values are checked before any is taken. A vsync is kept as its
 * age. Not here: the first-person eye, menus and an event's camera, which find their own way after a load, and what is only told (RPC).
 * The bounds are what the code can reach, with room to spare: a save checks them too, so no file is written that a load would refuse.
 * A field added, taken out or given another meaning is another format (snapshot.c VERSION). */
enum { VIEW_INT, VIEW_FLOAT, VIEW_AGE, VIEW_SHORT };
#define PLACE 268435456.0 /* 20.12: 65536 world units */
#define WORLD 131072.0
#define TURNS 100000.0
#define ZOOM 0.001, 10000 /* (never 0: distances are divided by it) */
#define VIEW(kind, field, count, ...) { &field, #field, kind, count, __VA_ARGS__ }
static const struct {
    void* at;
    const char* name;
    int kind, count;
    double lo, hi;
} view_fields[] = {
    VIEW(VIEW_AGE, s.last_tick, 1, 0, 0), VIEW(VIEW_AGE, s.last_place, 1, 0, 0), VIEW(VIEW_AGE, s.last_input, 1, 0, 0),
    VIEW(VIEW_AGE, s.act_vsync, 1, 0, 0), VIEW(VIEW_AGE, s.act_last, 1, 0, 0), VIEW(VIEW_AGE, s.act_arm_vsync, 1, 0, 0),
    VIEW(VIEW_AGE, s.last_vsync, 1, 0, 0), VIEW(VIEW_AGE, s.fr_vsync, 1, 0, 0), VIEW(VIEW_AGE, s.floor_vsync, 1, 0, 0),
    VIEW(VIEW_INT, s.ticked, 1, 0, 1), VIEW(VIEW_INT, s.placed, 1, 0, 1), VIEW(VIEW_INT, s.offset, 1, 0, 1), VIEW(VIEW_INT, s.locked, 1, 0, 1),
    VIEW(VIEW_FLOAT, s.rate, 1, -WORLD, WORLD), VIEW(VIEW_FLOAT, s.fraction, 1, -4096, 4096),
    VIEW(VIEW_FLOAT, s.zoom, 1, ZOOM), VIEW(VIEW_FLOAT, s.zoom_applied, 1, ZOOM), VIEW(VIEW_FLOAT, s.room_zoom_max, 1, ZOOM),
    VIEW(VIEW_FLOAT, s.arm, 1, 0, WORLD), VIEW(VIEW_INT, s.arm_yaw, 1, -65536, 65536), VIEW(VIEW_INT, s.arm_pitch, 1, -65536, 65536),
    VIEW(VIEW_INT, s.arm_look, 3, -PLACE, PLACE), VIEW(VIEW_INT, s.arm_dir, 1, 0, 1),
    VIEW(VIEW_INT, s.stick_yaw, 1, -65536, 65536), VIEW(VIEW_INT, s.stick_yaw_valid, 1, 0, 1),
    VIEW(VIEW_INT, s.act_seen, 1, 0, 1), VIEW(VIEW_INT, s.act_drawn, 1, 0, 1), VIEW(VIEW_INT, s.act_releasing, 1, 0, 1),
    VIEW(VIEW_FLOAT, s.act_yaw, 1, -TURNS, TURNS), VIEW(VIEW_FLOAT, s.act_zoom, 1, ZOOM), VIEW(VIEW_FLOAT, s.act_arm, 1, 0, WORLD),
    VIEW(VIEW_FLOAT, s.act_from_yaw, 1, -TURNS, TURNS), VIEW(VIEW_FLOAT, s.act_from_zoom, 1, 0, 10000),
    VIEW(VIEW_FLOAT, s.act_to_zoom, 1, 0, 10000), VIEW(VIEW_FLOAT, s.act_progress, 1, 0, 1), VIEW(VIEW_FLOAT, s.act_rate, 1, -WORLD, WORLD),
    VIEW(VIEW_INT, s.last_position, 3, -PLACE, PLACE), VIEW(VIEW_INT, s.last_look, 3, -PLACE, PLACE), VIEW(VIEW_INT, s.last_valid, 1, 0, 1),
    VIEW(VIEW_INT, s.fr_on, 1, 0, 1), VIEW(VIEW_INT, s.fr_seen, 1, 0, 1), VIEW(VIEW_INT, s.fr_solved, 1, 0, 1),
    VIEW(VIEW_INT, s.fr_own, 1, 0, 1), VIEW(VIEW_INT, s.fr_moved, 1, 0, 1), VIEW(VIEW_INT, s.fr_away, 1, 0, 1),
    VIEW(VIEW_INT, s.fr_tight, 1, 0, 1), VIEW(VIEW_INT, s.fr_script, 1, 0, 1), VIEW(VIEW_INT, s.fr_field_h, 1, 0, 65536),
    VIEW(VIEW_INT, s.fr_bodies, 1, 0, ACTION_FRAME_BODIES), VIEW(VIEW_INT, s.fr_framed, 1, 0, ACTION_FRAME_BODIES),
    VIEW(VIEW_INT, s.blow_on, 1, 0, 1), VIEW(VIEW_INT, s.blow_aimed, 1, 0, 0xFFFF), VIEW(VIEW_INT, s.blow_spot, 4, -32768, 32767),
    VIEW(VIEW_FLOAT, s.fr_player, 1, 0, WORLD), VIEW(VIEW_FLOAT, s.fr_base, 1, 0, WORLD * 100), VIEW(VIEW_FLOAT, s.fr_weight, 1, 0, 1),
    VIEW(VIEW_FLOAT, s.fr_weight_from, 1, 0, 1), VIEW(VIEW_FLOAT, s.fr_weight_to, 1, 0, 1), VIEW(VIEW_FLOAT, s.fr_weight_progress, 1, 0, 1),
    VIEW(VIEW_FLOAT, s.fr_yaw, 1, -TURNS, TURNS), VIEW(VIEW_FLOAT, s.fr_pitch, 1, -TURNS, TURNS), VIEW(VIEW_FLOAT, s.fr_turn, 1, -TURNS, TURNS),
    VIEW(VIEW_FLOAT, s.fr_from, 4, -WORLD, WORLD), VIEW(VIEW_FLOAT, s.fr_to, 4, -WORLD, WORLD), VIEW(VIEW_FLOAT, s.fr_at, 4, -WORLD, WORLD),
    VIEW(VIEW_FLOAT, s.fr_progress, 1, 0, 1), VIEW(VIEW_FLOAT, s.fr_arm, 1, 0, WORLD),
    VIEW(VIEW_FLOAT, s.fr_view_yaw, 1, -TURNS, TURNS),
    VIEW(VIEW_INT, s.fr_home, 6, -PLACE, PLACE),
    VIEW(VIEW_FLOAT, s.floor_at, 1, ZOOM), VIEW(VIEW_FLOAT, s.floor_from, 1, ZOOM), VIEW(VIEW_FLOAT, s.floor_to, 1, ZOOM),
    VIEW(VIEW_FLOAT, s.floor_progress, 1, 0, 1), VIEW(VIEW_INT, s.floor_look, 3, -PLACE, PLACE),
    VIEW(VIEW_INT, s.shot, 1, 0, 1), VIEW(VIEW_INT, s.shot_home, 6, -PLACE, PLACE), VIEW(VIEW_FLOAT, s.shot_zoom, 1, ZOOM),
    VIEW(VIEW_INT, views.valid, 1, 0, 1), VIEW(VIEW_SHORT, views.game, 10, 0, 0), VIEW(VIEW_INT, views.game.t, 3, -PLACE, PLACE),
    VIEW(VIEW_SHORT, views.drawn, 10, 0, 0), VIEW(VIEW_INT, views.drawn.t, 3, -PLACE, PLACE),
};
#undef VIEW
#undef ZOOM
#define VIEW_FIELDS (int)(sizeof view_fields / sizeof *view_fields)
static int view_bytes(int i) { return view_fields[i].count * (view_fields[i].kind == VIEW_SHORT ? 2 : 4); }
int pc_camera_stick_file_size(void)
{
    int size = 0;
    for (int i = 0; i < VIEW_FIELDS; i++)
        size += view_bytes(i);
    return size;
}
void pc_camera_stick_file_save(void* out, unsigned vsync)
{
    char* to = out;
    for (int i = 0; i < VIEW_FIELDS; to += view_bytes(i), i++) {
        memcpy(to, view_fields[i].at, (size_t)view_bytes(i));
        if (view_fields[i].kind == VIEW_AGE) {
            unsigned age = vsync - *(const unsigned*)view_fields[i].at;
            memcpy(to, &age, sizeof age);
        }
    }
}
/* Whether every value of a file's view (pc_camera_stick_file_size bytes) is one it can have; `why`: the first that is not. */
int pc_camera_stick_file_check(const void* in, char* why, int size)
{
    const char* from = in;
    for (int i = 0; i < VIEW_FIELDS; from += view_bytes(i), i++) {
        for (int k = 0; k < view_fields[i].count && view_fields[i].kind <= VIEW_FLOAT; k++) {
            int whole;
            float real;
            memcpy(&whole, from + k * 4, 4), memcpy(&real, from + k * 4, 4);
            double value = view_fields[i].kind == VIEW_INT ? whole : (double)real;
            if (!(value >= view_fields[i].lo && value <= view_fields[i].hi)) { /* (not a number: neither) */
                snprintf(why, (size_t)size, "%s[%d] is %g, not from %g to %g", view_fields[i].name, k, value, view_fields[i].lo, view_fields[i].hi);
                return 0;
            }
        }
    }
    return 1;
}
/* The checked view of the state now in force, whose vsync is `vsync`. */
void pc_camera_stick_file_load(const void* in, unsigned vsync)
{
    const char* from = in;
    for (int i = 0; i < VIEW_FIELDS; from += view_bytes(i), i++) {
        memcpy(view_fields[i].at, from, (size_t)view_bytes(i));
        if (view_fields[i].kind == VIEW_AGE) {
            unsigned age;
            memcpy(&age, from, sizeof age);
            *(unsigned*)view_fields[i].at = vsync - age;
        }
    }
}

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

/* A setting within its limits (not a number: the least). */
static float bounded(float value, float least, float most) { return value > least ? value < most ? value : most : least; }
static float turn_speed(void) { return bounded(pc_camera_stick_speed, 0, PC_CAMERA_STICK_SPEED_MOST) * (4096.0f / 360.0f); } /* angle units a second */
static float zoom_speed(void) { return bounded(pc_camera_stick_zoom_speed, 0, PC_CAMERA_STICK_ZOOM_SPEED_MOST); }
static float body_room(void) { return bounded(pc_action_camera_room, 0, PC_ACTION_CAMERA_ROOM_MOST); }

static float zoom_max(void)
{
    float configured = bounded(pc_camera_stick_zoom_max, 1, PC_CAMERA_STICK_ZOOM_MOST);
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

static void release_begin(float zoom);
/* The follow camera takes over the turn and the zoom the stick gave an action's view, back in the field: its yaw turns by the
 * orbit's whole units and its zoom becomes the view's (the view drawn the same), the rest of the orbit (under a unit) eases
 * back over camera_stick_action_release. Not during an L1/R1 turn (it waits for the turn's end). y: the stick's, zooming on: the
 * placements follow the zoom ZOOM_LAG behind, so it goes over as far ahead of them as a zoom held in the field is (over this tick's
 * dt), and the zoom held through goes on without a stop. */
#define ZOOM_LAG 0.1f /* seconds the zoom placed follows the stick's by (pc_camera_stick_place) */
static void hand_over(pc_spherical_camera* camera, float y, float dt)
{
    if ((s.act_yaw == 0 && s.act_zoom == 1) || s.act_releasing || camera->delta.yaw)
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
    if (s.act_zoom != 1) {
        s.zoom_applied *= s.act_zoom;
        float speed = pc_camera_stick_zoom ? y * zoom_speed() : 0;
        s.zoom = s.zoom_applied * exp2f(speed * fmaxf(0, ZOOM_LAG - dt));
        if (s.placed && s.last_place == now()) { /* (placed in this vsync already, so this frame's step is not the placement's to make) */
            s.fr_zoomed = exp2f(speed * dt);
            s.zoom_applied *= s.fr_zoomed;
        }
        s.arm = (float)camera->values.distance * s.zoom_applied * (s.act_arm > 0 ? s.act_arm : 1); /* where the view is */
        s.act_zoom = 1;
        s.offset = 1;
    }
    s.rate = s.act_rate, s.act_rate = 0; /* the stick held on turns on at its speed */
    s.act_handovers++;
    release_begin(1);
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
    if (gap > 8 || (locked && s.locked))
        s.rate = 0; /* a turn left behind (the first locked tick keeps it: the action that begins there goes on with it, action_step) */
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
        s.fraction = 0;
        if (!pc_camera_stick)
            s.rate = 0;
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

    /* The free view an action left (pc_camera_stick_view): the follow camera takes its turn over (in the loot after it too). */
    hand_over(camera, y, dt);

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
        float target = -x * turn_speed();
        float k = dt / 0.06f;
        s.rate += (target - s.rate) * (k > 1 ? 1 : k);
        if (!x && fabsf(s.rate) < 4)
            s.rate = 0;
        s.fraction += s.rate * dt;
        int step = (int)s.fraction;
        if (step) {
            s.fraction -= (float)step;
            camera->values.yaw = (camera->values.yaw + step) & 0xFFF;
            if (s.fr_on) /* the view an action left turns with it while it eases back */
                s.fr_yaw = remainderf(s.fr_yaw + (float)step * (2 * PI / 4096.0f), 2 * PI);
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
        z *= exp2f(y * zoom_speed() * dt);
        s.offset = 1;
    }
    float lo = zoom_min(), hi = zoom_max();
    s.zoom = z < lo ? lo : z > hi ? hi : z;
}

void pc_camera_stick_tick(void* spherical, int locked)
{
    s.frame_read = 1;
    tick(spherical, locked, 0);
}

const char* pc_camera_stick_context(int field_mode, int camera_mode, int current_menu)
{
    int m = current_menu & 0x3F;
    switch (field_mode) {
    case 5: /* the Triangle menu (and a loot list the RPC opens) */
        return m < 16 ? menu_names[m] : NULL; /* (0x1F closing, 0x3F closed) */
    case 2:
        /* what a fight gives: the drops (vs_items_openPendingEnemyLoot), then an ability or an art won (13 the wait, 14 its message) */
        return camera_mode >= 12 && camera_mode <= 14 ? "loot" : NULL;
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
    /* No menu, but game frames that place the follow camera and read no input: 10 his weapon drawn or put away, 12 the wait before the
     * field, the frame one of those, a menu or a message gives back to the field (its step ran, not the field's; an action's end goes
     * to the wait after this hook: 2 is the last mode seen here), a menu closing, the targeting's first frame. */
    int left = s.frame_mode;
    int follows = !s.frame_read && (field_mode == 10 || field_mode == 12 || (field_mode == 5 && (current_menu & 0x3F) >= 16)
        || (field_mode == 1 && (left == 2 || left == 5 || left == 6 || (left >= 9 && left <= 12)))
        || (field_mode == 2 && camera_mode >= 1 && camera_mode <= 3));
    s.frame_read = 0;
    s.frame_mode = field_mode;
    s.menu_context = name;
    s.menu_allowed = follows || (name && pc_camera_stick_menu_listed(name));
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
    float rate = turn_speed() * dt;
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
 * nothing wrong), not disabled (0x1100) and not the alternate set.
 *
 * None of the room's moving groups (a lift, a door, a script's object: scene_triangle.moving) stops any of the camera's
 * arms (the follow camera's, the framing's, the eye view's). Their captured triangles stay where the room was captured: a
 * lift that rose left its ghost under Ashley (zone 24 room 2: the eye view pulled in by up to 122 units in a frame, to
 * nothing). Taken where they are, they never reached the follow camera's arm (zoomed all the way out) or the eye view's
 * in the 29 rooms with platforms, turning a full turn; and one that did would push the camera in with a jump as it
 * passed. camera_moving_groups_smoke. */
static int solid(const scene_triangle* t, unsigned facing)
{
    unsigned flags = t->flags;
    if ((flags & 0x9100) || t->moving)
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

/* The zoom's pitch, in the game's angle units: slightly steeper zoomed out, flatter zoomed in (pitch < 0: above). */
static float zoom_pitch(float zoom)
{
    float lo = zoom_min(), hi = s.room_zoom_max > 1 ? s.room_zoom_max : 1.5f;
    float u = zoom >= 1 ? (zoom - 1) / (hi > 1.001f ? hi - 1 : 1) : -(1 - zoom) / (1 - lo > 0.001f ? 1 - lo : 1);
    u = u > 1 ? 1 : u < -1 ? -1 : u;
    return -u * pc_camera_stick_zoom_pitch * (4096.0f / 360.0f);
}

/* The stick's zoom on the follow camera's values: the distance scaled by `zoom`, the pitch a little steeper zoomed out
 * (flatter in), and beyond the game's own distance the arm stopped short of the first solid room surface. `arm` is the
 * spring arm, pulled in at once and let out gradually over dt (0: none yet, the surface's limit at once). */
static float zoom_values(pc_spherical_values* values, const int* look_at, float zoom, float* arm, float dt, float* hit)
{
    float desired = values->distance * zoom;
    int pitch = values->pitch + (int)lrintf(zoom_pitch(zoom));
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
    float k = dt / ZOOM_LAG, was = s.zoom_applied;
    s.zoom_applied += (target - s.zoom_applied) * (k > 1 ? 1 : k);
    if (fabsf(s.zoom_applied - target) < 0.002f)
        s.zoom_applied = target;
    s.fr_zoomed = (s.fr_zoomed > 0 ? s.fr_zoomed : 1) * (was > 0.05f ? s.zoom_applied / was : 1);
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
 * battle's placement and the effect scripts' cameras) is orbited about its own look-at and its arm scaled; the turn's
 * speed, the zoom's range and pitch and the arm's stop before a surface (only past the game's own distance) are the follow
 * camera's; the game's camera values and the matrix the game reads (pc_camera_stick_game_view) stay its own.
 * The cutaway walls, the MPD view triggers and the sky's scroll take the free view's yaw (pc_camera_stick_view_yaw).
 * When the action ends the field's first tick hands the turn and the zoom to the follow camera (hand_over): the view goes on from where the
 * stick left it; the loot and the ability won do too (pc_camera_stick_menu), and the stick's speed goes over with the turn both
 * ways, so a held stick turns on without a stop. Where no tick comes (a cutscene, a menu) the view eases back to the game's over
 * camera_stick_action_release; a cut of the game's own camera is a cut of the view too (the orbit is about its look-at). With
 * the stick untouched the orbit is 0 and the zoom 1: nothing changes. Only the stick turns the orbit, all the way round and
 * through every phase (a spell's or an item's casting, its effect and the camera's return alike), as the follow camera's turns
 * in the field: no limit on the view's yaw pins it, and nothing but R3 or the release eases it back. */
#define HANDOVER_WAIT 16 /* vsyncs after an action the orbit waits for the field's tick before it eases back */

static void release_begin(float zoom)
{
    s.act_releasing = 1;
    s.act_from_yaw = s.act_yaw;
    s.act_from_zoom = s.act_zoom;
    s.act_to_zoom = zoom;
    s.act_progress = 0;
    s.act_releases++;
}

/* The follow camera's zoom, which the action's placements already carry (the view's zoom goes on from it). */
static float placed_zoom(void) { return s.zoom_applied > 0.05f ? s.zoom_applied : 1; }

/* The player's first zoom in an action: from then on the distance is his, starting from the one the action's framing has. */
static void player_takes_distance(void)
{
    if (s.fr_own)
        return;
    s.fr_own = 1;
    if (s.fr_on && s.fr_player > 1)
        s.act_zoom = s.fr_at[3] / s.fr_player;
    else if (!s.shot)
        s.act_zoom *= s.floor_at;
    if (s.shot) { /* (the shot goes on from where it is) */
        s.shot_zoom = s.act_zoom;
        return;
    }
    s.floor_at = s.floor_from = s.floor_to = 1, s.floor_progress = 1;
}

static void action_step(int action, unsigned t)
{
    unsigned gap = s.act_seen ? t - s.act_vsync : 1;
    s.act_seen = 1;
    s.act_vsync = t;
    s.act_moved = 0;
    float dt = pc_clock_seconds_f((float)(gap < 1 ? 1 : gap > 8 ? 2 : gap));
    if (action)
        s.act_last = t;
    if (action && pc_camera_stick) {
        if (s.r3_latched) { /* R3, as in the field: the game's yaw and distance */
            s.r3_latched = 0;
            s.act_rate = 0;
            if (s.act_yaw != 0 || s.act_zoom * placed_zoom() != 1)
                release_begin(1 / placed_zoom());
            s.fr_own = 0, s.fr_moved = 1; /* (the framing goes back to the game's distance as far as it can) */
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
            if (s.act_rate == 0 && t - s.last_tick <= 8) /* the turn the stick held on makes already */
                s.act_rate = s.rate, s.rate = 0;
            /* The follow camera's turn and zoom (tick): its speed, its easing, its range. */
            float target = -x * turn_speed(), k = dt / 0.06f;
            s.act_rate += (target - s.act_rate) * (k > 1 ? 1 : k);
            if (!x && fabsf(s.act_rate) < 4)
                s.act_rate = 0;
            s.act_moved = s.act_rate * dt * (2 * PI / 4096.0f);
            s.act_yaw = remainderf(s.act_yaw + s.act_moved, 2 * PI);
            if (pc_camera_stick_zoom && y) {
                room_limits();
                player_takes_distance();
                if (t - s.last_tick <= 8)
                    s.zoom = s.zoom_applied; /* (the action's zoom goes on from what is placed: nothing left for the placements to catch up with) */
                /* (from a framing beyond the zoom's range: not further out, and back into it as far as the stick goes) */
                float was = s.act_zoom * placed_zoom(), z = was * exp2f(y * zoom_speed() * dt);
                float lo = fminf(zoom_min(), was), hi = fmaxf(zoom_max(), was);
                s.act_zoom = (z < lo ? lo : z > hi ? hi : z) / placed_zoom();
            }
            s.act_steps++;
            return;
        }
    } else if (!s.act_releasing && (s.act_yaw != 0 || s.act_zoom != 1) && (!pc_camera_stick || t - s.act_last > HANDOVER_WAIT)) {
        s.act_rate = 0;
        release_begin(1); /* no field tick takes it over */
    }
    if (s.act_releasing) {
        float time = pc_camera_stick_action_release;
        s.act_progress = time > 0.001f ? fminf(1, s.act_progress + dt / time) : 1;
        if (s.act_progress >= 1) {
            s.act_yaw = 0, s.act_zoom = s.act_to_zoom, s.act_releasing = 0;
        } else {
            float k = 0.5f - 0.5f * cosf(s.act_progress * PI); /* eased in and out */
            s.act_yaw = s.act_from_yaw * (1 - k);
            s.act_zoom = s.act_from_zoom + (s.act_to_zoom - s.act_from_zoom) * k;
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
        if ((t[i].flags & 0x9100) || t[i].moving || (int)g >= groups || !drawn[g]) /* (moving groups: solid) */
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

/* ---- camera collision (the eye view) ---- */
/* Camera collision: the nearest enabled room triangle (any group: cut walls too; not the moving groups, as solid) along
 * origin + t * direction, t in (from, to]; -1 when none. */
static float room_hit(const float origin[3], const float direction[3], float from, float to)
{
    int count = 0;
    const scene_triangle* t = pc_scene_triangle_data ? pc_scene_triangle_data(&count) : NULL;
    float best = -1;
    for (int i = 0; t && i < count; i++) {
        if ((t[i].flags & 0x9100) || t[i].moving) /* disabled, the void's shells, the alternate set; moving groups */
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
    if (s.fr_weight > 0 && s.fr_field_h > 0) /* the action camera's: the field's lens */
        return (int)lrintf((float)game_h + s.fr_weight * (float)(s.fr_field_h - game_h));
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
    const char* why = eye_suspended();
    /* An event's camera that changed the view in a step (event_track) takes it at once. */
    if (s.ev_step && why && !strcmp(why, "event"))
        s.ey_w = 0;
    s.ev_step = 0;
    float target = why || !s.ey_head_valid ? 0 : 1;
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
    const char* why = eye_suspended(); /* now, not at the last view drawn: photo mode holds the game between two of them */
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
        (unsigned)__builtin_popcountll(s.ey_head_mask), s.ey_head_mask, s.ey_weight, why ? "\"" : "",
        why ? why : "null", why ? "\"" : "", s.ey_held, s.ey_returning, wrap_units(s.ey_yaw), s.ey_pitch,
        s.ey_saved_yaw, s.ey_head, s.ey_head_valid, s.ey_feet[0] + s.ey_offset[0], s.ey_feet[1] + s.ey_offset[1],
        s.ey_feet[2] + s.ey_offset[2], s.ey_feet[0], s.ey_feet[1], s.ey_feet[2], s.ey_drawn, s.ey_eye[0], s.ey_eye[1],
        s.ey_eye[2], s.ey_target[0], s.ey_target[1], s.ey_target[2], s.ey_reach, s.ey_wanted, s.ey_checks,
        s.ey_blocked, s.ey_inside, s.ey_hidden_draws, s.ey_turns, s.ey_engages, s.ey_returns, pc_camera_stick_cutaway(),
        pc_camera_stick_near_bucket(8), s.ey_pose_vsync ? t - s.ey_pose_vsync : 0, s.ey_facing,
        units_between((float)s.ey_facing, wrap_units(s.ey_yaw)) * (360.0f / 4096), game.h, drawn.h);
}

/* A camera's arm at the view's zoom: its length, and the pitch that goes with the zoom. */
static void zoom_arm(double d[3], float zoom)
{
    for (int k = 0; k < 3; k++)
        d[k] *= zoom;
    if (zoom != 1) { /* the zoom's pitch, as the follow camera's (zoom_values) */
        double flat = sqrt(d[0] * d[0] + d[2] * d[2]), arm = sqrt(flat * flat + d[1] * d[1]), pitch = atan2(d[1], flat);
        double low = -896 * (2 * PI / 4096), to = pitch + (zoom_pitch(placed_zoom() * zoom) - zoom_pitch(placed_zoom())) * (2 * PI / 4096);
        if (flat > 1 && pitch <= 0 && pitch >= low) {
            to = to < low ? low : to > 0 ? 0 : to;
            d[0] *= arm * cos(to) / flat, d[2] *= arm * cos(to) / flat, d[1] = arm * sin(to);
        }
    }
}
/* An effect's own shot with the player's zoom let out: its camera carried by as much as the game's own stands further out than the
 * zoomed one it began from (the scripts turn to a new look-at from where the camera stands: its arm alone says nothing of the zoom). */
static int shot_view(int* position)
{
    if (!s.shot || s.floor_at == 1)
        return 0;
    double home[3], out[3];
    for (int k = 0; k < 3; k++)
        out[k] = home[k] = (double)s.shot_home[0][k] - s.shot_home[1][k];
    zoom_arm(out, s.floor_at);
    for (int k = 0; k < 3; k++)
        position[k] += (int)lrint(out[k] - home[k]);
    return 1;
}
/* The game's view with the stick's orbit and zoom over it (the free view), and the original framing's floor under the player's zoom: 1
 * when moved. */
static int stick_view(int* position, int* look_at)
{
    unsigned t = now();
    float zoom = s.shot ? s.act_zoom / s.shot_zoom : s.act_zoom * s.floor_at;
    if (s.act_yaw == 0 && zoom == 1) {
        s.act_arm = 0;
        return 0;
    }
    double dx = (double)position[0] - look_at[0], dy = (double)position[1] - look_at[1],
           dz = (double)position[2] - look_at[2];
    /* The yaw sense of vs_battle_syncCameraAnglesFromPosition (atan2 of x over z): the orbit adds act_yaw to it. */
    double c = cos(s.act_yaw), sn = sin(s.act_yaw);
    double d[3] = { dx * c + dz * sn, dy, dz * c - dx * sn };
    zoom_arm(d, zoom);
    double length = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / 4096;
    /* The game's own distance: what the placement had before the follow camera's zoom in. */
    double base = length / zoom / (placed_zoom() < 1 ? placed_zoom() : 1);
    double placed = length;
    s.act_hit = -1;
    /* As the follow camera's arm (zoom_values): only the part zoomed out beyond the game's own distance stops before a
     * surface, so a turn past a wall near the look-at never pulls the view in. The cutaway walls take the view's yaw. */
    if (pc_camera_stick_collision && length > base + 1) {
        float o[3] = { look_at[0] / 4096.0f, look_at[1] / 4096.0f, look_at[2] / 4096.0f };
        float dir[3] = { (float)(d[0] / 4096 / length), (float)(d[1] / 4096 / length), (float)(d[2] / 4096 / length) };
        const float margin = 64;
        s.act_hit = free_arm_hit(o, dir, (float)base, (float)length + margin);
        /* The arm as a share of its length (the game's own arm changes under it): in at once, out gradually. */
        float limit = s.act_hit > 0 ? fmaxf((float)(base / length), (s.act_hit - margin) / (float)length) : 1;
        limit = limit > 1 ? 1 : limit;
        if (s.act_arm <= 0 || limit < s.act_arm)
            s.act_arm = limit;
        else if (s.act_arm_vsync != t)
            s.act_arm = fminf(limit, s.act_arm + 1500 / (float)length * (float)(t - s.act_arm_vsync > 4 ? 4 : t - s.act_arm_vsync) / (float)pc_clock_field_rate());
        /* (the zoom eased in under a short arm: never nearer than the game's own distance) */
        s.act_arm = fmaxf(s.act_arm, (float)(base / length));
        s.act_arm_vsync = t;
        placed = length * s.act_arm;
    } else {
        s.act_arm = 1;
    }
    double scale = length > 0 ? placed / length : 1;
    for (int k = 0; k < 3; k++)
        position[k] = look_at[k] + (int)lrint(d[k] * scale);
    return 1;
}

/* ---- the action camera ----
 * What the view does while an action runs (setting action_camera). The game's own framing of an action widens its lens, goes to a set
 * distance and to the middle between the one acting and his target; the player's zoom then multiplies on top, which can put a head or a
 * whole body out of the picture.
 *
 * Stays put (the default): the view stays the player's and moves only as far as it must so the one acting and everyone acted on are
 * whole in the picture (action_frame.h): his yaw, his pitch, the field's lens; the distance kept unless they do not fit (back) or a
 * standing body would be under action_camera_size of the picture's height (in), at that distance the smallest shift of the look-at.
 * Framed already: nothing moves. It is solved when the action begins, from the view last drawn, eased in over action_camera_ease and then
 * stands still in the world; solved again (eased alike) only when a drawn body would leave the picture or a chained action brings in
 * someone who is not in it. The bodies are the ones drawn, feet to head, with action_camera_room about them for what they do. The
 * stick turns it as in the field; from the player's first zoom the distance is his for that action. A wall stops it as it stops the
 * follow camera (never nearer than the game's own distance). When the action ends it eases to the follow camera's view, the
 * player's zoom untouched.
 *
 * Only the drawn view: the game's camera, lens and timing run as they do. An effect that shakes the game's camera shakes this
 * one alike; one whose script moves the camera (Ward, Eureka, Mark Trap, Bloody Sin) shows its own shot, eased in and out, at the
 * distance it was made for: the player's zoom in is let out for it.
 *
 * Original: the game's framing, its lens and moves. Only the player's zoom in is let out for that action until both are in the
 * picture, at most to the game's own distance (floor_step). */
extern double pc_view_aspect(void) __attribute__((weak));
extern unsigned vs_effects_cameraInterpolationMode __attribute__((weak));
extern char vs_effects_enabledShakeChannels __attribute__((weak));
/* BATTLE vs_effects_effectCamera, the effects' camera (5BF94.h D_800F54D8_t; all ints): what vs_effects_applyEffectCamera places the game's
 * camera from, its shakes the offsets along the view's axes (20.12). */
typedef struct {
    int position[4], look_at[4];
    int shake_lateral, shake_vertical, shake_depth, shake_roll;
    int roll, near_clip, projection, far_clip;
} effect_camera;
extern effect_camera vs_effects_effectCamera __attribute__((weak));

static int game_lens(void)
{
    return vs_gte_screen_game ? (int)((unsigned)vs_gte_screen_game().h & 0xffff) : 0x200;
}
static float half_width(void) { return 120.0f * (pc_view_aspect ? (float)pc_view_aspect() : 4.0f / 3); }
#define HALF_HEIGHT 112.0f /* the picture's visible lines */
#define FAR_RANGE (GAME_FAR * zoom_max()) /* the furthest the player can have the view */
static float ease01(float x) { return x >= 1 ? 1 : x <= 0 ? 0 : 0.5f - 0.5f * cosf(x * PI); }

/* A blow a block, a step or someone else stops is the game's at what it hits from then on (vs_battle_resolveActionTargets): whom it was aimed
 * at stays in the picture, and so does the spot. */
void pc_camera_blow_begins(void) { s.blow_on = 1, s.blow_aimed = 0, s.blow_spot[3] = 0; }
/* The action's view is over. The game's recovery (camera mode 11) also follows a targeting put away and a chest closed, where no action
 * began and its queue still has the last one's: nobody is framed for that, and the view stays. */
static void blow_ends(void) { s.blow_on = 0, s.blow_aimed = 0, s.blow_spot[3] = 0; }
void pc_camera_blow_stopped(int actor, const short* spot)
{
    if (actor >= 0 && actor < 16)
        s.blow_aimed |= 1 << actor;
    s.blow_spot[3] = spot != NULL;
    for (int k = 0; spot && k < 3; k++)
        s.blow_spot[k] = spot[k];
}

/* Whom the running action concerns: Ashley first when he is among them, then the main other (the one acting on him, the one his stopped
 * blow was aimed at, or his first target), then the rest. */
static int action_slots(int* out)
{
    struct pc_dev_action act;
    int n = 0, targets[ACTION_FRAME_BODIES];
    if (!pc_dev_battle_action || !pc_dev_battle_action(&act)) {
        out[n++] = 0; /* an effect of its own: Ashley */
        return n;
    }
    if (!s.blow_on)
        return 0;
    int count = pc_dev_battle_targets ? pc_dev_battle_targets(targets, ACTION_FRAME_BODIES) : 0;
    int ashley = act.actor == 0 || (s.blow_aimed & 1);
    for (int i = 0; i < count; i++)
        ashley |= targets[i] == 0;
    if (ashley)
        out[n++] = 0;
    if (act.actor > 0)
        out[n++] = act.actor;
    for (int i = 1; i < 16 && n < ACTION_FRAME_BODIES; i++)
        if ((s.blow_aimed >> i & 1) && i != act.actor)
            out[n++] = i;
    for (int i = 0; i < count && n < ACTION_FRAME_BODIES; i++) {
        int known = 0;
        for (int k = 0; k < n; k++)
            known |= out[k] == targets[i];
        if (!known)
            out[n++] = targets[i];
    }
    return n;
}

#define BONE_ROUND 8.0f /* world units about a bone's middle that are body too */
typedef struct {
    int slot;
    float feet[3], height;
    struct pc_dev_body body;
} drawn_body;
static int drawn_bodies(const int* slots, int count, drawn_body* out)
{
    struct pc_dev_actor actors[17];
    int n = pc_dev_actors ? pc_dev_actors(actors, 17) : 0, found = 0;
    for (int i = 0; i < count; i++)
        for (int k = 0; k < n; k++)
            if (actors[k].slot == slots[i] && pc_dev_actor_body && pc_dev_actor_body(slots[i], &out[found].body)) {
                out[found].slot = slots[i];
                out[found].height = actors[k].height;
                memcpy(out[found].feet, actors[k].pos, sizeof out[found].feet);
                found++;
                break;
            }
    return found;
}
/* The bodies the running action concerns as they are drawn now, and last the spot a stopped blow hits. */
static int action_bodies(drawn_body* out)
{
    int slots[ACTION_FRAME_BODIES], count = drawn_bodies(slots, action_slots(slots), out);
    struct pc_dev_action act;
    if (count > 0 && count < ACTION_FRAME_BODIES && s.blow_spot[3] && pc_dev_battle_action && pc_dev_battle_action(&act)) {
        drawn_body* spot = &out[count++];
        spot->slot = -1, spot->height = 0, spot->body.points = 1;
        for (int k = 0; k < 3; k++)
            spot->feet[k] = (float)s.blow_spot[k], spot->body.point[0][k] = 0;
    }
    return count;
}
static action_frame_box body_box(const drawn_body* b, float room)
{
    action_frame_box box = { { 1e9f, 1e9f, 1e9f }, { -1e9f, 0, -1e9f } };
    for (int i = 0; i < b->body.points; i++)
        for (int k = 0; k < 3; k++) {
            box.lo[k] = fminf(box.lo[k], b->body.point[i][k] - BONE_ROUND);
            box.hi[k] = fmaxf(box.hi[k], b->body.point[i][k] + BONE_ROUND);
        }
    box.lo[1] = fminf(box.lo[1], room - b->height); /* one lying down gets up when he is struck */
    for (int k = 0; k < 3; k++) {
        box.lo[k] += b->feet[k] - room;
        box.hi[k] += b->feet[k] + (k == 1 ? 0 : room); /* (the floor holds) */
    }
    return box;
}

static void frame_drop(void)
{
    s.fr_on = 0, s.fr_weight = s.fr_weight_from = s.fr_weight_to = 0, s.fr_weight_progress = 1, s.last_valid = 0, s.fr_away = 0, s.shot = 0;
}
static void weight_to(float to)
{
    if (s.fr_weight_to == to)
        return;
    s.fr_weight_from = s.fr_weight, s.fr_weight_to = to, s.fr_weight_progress = 0;
}

/* The framed view solved for the bodies as they are, from where it is (or heads for): `begin` for an action's first. */
static void frame_solve(const drawn_body* bodies, int count, int begin)
{
    action_frame_box boxes[ACTION_FRAME_BODIES];
    float stand = 0;
    for (int i = 0; i < count; i++) {
        boxes[i] = body_box(&bodies[i], body_room());
        if (i == 0)
            stand = boxes[i].hi[1] - boxes[i].lo[1] - body_room();
    }
    float yaw = s.fr_yaw + s.act_yaw - s.fr_turn, h = (float)s.fr_field_h;
    float margin = fmaxf(0, fminf(0.4f, pc_action_camera_margin));
    action_frame_lens lens = action_frame_axes(yaw, s.fr_pitch, h, half_width(), HALF_HEIGHT, margin);
    float far = pc_action_camera_size > 0.001f && stand > 0 ? stand * h / (pc_action_camera_size * 2 * HALF_HEIGHT) : 1e9f;
    float distance = s.fr_own ? s.fr_player * s.act_zoom : s.fr_moved ? s.fr_player / placed_zoom() : s.fr_to[3];
    float range = fmaxf(FAR_RANGE, distance), most = range;
    if (s.fr_own)
        far = 1e9f, most = distance;
    action_frame_view v;
    s.fr_walled = 0;
    for (int tries = 0; tries < 4; tries++) {
        v = action_frame_solve(&lens, s.fr_to, distance, far, most, range, boxes, count);
        if (s.fr_own)
            v.distance = distance;
        if (!pc_camera_stick_collision || v.distance <= s.fr_base + 1)
            break;
        /* The follow camera's arm: past the game's own distance it stops before a surface. */
        const float gap = 64;
        float dir[3] = { -lens.away[0], -lens.away[1], -lens.away[2] };
        float hit = free_arm_hit(v.look, dir, s.fr_base, v.distance + gap);
        float limit = hit > 0 ? fmaxf(s.fr_base, hit - gap) : v.distance;
        if (limit >= v.distance - 0.5f)
            break;
        most = limit, s.fr_walled = 1;
        if (s.fr_own)
            break; /* (the arm drawn stops it: frame_view) */
    }
    /* Not everyone fits (a wall behind the camera): without the margin more of them may. */
    s.fr_tight = v.framed < count && margin > 0;
    if (s.fr_tight) {
        lens = action_frame_axes(yaw, s.fr_pitch, h, half_width(), HALF_HEIGHT, 0);
        v = action_frame_solve(&lens, s.fr_to, distance, far, most, range, boxes, count);
        if (s.fr_own)
            v.distance = distance;
    }
    float to[4] = { v.look[0], v.look[1], v.look[2], v.distance }, change = 0;
    for (int k = 0; k < 4; k++)
        change = fmaxf(change, fabsf(to[k] - s.fr_to[k]));
    s.fr_far = far, s.fr_fit = v.fit, s.fr_framed = v.framed, s.fr_bodies = count;
    s.fr_solves++;
    s.fr_moved = 0;
    if (begin)
        s.fr_still = change < 0.01f;
    if (change < (begin ? 0.01f : 4)) /* nothing better than where it is */
        return;
    if (!begin)
        s.fr_again++;
    memcpy(s.fr_from, s.fr_at, sizeof s.fr_from);
    memcpy(s.fr_to, to, sizeof s.fr_to);
    s.fr_progress = 0;
}

/* Whether a body drawn now is out of the picture the framing heads for (half the margin is the slack). Someone it could not hold when it
 * was solved is no reason to solve it again: only those it holds, or someone new. */
static int frame_lost(const drawn_body* bodies, int count)
{
    if (count > s.fr_bodies)
        return 1;
    if (s.fr_framed > 0 && s.fr_framed < count)
        count = s.fr_framed;
    float margin = s.fr_tight ? 0 : fmaxf(0, fminf(0.4f, pc_action_camera_margin)) / 2;
    action_frame_lens lens = action_frame_axes(s.fr_yaw + s.act_yaw - s.fr_turn, s.fr_pitch, (float)s.fr_field_h, half_width(), HALF_HEIGHT, margin);
    action_frame_reach r = action_frame_none();
    for (int i = 0; i < count; i++) {
        for (int p = 0; p < bodies[i].body.points; p++) {
            float at[3];
            for (int k = 0; k < 3; k++)
                at[k] = bodies[i].feet[k] + bodies[i].body.point[p][k];
            action_frame_add(&r, &lens, s.fr_to, at);
        }
        action_frame_add(&r, &lens, s.fr_to, bodies[i].feet);
    }
    return action_frame_need(&r) > s.fr_to[3];
}

/* An effect's script has the game's camera: from its first move until that camera is back where it was. */
static int scripted_shot(int action, int game[2][3])
{
    int moving = &vs_effects_cameraInterpolationMode && vs_effects_cameraInterpolationMode != 0;
    int own[2][3];
    memcpy(own, game, sizeof own);
    if (&vs_effects_effectCamera && &vs_effects_enabledShakeChannels && vs_effects_enabledShakeChannels) { /* (without the shake) */
        memcpy(own[0], vs_effects_effectCamera.position, sizeof own[0]);
        memcpy(own[1], vs_effects_effectCamera.look_at, sizeof own[1]);
    }
    if (!action) {
        s.fr_away = 0;
    } else if (moving) {
        s.fr_away = 1;
    } else if (s.fr_away) {
        float gap = 0;
        for (int p = 0; p < 2; p++)
            for (int k = 0; k < 3; k++)
                gap = fmaxf(gap, fabsf((float)own[p][k] - (float)s.fr_home[p][k]) / 4096);
        s.fr_away = gap > 32;
    }
    if (!s.fr_away)
        memcpy(s.fr_home, own, sizeof s.fr_home);
    return s.fr_away && pc_action_camera_effects;
}
static int shot_shown(void) { return s.fr_away && (pc_action_camera_effects || pc_action_camera == PC_ACTION_CAMERA_ORIGINAL); }

static void frame_step(int action, unsigned t, int game[2][3], const int* position, const int* look_at)
{
    unsigned gap = s.fr_seen ? t - s.fr_vsync : 1;
    s.fr_seen = 1, s.fr_vsync = t;
    float dt = pc_clock_seconds_f((float)(gap < 1 ? 1 : gap > 8 ? 2 : gap));
    float share = pc_action_camera_ease > 0.001f ? dt / pc_action_camera_ease : 1;
    int scripted = s.fr_script;
    int wanted = action && pc_action_camera == PC_ACTION_CAMERA_STAYS;
    if (!action) { /* the player's view, for the next action */
        double d = 0;
        for (int k = 0; k < 3; k++)
            d += ((double)game[0][k] - game[1][k]) * ((double)game[0][k] - game[1][k]);
        s.fr_player = (float)(sqrt(d) / 4096);
        s.fr_base = s.fr_player / placed_zoom();
        s.fr_field_h = game_lens();
        s.fr_own = 0;
        if (s.fr_on && s.fr_zoomed > 0) /* the follow camera's zoom: the view an action left zooms with it while it eases back */
            s.fr_at[3] *= s.fr_zoomed, s.fr_from[3] *= s.fr_zoomed, s.fr_to[3] *= s.fr_zoomed;
    }
    s.fr_zoomed = 0;
    if (event_owned() || first_person()) { /* their own views, at once */
        frame_drop();
        return;
    }
    if (wanted && !s.fr_on) { /* an action begins: from the view last drawn */
        int fresh = s.last_valid && t - s.last_vsync <= 8;
        const int *p = fresh ? s.last_position : position, *l = fresh ? s.last_look : look_at;
        double d[3];
        for (int k = 0; k < 3; k++)
            d[k] = ((double)p[k] - l[k]) / 4096, s.fr_to[k] = (float)(l[k] / 4096.0);
        s.fr_to[3] = (float)sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        s.fr_yaw = (float)atan2(d[0], d[2]), s.fr_pitch = (float)atan2(d[1], sqrt(d[0] * d[0] + d[2] * d[2]));
        s.fr_turn = s.act_yaw - (fresh ? s.act_moved : 0); /* (that view was drawn before this step's turn) */
        if (s.fr_player <= 1)
            s.fr_player = s.fr_to[3], s.fr_base = s.fr_to[3] / placed_zoom();
        if (s.fr_field_h <= 0)
            s.fr_field_h = 0x200;
        memcpy(s.fr_at, s.fr_to, sizeof s.fr_at);
        memcpy(s.fr_from, s.fr_to, sizeof s.fr_from);
        s.fr_progress = 1, s.fr_arm = 0, s.fr_moved = 0, s.fr_solved = 0, s.fr_solves = s.fr_again = 0, s.fr_still = 1, s.fr_bodies = s.fr_framed = 0;
        s.fr_on = 1;
        s.fr_weight = s.fr_weight_from = s.fr_weight_to = 1, s.fr_weight_progress = 1;
    }
    if (s.fr_on)
        weight_to(wanted && !scripted ? 1 : 0);
    if (wanted) {
        static drawn_body bodies[ACTION_FRAME_BODIES];
        int count = action_bodies(bodies), first = !s.fr_solved;
        if (count > 0) {
            /* (a chained action keeps the framing unless someone new is not in it) */
            if (first || s.fr_moved || (!scripted && frame_lost(bodies, count)))
                frame_solve(bodies, count, first);
            s.fr_solved = 1;
        }
    }
    if (s.fr_progress < 1) {
        s.fr_progress = fminf(1, s.fr_progress + share);
        float k = ease01(s.fr_progress);
        for (int i = 0; i < 4; i++)
            s.fr_at[i] = s.fr_progress >= 1 ? s.fr_to[i] : s.fr_from[i] + (s.fr_to[i] - s.fr_from[i]) * k;
    }
    if (wanted && s.fr_own) /* the stick's zoom: his distance, at once */
        s.fr_at[3] = s.fr_from[3] = s.fr_to[3] = s.fr_player * s.act_zoom;
    if (s.fr_weight_progress < 1) {
        s.fr_weight_progress = fminf(1, s.fr_weight_progress + share);
        s.fr_weight = s.fr_weight_progress >= 1 ? s.fr_weight_to
                                                : s.fr_weight_from + (s.fr_weight_to - s.fr_weight_from) * ease01(s.fr_weight_progress);
    }
    if (s.fr_weight <= 0 && !wanted)
        s.fr_on = 0;
}

/* The framed view over the one given (the game's, with the stick's orbit): 1 when drawn. */
static int frame_view(int action, unsigned t, int game[2][3], int* position, int* look_at)
{
    int step = !s.fr_seen || t != s.fr_vsync;
    unsigned since = s.fr_seen ? t - s.fr_vsync : 1;
    if (step)
        frame_step(action, t, game, position, look_at);
    if (!s.fr_on || s.fr_weight <= 0)
        return 0;
    float yaw = s.fr_yaw + s.act_yaw - s.fr_turn, pitch = s.fr_pitch;
    if (!action) /* (the follow camera has taken the turn over: tick turns the view held with it) */
        yaw = s.fr_yaw, s.fr_turn = s.act_yaw;
    else if (step && s.fr_weight_to >= 1)
        s.fr_yaw = remainderf(yaw, 2 * PI), s.fr_turn = s.act_yaw;
    double dir[3] = { sin(yaw) * cos(pitch), sin(pitch), cos(yaw) * cos(pitch) };
    float distance = s.fr_at[3];
    /* Turned or zoomed by the stick, the arm stops before a surface as the follow camera's (stick_view). */
    if (pc_camera_stick_collision && distance > s.fr_base + 1 && (s.fr_own || s.act_yaw != 0)) {
        const float gap = 64;
        float unit[3] = { (float)dir[0], (float)dir[1], (float)dir[2] };
        float hit = free_arm_hit(s.fr_at, unit, s.fr_base, distance + gap);
        float limit = hit > 0 ? fminf(distance, fmaxf(s.fr_base, hit - gap)) : distance;
        if (s.fr_arm <= 0 || limit < s.fr_arm)
            s.fr_arm = limit;
        else if (step)
            s.fr_arm = fminf(limit, s.fr_arm + 1500 * pc_clock_seconds_f((float)(since > 4 ? 4 : since))); /* (as the follow camera's: zoom_values) */
        distance = fminf(distance, s.fr_arm);
    } else {
        s.fr_arm = 0;
    }
    /* The effects' shake, along this view's own axes (vs_effects_applyEffectCamera's offsets). */
    double shake[3] = { 0, 0, 0 };
    if (&vs_effects_effectCamera && &vs_effects_enabledShakeChannels && vs_effects_enabledShakeChannels) {
        const effect_camera* e = &vs_effects_effectCamera;
        double flat = -sin(pitch) * e->shake_vertical - cos(pitch) * e->shake_depth;
        shake[0] = cos(yaw) * e->shake_lateral + sin(yaw) * flat;
        shake[1] = cos(pitch) * e->shake_vertical - sin(pitch) * e->shake_depth;
        shake[2] = -sin(yaw) * e->shake_lateral + cos(yaw) * flat;
    }
    double w = s.fr_weight, look[3], arm[3];
    for (int k = 0; k < 3; k++) {
        s.fr_shake[k] = (float)(shake[k] / 4096);
        look[k] = look_at[k] + w * (s.fr_at[k] * 4096.0 + shake[k] - look_at[k]);
    }
    if (w >= 1) {
        for (int k = 0; k < 3; k++)
            arm[k] = dir[k] * distance * 4096;
    } else { /* between the two: their directions and distances, not a line that cuts across */
        double g[3] = { (double)position[0] - look_at[0], (double)position[1] - look_at[1], (double)position[2] - look_at[2] };
        double flat = sqrt(g[0] * g[0] + g[2] * g[2]), length = sqrt(flat * flat + g[1] * g[1]);
        double gy = atan2(g[0], g[2]), gp = atan2(g[1], flat);
        double y = gy + w * remainder(yaw - gy, 2 * PI), p = gp + w * (pitch - gp), d = length + w * (distance * 4096.0 - length);
        arm[0] = sin(y) * cos(p) * d, arm[1] = sin(p) * d, arm[2] = cos(y) * cos(p) * d;
    }
    for (int k = 0; k < 3; k++) {
        look_at[k] = (int)lrint(look[k]);
        position[k] = (int)lrint(look[k] + arm[k]);
    }
    double gx = (double)game[0][0] - game[1][0], gz = (double)game[0][2] - game[1][2];
    s.fr_view_yaw = (float)remainder(atan2(arm[0], arm[2]) - atan2(gx, gz), 2 * PI); /* from the game's own view */
    return 1;
}

/* The original framing's floor: how far the player's zoom in is let out so both are in the picture under the game's lens
 * and look-at, at most to the game's own distance. */
static void floor_step(int action, unsigned t, const int* position, const int* look_at)
{
    unsigned gap = t - s.floor_vsync;
    s.floor_vsync = t;
    float dt = pc_clock_seconds_f((float)(gap < 1 ? 1 : gap > 8 ? 2 : gap)), most = placed_zoom() < 1 ? 1 / placed_zoom() : 1, to = 1;
    int moved = 0;
    for (int k = 0; k < 3; k++) {
        moved |= abs(look_at[k] - s.floor_look[k]) > 4 * 4096;
        s.floor_look[k] = look_at[k];
    }
    int shown = action && shot_shown();
    if (shown && !s.shot && !s.fr_own) {
        s.shot = 1, s.shot_zoom = 1;
        memcpy(s.shot_home, s.fr_home, sizeof s.shot_home);
    } else if (s.shot && !shown && s.floor_at == 1) {
        s.shot = 0;
    }
    if (shown && s.shot) {
        to = most; /* the effect's own shot moves all the while: from the game's own distance, as it was made */
    } else if (action && pc_action_camera == PC_ACTION_CAMERA_ORIGINAL && !s.fr_own && s.act_zoom == 1 && most > 1) {
        to = fminf(s.floor_to, most);
        static drawn_body bodies[ACTION_FRAME_BODIES];
        int count = moved ? 0 : action_bodies(bodies); /* (once the game's look-at is there) */
        if (count > 0) {
            double d[3], length;
            float look[3];
            for (int k = 0; k < 3; k++)
                d[k] = ((double)position[k] - look_at[k]) / 4096, look[k] = (float)(look_at[k] / 4096.0);
            length = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            int h = game_lens(); /* (once it widens it goes on to 0x300: handle_combat_camera_zoom.zig) */
            action_frame_lens lens = action_frame_axes((float)atan2(d[0], d[2]) + s.act_yaw, (float)atan2(d[1], sqrt(d[0] * d[0] + d[2] * d[2])),
                (float)(h > s.fr_field_h ? (h > 0x300 ? h : 0x300) : h), half_width(), HALF_HEIGHT, 0);
            action_frame_reach r = action_frame_none();
            for (int i = 0; i < count; i++) {
                action_frame_box box = body_box(&bodies[i], body_room());
                action_frame_add_box(&r, &lens, look, &box);
            }
            if (length > 1)
                to = fminf(most, fmaxf(to, action_frame_need(&r) / (float)length));
        }
    }
    if (s.shot && !shown && action && s.fr_on && s.fr_weight < 1)
        to = s.floor_to; /* the framed view eases back over the shot: let out until it covers it */
    if (to != s.floor_to)
        s.floor_from = s.floor_at, s.floor_to = to, s.floor_progress = 0;
    if (s.fr_on && s.fr_weight >= 1) /* not in sight: at once, and the framed view's easing is the only one */
        s.floor_at = s.floor_from = s.floor_to, s.floor_progress = 1;
    if (s.floor_progress < 1) {
        s.floor_progress = pc_action_camera_ease > 0.001f ? fminf(1, s.floor_progress + dt / pc_action_camera_ease) : 1;
        s.floor_at = s.floor_progress >= 1 ? s.floor_to : s.floor_from + (s.floor_to - s.floor_from) * ease01(s.floor_progress);
    }
}

int pc_camera_stick_view(int action, int* position, int* look_at)
{
    unsigned t = now();
    if (!action)
        blow_ends();
    event_track(t);
    if ((eye.engaged || s.ey_w > 0) && (!s.ey_seen || t != s.ey_vsync))
        eye_step(t);
    if (s.ey_weight > 0) { /* the eye view replaces the game's camera (an action's too): no free view */
        s.act_drawn = 0;
        frame_drop();
        return eye_view(position, look_at);
    }
    int step = !s.act_seen || t != s.act_vsync;
    if (step)
        action_step(action, t);
    int game[2][3];
    memcpy(game[0], position, sizeof game[0]);
    memcpy(game[1], look_at, sizeof game[1]);
    if (step) {
        s.fr_script = scripted_shot(action, game);
        floor_step(action, t, position, look_at);
    }
    int carried = shot_view(position);
    s.act_drawn = stick_view(position, look_at) | carried;
    s.fr_view_yaw = s.act_yaw;
    if (carried)
        s.fr_view_yaw = (float)remainder(atan2((double)position[0] - look_at[0], (double)position[2] - look_at[2])
            - atan2((double)game[0][0] - game[1][0], (double)game[0][2] - game[1][2]), 2 * PI);
    s.act_drawn |= frame_view(action, t, game, position, look_at);
    memcpy(s.last_position, position, sizeof s.last_position);
    memcpy(s.last_look, look_at, sizeof s.last_look);
    s.last_vsync = t, s.last_valid = 1;
    return s.act_drawn;
}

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
static int view_to_drawn(const void* in, void* out);
int pc_camera_stick_to_drawn(const void* in, void* out, const void* current)
{
    return game_view_valid && !memcmp(current, &drawn_view, sizeof drawn_view) && view_to_drawn(in, out);
}
/* The same while the game's own view is in force (the actors being posed): what the picture shows of them is decided there. */
int pc_camera_stick_posed_to_drawn(const void* in, void* out, const void* current)
{
    return game_view_valid && !memcmp(current, &game_view, sizeof game_view) && view_to_drawn(in, out);
}
static int view_to_drawn(const void* in, void* out)
{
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
int pc_camera_stick_view_yaw(void) { return game_view_valid ? (int)lrintf(s.fr_view_yaw * (4096.0f / (2 * PI))) : 0; }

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
        "\"action_release\":%g,"
        "\"event\":{\"owned\":%d,\"steps\":%d},"
        "\"action\":{\"yaw\":%g,\"zoom\":%g,\"drawn\":%d,\"releasing\":%d,\"arm\":%g,\"hit\":%g,\"handovers\":%d,"
        "\"releases\":%d,\"steps\":%d,\"vsyncs_since_action\":%u,\"floor\":%g,"
        "\"frame\":{\"on\":%d,\"weight\":%g,\"look\":[%g,%g,%g],\"distance\":%g,\"to\":[%g,%g,%g,%g],\"progress\":%g,\"player\":%g,"
        "\"base\":%g,\"far\":%g,\"fit\":%g,\"bodies\":%d,\"framed\":%d,\"solves\":%d,\"again\":%d,\"still\":%d,\"own\":%d,"
        "\"walled\":%d,\"away\":%d,\"shake\":[%g,%g,%g],\"lens\":%d}},"
        "\"action_camera\":%d,\"action_camera_margin\":%g,\"action_camera_size\":%g,\"action_camera_ease\":%g,"
        "\"action_camera_room\":%g,\"action_camera_effects\":%d}",
        pc_camera_stick, pc_camera_stick_speed, pc_camera_stick_deadzone, pc_camera_stick_curve,
        pc_camera_stick_invert_x, pc_camera_stick_invert_y, pc_camera_stick_zoom, pc_camera_stick_zoom_speed,
        pc_camera_stick_zoom_min, pc_camera_stick_zoom_max, pc_camera_stick_zoom_pitch, pc_camera_stick_collision,
        pc_camera_stick_r3, pc_camera_stick_idle_reset, pc_camera_stick_keys, active, s.locked, s.stick[0],
        s.stick[1], s.shaped[0], s.shaped[1], s.rate, s.zoom, s.zoom_applied, s.room_zoom_max, s.room_extent,
        s.game_distance, s.desired, s.hit, s.arm, s.placed_distance, s.placed_pitch, s.placed_yaw, s.offset,
        s.ticks, s.turns, s.resets, s.ticked ? t - s.last_tick : 0, s.stick_yaw_valid ? s.stick_yaw : -1,
        first_person(), s.fp_looks, s.fp_yaw, s.fp_pitch, pc_camera_stick_menus, s.menu_context ? "\"" : "",
        s.menu_context ? s.menu_context : "null", s.menu_context ? "\"" : "", s.menu_allowed, s.menu_ticks,
        s.menu_places, s.menu_ticks ? t - s.menu_vsync : 0, pc_camera_stick_action_release,
        event_owned(), s.ev_steps, s.act_yaw * (180 / PI), s.act_zoom, s.act_drawn, s.act_releasing, s.act_arm, s.act_hit, s.act_handovers,
        s.act_releases, s.act_steps, s.act_last ? t - s.act_last : 0, s.floor_at, s.fr_on, s.fr_weight, s.fr_at[0], s.fr_at[1], s.fr_at[2],
        s.fr_at[3], s.fr_to[0], s.fr_to[1], s.fr_to[2], s.fr_to[3], s.fr_progress, s.fr_player, s.fr_base, s.fr_far, s.fr_fit, s.fr_bodies, s.fr_framed,
        s.fr_solves, s.fr_again, s.fr_still, s.fr_own, s.fr_walled, s.fr_away, s.fr_shake[0], s.fr_shake[1], s.fr_shake[2],
        pc_camera_lens_h(game_lens()), pc_action_camera, pc_action_camera_margin, pc_action_camera_size, pc_action_camera_ease,
        pc_action_camera_room, pc_action_camera_effects);
}
