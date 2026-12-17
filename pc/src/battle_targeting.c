/* Battle targeting hooks (battle_targeting.h; rood.battle, pc/docs/Extensions.md "Battle targeting").
 *
 * The game's own pieces, unchanged in what they decide:
 *   the list       vs_battle_targetSphere->targetList0 / targetCount, filled by the collectors
 *                  (vs_battle_collectDirectActionTargets for the ○ attack) through vs_battle_setSphereTargets: actor,
 *                  limb and the hit chance the screen prints (vs_battle_previewActionAgainstLimb, not committed)
 *   the menu       vs_battle_updateTargetSelectionMenu (5BF94: step 0 opens it, 19 reads the pad, 20 confirms,
 *                  21 cancels); its first step calls pc_battle_targets_opened (the event, a highlight asked there
 *                  is taken before the rows are made), step 19 takes a later highlight as the d-pad moves the cursor
 *                  and an attack as ○ confirms it
 *   the attack     vs_battle_beginActorActionSelection(0, 1) and vs_battle_commitSelectedAction(1), the game's own
 *                  (battle_exec.zig field mode 1 calls pc_battle_attack_button where ○ attacks)
 * Hidden (action mode, rood.battle.begin_attack): the same selection without its screen: the room is not dimmed,
 * the sphere not drawn, and the menu's first step closes it at once with the plugin's entry (or none: ✕'s cancel).
 *
 * Action mode's ○: the press is held back; released before `hold` seconds (the game's own held count,
 * _buttonHeldFrameCount, in its 60ths) it starts the hidden selection, held to `hold` it opens the usual screen. A
 * press the field stops reading (a menu, a cutscene) is dropped. The settings (on, hold) are the plugin's, not game
 * state. */
#include "common.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/3A1A0.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/target_block.h"
#include "../../pc/src/game/SLUS_010.40/main.h"
#include "battle_targeting.h"

extern int snprintf(char*, unsigned long, const char*, ...);

extern D_800EB9B8_t* vs_battle_targetSphere;
extern u_int vs_battle_execMode;
extern u_int _cameraMode;
extern u_int _buttonHeldFrameCount[];
extern u_char vs_battle_actionCategoryIncludesSource[], vs_battle_actionCategoryTargetActorMasks[]; /* BATTLE's data */
int vs_actors_actorFacingDeltaToPoint(D_800F4538_t* actor, SVECTOR* point);

#define CIRCLE 0x20

/* The plugin's settings (host state: a save state or a rewind does not change them). */
static int mode_on __attribute__((section(".data.rood_host")));
static double mode_hold __attribute__((section(".data.rood_host"))) = 0.33;
static pc_battle_targets_sink sink __attribute__((section(".data.rood_host")));

/* The selection now: requests from Lua, the open list. */
static struct {
    int requested; /* begin_attack asked */
    int waiting;   /* action mode holds a ○ press */
    int hidden;    /* the selection runs without its screen */
    int open;      /* a list is open (between its first step and its close) */
    int select;    /* a highlight asked, -1 none */
    int attack;    /* an attack asked, -1 none */
    int attacked;  /* this list was confirmed by an attack asked */
    int action;    /* the open list's action */
} now = { 0, 0, 0, 0, -1, -1, 0, -1 };

/* What happened (RPC battle_targets: the tests; host state, so a rewind keeps the counts). */
static struct {
    unsigned events, shown, hidden_lists, attacks, cancels, selects, taps, holds;
    int last_count, last_attack, last_actor, last_limb, last_hidden;
} seen __attribute__((section(".data.rood_host"))) = { 0, 0, 0, 0, 0, 0, 0, 0, -1, -1, -1, -1, 0 };

static int list_ok(void)
{
    D_800EB9B8_t* s = vs_battle_targetSphere;
    return now.open && vs_battle_execMode == 2 && _cameraMode >= 1 && _cameraMode <= 3 && s && s->targetList0;
}

static int count_now(void)
{
    int n = (u_char)vs_battle_targetSphere->targetCount;
    return n > 24 ? 24 : n;
}

int pc_battle_targets(pc_battle_target* out, int max)
{
    D_800F4538_t* ashley = vs_actors_actorRecords[0];
    int n, i;
    if (!list_ok())
        return -1;
    n = count_now();
    for (i = 0; i < n && i < max; ++i) {
        const func_800C5798_t* row = &vs_battle_targetSphere->targetList0[i];
        pc_battle_target* t = &out[i];
        SVECTOR point;
        int id = row->actorId;
        t->index = i;
        t->actor = id < 16 && vs_battle_actors[id] ? id : -1;
        t->limb = (signed char)row->limb;
        t->hit = row->hitChance;
        t->enemy = t->actor >= 0 && vs_battle_actors[id]->allegiance == 4;
        if (t->actor >= 0 && vs_actors_actorRecords[id]) {
            point = vs_actors_actorRecords[id]->instance.position;
        } else {
            point.vx = (short)(row->positionXY & 0xFFFF);
            point.vy = (short)(row->positionXY >> 16);
            point.vz = (short)(row->positionZAndPad & 0xFFFF);
            point.pad = 0;
        }
        if (ashley) {
            int dx = point.vx - ashley->instance.position.vx, dz = point.vz - ashley->instance.position.vz;
            double d = 0;
            if (dx || dz) {
                /* sqrt by Newton's steps: no libm in the game units */
                double sq = (double)dx * dx + (double)dz * dz;
                d = sq;
                for (int k = 0; k < 40; ++k)
                    d = 0.5 * (d + sq / d);
            }
            t->angle = vs_actors_actorFacingDeltaToPoint(ashley, &point);
            t->distance = (int)(d + 0.5);
        } else {
            t->angle = 0;
            t->distance = 0;
        }
    }
    return n;
}

/* The actor the last confirmed selection struck (seen.last_actor) while it stands (HP above 0): its turn from Ashley's
 * facing and distance now, as pc_battle_targets gives them (index -1). 0 when none. */
int pc_battle_last_target(pc_battle_target* out)
{
    D_800F4538_t* ashley = vs_actors_actorRecords[0];
    int id = seen.last_actor;
    if (id <= 0 || id >= 16 || !vs_battle_actors[id] || !vs_actors_actorRecords[id] || !ashley)
        return 0;
    {
        vs_battle_actor2* stats = ((vs_battle_ActorStatsView*)vs_battle_actors[id])->stats;
        if (!stats || stats->currentHP == 0)
            return 0;
    }
    SVECTOR point = vs_actors_actorRecords[id]->instance.position;
    int dx = point.vx - ashley->instance.position.vx, dz = point.vz - ashley->instance.position.vz;
    double sq = (double)dx * dx + (double)dz * dz, d = sq;
    for (int k = 0; sq > 0 && k < 40; ++k)
        d = 0.5 * (d + sq / d);
    out->index = -1;
    out->actor = id;
    out->limb = seen.last_limb;
    out->hit = 0;
    out->enemy = vs_battle_actors[id]->allegiance == 4;
    out->angle = vs_actors_actorFacingDeltaToPoint(ashley, &point);
    out->distance = (int)(d + 0.5);
    return 1;
}

int pc_battle_target_info(int* action, int* hidden, int* selected, int* direct)
{
    if (!list_ok())
        return 0;
    if (action)
        *action = now.action;
    if (hidden)
        *hidden = now.hidden;
    if (selected) {
        int s = (u_char)vs_battle_targetSphere->selectedTarget;
        *selected = s < count_now() ? s : -1;
    }
    if (direct)
        *direct = _cameraMode == 1;
    return 1;
}

int pc_battle_target_sides(void)
{
    int category, mask, sides;
    if (!list_ok() || now.action < 0 || now.action > 255)
        return 0;
    /* (the collectors' test: an actor is listed when its allegiance (1 Ashley, 2 an ally, 4 hostile, 8 neutral) meets
     * the category's mask; Ashley, the source, only when the category includes him) */
    category = vs_main_actions[now.action].category;
    mask = vs_battle_actionCategoryTargetActorMasks[category];
    sides = mask & (PC_BATTLE_SIDE_ALLY | PC_BATTLE_SIDE_ENEMY | PC_BATTLE_SIDE_NEUTRAL);
    if ((mask & 1) && vs_battle_actionCategoryIncludesSource[category])
        sides |= PC_BATTLE_SIDE_SELF;
    return sides;
}

int pc_battle_target_select(int index)
{
    if (!list_ok() || index < 0 || index >= count_now())
        return 0;
    now.select = index;
    seen.selects++;
    return 1;
}

int pc_battle_target_attack(int index)
{
    if (!list_ok() || index < 0 || index >= count_now())
        return 0;
    now.attack = index;
    return 1;
}

int pc_battle_begin_attack(void)
{
    if (list_ok())
        return 0;
    now.requested = 1;
    return 1;
}

void pc_battle_action_mode(int on, double hold)
{
    mode_on = on != 0;
    if (hold >= 0)
        mode_hold = hold;
    if (!mode_on)
        now.waiting = 0;
}

int pc_battle_action_mode_state(double* hold)
{
    if (hold)
        *hold = mode_hold;
    return mode_on;
}

void pc_battle_set_targets_sink(pc_battle_targets_sink s) { sink = s; }

int pc_battle_attack_button(int ready)
{
    now.hidden = now.open = 0; /* the field is free: no selection runs */
    if (now.requested) {
        now.requested = 0;
        now.waiting = 0;
        if (ready) {
            now.hidden = 1;
            return PC_ATTACK_HIDDEN;
        }
    }
    if (!mode_on || !ready) {
        now.waiting = 0;
        return PC_ATTACK_GAME;
    }
    if (now.waiting) {
        if (vs_main_buttonsState & CIRCLE) {
            if (_buttonHeldFrameCount[5] >= mode_hold * 60.0) {
                now.waiting = 0;
                seen.holds++;
                return PC_ATTACK_SCREEN;
            }
            return PC_ATTACK_WAIT;
        }
        now.waiting = 0;
        if (vs_main_buttonsReleased & CIRCLE) { /* let go this frame: a tap */
            seen.taps++;
            now.hidden = 1;
            return PC_ATTACK_HIDDEN;
        }
        return PC_ATTACK_GAME; /* let go while the field was not reading it */
    }
    if (vs_main_buttonsPressed.all & CIRCLE) {
        if (mode_hold <= 0) {
            seen.holds++;
            return PC_ATTACK_SCREEN;
        }
        now.waiting = 1;
        return PC_ATTACK_WAIT;
    }
    return PC_ATTACK_GAME;
}

void pc_battle_attack_idle(void)
{
    now.waiting = 0;
    now.requested = 0;
}

int pc_battle_targets_hidden(void) { return now.hidden; }

void pc_battle_targets_begin(int action) { now.action = action; }

int pc_battle_targets_opened(void)
{
    int count, action = now.action, direct = _cameraMode == 1;
    now.open = 1;
    now.attacked = 0;
    now.select = now.attack = -1;
    count = vs_battle_targetSphere && vs_battle_targetSphere->targetList0 ? count_now() : 0;
    seen.events++;
    if (now.hidden)
        seen.hidden_lists++;
    else
        seen.shown++;
    seen.last_count = count;
    seen.last_hidden = now.hidden;
    if (sink)
        sink(count, action, now.hidden, direct);
    return now.hidden ? pc_battle_targets_take_attack() : -1; /* shown: the pad's step takes it */
}

int pc_battle_targets_take_select(void)
{
    int s = now.select;
    now.select = -1;
    return s;
}

int pc_battle_targets_take_attack(void)
{
    int a = now.attack;
    now.attack = -1;
    if (a >= 0 && list_ok() && a < count_now()) {
        const func_800C5798_t* row = &vs_battle_targetSphere->targetList0[a];
        seen.attacks++;
        now.attacked = 1;
        seen.last_attack = a;
        seen.last_actor = row->actorId;
        seen.last_limb = (signed char)row->limb;
        return a;
    }
    return -1;
}

void pc_battle_targets_closed(void)
{
    if (now.open && now.hidden && !now.attacked)
        seen.cancels++;
    now.open = now.hidden = 0;
    now.select = now.attack = -1;
}

int pc_battle_targets_json(char* out, int size)
{
    pc_battle_target list[24];
    int n = pc_battle_targets(list, 24), len, action = -1, hidden = 0, selected = -1, direct = 0,
        sides = pc_battle_target_sides();
    double hold = 0;
    int on = pc_battle_action_mode_state(&hold);
    pc_battle_target_info(&action, &hidden, &selected, &direct);
    len = snprintf(out, size,
        "{\"open\":%d,\"action\":%d,\"sides\":%d,\"hidden\":%d,\"selected\":%d,\"direct\":%d,\"action_mode\":%d,\"hold\":%.3f,"
        "\"waiting\":%d,\"events\":%u,\"shown\":%u,\"hidden_lists\":%u,\"attacks\":%u,\"cancels\":%u,\"selects\":%u,"
        "\"taps\":%u,\"holds\":%u,\"last_count\":%d,\"last_attack\":%d,\"last_actor\":%d,\"last_limb\":%d,"
        "\"last_hidden\":%d,\"targets\":[",
        n >= 0, action, sides, hidden, selected, direct, on, hold, now.waiting, seen.events, seen.shown, seen.hidden_lists,
        seen.attacks, seen.cancels, seen.selects, seen.taps, seen.holds, seen.last_count, seen.last_attack,
        seen.last_actor, seen.last_limb, seen.last_hidden);
    for (int i = 0; i < n && len < size; ++i)
        len += snprintf(out + len, size - len,
            "%s{\"index\":%d,\"actor\":%d,\"limb\":%d,\"hit\":%d,\"angle\":%d,\"distance\":%d,\"enemy\":%d}",
            i ? "," : "", list[i].index, list[i].actor, list[i].limb, list[i].hit, list[i].angle, list[i].distance,
            list[i].enemy);
    if (len < size)
        len += snprintf(out + len, size - len, "]}");
    return len < size ? len : -1;
}
