# rood.crafting modern look Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make the plugin's modern look match the modern Items screen. That means icon rows on the left, the result's card on the right, a section strip (Blades / Shields / Armor / Any weapon) switched with L2 / R2, Items' sort card on Select, Details on Square, and the footer's prompts and breadcrumb.

**Architecture:** This is approach 1 in the spec. The host gains a few read-only pieces:
- the modern theme's colours, sizes and fonts (`rood.draw.theme()`, plus three theme font names for `rood.draw.style`);
- two modern-pass primitives: `d.circle`, and `d.item_icon`, which calls the Items list's own icon drawer `uidraw::bag_icon`;
- the hand-off's layout frame, the footer prompts and the game's sort criteria (`rood.game.workshop_screen.frame / prompts / sort_criteria`).

The plugin then draws the modern look in a new `modern.lua`, as `classic.lua` draws the classic one. Its numbers come from the theme, or from `look.lua` where the theme has none. Daemeous's screens are not touched. Only our hand-off branch in `ui_workshop_draw.cpp` changes: it records the frame and adds the plugin's prompts.

**Tech Stack:** C / C++ (ui, hud, Lua API), Lua 5.4 plugin, Python smoke over RPC (`pc/tools/rood_rpc.py`).

**Spec:** `pc/docs/plans/2026-12-12-crafting-modern-design.md` (binding). Earlier: `2026-12-12-crafting-plugin-design.md`, `-plan.md`.

## Global Constraints

- Build: `flock ~/.cache/cpu-heavy.lock nice -n 15 taskset -c 5-11 python3 pc/tools/build_boot.py --arch 64 --battle`. Check first that no build is already running in the worktree (`pgrep -x python3 -a | grep build_boot`).
- Tests: `flock <the test lock> env ROOD_ARCH=64 nice -n 15 taskset -c 5-15 python3 pc/tests/run.py --save $PWD/pc/build/test-card1.mcd <suites>`. Keep a landing to about 20 minutes of tests. Run only the touched suites: `crafting_smoke crafting_screens_smoke lua_stub_test`, plus `lua_smoke` for Tasks 1-2.
- Daemeous owns the modern menus (`pc/src/ui`). Never change how his screens draw. Allowed:
  - reading his theme, fonts and `bag_icon` through what his headers already export (`ui_theme.h`, `ui_draw_internal.h`);
  - editing our own hand-off lines: the `PC_UI_WS_PLUGIN` branch of `ui_workshop_draw.cpp` (`draw_workshop`, the `if (v.mode == PC_UI_WS_PLUGIN)` block) and `workshop_screen.{h,c}`.
  - If a needed function is file-local in his code, stop and report. Do not move it.
- Look values the plugin owns go in `look.lua` (data). Theme values are read live from `rood.draw.theme()` and never copied in. No colour, size or font literal in `modern.lua`.
- No PS1 patches or bridges. No setting whose only job is correctness. Player choices (the sort, the After pick) are fine.
- Never commit game data, game text, images, or home or scratch paths. Item, stat and class names come from the game at run time.
- Crafting behaviour does not change: `plan.lua`, `run.lua` and the effects stay as landed, apart from the display fields Task 3 carries. The classic look does not change, and its smoke checks must still pass.
- Cull what the redesign makes dead: the old modern drawing in `screens.lua`, unused `look.lua` keys, and their tests. Don't convert dead code.
- Proof: screenshots from real play, in the owner's text settings (`settings apply "ui_text font"`, `"ui_text_field sdf"`), at 4:3 (960x720) and 16:9 (1920x1080). Proof is required before the landing.
- Each commit ends with the implementer's own `Co-Authored-By:` line.

## Review Focus

1. **The theme or scale changes while the screen is open** (theme.json edited, tint, `ui_scale`, a window resize). Styles are immutable handles, and a plugin has at most 256. The style cache must rebuild when the theme or the unit changes, never grow without bound, and reflect the new values on the next frame. *Test: Task 3 `style_cache_rebuilds_on_change`.*
2. **Narrow layouts and long text**: 4:3 at the smallest layout (`layout_min_w` 720), long material + name, 30+ rows. Every row and card command stays inside its column, and the list scrolls with the focus in view. *Test: Task 3 `layout_fits_narrow_and_wide`.*
3. **No frame yet, or an empty section**: the first frame before the hand-off has drawn, a planner still working, a section with no rows, or Any weapon before the target scan ends. The draw shows "Looking..." or "Nothing to make here", nothing raises, and L2 / R2 still move. Select and Circle do nothing on an empty list. *Test: Task 3 `draw_without_frame_or_rows`; Task 5 smoke `modern_sections`.*
4. **A sort carried across sections**: a stat chosen for Blades doesn't exist for Armor. Switching section resets to Steps. A replan after Done keeps the section's sort. *Test: Task 4 `sort_rows_unknown_stat_falls_back`; Task 5 smoke `modern_sort`.*
5. **Stale hand-off state**: prompts or the frame from a closed screen show on the next Workshop command or a later open. They are cleared in `pc_ws_screen_close`, and `frame()` is nil once the branch stops drawing. *Test: Task 2 `prompts_cleared_on_close`.*

---

### Task 1: Theme, theme fonts, `d.circle`, `d.item_icon`

**Files:**
- Create: `pc/src/ui/ui_theme_view.h`, `pc/src/ui/ui_theme_view.cpp` (ours: a C view of `ui::theme()`)
- Modify: `pc/src/hud/hud_internal.h` (`CMD_CIRCLE`, `CMD_ICON`), `pc/src/hud/hud_draw.cpp` (`font_of`, `render`)
- Modify: `pc/src/lua/lua_api_hud.cpp` (style fonts, `api_circle`, `api_item_icon`, `api_theme`, RPC `hud {stats}` JSON for the new types)
- Modify: `pc/CMakeLists.txt` (add `src/ui/ui_theme_view.cpp` beside `src/ui/ui_theme.cpp`; `build_boot.py` globs)
- Modify: `pc/docs/Extensions.md` (HUD drawing table), `pc/docs/lua/rood_hud.lua` (stub)
- Test: `pc/tests/lua/plugins/test.workshop_screen/main.lua` (fixture draws), `pc/tests/crafting_smoke.py` (`screen_session`, modern only)

**Interfaces:**
- Produces (C, `ui_theme_view.h`):
  ```c
  enum { PC_UI_THEME_COLORS = 15 };
  extern const char* const pc_ui_theme_color_names[PC_UI_THEME_COLORS]; /* ground panel rule rule2 bone ash dim accent accent_soft gold hp mp risk up down */
  typedef struct {
      unsigned rgb[PC_UI_THEME_COLORS]; float alpha[PC_UI_THEME_COLORS]; /* from ui::theme()'s ImU32 0xAABBGGRR */
      float tab_size, label_size, name_size, body_size, hint_size, margin_x, top, tab_height, row_height, rail_width,
            layout_min_w, focus_grow;
  } pc_ui_theme_view;
  int pc_ui_theme_view_get(pc_ui_theme_view* out); /* 1: filled from the live (tinted) theme */
  ```
  The Lua side declares it weak (`__attribute__((weak))`), as `lua_api_hud.cpp` does its other hosts. Without it, `theme()` returns nil.
- Produces (Lua):
  - `rood.draw.theme() -> { colors = {<name> = 0xRRGGBB}, alpha = {<name> = 0..1}, sizes = {<field> = layout units / seconds}, fonts = { name = "theme_name", label = "theme_label", data = "theme_data" } } | nil`. A new table on each call, read-only data.
  - `rood.draw.style{font = "theme_name" | "theme_label" | "theme_data", ...}`: the modern menus' three fonts (`uidraw::fonts.name / label / data` after `uidraw::ensure_fonts(ui::theme())`). Store them as `Style.font = PC_UI_TEXT_STYLES + 0..2`. `d.text` / `d.fit` with such a style raise in the classic flavour ("theme fonts are the modern pass's").
  - `d.circle(cx, cy, r, color[, alpha[, width]])`: modern pass only (raises in the classic flavour). `width` nil or 0 means filled, otherwise an outline that wide (panel pixels).
  - `d.item_icon(kind, cx, cy, size, color[, alpha[, sub]])`: modern pass only.
    - `kind` is one of `"weapon" | "blade" | "grip" | "shield" | "armor" | "gem"`, mapped to `PC_UI_IC_*`.
    - `sub` is the part's category word (`rood.game` parts' `category`, e.g. "Helm"). Items' rows pick the armour icon from it.
    - Drawn by `uidraw::bag_icon(f, category, 0, sub, "", wx, wy, size_px, col)`, with `Frame{dl, 0, 0, 1}` in window pixels.
  - RPC `hud {stats}` `last` lists `{"type":"circle",x,y,w}` and `{"type":"icon","kind":..,"sub":..,x,y,h}`.

- [ ] **Step 1: Write the failing test.** Extend the fixture's `draw`. When the global `probe` is set, it draws one `d.circle` and one `d.item_icon("armor", ..., "Helm")`, and a `d.fit` with a `theme_label` style. It stores `rood.draw.theme()` in the global `theme`. Then add `screen_theme_primitives (modern)` to `screen_session`, right after `screen_opens_on_combine`:
  - `fixture(g, "probe = true")`, then `g.run(4)`;
  - `stats["last"]` has one `circle` and one `icon` with `kind == "armor"` and `sub == "Helm"`;
  - `lua eval` of `theme.colors.bone`, compared with RPC `ui_menu`'s theme JSON (`theme_json`: its `bone`), converted to `0xRRGGBB`;
  - `theme.sizes.row_height > 0`, `theme.fonts.label == "theme_label"`.
- [ ] **Step 2: Run** `... run.py ... crafting_smoke` (or `crafting_smoke.py --only screens`). Expected: FAIL (`d.circle` is nil).
- [ ] **Step 3: Implement** `ui_theme_view.cpp`, the two command types, their render in `hud_draw.cpp::render`, the style fonts, the three Lua functions and the JSON.
  - `CMD_ICON` keeps `PC_UI_IC_*` in `button` and `sub` in the text arena.
  - Measure (`hud_draw.cpp::measure`) uses `font_of`, so `d.measure` works for theme fonts.
  - Outside an ImGui frame, measure keeps its fallback.
- [ ] **Step 4: Update** `Extensions.md` (the drawing table rows; the `rood.draw.style` font list) and `pc/docs/lua/rood_hud.lua` (`function rood.draw.theme()`, `d.circle`, `d.item_icon`, the font values).
- [ ] **Step 5: Build, then run** `crafting_smoke` (`--only screens` locally), `lua_smoke` and `lua_stub_test`. Expected: PASS, classic checks included.
- [ ] **Step 6: Commit** `Lua drawing: rood.draw.theme(), the modern menus' fonts for styles, d.circle and d.item_icon (the Items list's icons)`.

### Task 2: The hand-off: frame, prompts, sort criteria, buttons

**Files:**
- Modify: `pc/src/ui/workshop_screen.h`, `pc/src/ui/workshop_screen.c` (frame and prompts store; cleared in `pc_ws_screen_close`)
- Modify: `pc/src/ui/ui_workshop_draw.cpp`: the `PC_UI_WS_PLUGIN` block only (record the frame; `out.hint` for each plugin prompt, then Triangle; crumb parts)
- Modify: `pc/src/game/MENU/items1.h` (`pc_craft_sort_criteria`), `pc/src/game/MENU/MENUC.PRG/168.c` (`pc_menuc_screen_sort_criteria` wrapper, beside `pc_menuc_screen_sort_value`)
- Modify: `pc/src/lua/lua_api_menu_ext.cpp` (`frame`, `prompts`, `sort_criteria`)
- Modify: `pc/docs/Extensions.md` (the `rood.game.workshop_screen` table), `pc/docs/lua/rood.lua` (stub)
- Test: fixture `test.workshop_screen/main.lua`, `crafting_smoke.py` `screen_session`

**Interfaces:**
- Produces (C, `workshop_screen.h`):
  - `void pc_ws_modern_frame(float ox, float oy, float k, float W, float H, float top);`
    - The PLUGIN block calls it each draw with `f.ox, f.oy, f.k, f.W, f.H` and the block's `top`.
  - `int pc_ws_modern_frame_get(float out[6]);`
    - It returns 0 when the block did not draw in the last two presented frames.
  - `void pc_ws_prompts_set(int n, const int* b0, const int* b1, const char* const* verbs, int crumbs, const char* const* crumb);`
    - Up to 5 prompts (`PC_PROMPT_*`; `b1` is -1 for none) and up to 3 crumb parts. The strings are copied, 31 bytes each.
  - `int pc_ws_prompts_get(int i, int* b0, int* b1, const char** verb);` and `const char* pc_ws_crumb_get(int i);` (NULL past the end).
- Produces (C, `items1.h`): `int pc_craft_sort_criteria(int kind, int* stats, int cap);`
  - It returns the count of the game's criteria for kind 0 blade / 1 shield / 2 armour, the list `pc_craft_sort_open` shows (By name and the own row excluded).
- Produces (Lua, `rood.game.workshop_screen`):
  - `frame() -> { x, y, unit, w, h, top, prompts } | nil`.
    - `x, y` are where layout (0, 0) is, in panel pixels.
    - `unit` is panel pixels per layout unit: `k * 240 / pc_gl_view[3]`, with `x = (ox - pc_gl_view[0]) * 240 / pc_gl_view[3]` (likewise `y`).
    - `w, h` are the layout's size. `top` is the body's top in layout units, below the sub-tab strip.
    - `prompts` is the number of plugin prompts the footer drew last.
    - Not guarded: `draw` calls it.
  - `prompts(list | nil[, crumb])`:
    - `list` holds `{button, text}` or `{button, button2, text}`. Button names are `d.glyph`'s. At most 5; more raise. nil clears.
    - `crumb` is a list of at most 3 strings appended after "Combine".
    - Guarded like `stats`.
  - `sort_criteria(kind) -> {{stat = n, name = s, help = s}...}`.
    - In the game's order. `name` and `help` are UTF-8, made as `items_bridge.c` makes `stat_name` / `stat_help` (`pc_ui_item_help` with the same index arithmetic): the game's capitals, not title-cased.
    - Guarded.

- [ ] **Step 1: Write the failing tests** in `screen_session` (modern; the fixture gains globals the smoke sets):
  - `screen_gets_buttons (modern)`: `l1 r1 l2 r2 select start` pressed once each reach `presses` as 1 each. `s.ws()` stays in plugin mode, and its category stays Workshop. Square is already covered by `screen_classic`.
  - `screen_frame (modern)`: `lua eval` of `rood.game.workshop_screen.frame()` has `unit > 0`, `w` of 960 at 4:3 or 1280 at 16:9 (at `ui_scale` 100 %), and `0 < top < h`.
  - `screen_prompts (modern)`: the fixture's `tick` calls `prompts({{"circle","Select"},{"l2","r2","Section"}}, {"Blades"})` once. Then `frame().prompts == 2`.
  - `prompts_cleared_on_close (modern)`: after `screen_back` and a reopen without the call, `frame().prompts == 0`.
  - `sort_criteria (modern)`: the fixture's `tick` stores `#sort_criteria("blade")`. It equals the classic `BLADE_CRITERIA` (24), and the first `name` is non-empty.
- [ ] **Step 2: Run** `crafting_smoke.py --only screens`. Expected: FAIL (`frame` is nil). If a button in `screen_gets_buttons` does not reach the fixture, find where it stops. The fix goes in `workshop_screen.c` or our PLUGIN routing. Report before touching `ui_shell.cpp`.
- [ ] **Step 3: Implement** the store, the PLUGIN block lines, the criteria function and wrapper, and the three Lua functions. In Lua, map button names to `PC_PROMPT_*` with the table `d.glyph` uses.
- [ ] **Step 4: Update** `Extensions.md` and the `rood.lua` stub.
- [ ] **Step 5: Build, then run** `crafting_smoke` (`--only screens`), `lua_stub_test`. Expected: PASS.
- [ ] **Step 6: Commit** `menu.workshop_screen: the modern hand-off's frame, the plugin's footer prompts and crumb, the game's sort criteria`.

### Task 3: Modern rows, sections and card

**Files:**
- Create: `pc/plugins/rood.crafting/modern.lua` (the modern draw), `pc/plugins/rood.crafting/tests/modern_test.lua`
- Modify: `pc/plugins/rood.crafting/main.lua` (sections, modern keys, prompts, dispatch), `screens.lua` (dispatch the modern look to `modern.lua`), `look.lua` (`modern = {...}` replaced)
- Modify: `pc/plugins/rood.crafting/plan.lua` `item_of` (carry `range`, `risk`, `damage_type`, `types` from the combine's result: display only)

**Interfaces:**
- Consumes: Task 1 (`rood.draw.theme`, theme fonts, `d.circle`, `d.item_icon`) and Task 2 (`frame`, `prompts`).
- Produces (`modern.lua`, module `M`). `T` is the `rood.draw.theme()` table. `F` is `frame()`. `A` is main.lua's `{L, look, styles}`. `st` is main.lua's state.
  - `M.layout(L, T, F) -> { unit, strip = {x,y,w,h}, list = {x,y,w,h}, card = {x,y,w,h}, row_h }`: panel pixels.
    - Columns follow the theme's `margin_x`. The card's width is `L.card_w_wide` when `F.w >= L.wide_w`, else `L.card_w_narrow`. `L.gap` separates the columns.
    - `row_h = T.sizes.row_height * unit`.
  - `M.styles(L, T, unit) -> {name, sub, label, data, ...}`.
    - Handles are cached by `font .. size .. tracking`. The cache is dropped when `unit` or any `T.sizes` value used changes.
  - `M.sections(d, L, T, lay, cur, counts)`: the strip. `counts[i]` is shown after the name. The section `cur` is lit like Items' chips: `bone`, with an `accent` underline.
  - `M.rows(d, L, T, lay, list, cur, top)`. `list` holds `{name, sub, kind, icon_sub, storage, dim}`.
    - The ring is `d.circle` (`accent` on the focus, else `rule2`), with `d.item_icon` inside.
    - The name uses `theme_name`, the sub line `theme_label`.
    - A gold `L.words.storage_tag` sits at the right when `storage`.
    - The focus band is the theme's `accent_soft` → transparent gradient plus an `accent` bar.
    - Scroll keeps `cur` in view.
  - `M.card(d, L, T, lay, res, cmp, route, others)`: the result card.
    - Kind and material label; the name; DP / PP bars (`hp`, `gold`) from `dp/dp_max`, `pp/pp_max`.
    - STR / INT / AGL as changes (`up` / `down`, from `cmp`).
    - RANGE / RISK / damage type.
    - ROUTE: one line a step, `A + B → R`, as Items' PARTS.
    - The storage need; `L.words.others` with `others` when > 0; the Start hint line (`d.glyph("start")` + `L.words.original`).
  - `M.make(d, A, view, st, S)`, `M.pick(...)`, `M.routes(...)`, `M.confirm(...)` keep the signatures of `classic.lua`'s. They return without drawing when `F` or `T` is nil.
- Produces (`main.lua`):
  - `S.section`: 1..4 (`L.sections = {"blade","shield","armor","any"}`). The modern look's `keys` are `section_prev = "l2"`, `section_next = "r2"`, `sort = "select"`, `details = "square"`, `classic = "start"`, `right = "right"`, `ok = "circle"`, `back = "cross"`. The classic `keys` stay as they are.
  - Section 4 is the Any weapon page over the blade targets (`targets.blade`).
  - Cross on Make or on the Any weapon picker leaves the screen. Cross on the routes list returns to the picker.
  - Prompts per page come from `L.prompts[page]`, sent with `workshop_screen.prompts` from `tick` when the page or section changes. The crumb is the section's name and the focused result's name.

- [ ] **Step 1: Write the failing tests** in `tests/modern_test.lua`. Use a recording `d` (records every call and its arguments), a fake `T` with distinctive colours (`bone = 0x010203`, ...), and `F = {x=0, y=0, unit=0.333, w=1280, h=720, top=160}`:
  - `rows_have_ring_icon_name_sub`: 3 rows give 3 `item_icon` calls with each row's `kind` and `icon_sub`, 4 `circle` calls (3 rings, plus the focused row's glow), and `fit` texts equal to each name and sub.
  - `storage_tag_only_when_storage`: `L.words.storage_tag` is drawn once for one storage row of three, in `T.colors.gold`.
  - `sections_strip_counts`: the four names from `L.section_names` are drawn with their counts. The lit one is in `T.colors.bone` and the others in `T.colors.ash`.
  - `card_values`: for `res = {dp=40, dp_max=50, pp=10, pp_max=20, range=3, risk=2, damage_type="edged"}` and `cmp` STR +2 / AGL -1, the texts include `"+2"` in `T.colors.up` and `L.minus .. "1"` in `T.colors.down`. One ROUTE line per step.
  - `no_literal_colours`: every colour argument the draw of Make passes is a value of `T.colors`.
  - `layout_fits_narrow_and_wide`: at `F.w` 720, 960 and 1280, every row and card command lies inside its rectangle. With 30 rows and `cur = 30`, the focused row is drawn.
  - `draw_without_frame_or_rows`: with `F` nil there are no calls and no error. With `st.job` set, `L.words.planning` is drawn. With no rows, `L.words.nothing` is drawn.
  - `style_cache_rebuilds_on_change`: the same `(L, T, unit)` gives the same handles. A new `unit` gives new handles, and the cache size stays ≤ the number of styles one frame uses. Stub `rood.draw.style` to count the handles made.
- [ ] **Step 2: Run** `crafting_smoke.py --only plan_unit` (it runs every file in the plugin's `tests/`). Expected: FAIL (`modern` missing).
- [ ] **Step 3: Implement** `modern.lua`, the `look.lua` modern data, `main.lua`'s sections, keys, prompts and dispatch, and `plan.lua`'s carried fields. Read `T` and `F` once per draw and pass them down.
  - New `look.lua` modern keys: `sections`, `section_names`, `card_w_wide`, `card_w_narrow`, `wide_w`, `gap`, `ring_r`, `icon_size`, `sub_gap`, `label_tracking`, `prompts`, `words` (`storage_tag = "STORAGE"`, `others = "%d other routes"`, `original = "Original Combine"`, `planning`, `nothing`, `route_head = "ROUTE"`, ...), `keys`, `glyph_text`.
  - Layout numbers go in `look.lua` where the theme has none.
- [ ] **Step 4: Run** `--only plan_unit`, then build and `--only craft_screens`. Expected: unit PASS. The modern craft sessions may fail only in the checks Task 5 rewrites (`any_weapon_routes`, `edges_hold (modern)`). Note which ones.
- [ ] **Step 5: Commit** `rood.crafting modern: Items-style rows with the menus' icons, the section strip (L2 / R2), the result card`.

### Task 4: Sort card, Details, Confirm, Any weapon, Done

**Files:**
- Modify: `pc/plugins/rood.crafting/modern.lua`, `main.lua`, `screens.lua` (a pure `sort_rows`), `look.lua`
- Test: `pc/plugins/rood.crafting/tests/modern_test.lua`, `tests/screens_test.lua`

**Interfaces:**
- Consumes: Task 2 `sort_criteria`, `sort_value`; Task 3's `M.layout`, `M.styles`, `M.rows`, `M.card`.
- Produces:
  - `screens.sort_rows(rows, key, value_of, name_of) -> new list`.
    - `key` is `"steps"`, `"name"` (a to z, case-folded) or a stat number (`value_of(row)` highest first).
    - Ties keep the steps order: fewer steps, then less storage, then `row.key`.
    - An unknown key falls back to steps.
  - `screens.sort_label(L, name) -> string`: the game's capitals in title case. Every word in `L.sort_keep` (`DP PP STR INT AGL RISK MP HP`) stays as it is. `L.sort_stat_labels[stat]` overrides (`[0] = "Default order"`).
  - The sort entries per section: `{ {key = "steps", label = L.words.sort_steps}, <the game's criteria>, {key = "name", label = L.words.sort_name} }`.
  - `M.sort_card(d, L, T, lay, entries, cur, help)`: in the card's place, like Items' `sort_card`. Rows, the focus band, the focused entry's help under a rule; `L.words.sort_steps_help` / `sort_name_help` for the plugin's two.
  - `M.details(d, L, T, lay, res, held, labels)`: the card widened to `L.details_w_wide / narrow`. Class, affinity and type bars (Items' Details):
    - one row per entry, `labels` from `rood.game.labels()`;
    - range from the largest absolute value, rounded up to 10;
    - a centre zero when any value is negative;
    - a tick at `held`'s value when a part is held.
  - `M.confirm(d, A, view, st, S)`: the list stays and the card becomes Confirm.
    - Requires rows, each with its icon, name, `(Storage)` and `, equipped` tags (from `screens.confirm_lines`), then Result.
    - The After line with Reassemble / Leave loose (unavailable: `T.colors.dim` with `screens.reason_text`).
    - The status (`working`, `done`, a stop reason) in `up` / `down`.
  - `main.lua`:
    - `S.sorting = {cur}` while the sort card is open. Up / Down wrap. Circle applies (`keep_focus_resort`). Cross or Select closes without a change.
    - `S.sort[section]` resets to `"steps"` on a section switch.
    - `S.details` is toggled by Square and closed by Cross.
    - In the Any weapon section, Circle on a target lists routes as rows (`string.format(L.ready, r.ready, r.total)`, dim when not all ready). Left / Right still pick the material, and the card shows `material_pick`.

- [ ] **Step 1: Write the failing tests:**
  - `screens_test.lua` `sort_rows_keys`: rows with names and values:
    - `"steps"` gives fewest first;
    - `"name"` gives a to z;
    - stat `8` gives `value_of` highest first, ties by steps.
  - `screens_test.lua` `sort_rows_unknown_stat_falls_back`: stat `999` with a `value_of` that returns nil equals `"steps"`.
  - `screens_test.lua` `sort_label_title_case`: `"MAX DP"` becomes `"Max DP"`, `"BLADE TYPE"` becomes `"Blade Type"`, and stat 0 gives `"Default order"`.
  - `modern_test.lua` `sort_card_rows_and_help`: 9 entries with `cur = 9` gives 9 row texts in order (or the visible window with the focus in it) and the focused help drawn.
  - `modern_test.lua` `details_bars`: classes `{human = 3, beast = -2}`, held `{human = 1}`:
    - one bar per class, with a zero line (a negative is present);
    - one tick, for the held part;
    - widths proportional to the value over 10.
  - `modern_test.lua` `confirm_card`: the lines of a route through a worn weapon with `opts = {reassemble = false, reason = "no_fit"}` give:
    - Reassemble drawn in `T.colors.dim`;
    - the reason text drawn;
    - Requires icons, one per leaf.
- [ ] **Step 2: Run** `--only plan_unit`. Expected: FAIL.
- [ ] **Step 3: Implement**, then run `--only plan_unit`. Expected: PASS.
- [ ] **Step 4: Commit** `rood.crafting modern: Items' sort card (the game's criteria, Steps, Name), Details bars, the Confirm card, Any weapon as a section`.

### Task 5: Smoke, proof, cull, docs

**Files:**
- Modify: `pc/tests/crafting_smoke.py` (`craft_session`, `craft_edges`, the docstring's craft_screens list), `pc/tests/run.py` (the suite's note only)
- Modify: `pc/plugins/rood.crafting/screens.lua`, `look.lua`, `main.lua`, `tests/screens_test.lua` (cull), `README.md` (the modern look, pad), `pc/docs/Extensions.md` (if wording moved)

**Interfaces:** consumes everything above. It produces no new API.

- [ ] **Step 1: Rewrite the modern checks** in `craft_session` (in the 960x720 and 1920x1080 modern sessions):
  - `modern_rows`: `stats["last"]` has an `icon` command per drawn row, of kind `blade` on Blades. The first rows' names are drawn (`make_lists_rows` as before).
  - `modern_layout`: with `frame()` read by `lua eval`, the first row's name `x ≥ frame.x + margin_x * unit`, and the card's rightmost command `≤ frame.x + (frame.w - margin_x) * unit + 1`. This replaces `craft_edges`' modern gold-line branch.
  - `modern_theme`: the 960x720 session only. It launches with `ROOD_UI_THEME` pointing at a copy of `pc/assets/ui/theme.json` in `out` with `bone` changed. The focused row's name text command has that colour. This proves the colours are read, not copied.
  - `modern_sections`:
    - `r2` three times shows Shields, Armor, then Any weapon (the lit section's name in the strip); `l2` returns to Blades.
    - The texts include all four `look.section_names`.
    - On an empty section, `select` changes nothing.
  - `modern_sort`:
    - `select` draws the sort card: `look.words.sort_steps`, `sort_name` and at least one game criterion's label.
    - `up` (wraps to Name) then `circle` puts the row texts in name order.
    - `select`, `down` (wraps to Steps), `circle` puts the steps order back.
  - `modern_details`: `square` draws the first two class labels from `rood.game.labels()`. A second `square` removes them.
  - Any weapon (modern): `l2` (Blades → Any weapon), `down`, `circle` gives the `\d+ of \d+ ready` rows. Then `cross` back to the picker and `r2` back to Blades. Classic keeps `r2` and `cross cross`.
  - Confirm and `one_press_route` stay as they are (their texts are unchanged).
- [ ] **Step 2: Run** `crafting_screens_smoke`. Expected: PASS, classic sessions unchanged.
- [ ] **Step 3: Cull and run.**
  - Remove from `screens.lua` the old modern drawing: `piece`, `clip`, `put`, `put_right`, `arrow`, `scroll_cues`, `focus`, `head_window`, `compare_inline`, `plain_lines`, `list_row`, `route_and_compare` and the modern branches of `draw_*`. Keep whatever `classic.lua` still calls: grep `S%.` uses in `classic.lua`.
  - Remove `sorted`'s `gain` / `type` modes and `S.gain`, if `sort_rows` replaced them.
  - Remove the unused `look.lua` keys (`sorts`, `sort_names`, `gain`, the old `modern` panel geometry) and their tests (`compare_inline`, `sorted: steps, gain, type`, the `sorts` asserts).
  - Run `--only plan_unit` and `crafting_screens_smoke`. Expected: PASS.
- [ ] **Step 4: Proof.** Run `python3 pc/tests/crafting_smoke.py --only craft_screens --shots <scratch dir outside the repo>` under the test lock. The pictures are taken in the owner's text settings. Check these for overlaps, clipping and alignment with the tab strip and footer:
  - `modern-960x720-*` and `modern-1920x1080-*`: Make, sort card, Details, Any weapon, Confirm with After, done;
  - the classic pictures, to confirm they are unchanged.
  - Hand the paths to the controller. Never commit them.
- [ ] **Step 5: Update** the `README.md` modern rows and pad (L2 / R2 sections, Select sort, Square details, Start original Combine, Right routes) and the craft_screens docstring.
- [ ] **Step 6: Commit** `rood.crafting modern: smoke for sections, sort, details and the theme's colours; old modern drawing culled; README`.
