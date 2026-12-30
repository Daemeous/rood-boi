# Save anywhere, autosave, Rest, and room state in saves: design

Date: 2026-12-25. Status: draft for the owner's approval.

## Intent

Losing progress should not happen. Save states are memory images tied to one
build, so a new version can't load them, and that cost the owner an hour of
play. Real game saves are versioned JSON and carry across versions. This
work makes real saves easy to take: anywhere it is safe, automatically when a
room is clear, and with an optional Rest at save points. The goal is
convenience; the safety of progress follows from saves being real saves.

## Goals

- **Save anywhere.** DATA > Save works whenever the room is clear and nothing
  special is going on. A refused save says why.
- **Autosave.** A real save, written to its own rotating slots (never a manual
  slot), when a room becomes clear (its last enemy falls) and when Ashley
  enters a room that is already clear. The same safety rules apply.
- **Rest.** A new entry on the main (field) menu, greyed out unless Ashley
  stands on a save point. With the room clear it refills HP and MP and sets
  Risk to 0.
- **Room state in saves.** Loading a save made away from a save point puts the
  player back as they were: enemies that were killed stay dead, crates stay
  where they were pushed, spent traps stay spent, puzzles keep their state.

## Non-goals

- Making save states portable across versions. They stay a quick
  experimenting tool. Moving them onto the saves' representation is separate
  (T12 run 2).
- Changing what save points do when these options are off.
- New save or load screens. Save anywhere and autosave rows use the existing
  list, with a proper room name and picture.

## Anti-goals (failure even if it "works")

- A load that silently restores a room wrong: a reset crate puzzle that
  strands the player, or enemies back in a room that was cleared.
- A save taken during a cutscene, a timer, Time Attack, a boss, or mid-action,
  which loads into a broken state.
- An autosave overwriting a manual save.
- Any of this changing the game for a player who hasn't turned it on.

## Constraints

- Gameplay-changing quality of life is optional and off by default, like the
  storage extras. Vanilla stays classic.
- Saves stay the versioned JSON format (game_save.cpp). New data goes in new
  named, validated fields with a version bump and migration. No raw memory.
- Look and feel tunables (autosave slot count, the menu label) live in data,
  not constants.

## What exists today (from the survey)

- A save already records Ashley's cell, layer and facing (4 directions), not
  the save point (`vs_save_captureAshleySnapshot`). Load enters the room at
  that cell through the door record. The only save point dependency is
  `saveLocation`, used for the list's location name and the save picture key.
- Saves keep story and script flags, chests, doors, stats, inventory, and the
  4-room enemy cache (`roomCache`). They do not keep crate positions, traps
  already sprung, puzzle state, a running event, or scene timers.
- The best existing "is it safe" gate is fast travel's `fill()` and
  `fast_travel_rules.c`: events, room transitions, game over, recovery timers,
  falling, the saving-disabled flag, the warp flag, menu restrictions.
- There is no "hostiles alive" predicate (building blocks: allegiance,
  defeated, HP), no Lua room enter or exit event, no hook on the main menu, and
  no heal or save effect for plugins.

## Approaches considered

1. **Accept that rooms reset on load.** Simplest. Loading puts you where you
   saved but the room is as if freshly entered. Rejected: it hits the
   anti-goals, because pushed crates and puzzles reset.
2. **Refuse to save in rooms with crates, traps or puzzles.** Safe but leaves
   many rooms unsaveable for good.
3. **Save the current room's state, and refuse only where we can't record it
   yet (chosen).** Loading restores the room exactly as it was. A room with
   any state we don't know how to record is refused with a reason, so the game
   is never wrong. As recording grows, fewer rooms are refused.

The owner chose 3 (2026-12-25).

## The design

### Shape: core capabilities, one optional plugin

- **Core (stock), all inert unless asked:**
  - `pc_save_safe(reason*)`: one native predicate with a reason code. It
    combines fast travel's gate, a "room clear" test (no living hostile actor
    in the room), no scene timer or Time Attack, not a boss room, Ashley not
    falling, climbing, carrying, on a crate or in a trap, no menu or event
    running, and the room's state recordable (below). Exposed to Lua and RPC.
  - **Room-clear event:** a native signal when the room's last hostile falls,
    and on room entry with the room already clear. Exposed to plugins as an
    event.
  - **Save effect:** write a real save to a named slot kind (manual or auto)
    from the field, through the same capture as DATA. Exposed as a core effect.
  - **Rest effect:** refill HP and MP to max and set Risk to 0.
  - **Main menu row hook:** plugins add a row to the field menu with an
    enabled predicate and an action, in the classic look.
  - **Room state section** in the save (below).
- **Plugin (`rood.save_rest`, Options > Plugins, off by default):** three
  switches, all off at first: Save anywhere, Autosave, Rest. It uses only the
  core capabilities above.

My call: one plugin with three switches, rather than three plugins, since they
share the safety rules. The owner can ask for a split.

### Save anywhere

- DATA > Save is enabled off a save point when the plugin's switch is on and
  `pc_save_safe` passes. Otherwise it is greyed out, with the reason on the
  help line.
- `saveLocation` for these saves is a new "room" kind carrying zone and room.
  The list shows the room's name; the picture is the room's picture, framed as
  the original location pictures are.
- Facing is saved to full precision (a new field) so the player loads facing
  the same way.

### Autosave

- Triggers: the room-clear event (the last enemy falls) and entering a room
  already clear, including rooms that never had enemies (owner, 12-25).
  `pc_save_safe` must pass.
- A trigger that isn't safe yet stays pending while Ashley is in the room and
  writes as soon as it becomes safe (the last kill usually lands mid-attack,
  with the enemy still dying). Leaving the room drops it; the next room's own
  trigger takes over. (My call.)
- Enemy drops on the floor are room state that isn't saved. Until drops are
  recorded, a pending autosave waits until they are picked up, and save
  anywhere refuses with "items on the floor". (My call.)
- Rotating autosave slots, 3 by default (a data tunable), shown in the save
  list marked as Auto, newest first.
- A short, unobtrusive "Saved" notice, in the classic HUD style.
- Rate: at most one autosave per room entry or clear. Re-entering the room the
  newest autosave was written in, with nothing else changed, writes nothing, so
  walking back and forth doesn't churn the slots. (My call.)
- Because quiet rooms autosave too, the slots turn over quickly; an older
  autosave from before a bad situation (low HP deep in a dungeon) is soon
  overwritten. Manual saves are never touched, and the slot count is a data
  tunable for players who want more history.

### Boss rooms

Refused only while the boss is alive: the boss check is the hostile-alive
test, with no list of boss rooms. After the win, an arena saves like any room,
subject to its room state being recordable. (My call.)

### Classic and modern menus

The Rest row and the greyed Save with its reason go into the classic field
menu now, through a data-described row hook (label, enabled predicate,
reason, action) that the modern menus can use too. Wiring it into the modern
menus is Daemeous's, through an issue or PR. (My call.)

### Rest

- A main menu row, placed after the existing rows, greyed out unless Ashley
  stands on a save point (`vs_field_currentSavePointId`) and the room is clear.
- Refills HP and MP and sets Risk to 0. It changes nothing else (status
  effects as they are). A short confirmation sound and notice.

### Room state in saves

- A new `room_state` section for the current room only, with named, validated
  fields:
  - enemies: covered by the existing 4-room cache. A test proves the save room
    and nearby cleared rooms stay cleared on load.
  - crates and movable blocks: position, layer, stacking.
  - traps: which have been sprung or disarmed.
  - puzzles and room mechanisms: their state (switches, doors opened by
    mechanisms, platforms).
- On load, the room is entered and its state applied before the first frame
  the player sees.
- **Recordable or refused.** Each room is checked when the save is asked for:
  if the room holds any state kind not yet supported, `pc_save_safe` refuses
  with "this room's state can't be saved yet". Support grows by kind; the
  refusal list shrinks.
- Schema version bump with migration; old saves load as before, with no
  `room_state`.

## Build order

1. `pc_save_safe` plus the room-clear test, with a dev panel and RPC readout,
   and tests for each refusal reason.
2. Save anywhere: the plugin switch, the "room" save kind, the list name and
   picture, full facing, refusing every room with crates, traps or puzzles at
   first (safe by construction).
3. Autosave: the room-clear event, the slots, the notice.
4. Rest: the main menu row hook and the rest effect.
5. Room state: enemies proven first, then crates, traps and puzzles one kind at
   a time, each lifting its rooms from the refusal list.

Each step lands on its own with tests, real-play captures where it draws, and
the owner's settings.

## Tests

- Each refusal reason, set up for real (an enemy alive, a cutscene, a timer,
  Time Attack, a boss, falling, on a crate).
- Save anywhere, then load: same room, same cell, same facing, same stats and
  inventory, room clear.
- Autosave fires on clear and on entering a clear room, never in an unsafe
  state, rotates slots, and never touches manual saves.
- Rest: greyed off a save point and with enemies alive; at a save point,
  HP/MP full and Risk 0.
- Room state: per kind, change the room, save, load, compare against the state
  before the save.
- With the plugin off: no change to saving, menus or autosaves, and the
  snapshot and golden frame checks hold.

## Left to the builder

- Exactly where crate, trap and puzzle state lives in game memory, and how to
  name it.
- The room-clear test's details (which actors count as hostile, summoned or
  scripted enemies).
- The picture framing for "room" saves, reusing the save-picture work.
- The notice's look within the classic HUD.
