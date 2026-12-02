# T2: everything but the game's logic at the display's rate (plan, 2026-12-01)

Status: plan for the owner to review. Nothing here changed game or renderer code; the measurements came from
`pc/tools/present_steps.py` (new, measurement only). Ties: `pc/docs/PS1_Ties.md` T2; the earlier line of this plan is
`pc/docs/plans/2026-11-29-de-ps1-velocity.md` ("T2: logic at its fixed rate, everything else presented at the display's rate";
"Feel: highest: menus, HUD and effects at the display's rate") and `pc/docs/plans/2026-11-12-t1-renderer-thread.md` (R5).

**Short version.** T1 R5 already puts the 3D picture on the display's clock: characters, weapons, props, rooms, the
camera and native particles move on every image (144 a second on a 144 Hz display). Everything else does not, and it falls into
three different problems with three different fixes:

1. **Host-drawn UI (the modern menus, claimed HUD, plugin panels) is built once per game field (59.94 a second), not once per
   image.** Measured: its glides advance 44 to 61 times a second on a 144 Hz display. This is a side effect of T1 R4c (the UI is
   built on the game thread with the present header, then the renderer draws that one copy for every image of the field). It is
   the cheapest and most certain win: the UI's own animation is a function of time, so build it for each image's time.
2. **Game-drawn 2D (the classic look's HUD, menus, text boxes, pop-up digits, the targeting sphere) steps at the game's 30.**
   Measured 27 to 34 a second everywhere. The game moves these objects once per game frame; nothing between two frames exists
   to show. The fix is to tween them between the last two game frames, the way 3D already is (the replay already matches 3D
   triangles between frames by "surface" and nearest position; the same can be done for 2D sprites). Largest slice, largest
   felt change in the classic look, real risk of wrong matches.
3. **Fades.** The screen fade is already interpolated, but only on frames that also have a recorded 3D camera; the title's
   fade steps once per field (60 a second) going out and once per game frame (30) coming in.

The velocity doc's "2 to 3 days" for T2 covered R5 (done) and the cheap end of item 1; items 2 and 3 are about 8 to 10 more
agent-days, and item 2 is a bridge until T4/T8 make 2D an object list.

## 1. Inventory, measured

### Method

`pc/tools/present_steps.py` (ROOD_ARCH=64, Vulkan, headless EGL on this machine's NVIDIA GPU, the pinned test card
`pc/build/test-card1.mcd`, build of main at 7fb2302dd): the game runs on a simulated 144 Hz display
(`ROOD_PRESENT_SIM_HZ=144`, no waiting), display pacing, `interpolate 1`, `present_rate 0`, `render_thread 2`, AA off, GI off, 4:3
960x720. An RPC `present_dump {count}` burst records the window's images (2.4 per game field, so 4.8 per game frame at 30 a
second), and the tool compares each image with the one before.

The number to trust is the region's **duty**: the share of image pairs, between its first and last change, in which at least 3
pixels of the region changed (threshold 4 per channel). Smooth motion has duty 1.0; at 144 Hz a thing that changes once per
field has 0.42 (60 a second), once per game frame 0.21 (30 a second). `per_second` is duty times 144. For one thing (a
digit) the tool tracks its centroid per image instead. Interpolation off (`--control`) gives the reference: one image per field,
changes only on game frames. Heat maps colour each pixel by the mean gap between its changes (green display rate, yellow 60,
blue 30, magenta slower); they show where things are but misclassify slow smooth motion (a body moving under a pixel an
image reads as 60), so the duty of a region is the evidence, not the colours.

Caveats: screens where the 3D behind the UI is frozen (menus) give clean whole-picture numbers; battle scenes mix smooth 3D with
stepped 2D, so those are read per region (the gauges, the badge, the figure, the sphere's rim); no attack landed in the fight
scenes (the save-room and zone 9/18 attacks end at "No target in range" or in the targeting sphere), so **hit effects were not
measured**, only the status-tick pop-ups (damage, heal) and what the HUD and the sphere do around an attack.

### Results

| Category | Route (suite scene) | Measured at 144 Hz | Verdict |
|---|---|---|---|
| Characters, props, weapons, the room, the camera | save room: idle, walk, turn (`field_walk`); battle idle (`battle_mode`) | every image differs (144 a second; the same route with interpolation off: 29 to 40) | smooth (R5) |
| Ashley's 3D model in the modern menu | `menu_modern`, Equipment/Ashley screen | model region duty 1.00 | smooth |
| Classic menu: open, close, cursor, submenu, back out | `menu_classic`, ui_menus 0 | whole picture 29.5 distinct a second in every step (3D behind frozen); map screen (classic) duty 0.22, 31 a second for open, scroll and zoom (`map_screen`) | **30** |
| Modern menu glides (focus bar, list scroll) | `menu_modern`, ui_menus 1 | list region: held cursor duty 0.42 (60.6 a second); one step 0.30 (43.8, a short glide); submenu cursor 0.38 (54) | **field rate (60)** |
| Modern menu open slide, info box, footer | `menu_modern` | 29.8, 32.0, 28.8 a second | **30** (driven by game ticks) |
| HP / MP gauges (classic look, a fight) | `fight`, `battle_mode` | duty 0.21 to 0.22: 30.4 a second | **30** |
| BATTLE MODE badge | same | 26.7 to 28.5 a second | **30** |
| Limb figure (bottom left) | same | 32.9 to 34.6 a second | **30** |
| Lower-right panel | same | 32 to 47 a second | **30** |
| Targeting sphere (wire, rim region) | `fight`, `battle_mode` (Circle into the sphere) | duty 0.21: 29.8 to 30.4 a second | **30** |
| Damage and heal digit bouncing over Ashley | `popups` (poison and regen status ticks), classic and modern look | the digit's place changes on 11 to 12 of 55 to 60 images: 28.8 a second, each place held 5 images, in both looks | **30**, even for the modern claim (it draws the game's `bounce`, which moves once per game frame) |
| MISS pop-up | same label path (style 2, `miss_stroke_smoke.py`), not measured separately | by code | 30 |
| Talk bubble zoom and text (first bubble of the opening) | `dialogue`, `first_bubble` checkpoint | 26 to 28 distinct a second (3D static) | **30** |
| Title menu cursor | `title` | every moving pixel of the burst is in the 30 class (heat map); the cursor moves once, so no duty to read | 30 (indirect) |
| Title to New Game fade | `title` (mean luminance per image) | going out, steps every 2 to 3 images (60 a second); after black, every 5 images (30 a second) | **60 then 30** |
| Risk gauge | `fight`, `battle_mode`: "RISK ZERO" static | not measured moving (no hit) | by code: 30 |
| Hit effects, status effects, sparks | not measured (no hit landed) | by code and `Native_Rendering.md`: native particles smooth; particles on fixed layers (depth modes 5-8), vertex morphs (SEQ 36 to 39), texture animation other than `interp_uv`'s room scrolls and the `src/EFFECT` screen-space plugins step | unmeasured |

Everything the classic look draws as packets is at the game rate, including the part drawn by `rood.classic` claims (the
claim's commands become packets in the game's frame: `pc_hud_classic_draw`). The modern look's claims
(`rood.hud`) are drawn by the host, but from element records whose values (age, bounce) come from the game once per game frame.

### Why the modern UI is at 60, not 144 (found while measuring)

`pc_overlay_frame` (dev_overlay.cpp) builds the whole ImGui frame: the modern menus (`pc_ui_draw_frame(dt)`, glides by
`approach(dt)` on real time), the HUD claims' pass (`pc_hud_frame`), plugin panels (`rood.draw.panel`, documented as "every
presented frame"), the Travel prompt and the notices, and the dev windows. Before T1 R4c the Vulkan presenter called it per
presented image (the OpenGL presenter still does: gl_present.c calls it once per image). R4c (af6c9d09c) moved it to the
header fill: `pc_present_header_fill` -> `pc_overlay_build` -> `pc_overlay_frame` once per game vsync, `pc_vk_overlay_snapshot` clones the
draw data, and `present_display_images` (boot_window.c) draws that one snapshot for all 2 to 3 images of the field. That is the
60 measured, and it is also why `lua_runtime.h`'s comment ("every presented image") is no longer true. Frame cost: the host's
whole vsync work with a modern menu open measured 0.89 ms (`ROOD_PERF`), against 16.7 ms of field; the overlay build has no
section of its own yet (slice 0 adds one).

## 2. Approach by category

Rule for all of it: nothing here may write guest memory or anything the game reads. Tweened values live in host copies
(`pc_hud_fields`, the replay's recordings, the overlay's own state); the game's state, `snapshot hash`, the replay hashes of
`build_compare` and the save states stay equal.

### A. Host-drawn UI (modern menus, modern HUD claims, panels, Travel prompt, notices): **build per image**

Build the UI for each image's time instead of once per field. `pc_overlay_build` today runs once in `pc_present_header_fill`. Make it
produce a **track** of snapshots: one per image the field will show, each built with `io.DeltaTime` = the time since the previous
one and the game state frozen at the field's (the game thread is the one that runs between game frames, so reading it is safe,
and it only reads). The renderer picks, for each image, the latest snapshot whose phase is at or before the image's phase
(`present_display_images` already knows each image's phase; the header carries the list).

- How many: predicted from the same grid the renderer follows (the display's interval over the field), capped at the
  `present_rate` limit, one when the UI is at rest (`pc_ui_draw_at_rest()` plus no HUD element or panel in motion), so gameplay
  with no menu open costs nothing extra. A wrong prediction only costs a repeated or skipped snapshot (never a wrong
  picture). Prediction needs the vblank grid (`vb_interval_ns`, a static on the renderer's side today) published atomically.
- The dev windows (editor, material review, ImGui demo panels) are not a track: when the editor is visible the build stays
  one per field as today (a window not submitted in a frame is not drawn, so a second frame without it would flicker).
  Players do not have them open.
- **Unsafe, must stay once per field:** anything in the build that consumes input or returns a request to the game:
  `pc_ui_draw_pointer` clicks (clicks are handled inside the draw: `ui_draw.cpp`'s pointer `m`), the shell's request queue
  (`pc_ui_shell_pop_request`), `pc_lua_frame` (plugin `on_frame` logic), rood.draw.panel's *state*, and `ImGui::NewFrame`'s input
  events. The extra builds are "visual only": no click, no request, no Lua `on_frame`. Needs an audit of every `pc_ui_*` call in
  `pc_overlay_frame` for mutation (the biggest risk of this slice, and its first half-day).
- Lua claims and panels run k times per field. Their documented contract is "every presented frame" with `dt`, so a plugin
  written for it already expects images; the cost (rood.hud's frame, ms per pass in `RPC hud {stats}`) multiplies by k, which
  is why the budget rule (a draw over its budget is dropped for the frame) must count per pass.
- Time source: the real clock today (`clock_gettime` in `pc_overlay_frame`), which is why the modern-menu tests wait for
  `at_rest`. With a simulated display (`ROOD_PRESENT_SIM_HZ`) or fast mode the track's times must come from the field grid
  (field start plus phase) so runs repeat. The same switch makes `render_jitter_smoke` meaningful for the UI.
- Game-driven values inside the modern look (the open slide: 30 a second, the digit bounce, `age`) do not become smooth by this:
  they are stepped *inputs*. They need B: a `phase` in `pc_hud_fields` and the menu model (`ui_model.h`), so `age + phase` and
  the open slide's step can be fractional. Do it for the modern claims in a later slice (slice 5).

Code: `dev_overlay.cpp` (`pc_overlay_frame` and a visual-only entry), `present_header.c` (the track in the header),
`vk_overlay.cpp` (`pc_vk_overlay_snapshot` -> a list; `pc_vk_overlay_render` takes an index), `boot_window.c`
(`present_display_images` hands each image its snapshot), `ui/ui_draw.cpp`, `ui/ui_shell.cpp`, `hud/hud_elements.cpp`,
`lua/lua_api_hud.cpp` (`pc_hud_frame`, `pc_hud_panels`), `fast_travel_prompt.cpp`, `savestate_notice.cpp`, `gl_present.c`
(GL already builds per image: nothing to do, keep its behaviour).

### B. Game-drawn 2D (classic HUD, menus, text boxes, digits, the targeting sphere): **tween between the last two game frames**

The 3D replay (`gpu_hw.c` `replay_frame`) already redraws frame B's ops at t between A and B. It matches B's triangles with A's
by `surface` (hash of code, texture page, CLUT and UVs) and nearest world position (`find_match`), and moves the keyed ones.
Plain 2D ops (`!has_world`) are replayed as B drew them.

- **Method.** Record each 2D triangle's screen position and its surface key (same hash). In the replay, match 2D sprites of
  B to A by surface and nearest screen position within a gate, and draw the vertices at lerp(A, B, t). Rejections: no match
  (appearing: draw at B), displacement over a gate (a jump: draw at B; the gate per kind), several equal candidates (identical
  glyphs in a column: match by order within the surface when the nearest is ambiguous), flat quads (bars, boxes) matched by
  colour and top-left when the size differs (a gauge's fill grows: lerp the size too).
- **What this covers at once:** pointing hand, slide-ins and slide-outs of menu windows, scrolling lists (rows move 12
  pixels per frame), the ordering-table-drawn damage digits' bounce, status words and their slides, gauge widths, text boxes'
  zoom (`ui_bubbles.c`), the map's cursor and scroll, the target row's slide. It is also generic: the Option screens and
  anything else the game moves.
- **What it cannot do:** things that change identity instead of position: a digit that goes 158 -> 159 (different glyph: appears
  at once, correct), a typewriter (new glyph appears: correct), a page change. Text that **blinks** or palette **cycles** (the
  BATTLE MODE badge pulse is a CLUT or colour step: a tween of colour per matched sprite, optional, off first).
- **Alternative or complement:** per-kind tweening from the HUD records (`pc_hud_fields`: `x, y, w, h, age, bounce, slide,
  menu_step`, 46 kinds in `hud.h`): exact where a value is known (gauge fill from `hp/max_hp`, `bounce`, `menu_step`), but only for
  kinds the bridge claims and only where the classic Lua draws them (a claim's commands are packets), and every kind needs its
  own rule. The generic sprite tween first, the record-based rules only where the generic one wobbles. Decide after the spike
  (slice 2): count, on the routes of this document, the share of 2D triangles matched uniquely and moved by under the gate.
- **Unsafe:** the **cursor** is game logic, but showing it between two cells is display only (it adds no latency: B is shown
  as the 3D already is, one game frame behind B's arrival, which the game itself does with its double buffer). Do not extrapolate
  anything (an overshoot on a stop is visible; there is no input to predict from). Anything that waits on a display state
  (the typewriter's "page done", `PRESS BUTTON`) keeps its game timing.
- Where it hooks: `gpu_hw.c` recording (`recorded_triangle` gains screen xy, a 2D key), `replay_frame` (vertex move after the
  `scratch` copy at the `has_world` test), `find_match` (a 2D twin), `hw_target`'s `matching` rule (today a frame with no 3D
  camera is not interpolated at all: `matching` needs `a->valid && b->valid` for the 3D; screens with no 3D, the title and the
  menus' frozen backdrop, must be allowed to tween their 2D alone).
- Native replacements (the T4/T8 route): a sprite list as an object list makes this exact and removes the matching. This slice is
  the bridge; it should be deleted when T8 arrives (cull rule).

### C. Fades: **interpolate the value, not the polygons**

`record_fade` (gpu_hw.c) already extracts a screen fade as one number per frame and `hw_target` lerps it, but only inside the 3D
branch (`matching` and `t` set), so frames without a camera (the title, menus over nothing) step at the field and the game
frame. Move the `present_fade` lerp out of that branch; give the menu background's fade steps
(`pc_menu_fade_levels(step)` in `project_settings.cpp`, `step` 1 to 15 of 16, a function of the game's step) a `step + phase`
form (one more argument). **Another worker is changing the classic menu fade right now: this slice starts after that lands**
so it builds on the settled function.

### D. Effects and the sphere

- Native particles, drop shadows, weapons: smooth already.
- Particles on fixed layers, vertex morphs, texture animation, the screen-space effect plugins (`src/EFFECT`), the targeting
  sphere: packets that step. B covers the ones that are sprites (the sphere's rim and lines are line and quad packets, matched
  like glyphs); vertex morphs and texture animation need an evaluation at fractional time inside the native path (the morph
  data is the SEQ's per-tick opcodes: interpolate the vertex buffers like the pose). Unmeasured, therefore last, and each as
  its own small slice after a measurement of the effect (the same tool, with a landing hit; a route is needed: `occlusion_smoke`'s
  zone 9 room 18 Zombie, driven through the whole attack by `damage_numbers_smoke`'s approach of setting HP, would give it).

### E. Do not touch (stays at the game's rate)

Logic and every counter the game derives from ticks: the typewriter and page timers, battle timers, input reads (T20),
sound (`audio` runs per vsync), animation ticks (T2's note: no fractional time exists in the game's animation and none is
added). Dialogue text reveal is shown as the game reveals it.

## 3. Determinism and parity rules

1. **Game state**: unchanged by any slice. Gate: `build_compare` state hashes (`snapshot hash`: statics, heap, overlays) and
   `snapshot_equivalence` equal, with every new setting on. The tweens read recorded host copies; they write none of the game's.
2. **Setting off = today's picture**: each new setting, off, must give the same present hashes as the build before it
   (`build_compare --play-menus` with the display hash, the `menus` lane, `interp_menu_2d_smoke.py`, `interpolation_smoke.py`,
   `present_pacing_smoke.py`). New settings default on only where this holds with them off *and* where the owner agrees (section 6).
3. **Setting on is repeatable**: two runs, and runs with `ROOD_RENDER_JITTER` seeds, give equal frame hashes
   (`render_jitter_smoke.py`, `present_canary_smoke.py`). That needs the UI clock to come from the field grid in fast and
   simulated-display runs (section 2A). A replay hash lane with 2D tween on is a new reference, not a comparison with before.
4. **History resets**: a tween reads A and B from the recordings; it is off for the first frame after `pc_hw_history_cut`,
   a snapshot restore (`pc_hw_resync`), a resolution or aspect change, and an element's first frame (age 0). Same as the 3D.
5. **Presentation only**: a stepped value that feeds back (a menu cursor index, a click's target) is read from the logic
   frame's layout, never from an in-between image's. Hit-testing for the mouse in the modern menus uses the layout the field's
   first build made.
6. Photo mode captures before the overlay: unchanged. Charge skip and fast mode present fewer images: k = 1 there.

## 4. Slices (in order of what a player feels per hour of work)

Estimates are agent time, one worker. Proofs use the existing suites plus the new scene tool.

| # | Slice | Player feels | Setting (default) | Proof | Size | Risk |
|---|---|---|---|---|---|---|
| 0 | **Harness.** `present_steps.py` (done) plus `display_rate_smoke.py` asserting each category's measured duty (`>= 0.9` where a slice makes it smooth, and `<= 0.25` for the unchanged ones so a regression of the control is seen); a `PC_COST_OVERLAY` section in `frame_cost.h` for the overlay build; `lua_runtime.h`'s stale comment fixed | nothing | none | the smoke on the current build is the "before" column of section 1 | 0.5 day | none |
| 1 | **Modern UI per image** (2A without the claims' tween): track in the header, visual-only builds, field-grid clock for tests, renderer picks by phase, editor-open fallback | the modern menus' focus bar, scrolling, tabs and popovers glide at 144 instead of 60; panels and prompts too | `ui_display_rate` 0/1 (**1**; off = one build per field as today) | `menu_modern` duty of the list region >= 0.9 at 144 (now 0.30 to 0.42); the click and request audit as unit checks (a click in a field produces one request); `ui_*` smokes and `menu_*` smokes unchanged with it off; `render_jitter_smoke` with it on; ROOD_PERF host time per vsync with a menu open, at 90 and 144 | 2 to 3 days (half a day is the mutation audit) | clicks fired twice; plugin `on_frame` and panel budgets multiplied; wrong snapshot index on a display change (ugly for one image, not wrong) |
| 2 | **Spike: how well do 2D sprites match** (B's feasibility, no behaviour change): record 2D keys and screen positions behind an env switch, count per route (classic menu open and cursor, battle HUD with the sphere, popups, dialogue, map, title) the share matched uniquely, moved under 64 pixels, and the cases that would wobble; write the result into this plan | nothing; decides slice 3's shape | env only | the count on the section 1 routes, printed | 1 day | none (kept out of the default build, deleted after) |
| 3 | **Classic 2D tween** (2B), in parts, each behind its own kind switch: **3a** menus (the pointing hand, window slides, list scroll, the map cursor), **3b** HUD pop-ups (digits, status words, damage and heal), **3c** gauges and bars (size lerp), **3d** text boxes and bubbles (zoom), targeting sphere and lines. `hw_target`'s `matching` relaxed to allow 2D-only frames | the classic look's HUD and menus move at 144 instead of 30: the largest change a player of the classic look sees | `interp_2d` master (**1**), `interp_2d_menus`, `interp_2d_hud`, `interp_2d_text`, `interp_2d_targeting` (each 1; the cursor's own easing in section 6) | per part: the route's duty >= 0.9 (menu cursor and slide on `menu_classic`, gauges and sphere on `fight`, digits on `popups` (moves per second at the display rate), map); parity lanes unchanged with the master off; a "no wobble" check: the tweened image at t = 0 and t = 1 equals A's and B's own (as `animation_smoke`'s endpoints); `classic_parity.py` and the classic HUD smokes with it off | 5 to 6 days (3a 2, 3b 1, 3c 1, 3d 1.5) | wrong matches (a glyph column swapping rows), memory for the keys (a frame's 2D triangles are already recorded), the replay's feedback ops (`op_feedback`: a 2D op sampling what an earlier op drew), an element that is also drawn by two layers |
| 4 | **Fades** (2C) after the other worker's menu fade lands | screen transitions, the title's dissolve and the menu background's fade are continuous | `interp_fades` (**1**) | the title scene's luminance series changes on every image during a fade (now every 2.4 and 4.8); `transition_fade_smoke.py`, `menu_fade_smoke.py`, `title_fade_smoke.py` with it off equal today's | 1 day | the fade polygons that `record_fade` does not detect stay stepped |
| 5 | **Modern claims at fractional time** (2A, the second half): `phase` in `pc_hud_fields`, `age + phase` in `rood.hud` and the modern menu model's steps (the open slide) | modern damage digits bounce, status words and the menu's open slide at 144 (now 30) | rides on `ui_display_rate` | `popups` modern: digit moves per second near the display rate; Lua API docs (`Extensions.md`) | 1.5 to 2 days | plugin authors get fractional `age` (additive: the integer stays); API stability |
| 6 | **Effects**: measure hit effects first (a route that lands a hit; slice 0's tool), then the fixed-layer particles, vertex morphs, texture animation and the screen-space effect plugins one by one by what the measurement shows | hit sparks and spell effects smooth | per effect, off by default until measured | the duty of each effect's region on a hit route | 3 to 5 days, undecided until measured | the biggest unknowns; some of it is T8 and not worth doing as packets |

Total to the point where HUD, menus and the sphere are at the display rate: slices 0 to 5, about 11 to 14 days. What a player feels
first is slice 1 (if they use the modern menus) and slice 3a, 3b and 3c (the classic look, which is the default look).
Slice 1 and slice 2 can run in parallel (different files: the overlay path and `gpu_hw.c` recording). Slices 3 and 4 both
touch `hw_target` and wait on each other's merge; slice 4 also waits on the other worker's fade.

Order rationale: slice 1 is cheap and certain; slice 2 is a day that avoids building the wrong thing in slice 3 (the biggest and
most speculative); fades are small but wait on someone else's work; effects are unmeasured.

## 5. Measuring again

```
ROOD_ARCH=64 taskset -c 10-13 nice -n 19 python3 pc/tools/present_steps.py menu_modern battle_mode fight popups \
    --out DIR --card pc/build/test-card1.mcd [--hz 144] [--control]
```

Output: per scene and burst `duty` and `per_second` per region, pixel classes, heat maps (`DIR/<scene>/heat-*.png`, game imagery,
keep out of git). Scenes and what they do are listed by `--list` and in the tool's docstring. 90 Hz is `--hz 90`; real
display numbers (the owner's 90 and 140 Hz) differ only by the images per field (1.5 and 2.3) and are the same
measurement, since the cadence of each category is a property of the game's field and frame, not of the display.

## 6. Open questions for the owner

1. **Should the pointing hand and menu cursors ease between cells?** The PS1 snaps. Tweened, the hand slides over one game
   frame (33 ms), so it looks continuous without looking soft. Default on with its own switch, or off ("classic" feel)?
2. **Damage numbers and status words floating smoothly** (the 30-a-second bounce becomes 144): on by default? (My view: yes; it is
   the same path as slides.)
3. **The modern look's open slide and glides**: stay on the game's tick (30) or follow the display? (Plan: follow the display,
   switchable, one setting with the modern UI's other glides.)
4. **Blinking and pulsing** (the BATTLE MODE badge, `OK` marks, the cursor's colour pulse): these are colour or palette steps.
   Tween the colour, or leave the original's discrete blink? (Plan: leave them, off.)
5. **Fades**: smooth ramps everywhere, or keep the game's 16 visible steps on the classic look (some players like the stepped fade;
   the PS1's has 15 or 16 distinct levels anyway)? The plan assumes smooth ramps behind `interp_fades` default on.
6. **Defaults.** `ui_display_rate` on by default (it is how the modern UI behaved before R4c), `interp_2d` on by default? Turning
   it on changes how the classic look moves, the thing "classic parity" protects; the master switch is the escape and the
   parity lanes run with it off. Alternatively default off for one release.
7. **Text.** Typewriter text and page changes are game timing and stay. Is a smoother reveal (a fractional glyph count at
   144) wanted, or is "text appears per game frame" part of the look?
8. **20 a second scenes** (game frame 3 or 4 fields): tweened the same way (the gaps are longer, so the matching gate is
   larger), or only where the matching holds? Plan: the same code, a per-scene gate.
9. **Hit effects**: a route that lands a hit is needed for slice 6. Should I drive one (set an enemy's HP and a target, as the
   status-tick tests set values), or do you have a save near a fight that is preferred?
