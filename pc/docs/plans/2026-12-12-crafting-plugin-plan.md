# rood.crafting Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** An optional plugin, `rood.crafting`, that replaces the Workshop's Combine with Make / Any weapon / Confirm screens. It plans multi-step routes from bag and storage and runs a whole route with one press. Every step is done by the game's own code.

**Architecture:** The core gains four general pieces:
- prediction on caller-supplied records;
- a storage query;
- workshop effects that take two records (combine, fetch, assemble, equip);
- a `menu.workshop_screen` hook honoured by MENUC's Combine and the modern Workshop tab.

The plugin is Lua and data: a pure planner (`plan.lua`), a route runner (`run.lua`) and the screens (`screens.lua`, drawn with `rood.draw.panel` in both looks).

**Tech Stack:** C (game units, bridges), C++ (Lua API), Lua 5.4 plugins, Python smoke suites over RPC (`pc/tools/rood_rpc.py`).

**Spec:** `pc/docs/plans/2026-12-12-crafting-plugin-design.md`

## Global Constraints

- Build: `flock ~/.cache/cpu-heavy.lock nice -n 15 taskset -c 5-11 python3 pc/tools/build_boot.py --arch 64 --battle`
- Tests: `flock /mnt/tomb-3/rood-boi/wip/codex-tests.lock env ROOD_ARCH=64 nice -n 15 taskset -c 5-15 python3 pc/tests/run.py --save $PWD/pc/build/test-card1.mcd <suites>`
- No PS1 patches or bridges. Each step is the game's own code: MENUC 168.c's `_combineBlades/_combineShields/_combineArmor` via `pc_workshop_combine`, and `workshop_bridge.c`'s commits, which mirror MENUC state 5.
- The plugin is optional and off by default: `optional = true`, `default_enabled = false`. With it off, the Workshop is the original's.
- No settings whose only job is correctness. Player choices (sort, the After pick) are fine.
- Look and feel go in data (`M.look`, the modern theme). The route cap goes in `M.look.max_steps` and the plugin's settings. Nothing is hard-coded.
- No game data, game text, images, home paths or scratch paths in the repo. Names come from the game at run time.
- Recipes come only from the game's tables (`rood.game.workshop_catalog()`) and code. No tables typed in by hand.
- Wording: "Requires", "Result", "(Storage)", "(Storage, 1x)", "After: Reassemble · Leave loose".
- Real-play captures in the owner's settings at 4:3 and 16:9, both looks, before landing any drawing task.
- Classic menu pieces hold their 4:3 edge at every aspect (`d.anchor("left"|"right")`).
- The modern Workshop tab is Daemeous's area. Keep the hook there minimal (hand-off only) and call it out in the landing note.
- Delete `pc/plugins/rood.craftbook` once rood.crafting covers its tests (Task 8).
- Every commit message ends with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Review Focus

1. **Bag fills mid-route.** Withdrawals and parts that return to the bag (grip and gems from a taken-apart weapon) overflow a category. Pre-flight refuses with the category's name, and nothing runs. *Test: Task 6 `preflight_counts_returned_parts`.*
2. **Records renumber after a step.** The second record is freed by `pc_inv_init_item`, and two identical blades are indistinguishable by name. The runner re-resolves each later step by the record it produced, never by name. *Test: Task 6 `resolve_after_free`, Task 6 smoke route with two same-type blades.*
3. **Equipped weapon used mid-route.** The unequip triggers a model reload, and the next step must wait until `workshop.busy` is false. The finished route shows Ashley's correct weapon model. *Test: Task 3 smoke `combine_equipped_waits_busy`, Task 6 smoke `route_through_equipped`.*
4. **A stored weapon's blade.** Fetching brings the whole weapon, so the grip and gems land in the bag. Pre-flight counts them. *Test: Task 2 `storage_lists_weapon_parts`, Task 6 `preflight_stored_weapon`.*
5. **Leaving mid-route.** If the menu closes, the plugin reloads or is disabled, the runner stops between steps. Each finished step stays as the original would leave it, and no effect runs after the screen is gone. *Test: Task 4 smoke `close_mid_route_stops`.*

---

### Task 1: Prediction on caller-supplied records

**Files:**
- Modify: `pc/src/hud/player_query.h` (declare the new function)
- Modify: `pc/src/hud/player_bridge.c` (factor out the body of `pc_player_combine`)
- Modify: `pc/src/lua/lua_api_player.cpp` (`combine()` around :398, `api_combine` :543)
- Modify: `pc/docs/Extensions.md` ("Player state")
- Test: `pc/tests/player_state_smoke.py`

**Interfaces:**
- Produces: `int pc_player_combine_raw(int kind, const unsigned char* first, const unsigned char* second, int first_record, pc_pq_combine* out, char* why, int why_size)`. It is weak like its siblings, runs `pc_workshop_combine` on copies, and fills `out->result` and `out->raw` exactly as `pc_player_combine` does. `pc_player_combine` becomes a wrapper that copies the two bag records and calls it.
- Produces (Lua): `rood.game.combine(a, b)` also accepts a result table from an earlier `combine()` as either argument. Such a table is recognised by its `raw` field, and its record is `a`'s record when it is first. The return shape is unchanged.

- [ ] **Step 1: Write the failing test.** Add `chain_check(s, check)` to `player_state_smoke.py` at the workshop (zone 47 room 0). It must assert:
  - `r1 = combine(b1, b2)` and `r2 = combine(r1, b3)` via `lua(g, ...)`;
  - the real combine of b1 and b2 (`g.call("ui_menu", ...)`, as in the existing preview check), followed by the preview `combine(b1, b3)` on the real result, gives `r2.raw == preview.raw` byte for byte;
  - the state hash (`g.call("snapshot", action="hash")`) is unchanged by the two predictions.
- [ ] **Step 2: Run it and check it fails.** Run `player_state_smoke`. Expected: FAIL "combine: a result table is not a record".
- [ ] **Step 3: Implement** `pc_player_combine_raw` and the Lua acceptance (read `raw` as a byte string of `raw_size`).
- [ ] **Step 4: Run it and check it passes.** Run `player_state_smoke`. Expected: PASS.
- [ ] **Step 5: Commit** the five files above.

### Task 2: Storage query

**Files:**
- Modify: `pc/src/hud/player_query.h`, `pc/src/hud/player_bridge.c`
- Modify: `pc/src/lua/lua_api_player.cpp` (new query `Q_STORAGE`, `api_storage`, registered next to `craftable` at :596)
- Modify: `pc/docs/Extensions.md`
- Test: `pc/tests/player_state_smoke.py`

**Interfaces:**
- Produces: `int pc_player_storage(pc_pq_part* out, int max)`. It reads `pc_resident_get()` (container_resident.h) and returns blades, shields and armour, including the blades of stored weapons, in the store's order. It returns -1 when `pc_resident_get()` is NULL. For each part:
  - `record` is the store index + 1;
  - `weapon` is the stored weapon's index + 1 when the part belongs to one (`pc_store_item.parent`);
  - `equipped` is 0.
- Produces (Lua): `rood.game.storage()` returns a list of part tables, each with `storage = true` and `category` (0..6, the container's), or nil and "no_store". Like the other queries, it is cached once per vsync.

- [ ] **Step 1: Write the failing test.** Add `storage_check` to `player_state_smoke.py`. Store an unequipped blade and an unequipped weapon with RPC's `pc_effect_store_bag_item` hook (the resident test hook used by `container_journey_check`). Then assert `storage()` lists the blade with `weapon == 0` and the weapon's blade with `weapon > 0` (`storage_lists_weapon_parts`). The state hash must be unchanged by the call.
- [ ] **Step 2: Run** `player_state_smoke`. Expected: FAIL (no `storage`).
- [ ] **Step 3: Implement** it, decoding records with the same `blade_result`/`armor_result` helpers as the bag.
- [ ] **Step 4: Run** `player_state_smoke` and `container_journey_check`. Expected: PASS.
- [ ] **Step 5: Commit.**

### Task 3: Workshop effects with two records

**Files:**
- Modify: `pc/src/ui/workshop_bridge.c`. Factor the commit half of `do_combine` (:1379) into an exported `int pc_workshop_commit_combine(int c, int a, int b)`, and `do_assemble`'s commit into `int pc_workshop_commit_assemble(int blade, int grip, int gems)`. The modern tab keeps calling them through `do_*`.
- Modify: `pc/src/ui/menu_effects.h`, `pc/src/ui/menu_effects.c`
- Modify: `pc/src/lua/lua_api_menu_ext.cpp` (`effect_args` at :205 reads the new fields; `acting` also counts while a workshop screen is open, see Task 4)
- Modify: `pc/docs/Extensions.md` (the effects table at ~:1610)
- Create: `pc/tests/crafting_smoke.py`. It reuses `ui_workshop_smoke`'s `Session`, `MASKS`, `WORKSHOP` and `o_combine`, the way `player_state_smoke` imports them.
- Modify: `pc/tests/run.py` (register `crafting_smoke`, 300 s, card-gated like `ui_workshop_smoke` at :1343)
- Modify: `pc/tests/affected.toml` (a rule for `pc/src/ui/workshop_bridge.c`, `pc/src/ui/menu_effects.*`, `pc/src/ui/workshop_screen.*`, `pc/plugins/rood.crafting/**`, MENUC `168.c` → `crafting_smoke`, `ui_workshop_smoke`, `player_state_smoke`)

**Interfaces:**
- Produces (C):
  ```c
  typedef struct { int category, index, second, gems; } pc_effect_args; /* second: the second record (0-based); gems: packed as PC_UI_REQ_WS_ASSEMBLE */
  int pc_effect_check_args(const char* name, const pc_effect_args* a);
  int pc_effect_run_args(const char* name, const pc_effect_args* a);
  ```
  The old `pc_effect_check/run(name, category, index)` wrap these. New result codes are added to `pc_effect_code`: `"busy"`, `"material"`, `"no_combine"`, `"not_workshop"`.
- Produces (effects):

  | Effect | Args | Does |
  |---|---|---|
  | `workshop.combine` | `{category = 1\|3\|4, a, b}` | `pc_workshop_commit_combine` |
  | `container.fetch` | `{category, index}` | `pc_move_to_bag(pc_resident_get(), ...)`, a stored weapon whole |
  | `workshop.assemble` | `{blade, grip, gems}` | `pc_workshop_commit_assemble` |
  | `equip.weapon` | `{record}` | the game's equip, as `PC_UI_REQ_EQUIP` in `equip_bridge.c` :664 |

  Each one refuses with `busy` while a model reload runs (`pc_ui_equip_busy()`).
- Produces (Lua): `rood.game.effect.check/run(name, {category=, a=, b=, index=, blade=, grip=, gems=, record=})`.

- [ ] **Step 1: Write the failing tests** in `crafting_smoke.py`, in two processes from one card, the same way as ui_workshop_smoke's parity:
  - `combine_parity_<kind>` for blades, shields and armour: (a) `o_combine(c, a, b)` in the original; (b) `rood.game.effect.run("workshop.combine", ...)` inside a test action. Assert `vs_main_inventory`, `vs_main_inventoryIndices` and Ashley's record are byte-equal under `MASKS`.
  - `combine_equipped_waits_busy`: combining the equipped weapon's blade returns `ok`. An immediate second effect returns `busy`. After the reload settles, Ashley's weapon is unequipped exactly as in the original.
  - `fetch_then_combine`: a stored blade is fetched, then combined. The bag equals the original's path (Container screen take-out, then Combine).
- [ ] **Step 2: Run** `crafting_smoke`. Expected: FAIL (unknown effect).
- [ ] **Step 3: Implement** the factoring, the effects and the args parsing.
- [ ] **Step 4: Run** `crafting_smoke`, `ui_workshop_smoke` and `ui_loot_smoke`. Expected: PASS, and the modern tab's parity is unchanged.
- [ ] **Step 5: Commit.**

### Task 4: The `menu.workshop_screen` hook (classic and modern)

**Files:**
- Create: `pc/src/ui/workshop_screen.h`, `pc/src/ui/workshop_screen.c` (the hook's state)
- Modify: `pc/src/game/MENU/MENUC.PRG/168.c`, `vs_menuC_exec`. The Combine row (case 5's `_combineTopMenu(1)`, state 9) enters a new state while `pc_ws_screen_held()`. That state:
  - clears the rows (`vs_mainMenu_clearMenuExcept`) but keeps the SETUP / COMBINE titles;
  - calls `pc_ws_screen_tick` each frame;
  - runs `_loadObject(0)` while a reload is pending, as state 6 does;
  - on `PC_WS_BACK` returns to the Setup list, and on `PC_WS_CLASSIC` calls `_combineTopMenu(1)`.
- Modify: `pc/src/ui/ui_workshop.cpp` (the Combine flow `PC_UI_WSP_COMBINE` ~:490 hands off while held; `pc_ui_ws_takes_tabs` is true meanwhile) and `ui_workshop_draw.cpp` (draws only the tab frame meanwhile)
- Modify: `pc/src/lua/lua_api_menu_ext.cpp` (the provider for the new kind; `acting` is incremented around `open/input/tick`)
- Create: `pc/tests/lua/plugins/test.workshop_screen/{plugin.lua,main.lua}` (a fixture: draws a label, counts buttons, returns "back" on circle and "classic" on square)
- Modify: `pc/docs/Extensions.md` ("Menu extensions": the new kind)
- Test: `pc/tests/crafting_smoke.py`

**Interfaces:**
- Produces (C):
  ```c
  enum { PC_WS_RUNNING = 0, PC_WS_BACK = 1, PC_WS_CLASSIC = 2 };
  enum { PC_WS_LOOK_CLASSIC = 0, PC_WS_LOOK_MODERN = 1 };
  typedef struct {
      int  (*held)(void);                 /* a loaded plugin registered the screen */
      void (*open)(int look);
      void (*button)(const char* name);   /* PS1 button names, edges only: "cross", "circle", "up", ... */
      int  (*tick)(void);                 /* PC_WS_* */
      void (*close)(void);                /* the menu left by any path, the plugin unloaded */
  } pc_ws_provider;
  void pc_ws_set_provider(const pc_ws_provider* p);
  int  pc_ws_screen_held(void);
  int  pc_ws_screen_tick(int look);       /* opens on first call, feeds the pad's pressed edges, returns PC_WS_* */
  void pc_ws_screen_close(void);
  ```
- Produces (Lua):
  ```lua
  rood.registry.register("menu.workshop_screen", "<id>/<name>",
    { open = fn(look), button = fn(name), tick = fn() -> "running"|"back"|"classic", close = fn() })
  ```
  Only one is honoured, the first registered. While open, `rood.game.effect.run` is allowed.

- [ ] **Step 1: Write the failing tests** in `crafting_smoke.py` with the fixture enabled (`g.call("lua", action="enable", plugin="test.workshop_screen")`), each in the classic look (ui_menus off) and the modern look:
  - `screen_opens_on_combine`: Setup › Combine opens the fixture. Its label is in RPC `hud {stats}` `panel_last`. MENUC's row items are cleared.
  - `screen_gets_buttons`: cross ×2 reaches the fixture's counter as 2, and the game's menu does not move.
  - `screen_back`: circle returns to the Setup list with the cursor on Combine.
  - `screen_classic`: square opens the original Combine top menu (its three category rows).
  - `plugin_off_is_original`: with the fixture disabled, Setup › Combine's menu items equal a run without plugins.
  - `close_mid_route_stops`: closing the menu while the fixture runs a two-step route through effects calls `close`. After it, no effect runs, and the bag equals the original after exactly the steps reported done.
- [ ] **Step 2: Run** `crafting_smoke`. Expected: FAIL.
- [ ] **Step 3: Implement** the hook, the MENUC state, the modern hand-off and the provider.
- [ ] **Step 4: Run** `crafting_smoke`, `ui_workshop_smoke`, `classic_parity`, `menu_edges_tour_smoke` and `lua_smoke`. Expected: PASS.
- [ ] **Step 5: Commit.**

### Task 5: The planner (pure Lua)

**Files:**
- Create: `pc/plugins/rood.crafting/plugin.lua` (`id = "rood.crafting"`, `name = "Crafting"`, `optional = true`, `default_enabled = false`, `api_version = 1`, a one-line player description)
- Create: `pc/plugins/rood.crafting/plan.lua`
- Create: `pc/plugins/rood.crafting/tests/plan_test.lua`

**Interfaces:**
- Consumes: `rood.game.combine(a, b)` (Task 1), `rood.game.storage()` (Task 2), `rood.game.inventory()`/`equipment()`/`workshop()`. These are injected as `env` so the tests can stub them.
- Produces:
  ```lua
  -- item:  {kind, record, storage=bool, weapon=n, equipped=bool, name, material, type, value, raw=?}
  -- step:  {kind, a=item, b=item, result=item}
  -- route: {steps={step...}, result=item, storage=n, cost=n}
  plan.reachable(env, opts)        -> rows   -- rows[i] = {key="kind/type/material", best=route, others={route...}}
  plan.routes_to(env, target, opts)-> list   -- target {kind, type, material?}; list[i] = {route, ready=n, total=n, missing={item...}}
  plan.better(r1, r2)              -> bool   -- fewest steps, then fewest storage items, then lowest summed value used up
  ```
  `opts.max_steps` defaults to `M.look.max_steps` (3). Loose, unequipped items are preferred: an assembled or equipped item is used only when no loose route to the same row exists. Any-weapon stand-ins have `missing = true` and come from `rood.game.workshop_catalog()` templates.

- [ ] **Step 1: Write the failing tests** in `plan_test.lua` (`rood.test`, a stubbed `env` whose `combine` is a table lookup):
  - `one_step_row`: two loose blades give 1 row, 1 step;
  - `two_step_row`: A+B→C, C+D→E lists E with 2 steps, and the predicted C is fed to the second `combine` as a result table;
  - `prefers_loose`: the same result from a loose blade or the equipped one picks the loose;
  - `storage_ranked_after_bag`: equal steps prefer 0 storage items, and the row's route has `storage == 1` when only storage works;
  - `cap`: `max_steps = 2` hides a 3-step result;
  - `routes_to_partial`: a target missing one item reports `ready == 1, total == 2`, with that item in `missing`;
  - `same_name_twins`: two identical blades are distinct items by record.
- [ ] **Step 2: Run** `g.lua_test(plugin="rood.crafting")` through `crafting_smoke`'s `plan_unit` case. Expected: FAIL.
- [ ] **Step 3: Implement** `plan.lua`: a breadth-first search over pairs up to `max_steps`, memoised by record identity, that keeps the best route per key by `plan.better`.
- [ ] **Step 4: Run** it again. Expected: PASS.
- [ ] **Step 5: Commit.**

### Task 6: The route runner and pre-flight

**Files:**
- Create: `pc/plugins/rood.crafting/run.lua`
- Create: `pc/plugins/rood.crafting/tests/run_test.lua`
- Test: `pc/tests/crafting_smoke.py`

**Interfaces:**
- Consumes: the effects (Task 3), the screen hook's `tick` (Task 4), and the routes (Task 5).
- Produces:
  ```lua
  run.preflight(env, route, after)  -> true | nil, reason   -- after: "reassemble" | "loose"
  run.start(route, after)           -> runner
  runner:tick(effect)               -> "running" | "done" | "stopped", reason?   -- one effect per call; waits on "busy"
  run.after_options(env, route)     -> nil | {reassemble = bool, reason = string?}  -- nil: nothing assembled or equipped
  ```
  Pre-flight checks bag room per category for every withdrawal, for each returned grip and gem, and for each result. It also checks every material against `workshop().materials` and that every item is still present.

  *Reassemble* runs `workshop.assemble` with the old grip and gems, then `equip.weapon` if the old weapon was equipped. `after_options` greys it out when `valid_grip` fails or the gems don't fit, with the reason.

  The last After pick is kept in `rood.settings` under `plugin:rood.crafting/after`, defaulting to "reassemble".

- [ ] **Step 1: Write the failing tests.**
  - Unit tests (`run_test.lua`, stubbed `effect`):
    - `preflight_counts_returned_parts`: the grips category at capacity − 0 with a route through an assembled weapon refuses with "grips";
    - `preflight_stored_weapon`;
    - `resolve_after_free`: step 2 uses step 1's result record even after step 1 frees its second record;
    - `waits_busy`: a `busy` code repeats the same step next tick;
    - `stops_on_refusal`.
  - Smoke tests (`crafting_smoke.py`, two processes):
    - `route_parity_two_step`: a two-step route, one input from storage, against the same fetch and two combines done by hand in the original screens. The memory is byte-equal under `MASKS`.
    - `route_through_equipped`, with Reassemble: the final weapon is assembled with the old grip and gems and equipped, equal to doing Combine, Assemble and Equip by hand in the original.
    - `route_twin_blades`: two same-type blades.
- [ ] **Step 2: Run** the unit tests and `crafting_smoke`. Expected: FAIL.
- [ ] **Step 3: Implement** `run.lua`.
- [ ] **Step 4: Run** them again. Expected: PASS.
- [ ] **Step 5: Commit.**

### Task 7: The screens (Make, Any weapon, Confirm) in both looks

**Files:**
- Create: `pc/plugins/rood.crafting/main.lua`. It registers `menu.workshop_screen`, holds the screen state, and does input and the draw.
- Create: `pc/plugins/rood.crafting/screens.lua` (the draw functions per screen and look)
- Create: `pc/plugins/rood.crafting/README.md`
- Test: `pc/tests/crafting_smoke.py`, `pc/plugins/rood.crafting/tests/screens_test.lua`

**Interfaces:**
- Consumes: plan (Task 5), run (Task 6), hook (Task 4), `rood.draw.panel(fn, {classic = true})`, and the classic primitives `d.window`, `d.cursor`, `d.bar`, `d.text_raw`, `d.anchor("left"|"right")`.
- Produces: `M.look` (data). It holds both looks' geometry and styles; the strings `requires = "Requires"`, `result = "Result"`, `storage = "(Storage)"`, `storage_n = "(Storage, %dx)"`, `after = "After"`, `reassemble = "Reassemble"`, `loose = "Leave loose"`, `equipped = "%s, equipped"`; `max_steps = 3`; and the `sorts` order `{"steps", "gain", "type"}`.
- Screen behaviour:
  - **Make:**
    - one row per `plan.reachable` row: the step count, plus "(Storage, Nx)" when the route needs storage;
    - the focused row shows its route (`A + B → C` per line) and the comparison with what is equipped (the design's Comparison rule) as +/− values;
    - triangle cycles the sort, and cross expands the row's other routes or goes to Confirm;
    - square is Classic Combine; R1 goes to Any weapon.
  - **Any weapon:** a target picker over the catalog templates, then `plan.routes_to` with "N of M ready" and the missing items greyed. Cross on a ready prefix goes to Confirm for those steps.
  - **Confirm:** Requires with (Storage) and equipped tags, then Result, plus the After line only when `run.after_options` is non-nil (←/→ switches it). Cross starts the runner; its ticks run inside the hook's `tick`.
- Missing classic primitives (if a scroll arrow or a greyed row is not there) are added to `lua_api_hud.cpp` in this task, with a line in Extensions.md.

- [ ] **Step 1: Write the failing tests.**
  - `screens_test.lua`: the `confirm_lines` and `make_row_text` pure formatters produce the exact wording above; there is no After line when nothing is assembled.
  - `crafting_smoke.py`, with rood.crafting enabled, for each look × {960x720, 1920x1080}:
    - `make_lists_rows`: the expected result names appear in `panel_last`;
    - `classic_is_game_draw`: the window is CLUT 0x373e and the text is the menu font's CLUT 0x37b8, as `player_state_smoke`'s craftbook check asserts;
    - `edges_hold`: the right-held pieces sit at their 4:3 distance from the right edge at 16:9;
    - `one_press_route`: Make, cross, cross runs a two-step route and the bag equals Task 6's parity result.
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement** `main.lua` and `screens.lua`.
- [ ] **Step 4: Run** `crafting_smoke`, `menu_edges_tour_smoke` and `classic_parity`. Expected: PASS. Then take the real-play captures (owner's settings, 4:3 and 16:9, classic and modern: Make, Any weapon, Confirm with After) to `/mnt/tomb-3/rood-boi/wip/crafting/` and send them.
- [ ] **Step 5: Commit** (the captures are not committed).

### Task 8: Options listing, docs, and culling rood.craftbook

**Files:**
- Delete: `pc/plugins/rood.craftbook/` (all of it)
- Modify: `pc/tests/player_state_smoke.py`. Remove `craftbook_check` (:250) and its call (:370); the queries it covered stay in `chain_check`/`storage_check`.
- Modify: `pc/tests/plugins_page_smoke.py`: a `crafting_listed` check that rood.crafting's row is on Options > Plugins, off.
- Modify: `pc/docs/Extensions.md` (replace the craftbook example at ~:478 with rood.crafting), `README.md` plugin list if it names craftbook (`grep -rn craftbook`)
- Modify: `pc/tests/affected.toml` (drop craftbook paths; the menu-extensions rule at :476 gains `crafting_smoke`)

- [ ] **Step 1: Write the failing test.** `crafting_listed` in `plugins_page_smoke.py`. Also `grep -rn craftbook pc/ --include=*` must return nothing (a check in `crafting_smoke`'s start).
- [ ] **Step 2: Run** `plugins_page_smoke` and `crafting_smoke`. Expected: FAIL.
- [ ] **Step 3: Delete** the craftbook and update the docs and tests.
- [ ] **Step 4: Run** `plugins_page_smoke`, `player_state_smoke`, `crafting_smoke`, `options_classic_smoke` and `lua_smoke`. Expected: PASS.
- [ ] **Step 5: Commit.**

---

## Self-review notes

- **Spec coverage.** Each part of the design maps to a task:

  | Design item | Task |
  |---|---|
  | Make | 5, 7 |
  | Any weapon | 5, 7 |
  | Confirm and After | 6, 7 |
  | Hook | 4 |
  | Combine effect | 3 |
  | Storage read | 2 |
  | Storage fetch | 3 |
  | Prediction | 1 |
  | Rows, copies and ranking | 5 |
  | Comparison | 7 |
  | Whole-route check | 6 |
  | Both looks and captures | 7 |
  | Plugin off is the original | 4 |
  | Replaces craftbook | 8 |
  | Single step equals original | 3 |
  | Route equals by hand | 6 |

- **Names used across tasks:**
  - `pc_player_combine_raw`, `pc_player_storage`;
  - `pc_effect_args`, `pc_effect_check_args`, `pc_effect_run_args`;
  - `pc_workshop_commit_combine`, `pc_workshop_commit_assemble`;
  - `pc_ws_*`, `menu.workshop_screen`;
  - `plan.reachable`, `plan.routes_to`, `plan.better`;
  - `run.preflight`, `run.start`, `run.after_options`, `runner:tick`.
