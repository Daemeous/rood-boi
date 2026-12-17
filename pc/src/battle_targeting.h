/* Battle targeting hooks (rood.battle; pc/docs/Extensions.md "Battle targeting"; design
 * pc/docs/plans/2026-12-14-targeting-plugin-design.md). The game builds the target list and judges everything
 * (range, hit chance, the attack); a plugin reads the list and picks or attacks with an entry, through the game's own
 * selection and commit. No rule lives here: the choosing is the plugin's, the numbers (the hold) are its data.
 * Battle builds (pc/src/battle_targeting.c, compiled with the game headers). Every call is on the game thread. */
#ifndef ROOD_BATTLE_TARGETING_H
#define ROOD_BATTLE_TARGETING_H

#ifdef __cplusplus
extern "C" {
#endif

/* One entry of the game's list, in list order. */
typedef struct {
    int index;    /* 0-based, the list's own order */
    int actor;    /* the actor slot (0..15), -1 for an entry that is not an actor (a chest) */
    int limb;     /* the body part the entry aims at (-1: the body) */
    int hit;      /* the hit chance the screen shows, percent */
    int angle;    /* the signed turn from Ashley's facing to the entry's actor (a chest: its tile), 12-bit units (4096 a turn) */
    int distance; /* from Ashley to the same point, on the floor, world units */
    int enemy;    /* the actor is hostile (allegiance 4) */
} pc_battle_target;

/* The list as it is now: how many entries (at most max are copied), or -1 while no list is open. */
int pc_battle_targets(pc_battle_target* out, int max);
/* While a list is open (1): the action (its index), whether the screen is hidden (action mode), the highlighted entry
 * (-1 none; when the list opens, the game's own start: its default target) and whether it is the direct (first) list of
 * an action, the one the ○ attack has. */
/* The actor the last confirmed selection struck, while it stands: its turn from Ashley's facing and distance now
 * (pc_battle_targets' fields; index -1). 0 when none. */
int pc_battle_last_target(pc_battle_target* out);
int pc_battle_target_info(int* action, int* hidden, int* selected, int* direct);
/* The sides the open list's action may aim at, as the game's collectors decide who is listed (the action's category:
 * vs_battle_actionCategoryTargetActorMasks, an actor's allegiance against it, and vs_battle_actionCategoryIncludesSource
 * for Ashley himself): PC_BATTLE_SIDE_* bits, 0 while no list is open. The heals and buffs list Ashley (SELF, with ALLY
 * and ENEMY: a heal reaches the undead too) and the game's default is him; the attacks and the other spells do not. */
enum { PC_BATTLE_SIDE_SELF = 1, PC_BATTLE_SIDE_ALLY = 2, PC_BATTLE_SIDE_ENEMY = 4, PC_BATTLE_SIDE_NEUTRAL = 8 };
int pc_battle_target_sides(void);
/* Highlight entry `index` (as the d-pad would) / confirm with it (as ○ would): 1 when taken. */
int pc_battle_target_select(int index);
int pc_battle_target_attack(int index);
/* Start the game's own attack selection with the screen hidden, at the field's next free frame (the ○ attack's own
 * conditions apply: the weapon drawn, Ashley ready): 1 when asked. The list's event follows; given no attack the
 * selection is cancelled as ✕ would. */
int pc_battle_begin_attack(void);
/* Action mode (owned by one plugin): a tap of ○ with the weapon drawn starts the hidden selection, a hold of `hold`
 * seconds or more opens the usual screen. on 0 turns it off. */
void pc_battle_action_mode(int on, double hold);
int pc_battle_action_mode_state(double* hold);
/* The event's sink: the Lua host sets it ("battle.targets" to every plugin); NULL: none. */
typedef void (*pc_battle_targets_sink)(int count, int action, int hidden, int direct);
void pc_battle_set_targets_sink(pc_battle_targets_sink sink);
/* RPC battle_targets (dev_rpc.c): the list, the state and the counts, as JSON in out (its length). */
int pc_battle_targets_json(char* out, int size);

/* The game's side (the Zig battle program, declared in 146C.c / 5BF94.c for its c modules). */
enum { PC_ATTACK_GAME, PC_ATTACK_SCREEN, PC_ATTACK_HIDDEN, PC_ATTACK_WAIT };
int pc_battle_attack_button(int ready); /* field mode 1, where ○ attacks: what the frame does (PC_ATTACK_*) */
void pc_battle_attack_idle(void);       /* any other field mode: a ○ held for action mode is dropped */
int pc_battle_targets_hidden(void);     /* the selection now runs with its screen hidden */
void pc_battle_targets_begin(int action); /* a player's selection starts (vs_battle_beginActorActionSelection): its action */
int pc_battle_targets_opened(void);     /* the menu's first step: the event; hidden, the attack asked (>= 0), else -1 */
int pc_battle_targets_take_select(void);/* a highlight asked since (>= 0), -1 none */
int pc_battle_targets_take_attack(void);/* an attack asked since (>= 0), -1 none */
void pc_battle_targets_closed(void);    /* the menu closed (confirmed or cancelled) */

#ifdef __cplusplus
}
#endif
#endif
