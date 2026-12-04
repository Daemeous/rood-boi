/* Analog movement: Ashley walks and runs by the left stick's angle and
 * travel (BATTLE vs_actors_updateAshleyMovementInput, the player's movement input). The original
 * reads the D-pad (eight directions, or the right-stick-shaped mode 7 pad that
 * the PC never presents); with the setting analog_move on, a left stick past
 * its dead zone gives the heading at any angle instead. The D-pad, the keyboard and the
 * stick's own D-pad bits (menus, and movement with the setting off) are unchanged; R2 still walks.
 *
 * Speed (analog_pace): 1 (default) the stick's pressure is the speed, continuous: from the dead
 * zone's edge (analog_min_speed percent of the run) to the full push (the run), along the curve
 * analog_curve (percent: 100 linear, more is gentler at the start); 0 the original's two paces
 * (at or past analog_run percent of the travel the run, below it the walk R2 held gives).
 *
 * The animation: the original plays one stride cycle (13 frames a foot) at the walk and at the run alike
 * (the run cycle's speed test never passes for Ashley), so the feet slide at the walk. With a continuous speed the cycle's
 * playback rate follows the speed (analog_anim_rate percent: 0 the original's fixed rate, 100 the feet
 * keep up exactly), counted in whole game frames with a carried fraction (pc_analog_anim_steps).
 *
 * The step: the engine truncates each frame's step to whole units, which bends the heading by up to a few degrees
 * at small speeds; pc_analog_step_remainder gives each actor the fraction it lost, carried to the next frame
 * (Ashley under analog_move; the enemies under enemy_free_angle).
 *
 * Interaction (chests, doors, blocks, the one-tile step lock): the game reads the nearest of the four
 * tile directions from Ashley's facing; pc_analog_cardinal keeps the one it chose until the facing has moved
 * analog_hysteresis degrees past the boundary, so a stick held at 45 degrees picks one side and keeps it
 * (only while the stick was the last input: the D-pad's rounding is the original's).
 *
 * Settings in project_settings.cpp (analog_move default on: a gamepad's stick; the keyboard has none). */
#include "analog_state.h"
#include "boot_controller.h"
#include <math.h>
#include <stdlib.h>

extern int pc_analog_move, pc_analog_dead_zone, pc_analog_run, pc_analog_pace, pc_analog_curve, pc_analog_min_speed,
    pc_analog_anim_rate, pc_analog_hysteresis, pc_enemy_free_angle, pc_anim_blend;
extern int pc_vertex_snap; /* render.c: the PS1's whole-unit positions */
extern int pc_rpc_left_stick(float out[2]) __attribute__((weak)); /* dev_rpc.c: input {left_stick} */

#define ACTORS PC_ANALOG_ACTORS
#define sticky pc_analog_st.sticky
#define latch pc_analog_st.latch
#define anim_acc pc_analog_st.anim_acc
#define remainders pc_analog_st.remainders
/* Set by pc_analog_move_get each frame, before the movement and the animation use them: not carried. */
static int active;   /* the stick moved Ashley this frame */
static int run_frac; /* 4096 = the run: this frame's continuous speed (0: not a continuous speed) */
static int pose_acc; /* her stride's carried fraction (1/256 tick) this frame when it plays below the tick rate, else 0 */

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* photo.cpp: a plugin captures the input, or a photo mode render runs (the game from the frozen moment): the game sees
 * no buttons (boot_window.c pc_window_buttons) and no live stick. */
extern int pc_photo_input_captured __attribute__((weak));
extern int pc_photo_rendering __attribute__((weak));
extern unsigned pc_vsync_count(void);
/* photo.cpp's history: the sticks the game read while the hold's lead ran, given back to a render that replays them. */
extern int pc_photo_history_replaying(void) __attribute__((weak));
extern void pc_photo_history_note_stick(int which, unsigned vsync, const float v[2], int valid) __attribute__((weak));
extern int pc_photo_history_take_stick(int which, unsigned vsync, float v[2], int* valid) __attribute__((weak));

/* The left stick (-1..1, down +y): the RPC's hold, else the gamepad. While the photo mode has the input its camera is
 * the stick's. A render that replays the lead's frames (photo.cpp) reads the stick as it was read live at each vsync.
 * One that has no lead (the hold was asked while the RPC held the game) runs from the held moment instead, and would
 * walk Ashley and run his stride at the stick's pace, camera step after step: it sees the stick as the last live frame
 * read it (frozen at capture), and her pose is the one play would draw next, at the blend fraction she was last drawn at. */
static void stick(float out[2])
{
    if (&pc_photo_rendering && pc_photo_rendering && pc_photo_history_take_stick && pc_photo_history_take_stick(1, pc_vsync_count(), out, NULL))
        return;
    if ((&pc_photo_input_captured && pc_photo_input_captured) || (&pc_photo_rendering && pc_photo_rendering)) {
        out[0] = pc_analog_st.last_stick[0];
        out[1] = pc_analog_st.last_stick[1];
        return;
    }
    if (!(pc_rpc_left_stick && pc_rpc_left_stick(out)))
        pc_controller_left_stick(out);
    pc_analog_st.last_stick[0] = out[0];
    pc_analog_st.last_stick[1] = out[1];
    if (pc_photo_history_note_stick)
        pc_photo_history_note_stick(1, pc_vsync_count(), out, 1);
}

/* The movement the stick asks for: *x and *z in the pad vector's units (ratan2's arguments, x
 * reversed: left is +, forward is -; 12-bit fixed point of the stick's travel), *frac the speed as a
 * fraction of the run, 4096 = the run (the D-pad's pace), or -1 for the walk (R2's pace). `dpad`: the D-pad
 * is held (the stick's turn to be, or not, the last input). 0 (the d-pad decides) when the setting is off or the
 * stick is inside its dead zone. */
int pc_analog_move_get(int* x, int* z, int* frac, int dpad)
{
    active = 0;
    run_frac = 0;
    if (!pc_analog_move) {
        sticky = 0;
        return 0;
    }
    float s[2];
    stick(s);
    float travel = sqrtf(s[0] * s[0] + s[1] * s[1]);
    float dead = clampi(pc_analog_dead_zone, 0, 95) / 100.0f;
    if (travel <= dead || travel <= 0) {
        if (dpad)
            sticky = 0;
        return 0;
    }
    float k = 4096.0f / (travel > 1 ? travel : 1);
    *x = (int)lrintf(-s[0] * k);
    *z = (int)lrintf(s[1] * k);
    if (!(*x || *z))
        return 0;
    if (pc_analog_pace == 0) {
        *frac = travel * 100.0f >= (float)pc_analog_run ? 4096 : -1;
    } else {
        float t = travel >= 1 ? 1.0f : (travel - dead) / (1 - dead);
        float curve = clampi(pc_analog_curve, 25, 400) / 100.0f;
        float low = clampi(pc_analog_min_speed, 0, 50) / 100.0f;
        float f = low + (1 - low) * powf(t, curve);
        *frac = clampi((int)lrintf(f * 4096.0f), 1, 4096);
        run_frac = *frac;
    }
    active = 1;
    sticky = 1;
    return 1;
}

/* The transition screens never read the pad: nothing moves her. */
void pc_analog_move_idle(void)
{
    active = 0;
    run_frac = 0;
}

/* The playback steps of Ashley's stride this frame: `base` whole frames in the original (the animation's
 * speed from the game: 1, 2 hasted); the stride animations walk, run and back (13..16, 19, 20, with the
 * drawn-weapon variants 100 more) follow the speed under a continuous analog pace, and stand still or go
 * on at a fraction of the rate (the fraction carried between frames). Else `base` itself. */
int pc_analog_anim_steps(int slot, int base, int animation)
{
    int id = animation >= 100 ? animation - 100 : animation;
    int stride = (id >= 13 && id <= 16) || id == 19 || id == 20;
    pose_acc = 0;
    if (slot == 0 && stride && pc_analog_move && &pc_photo_rendering && pc_photo_rendering
        && !(pc_photo_history_replaying && pc_photo_history_replaying())) {
        /* A photo render: her stride stays on the tick it was drawn at (the carried fraction, which the blend draws, is
         * the held moment's: anim_acc is restored with the state), so the held picture of her is the last live one. */
        pose_acc = anim_acc;
        return 0;
    }
    if (slot != 0 || !active || !run_frac || pc_analog_anim_rate <= 0 || !stride || base <= 0) {
        anim_acc = 0;
        return base;
    }
    float k = clampi(pc_analog_anim_rate, 0, 100) / 100.0f;
    float rate = 1.0f - (1.0f - run_frac / 4096.0f) * k;
    anim_acc += base * (int)lrintf(rate * 256.0f);
    int steps = anim_acc >> 8;
    anim_acc &= 255;
    pose_acc = anim_acc;
    return steps;
}

/* Where her stride is between its ticks, as 0..255 of the way to the next (0: it is on a tick, or not a slowed stride):
 * what pose_blend.c draws the pose at (scaled by the setting anim_blend, percent). Read once a frame, after pc_analog_anim_steps. */
int pc_analog_pose_progress(void)
{
    int acc = pose_acc * clampi(pc_anim_blend, 0, 100) / 100;
    pose_acc = 0;
    return acc;
}

/* Where actor `index`'s lost step fractions are kept (two ints: x, z, in units / 0x1000000), or NULL when
 * its steps stay as the original truncates them. */
int* pc_analog_step_remainder(int index)
{
    if (index < 0 || index >= ACTORS)
        return 0;
    int gate = index == 0 ? (pc_analog_move && active) : pc_enemy_free_angle != 0;
    if (!gate) {
        remainders[index][0] = remainders[index][1] = 0;
        return 0;
    }
    return remainders[index];
}

/* Where an actor truly is, past the whole units its position holds (pc_analog_st.subunit; the game's position, collision, AI and saves
 * never read it, the drawn actor does: actor_prepare.c pc_actor_bone_links). Two of the game's moves lose a fraction of a unit
 * from the whole-unit position, and their fractions are known:
 * - a carried step (above): the game's step code calls pc_actor_step_applied once it has landed whole; the actor is the remainder
 *   past its position;
 * - an eased move (vs_actors_setActorTranslation with a frame count: knockbacks, scripted slides, ledge climbs): the game moves a
 *   fraction of what is left each tick, truncated to whole units. pc_actor_ease_started notes where it began, what it covers and
 *   how long; pc_actor_ease_stepped, after each tick, puts the actor where a uniform move would be, if the game is doing what was
 *   noted (the frames left, and what is left to cover, as they should be), else the record is dropped.
 * Whenever the actor's position is anything but where a record left it (a teleport, a knockback, a load: another writer) the record
 * is void, and a fraction is never a whole unit: the drawn position stays within a unit of the game's. */
/* (pc_analog_st.subunit: saved and rewound with the game's state, so a resumed run draws the actor where the continuous one does.) */
static struct pc_actor_sub* sub_of(int index) { return index >= 0 && index < ACTORS ? &pc_analog_st.subunit[index] : 0; }

static void sub_set(struct pc_actor_sub* r, const int at[3], const float sub[3])
{
    for (int a = 0; a < 3; a++) {
        r->at[a] = at[a];
        r->sub[a] = sub[a] > 0.99f ? 0.99f : sub[a] < -0.99f ? -0.99f : sub[a];
    }
    r->valid = 1;
}

void pc_actor_step_applied(int index, int x, int y, int z)
{
    struct pc_actor_sub* r = sub_of(index);
    if (!r)
        return;
    r->ease = 0;
    const int at[3] = { x, y, z };
    const float sub[3] = { remainders[index][0] / 16777216.0f, 0, remainders[index][1] / 16777216.0f };
    sub_set(r, at, sub);
}

void pc_actor_ease_started(int index, const int position[3], const int delta[3], int frames)
{
    struct pc_actor_sub* r = sub_of(index);
    if (!r)
        return;
    r->valid = r->ease = 0;
    if (frames <= 0)
        return;
    for (int a = 0; a < 3; a++)
        r->start[a] = position[a], r->delta[a] = delta[a];
    r->frames = frames, r->done = 0, r->ease = 1;
    /* The game's steps (vs_actors_updateMotionAndLookAt): a tick moves by what is left over the ticks left, truncated to whole units. Played
     * through here, its worst distance from the uniform move: past a unit, the distance drawn is scaled to stay under one (a smooth path
     * that follows the game's, not one that is held at a unit from it and jumps back). */
    for (int a = 0; a < 3; a++) {
        double worst = 0;
        int left = delta[a], position = 0;
        for (int tick = 1; tick <= frames && frames <= 4096; tick++) {
            int step = left / (frames - tick + 1);
            left -= step, position += step;
            double dev = fabs((double)delta[a] * tick / frames - position);
            worst = dev > worst ? dev : worst;
        }
        r->gain[a] = worst > 0.98 ? (float)(0.98 / worst) : 1.0f;
    }
}

/* After a tick's step of an eased move: position, what is left to cover (the actor's unk34), the frames left (the actor's translationFrames). */
void pc_actor_ease_stepped(int index, const int position[3], const int left[3], int frames_left)
{
    struct pc_actor_sub* r = sub_of(index);
    if (!r || !r->ease)
        return;
    r->valid = 0;
    int ok = ++r->done == r->frames - frames_left && frames_left >= 0;
    for (int a = 0; a < 3; a++)
        ok &= position[a] + left[a] == r->start[a] + r->delta[a];
    if (!ok || frames_left == 0) {
        r->ease = 0;
        return;
    }
    float sub[3];
    for (int a = 0; a < 3; a++)
        sub[a] = r->gain[a] * (float)((double)r->start[a] + (double)r->delta[a] * r->done / r->frames - position[a]);
    sub_set(r, position, sub);
}

/* What each actor's body was last drawn past the game's offset (actor_prepare.c), for the drop shadow and the weapon drawn after it. */
static struct { int at[3], valid; float fraction[3], carried[3]; } drawn[PC_ANALOG_ACTORS];
void pc_actor_drawn_note(int slot, const int at[3], const float fraction[3], const float carried[3])
{
    if (slot < 0 || slot >= ACTORS)
        return;
    drawn[slot].valid = at != 0;
    for (int a = 0; at && a < 3; a++)
        drawn[slot].at[a] = at[a], drawn[slot].fraction[a] = fraction[a], drawn[slot].carried[a] = carried[a];
}
int pc_actor_drawn_get(int slot, const int at[3], int carried, float out[3])
{
    out[0] = out[1] = out[2] = 0;
    if (pc_vertex_snap || slot < 0 || slot >= ACTORS || !drawn[slot].valid)
        return 0;
    for (int a = 0; a < 3; a++)
        if (drawn[slot].at[a] != at[a])
            return 0;
    const float* from = carried ? drawn[slot].carried : drawn[slot].fraction;
    out[0] = from[0], out[1] = from[1], out[2] = from[2];
    return 1;
}

/* The fraction of a unit actor `index` is drawn past (x, y, z), its game position: zeros when it is where the game says. */
int pc_actor_subunit_offset(int index, int x, int y, int z, float out[3])
{
    const struct pc_actor_sub* r = sub_of(index);
    out[0] = out[1] = out[2] = 0;
    if (pc_vertex_snap || !r || !r->valid || r->at[0] != x || r->at[1] != y || r->at[2] != z)
        return 0;
    out[0] = r->sub[0], out[1] = r->sub[1], out[2] = r->sub[2];
    return 1;
}

/* The nearest of the four tile directions of a facing (0 = -z, 1 = -x, 2 = +z, 3 = +x), given as the game computes it,
 * (facing + 0x200) & 0xFFF: the original's quotient by 0x400, with hysteresis while the stick was the last input. */
int pc_analog_cardinal(int biased)
{
    int facing = biased - 0x200;
    int nearest = biased / 0x400;
    int band = 0x200 + (int)lrintf(clampi(pc_analog_hysteresis, 0, 44) * 4096.0f / 360.0f);
    if (pc_analog_move && sticky && latch >= 0 && band > 0x200) {
        int d = (facing - latch * 0x400) & 0xFFF;
        if (d > 0x800)
            d -= 0x1000;
        if (abs(d) <= band)
            return latch;
    }
    latch = nearest;
    return nearest;
}
