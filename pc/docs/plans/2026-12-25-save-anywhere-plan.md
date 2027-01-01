# Save anywhere, autosave, Rest, and room state in saves: implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Real, versioned JSON saves taken anywhere it is safe, automatically when a room is clear, plus Rest at save points, with the current room's state restored on load. All of it is optional and off by default.

**Architecture:** The core gets inert capabilities: one save-safety predicate (plain-C rules plus a game-side fill, the pattern `fast_travel_rules.c` and `fast_travel.c` already use), a room-clear signal, a field save writer moved out of MENU7 so it can run outside a menu, a main-menu row surface on the existing menu-extension provider (`ui/menu_ext.h`), and a `room_state` save section that grows one state kind at a time. One optional plugin, `rood.save_rest`, uses only those capabilities and holds the three switches, the words and the slot count.

**Tech Stack:** C (game units, battle builds), C++17 (save codec `game_save.cpp`, Lua bindings), Zig (battle top-level menu), Lua plugins (`rood.registry`, `rood.settings`, `rood.on`), Python test suites driven through `pc/tools/rood_rpc.py`.

**Spec:** `pc/docs/plans/2026-12-25-save-anywhere-design.md` (owner-approved 2026-12-25). Executors read both. This plan does not reopen its decisions.

## Global Constraints

From the spec's Constraints, verbatim:

- Gameplay-changing quality of life is optional and off by default, like the
  storage extras. Vanilla stays classic.
- Saves stay the versioned JSON format (game_save.cpp). New data goes in new
  named, validated fields with a version bump and migration. No raw memory.
- Look and feel tunables (autosave slot count, the menu label) live in data,
  not constants.

From the spec's Anti-goals, verbatim (each is a failure even if it "works"):

- A load that silently restores a room wrong: a reset crate puzzle that
  strands the player, or enemies back in a room that was cleared.
- A save taken during a cutscene, a timer, Time Attack, a boss, or mid-action,
  which loads into a broken state.
- An autosave overwriting a manual save.
- Any of this changing the game for a player who hasn't turned it on.

## Project rules (every task)

- Correctness never goes behind a setting. Only the plugin's three switches are optional; the core capabilities are always built and inert until asked.
- Every new suite can fail. Each task names its negative control.
- Tests run as `python3 pc/tests/run.py --play -j 1 --save pc/build/test-card1.mcd <suites>`. A new game suite gets a `Suite(...)` entry in `pc/tests/run.py` (beside `fast_travel_smoke`, guarded by `args.save.exists()`), joins `CHECKPOINT_SUITES` when it starts from `save_room`, and gets a rule in `pc/tests/affected.toml` for the files it covers.
- **Landing gate** (about 20 minutes). Every task's last verification step is:
  ```
  python3 pc/tools/build_boot.py --arch 64 --battle                              # 0 warnings
  python3 pc/tools/build_boot.py --arch 64 --battle --target windows --nrd off   # 0 warnings
  python3 pc/tests/run.py --play -j 1 --save pc/build/test-card1.mcd ps1_address_lint <the task's suites>
  ```
- A new game-side C file is added to `pc/tools/build_boot.py`'s battle unit list (beside `("pc/src/fast_travel.c", "fast_travel")`). A plain-C rules file goes in the host list (beside `"fast_travel_rules"`).
- New Lua API goes into the type stub `pc/docs/lua/rood.lua` (the `lua_stub_test` suite fails otherwise) and into `pc/docs/Extensions.md` ("Queries" table near line 226, "Menu extensions" near line 1642).
- Committed text never holds absolute home or mount paths or private service names. Ashley is he/him.
- Every commit message ends with `Co-Authored-By: Claude Opus 5.6 <noreply@anthropic.com>`.
- Drawing tasks (3, 4, 5, 6) land with a real-play capture taken in the owner's settings. Send it to the owner.

## Review Focus

Five failure modes the spec implies but its test list does not exercise, most likely first. Each has a test in its owning task.

1. **A write that fails during an autosave** (saving blocked, a full or read-only disk). The player expects the previous autosaves to survive, no "Saved" notice, and the rotation to stay where it was. Test: Task 5 `autosave_smoke fails`.
2. **An autosave still pending when it stops applying.** If the plugin or its Autosave switch is turned off, or Ashley dies, before the room becomes safe, nothing may be written afterwards. Test: Task 5 `autosave_smoke dropped`.
3. **The last kill leaves loot.** (The game puts nothing on the floor: the loot waits in a list, `_lootListHead`, until its menu opens and closes.) The pending autosave must wait until the loot is taken or left and then write; save anywhere must refuse with `drops` meanwhile. Test: Task 1 `drops` case, Task 5 `autosave_smoke fight`.
4. **A room save loaded with the plugin off**, or by a player who never enabled it. The save must still restore the room, cell and facing, because loading never depends on the plugin. Test: Task 3 `load_plugin_off`.
5. **Rest with a status effect active.** Only HP, MP and Risk change. Statuses, their timers, limb HP and inventory stay exactly as they were. Test: Task 6 `rest_keeps_statuses`.

---

### Task 1: The save-safety predicate and the room-clear test

Spec build-order step 1. Core only, inert: nothing calls it to change the game.

**Files:**
- Create: `pc/src/save_safe.h` (the shared interface; plain C, no game headers)
- Create: `pc/src/save_safe_rules.c` (the rules; plain C)
- Create: `pc/src/save_safe.c` (game side: fill, hooks, the hostile count; battle build)
- Create: `pc/src/room_state.h`, `pc/src/room_state.c` (state kinds present in the live room, and which kinds this build records; battle build)
- Create: `pc/tests/save_safe_probe.c` (CTest), `pc/tests/save_safe_smoke.py` (game suite)
- Modify: `pc/src/room_warp.c` (call `pc_save_safe_field_poll()` in `pc_room_warp_poll` before `pc_fast_travel_poll()`; call `pc_save_safe_room_loaded()` in `pc_room_warp_room_loaded`)
- Modify: `pc/src/game/SLUS_010.40/main.c` (call `pc_save_safe_reset()` beside `pc_fast_travel_reset()`)
- Modify: `pc/src/dev_rpc.c` (method table: `CUT("save_safe")`, and the dispatch chain)
- Modify: `pc/src/dev_overlay.cpp` (`gameplay_panel()`: a read-only "Save safety" block)
- Modify: `pc/src/lua/lua_api_game.cpp` (doc comment; bind `rood.game.save_safe`, weak extern like the file's other game calls)
- Modify: `pc/CMakeLists.txt` (add a `save_safe_probe` test beside `fast_travel_probe`), `pc/tools/build_boot.py`, `pc/tests/run.py`, `pc/tests/affected.toml`, `pc/docs/lua/rood.lua`, `pc/docs/Extensions.md`
- Modify: `game/battle/` scripts that block a tile, start a room effect or move a platform, and the Unlock spell on a door or chest (each calls `pc_room_state_changed`; the parts of the room a script shows or hides are compared with those shown when the entry ended)

**Interfaces:**
- Consumes: `vs_main_stateFlags` (`saveDisabled`, `gameOver`, `timeAttackActive`), `vs_state_sceneTimer`, `vs_battle_actors[]` (`allegiance == 4`, `defeated`, HP), `vs_menu_frameworkActionRestrictionFlags(0)` (bits 2 carrying, 4 hanging), Ashley's state flags (`vs_actors_actorStateFlags`: `0x4000` in the air, `0x70000` on a platform, `0x80000` carrying, `0x100000` on a ledge, `0x400000` on a crate), `pc_room_warp_warped()`, `pc_room_warp_phase()`, `vs_event_playbackPhase`, `vs_event_roomChangeState`, `vs_battle_screenTransitionStep`, `vs_field_gimmickInstances` (crates), `vs_field_currentSavePointId()`.
- Produces (`save_safe.h`):
  ```c
  enum pc_save_reason { PC_SAVE_OK, PC_SAVE_NO_ROOM, PC_SAVE_WARPED, PC_SAVE_EVENT, PC_SAVE_GAME_OVER,
      PC_SAVE_DISABLED, PC_SAVE_MENU, PC_SAVE_TIME_ATTACK, PC_SAVE_TIMER, PC_SAVE_HOSTILE, PC_SAVE_FALLING,
      PC_SAVE_CLIMBING, PC_SAVE_CARRYING, PC_SAVE_ON_CRATE, PC_SAVE_TRAP, PC_SAVE_BUSY, PC_SAVE_DROPS,
      PC_SAVE_ROOM_STATE, PC_SAVE_REASONS };
  enum { PC_ROOM_KIND_CRATES = 1, PC_ROOM_KIND_TRAPS = 2, PC_ROOM_KIND_MECHANISMS = 4, PC_ROOM_KIND_DROPS = 8 };
  typedef struct { int no_room, warped, event, game_over, disabled, menu, time_attack, timer, hostiles,
      falling, climbing, carrying, on_crate, trap, busy; unsigned kinds, supported; } pc_save_state;
  int pc_save_rule(const pc_save_state* s);       /* the first failing reason, in enum order */
  const char* pc_save_reason_code(int reason);    /* "ok", "no_room", "warped", "event", "game_over", "disabled",
                                                     "menu", "time_attack", "timer", "hostile", "falling", "climbing",
                                                     "carrying", "on_crate", "trap", "busy", "drops", "room_state" */
  /* save_safe.c (battle builds) */
  int pc_save_safe(int* reason);        /* live: 1 safe now; *reason set either way */
  int pc_save_safe_field(int* reason);  /* the verdict of the last field frame (what a menu opened over) */
  int pc_save_hostiles(void);           /* living hostile actors in the room */
  void pc_save_safe_field_poll(void);   /* each field frame (room_warp.c) */
  void pc_save_safe_room_loaded(void);  /* a room's sections are loaded (room_warp.c) */
  void pc_save_safe_reset(void);        /* the game's state is replaced (main.c) */
  int pc_save_safe_json(char* out, int size);
  ```
  `room_state.h`: `unsigned pc_room_state_kinds(void);` (the `PC_ROOM_KIND_*` present in the live room) and `unsigned pc_room_state_supported(void);` (kinds this build records; returns 0 in this task, and `PC_ROOM_KIND_DROPS` is never included).
  RPC `save_safe {}` returns `{ok, code, field_code, hostiles, kinds:[...], changes:[...], supported:[...], room:[zone,room], save_point}`.
  Lua: `rood.game.save_safe() -> ok:boolean, code:string` (the field verdict).

- [ ] **Step 1: Write the failing probe.** `pc/tests/save_safe_probe.c` asserts:
  - `pc_save_rule(&clear) == PC_SAVE_OK` for the all-zero state.
  - For each field, setting only that field (or `hostiles = 1`) gives its reason.
  - With two fields set, the earlier reason in enum order wins (`hostiles` together with `falling` gives `PC_SAVE_HOSTILE`).
  - `kinds = CRATES, supported = 0` gives `PC_SAVE_ROOM_STATE`. `kinds = CRATES, supported = CRATES` gives `PC_SAVE_OK`.
  - `kinds = DROPS, supported = ~0u` gives `PC_SAVE_DROPS`.
  - Every reason's code is distinct and non-empty.
- [ ] **Step 2: Write the failing smoke.** `pc/tests/save_safe_smoke.py` runs cases from the `save_room` checkpoint through RPC `save_safe`. Each reason is set up through the game's own path:
  - `clear`: the save room gives `ok`, hostiles 0. This is the **negative control** for every refusal: a predicate stuck on refuse fails it, and one stuck on `ok` fails the rest.
  - `hostile`: `spawn_enemy {entry, passive: true}` gives `hostile` and hostiles 1.
  - `boss`: a boss bestiary entry spawned gives `hostile`. There is no list of boss rooms.
  - `event`: a scene started through the `cutscene` RPC gives `event`.
  - `time_attack`: `timeAttackActive` stored gives `time_attack` (`menuf {submenu: 1}` only opens the start screen; the flag is what the course rooms' scripts test).
  - `timer`: a room whose script starts a timer, reached with `room_goto` (scripts on) and the warp then ended (`action: "clear"`; while warped every reading is `warped`), gives `timer`.
  - `jump`: a jump reads `falling` until he lands.
  - `crate`: in a crate room, beside a crate `room_state`, one lifted `carrying`, a jump at it `climbing`, then on it `on_crate`.
  - `door`, `traps`, `platform`: a door opened, a room with traps, a room with a platform: `room_state`.
  - `script`: a room whose script shows other parts of it once its enemy is dead stays refused.
  - `drops`: an enemy with a guaranteed drop is defeated. From the blow until its loot menu is closed no frame reads `ok` and `kinds` reports `drops` (the live reason is the fight's end or the menu, which come first); after it the room reads `ok` (Review Focus 3).
  - `warped`: `room_goto` with `block_saves: true` gives `warped`.
  - `menu`: with the field menu open, the live code is `menu` and `field_code` is `ok`.

  RAM writes only where no game path exists, and the case says so in its docstring.
- [ ] **Step 3: Run both and see them fail.** `python3 pc/tests/run.py --play -j 1 --save pc/build/test-card1.mcd ctest save_safe_smoke`. Expected: `save_safe_probe` fails to build (no `save_safe_rules.c`), and the smoke reports an unknown method `save_safe`.
- [ ] **Step 4: Implement** the files and signatures above.
  - `pc_save_rule` is a straight chain in enum order.
  - The fill mirrors `fast_travel.c` `fill()`: `busy` is `actionRecoveryTimer != 0`, `menu` is any field menu or main menu open, and `timer` is a running scene timer or puzzle timer.
  - `pc_save_safe_field_poll` stores the verdict for `pc_save_safe_field`.
  - Hostile means allegiance 4 (held by a script or not), or a neutral actor among the room's own spawns, with HP > 0, among actors 1 to 15. Training spawns count. The workshops' training dummies (they stand beside many save points) and allies do not. An enemy at 0 HP not yet removed is `busy`.
  - `pc_room_state_kinds` reports crates (an occupied gimmick slot), traps (any trap or healing panel in the room's data, sprung or not), mechanisms (a moving platform in the room, a door inside it opened, or anything a script or the Unlock spell changed after the room's entry) and drops (loot not yet offered). Detection errs toward reporting a kind. On the disc 103 of 421 rooms hold crates, traps or platforms.
  - The dev panel shows the live code, `field_code`, hostiles and kinds.
- [ ] **Step 5: Run and see them pass,** then the golden and snapshot checks prove the core is inert. Run `python3 pc/tests/run.py --play -j 1 --save pc/build/test-card1.mcd ctest save_safe_smoke golden_frames snapshot_equivalence lua_stub_test`. Expected: all PASS.
- [ ] **Step 6: Landing gate** (see Project rules) with suites `ctest save_safe_smoke golden_frames snapshot_equivalence lua_stub_test`.
- [ ] **Step 7: Commit.** `git add` the files above, then `git commit -m "Save safety: one predicate with a reason, the room-clear test, RPC save_safe and a dev readout"`.

### Task 2: Save format v2: the place and the full facing

Spec build-order step 2, the codec half. It lands alone: DATA saves at save points now write `place.kind = point`.

**Files:**
- Modify: `pc/src/game_save_io.h` (`PC_GAME_SAVE_VERSION = 2`)
- Modify: `pc/src/game_save.h` (add `pc_saved_place`; add `place` to `struct pc_game_save` after `location`)
- Modify: `pc/src/game_save.cpp` (`fields(pc_saved_place)`, `FIELD(place)` after the version 1 fields; `invalidState`; decode accepts 1 and 2 and migrates 1; encode writes 2), `pc/src/game_save_card.c` (`pc_game_save_place_from_location`; a card's save gets its place from it)
- Modify: `pc/src/game_save_live.h` (`pc_game_save_capture_live` fills `place` from the location), `pc/src/game/MENU/MENU7.PRG/260.c` (`_packageGameSaveData` puts Ashley's own facing in it: the title captures too, with no Ashley)
- Test: `pc/tests/save_store_test.c` (CTest `save_store`)

**Interfaces:**
- Produces:
  ```c
  enum { PC_SAVE_PLACE_POINT = 0, PC_SAVE_PLACE_ROOM = 1 };
  typedef struct { unsigned char kind, zone, room; unsigned short facing; } pc_saved_place; /* facing 0..4095 */
  ```
  JSON `state.place = {kind 0..1, zone, room, facing 0..4095}`. Validation: `place.zone == location.zone` and `place.room == location.room` (`invalidState` returns `"place room"`), and `kind == POINT` exactly when `saveLocation != 0`.
  `pc_game_save_capture_live(save, location, map)` sets `kind = location ? POINT : ROOM` and `facing = entryFacing * 1024`; DATA then sets `facing = vs_actors_actorRecords[0]->instance.facing & 0xFFF`.
- Migration: a v1 save decodes with `place = {saveLocation ? POINT : ROOM, location.zone, location.room, location.entryFacing * 1024}`, so that no version 1 save is refused for its kind. A legacy card keeps no place: exported and imported again, the facing is the quarter turn.

- [ ] **Step 1: Write the failing tests** in `save_store_test.c`:
  - `v2_round_trip`: a save with `place = {ROOM, z, r, 1234}` encodes, decodes, and is equal field for field.
  - `v1_migrates`: a v1 JSON fixture made by the current encoder decodes `PC_GAME_SAVE_OK` with `place.facing == entryFacing * 1024` and `kind == POINT`.
  - `place_mismatch_refused`: `place.room != location.room` gives `PC_GAME_SAVE_INVALID`.
  - `facing_range`: `facing = 4096` gives `PC_GAME_SAVE_INVALID`.
  - `version_3_unsupported`: version 3 gives `PC_GAME_SAVE_VERSION_UNSUPPORTED`. This is the negative control for the version gate.
- [ ] **Step 2: Run** `python3 pc/tests/run.py --play -j 1 --save pc/build/test-card1.mcd ctest`. Expected: `save_store` FAILS (no `place` member).
- [ ] **Step 3: Implement** the struct, fields, validation, migration and capture above. The v1 reader is the same `fields()` without `place`, followed by the migration.
- [ ] **Step 4: Run** `ctest save_native_smoke save_picture_smoke fast_travel_smoke` through run.py. Expected: PASS. The existing saves import and Continue as before, and fast travel's save case still finds `saveLocation` equal to the destination + 1.
- [ ] **Step 5: Landing gate** with `ctest save_native_smoke save_picture_smoke fast_travel_smoke`.
- [ ] **Step 6: Commit** with `git commit -m "Saves v2: the place (save point or room) and Ashley's full facing, v1 migrated"`.

### Task 3: Save anywhere

The rest of spec step 2: the plugin and its first switch, DATA > Save off a save point, the list's room name and picture, the facing applied on load. Every room that holds crates, traps, mechanisms or drops is refused. Task 1's `pc_room_state_supported()` returns 0, so this is safe by construction.

**Files:**
- Create: `pc/plugins/rood.save_rest/plugin.lua`, `main.lua`, `words.lua` (the reasons' words), `tests/save_rest_test.lua`
- Create: `pc/src/save_place.h`, `pc/src/save_place.c` (battle build: the entry's status, the room's name for a list, the loaded facing)
- Create: `pc/tests/save_anywhere_smoke.py`
- Modify: `pc/src/ui/menu_ext.h:22-25` (surface `PC_EXT_DATA_SAVE`), `pc/src/ui/menu_ext.c` (cap 1 for that surface)
- Modify: `pc/src/lua/lua_api_menu_ext.cpp:58-61` (kind `"menu.data_save"`), `:60-240` (the provider's `defs` and `state` for that surface)
- Modify: `pc/src/game_save_live.h:42-63` (`pc_game_save_apply_state` stages the place: `pc_save_place_stage`)
- Modify: `pc/src/room_warp.c:202-` (`pc_room_warp_room_spawned` calls `pc_save_place_apply()`)
- Modify: `pc/src/game/MENU/MENU7.PRG/260.c:3113-3118` (Save row enabled or greyed with the reason), `:3076-3083` (picture for a room save), `:223-241` (summary carries place), `:958-1030` and `:1140-1175` (room-kind row: room name, picture or fallback icon)
- Modify: `pc/src/game/TITLE/TITLE.PRG/22C.c:203-221`, `:902-1030`, `:1150-1185` (same rows on title Continue)
- Modify: `pc/src/game/MENU/MAINMENU.PRG/C48.c:440-444` (the fade holds for the picture when `pc_save_anywhere_ok()`)
- Modify: `pc/src/save_picture.cpp` (location 0, off a save point: the player's own camera, without the save point's light)
- Modify: `pc/plugins/rood.classic/main.lua`, `classic_hook.h` (a room save's row leaves MAP out: the longest names reach over its column)
- Modify: `pc/src/ui/data_*.{h,c}`, `ui_data_draw.cpp` (the modern Data screen: the room's name and the refusal)
- Modify: `pc/docs/lua/rood.lua:44,249`, `pc/docs/Extensions.md:1642-`, `pc/tests/run.py`, `pc/tests/affected.toml`

**Interfaces:**
- Consumes: `pc_save_safe_field`, `pc_save_reason_code` (Task 1); `pc_saved_place` and the capture (Task 2); `pc_ext_state`, `pc_ext_classic_help` (`ui/menu_ext.h`); `pc_game_query_room_names` (`hud/game_query.h`); `vs_encode` (`ui/vs_encode.h`).
- Produces:
  - Registry kind `"menu.data_save"`: entry `{ state() -> nil | ok:boolean, reason:string }`. `nil` means not listed, and DATA stays the original. At most one entry.
  - `int pc_save_anywhere_status(pc_ext_status* out);` returns 1 when the entry is listed. `out->enabled` is 1 only if both the plugin and `pc_save_safe_field` say yes. `out->reason` holds the plugin's words for the refusal.
  - `int pc_save_anywhere_ok(void);` returns 1 when no save point is under Ashley, `saveDisabled == 0`, and the status is enabled.
  - `void pc_save_place_stage(const pc_saved_place* place);` and `void pc_save_place_apply(void);`. A ROOM place sets Ashley's `instance.facing` once, in the staged zone and room, then clears the stage.
  - Plugin settings: `save_anywhere` (`boolean`, default `false`). Words (`words.lua`): `reasons[code]` for each `pc_save_reason_code`, and `other`.

- [ ] **Step 1: Write the failing Lua test.** `save_rest_test.lua` checks:
  - `rood.registry.get("menu.data_save", "rood.save_rest/save")` exists.
  - `rood.settings.get` of `save_anywhere` is `false` by default.
  - With the switch off, `state()` returns `nil`.
  - The words fit the help line. (That every reason has one is the smoke's `words`, against `save_safe_rules.c`.)
- [ ] **Step 2: Write the failing smoke.** `save_anywhere_smoke.py` runs from `save_room`, enables the plugin with `lua {action: "enable"}`, and sets switches with `game.lua("rood.settings.set(...)")`. Cases:
  - `off_original`: plugin off, then `room_goto` and `action: "clear"` to a clear room with no state kinds. DATA's Save row is greyed with the original text. This is the **negative control**.
  - `refused_reason`: switch on, a passive enemy spawned. Save is greyed and the help line reads the plugin's `hostile` word.
  - `save_load`: switch on, clear room, Ashley turned to an angle that is not a multiple of 1024. DATA > Save as a new file. The JSON has `place.kind == 1`, zone and room equal the live room, and facing within 16 of the live angle. Continue from it: same room, same cell, same facing (within 16), same stats and inventory, hostiles 0. The list row shows the room's name.
  - `state_room_refused`: in a crate room, Save is greyed with the `room_state` word.
  - `load_plugin_off`: the save from `save_load`, Continued in a fresh process with the plugin off, restores the room, cell and facing (Review Focus 4).
  - `save_point_unchanged`: switch on, at the card's save point. DATA > Save writes `place.kind == 0` and the save point's `saveLocation`, as before.
- [ ] **Step 3: Run** `python3 pc/tests/run.py --play -j 1 --save pc/build/test-card1.mcd lua_smoke save_anywhere_smoke`. Expected: FAIL (no plugin, no kind).
- [ ] **Step 4: Implement** the interfaces above.
  - At 260.c:3115, under `ROOD_PC`, when `!vs_menu_saveLocationId && !saveDisabled` and `pc_save_anywhere_status(&st)` lists the entry, the row's enabled state is `st.enabled`. Its help (`menuStrings[1]`) is `pc_ext_classic_help(0, st.reason)` while greyed.
  - `_packageGameSaveData` already passes `vs_menu_saveLocationId` (0 here), so Task 2's capture writes the ROOM kind.
  - A room-kind row in both list screens prints the room's name, encoded with `vs_encode`, in place of the location-table text. It shows the save's picture if it has one, else the fallback icon (`location = -3`).
  - The plugin's `state()` returns `nil` when the switch is off, else `rood.game.save_safe()` mapped to its words.
- [ ] **Step 5: Run** `lua_smoke lua_stub_test save_anywhere_smoke save_native_smoke save_menu_smoke plugins_page_smoke golden_frames` through run.py. Expected: PASS. `plugins_page_smoke` must list "Save and rest" with its switch off.
- [ ] **Step 6: Real-play capture** in the owner's settings: DATA over a clear room (Save enabled), over a room with an enemy (greyed, with the reason), and the Continue list with the room-named row. Send it to the owner.
- [ ] **Step 7: Landing gate** with the Step 5 suites.
- [ ] **Step 8: Commit** with `git commit -m "Save anywhere (rood.save_rest, off by default): DATA > Save in any safe room, the room's name and picture in the list"`.

### Task 4: The autosave files

Spec step 3, part one. Autosaves are files of their own that no manual save can take or be shown as.

**As built** (it differs from the first plan: a manual save from the field had no user, so only the automatic one exists and the capture in MENU7 stays where it is; the file is written on a thread of its own, since the write and its fsync would hold a frame):
- `pc/src/game_save_io.h`, `pc/src/memory_card.c`: files 101 to 120, `BASLUS-01040AUTO<n>.json` and `.png` in slot one's folder. `pc_native_save_auto_write(dir, files, save, storage, &file)` takes the first missing file of the first `files`, else the oldest. A file it cannot read, or a newer version's, is never replaced. `PC_AUTOSAVE_UNCHANGED` when the newest autosave holds the same but for the moment (`pc_game_save_forget_moment`: play time, identity, counters). `pc_native_save_next_file` and the card export never see an autosave.
- The picture: `rooms/z<zone>_r<room>.png` holds the newest picture any save took of the room; an autosave copies it, and has none otherwise. No picture is taken for one.
- `pc/src/autosave_writer.{h,c}` (host): one job at a time in buffers of its own. `pc_autosave_open`, `_start`, `_take`, `_wait`. The save lists, a card format and the end of the program wait for it.
- The live game's save counters and settings are not touched: the generation is the file's.
- MENU7 and TITLE: 220 rows, `Auto <n>` in place of `NO.` and the number; DATA > Save greys them, Circle on one is invalid, and the hand starts on NEW when the newest save is one. The modern list (`rood.classic/main.lua`) alike.

**Tests:** `save_store_test` (rotation, a lowered count, an unreadable and a newer file kept, unchanged, a failed write), `autosave_smoke lists`.

### Task 5: Autosave

Spec step 3, part two: the room-clear event, the pending rule, the plugin's switch, the notice.

**As built:**
- `pc/src/save_auto.{h,c}` (battle build). Its statics are game state: a save state keeps what is asked for.
- Event `room.clear {zone, room, cause}`, at most once a room entry and once a clear, never while an event or a transition runs: `cleared`, the last enemy fell; `entered`, none was there as the entry ended; `loaded`, the same after a save was loaded (the plugin leaves that one: what was just loaded is a save already).
- Effect `save.auto {slots}` (0 drops the request), allowed outside a menu's action since it only asks. The request is written on the first field frame `pc_save_safe` passes. Leaving the room, the switch, the plugin's unload and a replaced state drop it.
- Events `save.written {file}` and `save.failed`; `rood.hud.notice(text)`; the plugin says "Autosaved" or "Autosave failed".
- Settings `autosave` (`false`) and `auto_slots` (3, 1 to 20), for each journey (its id and the clears before it); 20 files in all, then the oldest autosave of the journey not played for longest goes.
- RPC `save_safe` tells `autosave`, the count of files asked for and not yet written.

**Tests:** `autosave_smoke` (`off` is the negative control of `enter`; `fight`, `dropped`, `fails`, `lists`), `save_rest_test.lua`.

### Task 6: Rest and the main-menu row hook

Spec step 4.

**Files:**
- Create: `pc/tests/rest_smoke.py`
- Modify: `pc/src/ui/menu_ext.h:22-25` (`PC_EXT_MAIN`, `PC_EXT_MAIN_MAX = 1`, `PC_EXT_MAIN_ROW = 10`), `pc/src/ui/menu_ext.c` (`pc_ext_main_row`, `pc_ext_main_row_run`)
- Modify: `pc/src/lua/lua_api_menu_ext.cpp:58-61` (kind `"menu.main_row"`), and the provider for that surface (its `run` counts as acting)
- Modify: `game/battle/vs_menu_frameworkUpdateMainMenuSelection.zig:25-143` (row 10 when `pc_ext_main_row` lists one: enabled bit, label, greyed help; confirm runs the action in place and the top level stays open)
- Modify: `game/battle/vs_menu_frameworkUpdateMenuOverlay.zig:76-82` (render row 10 too)
- Modify: `pc/src/game/BATTLE/BATTLE.PRG/5BF94.c:577-590` (externs so the generated `c_5BF94` declarations carry the new calls)
- Modify: `pc/src/save_safe.c` (`pc_rest_check`, `pc_rest_apply`), `pc/src/ui/menu_effects.c:100-165` (effect `"ashley.rest"`, codes `"no_save_point"`, `"hostile"`)
- Modify: `pc/plugins/rood.save_rest/main.lua`, its test, `pc/docs/lua/rood.lua`, `pc/docs/Extensions.md`, `pc/tests/run.py`, `pc/tests/affected.toml`

**Interfaces:**
- Consumes: `pc_save_safe_field`, `pc_save_hostiles` (Task 1); `pc_ext_classic_label`, `pc_ext_classic_help` (`ui/menu_ext.h`); `vs_field_currentSavePointId()`; `vs_battle_playMenuSelectSfx()`.
- Produces:
  ```c
  /* 1 when a plugin row is listed: its label and help in the game's encoding (static buffers), enabled 0/1 */
  int pc_ext_main_row(char** label, char** help, int* enabled);
  void pc_ext_main_row_run(void);
  int pc_rest_check(void);  /* PC_MOVE_OK, or a refusal: no save point under Ashley, or a hostile alive (field verdict) */
  int pc_rest_apply(void);  /* HP = maxHP, MP = maxMP, Risk = 0 on Ashley's actor; nothing else; the select sound */
  ```
  Registry kind `"menu.main_row"`: `{label, help, state() -> ok, reason, run()}`. Row 10 is placed after the existing rows at `y = visible_index * 16 + 18`. With nothing registered, the 10 rows are exactly the original's.
  Plugin settings: `rest` (`boolean`, `false`). Words: `M.words.rest_label = "Rest"` (the menu label tunable), `M.words.rest_help`, `M.words.rest_done`, `M.words.reasons.no_save_point`.

- [ ] **Step 1: Write the failing Lua test:** the `menu.main_row` entry is listed only while the `rest` switch is on, and its label is `M.words.rest_label`.
- [ ] **Step 2: Write the failing smoke.** `rest_smoke.py` cases:
  - `off_original`: plugin off. The field menu's rows and their positions equal the original's (the `classic` RPC row model), and golden frames of the open menu are unchanged. This is the **negative control**.
  - `greyed_off_point`: switch on, away from a save point. Rest is listed and greyed with the `no_save_point` word.
  - `greyed_hostile`: on the save point with a passive enemy spawned. Rest is greyed with the `hostile` word.
  - `rest_refills`: on the save point, HP and MP lowered and Risk raised (by fighting a spawned enemy, then killing it). Rest gives HP = max, MP = max, Risk = 0. The menu stays open and the notice shows.
  - `rest_keeps_statuses`: as above with a status active (poison from a fight or an item). Statuses, status timers, limb HP, inventory and every other stat are equal before and after Rest (Review Focus 5).
- [ ] **Step 3: Run** `lua_smoke rest_smoke` through run.py. Expected: FAIL.
- [ ] **Step 4: Implement** the interfaces above. The Zig change keeps `rowEnabled` for rows 0 to 9. Row 10's enabled and unselectable bits come from `pc_ext_main_row`, and its help replaces text box 7's string while it is greyed. The action runs from the confirm branch and returns 0.
- [ ] **Step 5: Run** `lua_smoke lua_stub_test rest_smoke ui_menus_smoke fast_travel_smoke golden_frames classic_parity`. Expected: PASS. `classic_parity` runs because classic-drawn menu code changed.
- [ ] **Step 6: Draft the modern-menu issue for the owner to file.** It asks Daemeous to wire `menu.main_row` and the `menu.data_save` reason into the modern menus. It goes in the hand-off message, not in a committed file.
- [ ] **Step 7: Real-play capture** in the owner's settings: the field menu with Rest greyed and enabled, and the refill.
- [ ] **Step 8: Landing gate** with the Step 5 suites.
- [ ] **Step 9: Commit** with `git commit -m "Rest (rood.save_rest switch): a field-menu row on save points refills HP and MP and clears Risk; plugins can add a main-menu row"`.

### Task 7: Room state: enemies proven

Spec step 5, first item: the existing 4-room cache covers enemies, and a test proves it. This is a test-only landing. A failure becomes a fix in this task.

**Files:**
- Create: `pc/tests/room_state_smoke.py` (one case per kind; later tasks add cases)
- Modify: `pc/tests/run.py`, `pc/tests/affected.toml`

**Interfaces:**
- Consumes: save anywhere (Task 3), `pc_save_hostiles` and RPC `save_safe` (Task 1).
- Produces: the suite's harness, `change_save_load_compare(room, change, snapshot)`. It returns the room's observable state before the save and after the load, for later tasks' cases.

- [ ] **Step 1: Write the test.** Case `enemies`: in a room with real enemies (`room_goto`, enemies on), kill them all, then walk through two more rooms. Clear the second as well and leave the third unvisited. Return to the first, save anywhere, Continue. The first and second rooms keep hostiles 0 on entry. The third spawns as fresh. That third room is the **negative control**: it proves the test can see enemies. A second one: the same save with its room cache emptied brings the first room's enemies back.
- [ ] **Step 2: Run** `python3 pc/tests/run.py --play -j 1 --save pc/build/test-card1.mcd room_state_smoke`. Expected: PASS. If it fails, the fix (in `game_save_live.h` or the room cache) belongs to this task, with the failure as its test.
- [ ] **Step 3: Landing gate** with `room_state_smoke`.
- [ ] **Step 4: Commit** with `git commit -m "Room state: a test proves cleared rooms stay cleared across save anywhere and Continue"`.

### Task 7b: Room state: shown parts, inner doors and spawn lines (format v3)

Pulled ahead of the crates: most rooms refused after a fight are refused for these two alone (the parts that mark a locked exit, and a door opened).

**Files:** `room_state.{h,c}`, `game_save.{h,cpp}`, `game_save_card.c`, `game_save_live.h`, `game_save_io.h` (`PC_GAME_SAVE_VERSION = 3`), `room_catalog.c` and `room_warp.h` (each room's count of parts, inner doors and spawn lines, from the disc), `room_warp.c` (applies as the room comes up), `2842C.h` (the room effects' records), `save_store_test.c`, `room_state_smoke.py`.

- JSON `roomState = {zone, room, parts: [{part, shown 0..1}], doors: [{door, open 0..1}], spawns: [{line, standing 0..1}]}`: every part, every inner door and every line of the spawn table of the room, by its number, as it stands, so the record does not depend on what a fresh entry shows. A save point's lists are empty; a version 2 save migrates to empty lists, which restore nothing.
- The codec refuses, on reading and on writing: another room's record, a number out of order, a count that is not the disc's room's.
- Applied before the room's first frame and again once its entry is over (an entry script runs in between). Both set an absolute state, so a change the script makes by its own flags and a recorded one agree. A door is turned by the game's own means (`vs_field_startRoomEffect`, `vs_field_finishRoomDoorRotation`, `vs_field_toggleDoorCollision`).
- A line of the spawn table without its actor when the room was saved brings none on the load (`pc_room_state_may_spawn`, asked by `vs_field_spawnRoomActors`): a room's clearing can set a story flag that calls for other enemies on the next entry, and a load is an entry. 47 rooms have such lines. Leaving and coming back spawns them, as without a load.
- A door still moving is `busy`. The one door whose effect does not turn a part (32/2), an Unlock spell, a blocked tile, a room effect, a platform and any other change of a part's flags still refuse (`mechanisms`).

### Task 8: Room state: crates (format v4)

Spec step 5, second item. Where crate state lives and how to name it is the builder's (spec "Left to the builder"). The starting points are `vs_field_gimmickInstances` (16 slots), `vs_field_findGimmickBelow`, `vs_actors_placeGimmick.zig` and `vs_field_createGimmickInstance.zig`.

**Files:**
- Modify: `pc/src/room_state.h`, `pc/src/room_state.c` (capture, stage, apply; `pc_room_state_supported()` gains `PC_ROOM_KIND_CRATES`)
- Modify: `pc/src/game_save.h` (`pc_saved_room_state`, `room_state` member), `pc/src/game_save_io.h` (`PC_GAME_SAVE_VERSION = 4`), `pc/src/game_save.cpp` (fields, validation, v3 migrated to an empty `room_state`)
- Modify: `pc/src/game_save_live.h` (capture when `place.kind == ROOM`; apply stages it), `pc/src/room_warp.c:202-` (`pc_room_warp_room_spawned` calls `pc_room_state_apply()`)
- Test: `pc/tests/save_store_test.c`, `pc/tests/room_state_smoke.py`

**Interfaces:**
- Consumes: `pc_saved_place` (Task 2); the harness (Task 7).
- Produces:
  ```c
  typedef struct { unsigned char slot, tileX, tileZ, layer; signed char below; } pc_saved_crate;  /* below: -1 floor */
  /* pc_saved_room_state (Task 7b) gains: unsigned char crateCount; pc_saved_crate crates[16]; */
  void pc_room_state_capture(pc_saved_room_state* out);
  void pc_room_state_stage(const pc_saved_room_state* in);
  void pc_room_state_apply(void);   /* in the staged room only, before its first presented frame; clears the stage */
  ```
  JSON `roomState = {zone, room, parts, doors, crates: [{slot 0..15, tileX 0..31, tileZ 0..31, layer 0..7, below -1..15}]}`. It is present only in room-kind saves. Validation: zone and room equal `place`, slots unique, `below` names a listed crate, no cycles. Save-point saves keep no `room_state`, so save points behave as before.

- [ ] **Step 1: Write the failing tests.** In `save_store_test.c`: `v4_room_state_round_trip`, `v3_migrates_empty_room_state`, `crate_below_cycle_refused`, `room_state_other_room_refused`. In `room_state_smoke.py`, case `crates`: in a crate room, push one crate and stack another, save anywhere, Continue. Crate positions, layers and stacking equal the state before the save, and the room now reads `ok` with Ashley off the crates. A second crate room left untouched loads as fresh (**negative control**).
- [ ] **Step 2: Run** `ctest room_state_smoke` through run.py. Expected: FAIL (save anywhere still refuses crate rooms; the codec has no `room_state`).
- [ ] **Step 3: Implement** the interfaces above. A crate room with any other unsupported kind stays refused.
- [ ] **Step 4: Run** `ctest room_state_smoke save_anywhere_smoke save_safe_smoke autosave_smoke save_native_smoke`. Expected: PASS. In `save_safe_smoke`, the case `on_crate` with Ashley off the crate now reads `ok`; update that expectation in this task.
- [ ] **Step 5: Landing gate** with the Step 4 suites.
- [ ] **Step 6: Commit** with `git commit -m "Room state v4: crates saved and restored; crate rooms can be saved anywhere"`.

### Task 9: Room state: traps (format v5)

Spec step 5, third item. Starting points: `vs_field_disableTrapAtPosition.zig`, `vs_field_beginTrapInteraction.zig`, `vs_field_checkActorTrapAndFallTriggers.zig`, `vs_main_stateFlags.floorTrapsDisabled20/40`.

**Files:** the same set as Task 8: `room_state.{h,c}`, `game_save.{h,cpp}`, `game_save_io.h` (`PC_GAME_SAVE_VERSION = 5`), `save_store_test.c`, `room_state_smoke.py`.

**Interfaces:**
- Produces: `pc_saved_room_state` gains `unsigned char trapsSpent[8];`, a bit per trap of the room in the order the room's trap data lists them (sprung or disarmed). JSON `room_state.trapsSpent`: 8 bytes, with bits only for traps the room has. `pc_room_state_supported()` gains `PC_ROOM_KIND_TRAPS`. A v4 save migrates to no traps spent.

- [ ] **Step 1: Write the failing tests:** `v5_traps_round_trip`, `v4_migrates_no_traps`, `trap_bit_beyond_room_refused`; and `room_state_smoke` case `traps` (spring one trap, disarm another, save, Continue: both stay spent, a third stays armed: **negative control**).
- [ ] **Step 2: Run** `ctest room_state_smoke`. Expected: FAIL.
- [ ] **Step 3: Implement** the interfaces above.
- [ ] **Step 4: Run** `ctest room_state_smoke save_anywhere_smoke save_safe_smoke`. Expected: PASS.
- [ ] **Step 5: Landing gate** with the Step 4 suites.
- [ ] **Step 6: Commit** with `git commit -m "Room state v5: spent traps saved and restored"`.

### Task 10: Room state: puzzles and mechanisms (format v6)

Spec step 5, last item: switches, doors opened by mechanisms, platforms. Starting points: `mpd_moving_platform.zig`, `vs_field_findMovingPlatformById.zig`, `vs_field_collectMovingPlatformPositions.zig`, `vs_field_applyUnlockEffectToRoomObject.zig`. Mechanism state that is already a script flag needs nothing new, and the test proves it.

**Files:** the same set as Task 8, with `PC_GAME_SAVE_VERSION = 6`.

**Interfaces:**
- Produces: `pc_saved_room_state` gains `unsigned char mechanismCount; pc_saved_mechanism mechanisms[16];`. Each `pc_saved_mechanism` is `{ unsigned char id, state; short position[3]; }`, where `id` is the room's own object id, `state` the object's mode, and `position` holds platform positions in world units. Validation: ids unique and present in the room's data on load. A save whose mechanism id the room lacks does not load (it decodes, then the load refuses with a log line rather than guessing). `pc_room_state_supported()` gains `PC_ROOM_KIND_MECHANISMS`. A v5 save migrates to none.

- [ ] **Step 1: Write the failing tests:** `v6_mechanisms_round_trip`, `v5_migrates_no_mechanisms`, `mechanism_duplicate_refused`; and `room_state_smoke` case `mechanisms` (throw a switch, move a platform, save, Continue: switch, opened door and platform as before; an untouched mechanism room loads as fresh: **negative control**).
- [ ] **Step 2: Run** `ctest room_state_smoke`. Expected: FAIL.
- [ ] **Step 3: Implement** the interfaces above.
- [ ] **Step 4: Run** `ctest room_state_smoke save_anywhere_smoke save_safe_smoke autosave_smoke golden_frames snapshot_equivalence`. Expected: PASS, plugin-off inertness included.
- [ ] **Step 5: Landing gate** with the Step 4 suites.
- [ ] **Step 6: Commit** with `git commit -m "Room state v6: puzzles and mechanisms saved and restored; only rooms with floor drops are still refused"`.
