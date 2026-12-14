# Targeting plugin and the shortcut menu's tap option (design, 2026-12-14)

## Why

Combat in the game is a menu: ○ with the weapon drawn opens the target sphere, the player walks a list of body parts and confirms. The owner wants an
optional, more direct feel (closer to an action game) without changing the game's rules: the game still decides what is in range, the hit chance and
the attack; only the choosing gets faster. A second, separate change is an accessibility option for the held L2 shortcut menu.

## Goals

1. Plugin hooks for battle targeting, so any plugin can read the game's target list and pick or attack with an entry.
2. `rood.targeting`, an optional plugin (off by default, Options > Plugins, like `rood.storage`), with three switches, each on its own:
   - **Facing target**: the target screen opens on the enemy nearest Ashley's facing.
   - **Best body part**: on that enemy, the body part with the highest hit chance.
   - **Action mode**: a tap of ○ (weapon drawn) picks both and attacks with no target screen; holding ○ about a third of a second opens the usual
     screen. Chains and defence work as now: the attack is the game's normal attack.
3. Options: the L2 shortcut menu can be held (today) or tapped open and tapped (or ✕) closed. An accessibility setting, not part of the plugin.

## Non-goals

No change to range, hit chance, damage or the AI. No new targeting rules for spells or area actions in this change (the hooks report what the game
lists for them, the plugin only acts on direct melee actions). Over-the-shoulder camera and free camera during actions are separate work.

## How the game does it today (code)

- ○ with the weapon drawn: `battle_exec.zig` execMode 1 calls `vs_battle_beginActorActionSelection(0, 1)`; `vs_battle_waitToCommitInitialTarget.zig`
  polls `vs_battle_updateTargetSelectionMenu` (step machine, step 19 is the input: ○ confirm, ✕ cancel, L2 next group, d-pad moves) and on 1 copies
  the index to `selectedTargetPreviewIndex` and calls `vs_battle_commitSelectedAction(1)`.
- The list: `vs_battle_collectDirectActionTargets.zig` (and the area/ground/environment collectors) fill `previews[]` entries of actor, limb and
  `hitChance` (from `vs_battle_previewActionAgainstLimb`, i.e. `_doesAttackHit`'s threshold, not committed) and hand them to
  `vs_battle_setSphereTargets`.
- Facing: `actor->instance.facing` (12-bit); `vs_actors_actorFacingDeltaToPoint` gives the signed turn to a point.
- L2 held: `battle_exec.zig` 144-147 -> `vs_field_beginShortcutMenu` (execMode 6); release -> `vs_field_endShortcutMenu`.

## Approaches considered

- **A. Hooks expose the game's own list; the plugin chooses (picked).** The game builds the list and judges everything; Lua scores and picks. The
  plugin's rules stay data and Lua (tunable, replaceable by other plugins); the C/Zig side is small and rule-free.
- B. All in the game code behind settings. Faster to write, but the choosing rules become hard-coded and other plugins cannot reuse them.
- C. A plugin that injects button presses to drive the menu. No new hooks, but fragile (timing, menu steps) and slow (the menu still opens).

## Design

- **Hooks** (`rood.battle`, a new Lua module beside `lua_api_game.cpp`), valid while the target list exists:
  - `rood.battle.targets()` -> array of `{ index, actor, limb, hit, angle, distance, enemy }`: the game's entries in list order, `hit` the shown
    percentage, `angle` the signed turn from Ashley's facing in degrees, `distance` in world units.
  - `rood.battle.select(index)` highlights an entry (as the d-pad would).
  - `rood.battle.attack(index)` confirms with that entry (as ○ would), through the game's own commit.
  - Event `battle.targets` when a list is ready (the target screen opens, or action mode asks for one), so a plugin can preselect.
  - Action mode needs the list without the screen: a hook `rood.battle.begin_attack()` starts the game's own selection with the screen hidden; the
    event then fires and the plugin attacks or, given nothing, the selection is cancelled as ✕ would.
- **Plugin scoring** (settings in the plugin's data, shown on its page): cone half-angle 60°, score = |angle| first, distance breaks ties; nothing in
  the cone -> nearest overall. Best part = highest `hit`, ties to list order. Hold threshold 0.33 s.
- **○ in action mode**: the hold is measured on the press: released before the threshold -> `begin_attack`; held past it -> the usual screen.
  Weapon sheathed: ○ draws it as now.
- **L2 tap option**: a setting `shortcut_menu = hold | tap`; tap opens on press and closes on the next L2 or ✕, or when a shortcut is chosen.

## Tests (proof)

RPC-driven battle scene (a fight in a known room with two enemies at different angles):
- `targets()` matches the screen's list (count, actors, hit chances).
- Facing target and best part preselect the expected entry; turning Ashley changes the pick.
- Action mode: a tap commits an attack on the expected actor and limb with no target screen; a hold opens the screen; plugin off -> unchanged.
- L2 tap: opens on tap, stays open with L2 up, closes on L2/✕/selection; hold mode unchanged.

## Left to the builder

Names inside the C/Zig side, where the hidden-screen flag lives, how the event reaches Lua, the test room.

## As built (2026-12-14)

- **✕ in the tapped shortcut menu.** In the code ✕ is the shortcut menu's slot 4 (`battle_exec.zig` field mode 6: ○ 1, △ 2,
  □ 3, ✕ 4, the d-pad 5-8), so it cannot only close. Tapped open, ✕ picks slot 4's shortcut when it holds one (which closes
  the menu, as any chosen shortcut does) and closes the menu when the slot is empty. L2 again always closes.
- **Where the hold is timed.** The ○ press is held back and timed in the game's side (`battle_targeting.c`), by the game's own
  held count (`_buttonHeldFrameCount`, 60ths); the threshold is the plugin's setting, given through
  `rood.battle.action_mode{hold}` (owned by the plugin, off when it unloads). A Lua tick would see the release a vsync late
  and the field would already have read the press. A tap starts the hidden selection directly; `begin_attack()` is the same
  entry for any other plugin.
- **angle / distance** are of the entry's actor (its position), so all of an actor's parts share them (a chest: its tile);
  distance is on the floor. `index` is 1-based in Lua (0-based in the RPC).
- **The hidden selection** skips the room's dim (`vs_battle_beginActorActionSelection`), the sphere's drawing and the menu's
  rows and box; it closes at the menu's first step. Shown, an `attack` asked during the event waits for the menu's pad step
  (as ○ would), a `select` there is the cursor's start (no sound).
- **Test room**: the Wine Cellar's zone 9 room 18 (RPC `room_goto` with enemies, no scripts) has two humanoids with five
  body parts each and hit chances that differ by part; `targeting_smoke` stores their positions at 40 and 20 degrees
  either side of Ashley, 130 units out.
