/* Game state snapshot for the developer tools (dev_state.c). */
#ifndef PC_DEV_STATE_H
#define PC_DEV_STATE_H
#ifdef __cplusplus
extern "C" {
#endif
struct pc_dev_state {
    int valid, zone, room, start_state, music_id, music_slot;
    int hp, max_hp, mp, max_mp, risk, has_player, x, y, z, facing;
    int game_over, intro_state; /* vs_main_stateFlags: Game Over screen up; prologue */
    float sub_x, sub_y, sub_z; /* the player: the part of a unit it is drawn past x, y and z (analog_move.c pc_actor_subunit_offset) */
};
void pc_dev_state(struct pc_dev_state* out) __attribute__((weak));
/* The room's characters (battle builds; weak elsewhere), for the
 * interactive fog (fog_sim.cpp): at most `max`, Ashley (slot 0) first;
 * returns how many. */
struct pc_dev_actor {
    int slot; /* the actor slot vs_actors_actorRecords[slot]: 0 Ashley */
    float pos[3]; /* its feet, world units (y down): the game's whole units plus the fraction it is drawn past them */
    float sub[3]; /* that fraction (analog_move.c pc_actor_subunit_offset; |sub| < 1) */
    float height; /* it stands this tall (world units), whatever its pose now: the game's own, which an attack's line is tested with */
    float radius; /* its drop shadow's radius (world units): its footprint */
    int facing; /* 0..4095 */
    int weapon_drawn; /* battle mode (its weaponDrawn; Ashley's is the player's) */
};
int pc_dev_actors(struct pc_dev_actor* out, int max) __attribute__((weak));
/* An actor's body as it was last drawn (actor_native.c), for the depth of field's focus on a character
 * (post_profile.cpp): the middle of each of its skeleton's bones' vertices, and its head (the middle of the bones
 * whose middles stand within PC_DEV_BODY_HEAD of the highest, chosen when its skeleton first shows, so a raised arm
 * mid-swing never becomes its head), each as an offset from its feet (pc_dev_actors pos; world units, y down).
 * Returns 0 when the slot's body has not been drawn lately. */
#define PC_DEV_BODY_POINTS 64
#define PC_DEV_BODY_HEAD 30.0f /* (the eye view's head_depth default: camera_stick.c) */
struct pc_dev_body {
    int points;
    float head[3];
    float point[PC_DEV_BODY_POINTS][3];
};
int pc_dev_actor_body(int slot, struct pc_dev_body* out) __attribute__((weak));
/* The battle action running now (one at a time, any actor; scene_submit.inc
 * pc_battle_action): returns 0 when none. */
struct pc_dev_action {
    int actor; /* the performer's slot */
    int action; /* vs_main_actions index */
    int phase; /* _cameraMode: 5 an effect action casts, 7 a swing or a release starts, 8 a chain step, 9 ending */
    int chain; /* the chain step */
    int type; /* vs_main_actions type: 1 spell, 2 ability, 3 break art, 5 item, 6 base attack, 7 trap */
    int plain; /* a plain attack (no effect) */
    float aim[3]; /* its aim point, world units */
    int target; /* its first target's actor slot (-1: none, or a point) */
};
int pc_dev_battle_action(struct pc_dev_action* out) __attribute__((weak));
/* Every actor the running action targets (slots, area and point targets left out; at most `max`): the count. */
int pc_dev_battle_targets(int* out, int max) __attribute__((weak));
/* What BATTLE's camera steps toward now (scene_submit.inc
 * pc_battle_camera_focus), for the depth of field's camera subject
 * (post_profile.cpp): returns 0 outside the battle overlay's states. */
struct pc_dev_camera {
    int state; /* vs_battle_execMode: 2 the action state */
    int mode; /* _cameraMode */
    int candidate; /* modes 1 and 3: a target candidate is chosen (the targeting sphere's) */
    float candidate_pos[3]; /* its point (the body part's or the actor's), world units */
    int candidate_actor; /* its actor slot (-1: none) */
    int area; /* mode 2: an area point */
    float area_pos[3];
    float look_at[3]; /* the camera's look-at, world units */
};
int pc_dev_battle_camera(struct pc_dev_camera* out) __attribute__((weak));
#ifdef __cplusplus
}
#endif
#endif
