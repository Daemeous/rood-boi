# T2: the classic UI at the display's rate, by native presenters (plan, 2026-12-01, revised with the owner's decisions)

Status: slice 0 (the harness) is done; slice 1 (the battle HUD) has its seam and its first element (the numbers over the actors and MISS, see "Slice 1: the presenter seam" below); slices 2 to 5 are the work. The measurements came from `pc/tools/present_steps.py`, and
`pc/tests/display_rate_smoke.py` now records them as the baseline. Ties: `pc/docs/PS1_Ties.md` T2; the earlier line of this plan is
`pc/docs/plans/2026-11-29-de-ps1-velocity.md` ("T2: logic at its fixed rate, everything else presented at the display's rate";
"Feel: highest: menus, HUD and effects at the display's rate") and `pc/docs/plans/2026-11-12-t1-renderer-thread.md` (R5).

**Goal (owner, 2026-12-01).** The **classic UI** at the display's vsync. Each classic UI piece is split into **game state at the fixed
tick** (what the game decides: a value, a cursor cell, a frame counter, a timer) and a **native presenter** that draws the same
sprites and layout from that state and the time, at every display image. It is not a tween of the old output: no matching of
last frame's sprites to this frame's. The presenter knows what the thing is (a gauge fill, a cursor, a bouncing digit, a sliding
window) and evaluates it at fractional time. This is the same shape as the 3D (R5: state at the tick, drawn at the display's time) and
the road to T4/T8 (2D as an object list).

The **modern UI** (ui_menus 1, rood.hud claims, plugin panels) is out of scope for T2: it stays as it is (its glides advance once per
game field since T1 R4c) and becomes contributor issues (build the overlay per image; fractional `age` in the claims). The measurements
of it stay in section 1 for those issues; the harness no longer asserts them.

**Owner's decisions.** Cursors glide between cells. Damage numbers and MISS float smoothly. Blinks stay blinks (a colour or palette step is
a discrete look, kept). Fades are smooth ramps. Every new setting defaults **on**. Text reveal stays at the game's pace (typewriter and
page timers are game logic). 20-a-second scenes (a game frame of 3 or 4 fields) are presented the same way, not only the 30 ones.

## Where things stand (measured at 144 Hz, section 1)

The 3D picture is smooth (R5). Everything the classic look draws as packets steps at the game's frame (27 to 34 a second): the battle HUD,
the menus, the pop-up digits, the sphere, the talk bubbles, the title; fades step at 60 then 30. Hit effects: the digit and badge step at
30, the picture is smooth, the sparks are mostly smooth (native particles) with some stepped layers.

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
stepped 2D, so those are read per region (the gauges, the badge, the figure, the sphere's rim). The first pass landed no attack
(the save-room and zone 9/18 attacks ended at "No target in range" or in the targeting sphere: the Zombie stands 380 units off with
scripts off); slice 0 added the `hit` scene, which puts that Zombie (slot 3) 90 units in front of Ashley (`enemy_near`: two stores
to its position) so the attack lands (HP 133 -> 97), and measured the hit below. The numbers are repeatable to the digit run to run
(the display is simulated), which is what lets `pc/tests/display_rate_smoke.py` assert them.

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
| MISS pop-up | same label path (style 2, `miss_stroke_smoke.py`), not measured separately | by code, and the digit above (a landed hit's number is the same label path) | 30 |
| Talk bubble zoom and text (first bubble of the opening) | `dialogue`, `first_bubble` checkpoint | 26 to 28 distinct a second (3D static) | **30** |
| Title menu cursor | `title` | every moving pixel of the burst is in the 30 class (heat map); the cursor moves once, so no duty to read | 30 (indirect) |
| Title to New Game fade | `title` (mean luminance per image) | going out, steps every 2 to 3 images (60 a second); after black, every 5 images (30 a second) | **60 then 30** |
| Risk gauge | `fight`, `battle_mode`: "RISK ZERO" static | not measured moving (no hit) | by code: 30 |
| **A landed hit: damage number** | `hit` (zone 9 room 18, Zombie in front of Ashley; the burst starts when the label appears) | the number's place changes 27.0 a second (15 of 80 images), 23.1 with interpolation off (control, 45 images at 59.94) | **30**, as the status-tick digits |
| **A landed hit: BATTLE MODE badge, gauges, figure** | same, sphere phase before the strike | badge 27.8 a second in the strike, gauges 32.3, figure 33.2 | **30** |
| **A landed hit: the picture** (strike camera, bodies, the weapon) | same | whole picture and the centre 144.0 a second (control: 30.7) | smooth (R5) |
| **A landed hit: red sparks** | same, red pixels in the strike's lower right (`track_mask`) | the red pixels differ from the image before on 19 of 28 image pairs where both show them: 97.7 a second (control: 4 of 9, 26.6) | **mostly the display's** (native particles) with some steps; only 28 pairs, so a rough number: slice 5 isolates them |
| Status effects, screen-space effect plugins, vertex morphs, texture animation | not measured separately | by code and `Native_Rendering.md`: native particles smooth; particles on fixed layers (depth modes 5-8), vertex morphs (SEQ 36 to 39), texture animation other than `interp_uv`'s room scrolls and the `src/EFFECT` screen-space plugins step | unmeasured (the `hit` route reaches them: slice 5) |

Everything the classic look draws as packets is at the game rate, including the part drawn by `rood.classic` claims (the
claim's commands become packets in the game's frame: `pc_hud_classic_draw`). The modern look's claims
(`rood.hud`) are drawn by the host, but from element records whose values (age, bounce) come from the game once per game frame.

### Why the modern UI is at 60, not 144 (found while measuring; out of scope for T2, kept for the contributor issues)

`pc_overlay_frame` (dev_overlay.cpp) builds the whole ImGui frame: the modern menus (`pc_ui_draw_frame(dt)`, glides by
`approach(dt)` on real time), the HUD claims' pass (`pc_hud_frame`), plugin panels (`rood.draw.panel`, documented as "every
presented frame"), the Travel prompt and the notices, and the dev windows. Before T1 R4c the Vulkan presenter called it per
presented image (the OpenGL presenter still does: gl_present.c calls it once per image). R4c (af6c9d09c) moved it to the
header fill: `pc_present_header_fill` -> `pc_overlay_build` -> `pc_overlay_frame` once per game vsync, `pc_vk_overlay_snapshot` clones the
draw data, and `present_display_images` (boot_window.c) draws that one snapshot for all 2 to 3 images of the field. That is the
60 measured, and it is also why `lua_runtime.h`'s comment ("every presented image") is no longer true. Frame cost: the host's
whole vsync work with a modern menu open measured 0.89 ms (`ROOD_PERF`), against 16.7 ms of field. Slice 0 added the section
(`PC_COST_OVERLAY`, "overlay" in RPC `perf`'s `cpu_sections`, ms per game vsync around `pc_overlay_build`): 0.03 ms standing in
the field (either look), 0.06 ms with a modern menu open, so building the modern UI k times per field (a contributor issue now) costs about 0.1 to 0.2 ms
a field at 144 Hz before plugins; the budget is not the problem.


## 2. Approach: state at the tick, a native presenter at the display's time

Rule for all of it: nothing here may write guest memory or anything the game reads. The presenters read the game's state (and keep
host copies of the last two ticks); the game's state, `snapshot hash`, the replay hashes of `build_compare` and the save states stay equal.

### The split, per piece

1. **State.** What the game decided at its tick, read host-side: for the HUD the element records the bridge already keeps
   (`pc_hud_fields`: `x, y, w, h, age, bounce, slide, menu_step`, 46 kinds in `hud.h`; `hud_bridge.c`), for menus and text boxes the
   menu and window state the game keeps (cursor cell, window rectangle and open step, list scroll, page), read the way the modern menus'
   model already does (`ui_model.h`). Every piece names its inputs; a value the game does not keep as state (it only appears in the
   packets it draws) is first lifted into a field by modernizing that chunk in place (the language strategy: MENU first), not recovered
   from the drawn output.
2. **Presenter.** A host-side function `draw(state_prev, state_now, phase)`: the same sprites (the game's own VRAM pages, CLUTs and
   UVs), the same layout, the same draw order and blend as today, at positions and sizes evaluated at `phase` between the last two ticks
   (`phase` is what the 3D already gets per image from the present header; a game frame of 3 or 4 fields (the 20 and 15 a second
   scenes) is the same code with a longer interval, no per-scene case). At `phase = 1` it is exactly the picture the game draws today.
3. **Handover.** With the presenter on, the game's own packets for that piece are not drawn (the classic claims' suppression, the
   `pc_hud_classic_draw` and `rood.classic` mechanism, is the pattern); off, they are and nothing changes. The switch is per piece and
   global (settings `interp_ui`, `interp_ui_hud`, `interp_ui_menus`, `interp_ui_text`, `interp_ui_fades`, `interp_ui_effects`, all
   default 1), tunable in data, the dev panel and RPC: a glide's curve and length are data (default: ease-out over the interval of the
   game frames; owner's "glide" feel), never constants.
4. **Where it is drawn.** In the renderer's present pass with the 3D (the replay), so a presenter's phase is the image's phase and the
   UI is correctly ordered over the 3D. Presenters are small, one per kind; the shared parts are the phase, the sprite emit and the
   easing curve.

### What each piece is

- **Battle HUD** (slice 1): gauge fills (HP, MP, risk) lerp their widths between the two ticks' values; the damage and heal numbers and MISS
  float along the game's own `bounce` function evaluated at fractional frame (the pop-up already carries frame, wait and amount); the
  BATTLE MODE badge, the limb figure and the risk readout move with their layout; their colour or palette blinks stay blinks (the step is
  evaluated at the tick, never blended).
- **Classic menus** (slice 2): the pointing hand glides between cells, windows slide and open/close (the open step is state), lists scroll
  by the row, status words slide. The cursor is game logic and stays at the tick: the presenter only shows it between two cells, one
  game frame behind, as the 3D is.
- **Text boxes, talk bubbles, the targeting sphere, the map** (slice 3): bubble zoom and window growth, the sphere's wire and line
  packets (they are geometry the game computes per tick: the presenter takes both ticks' vertices from the same lifted state), the map's
  cursor, scroll and zoom. The typewriter and page timers stay at the game's pace (text appears per game frame as it does).
- **Fades** (slice 4): the fade is one number per frame (`record_fade` already extracts it, `pc_menu_fade_levels(step)` is its function of
  the game's step): the presenter evaluates it at `step + phase` for every frame, including the ones with no 3D camera (the title, menus
  over nothing), as a smooth ramp.
- **Effects** (slice 5): the pieces that still step: particles on fixed layers (depth modes 5 to 8), vertex morphs (SEQ 36 to 39),
  texture animation other than `interp_uv`'s room scrolls, the `src/EFFECT` screen-space plugins. Each is measured first on the `hit`
  route and handled by what the measurement shows (an evaluation at fractional time inside the native path, or the object list of
  T8 where it is not worth doing as packets).

### Do not touch (stays at the game's rate)

Logic and every counter the game derives from ticks: the typewriter and page timers, battle timers, input reads (T20), sound (`audio` runs
per vsync), animation ticks (T2's note: no fractional time exists in the game's animation and none is added), blinks.

## 3. Determinism and parity rules

1. **Game state**: unchanged by any slice. Gate: `build_compare` state hashes (`snapshot hash`: statics, heap, overlays) and
   `snapshot_equivalence` equal with every new setting on. The presenters read state; they write none of the game's.
2. **The picture at the game's instants equals today's** (the proof of each slice): with a presenter on, the image at each game frame
   instant (phase 1) is pixel-identical to the presenter-off picture (`build_compare --play-menus` with the display hash, the `menus`
   lane, `interp_menu_2d_smoke.py`, `interpolation_smoke.py`, `present_pacing_smoke.py`; for the HUD the classic HUD smokes). A
   presenter that cannot reproduce today's picture exactly at the tick is not finished.
3. **Smooth in between**: `display_rate_smoke.py`'s rows for the piece flip from GAME to DISPLAY (the harness is the proof that the
   cadence changed), and a no-wobble check: the images at phase 0 and 1 equal the previous and current ticks' own (as
   `animation_smoke`'s endpoints).
4. **Setting off = today's picture**: each switch, off, gives the same present hashes as the build before it. Defaults are on (owner),
   the parity lanes run with the master off.
5. **Repeatable**: two runs, and runs with `ROOD_RENDER_JITTER` seeds, give equal frame hashes (`render_jitter_smoke.py`,
   `present_canary_smoke.py`). The presenters use the header's phase only (no real clock), so this holds without a test switch.
6. **History resets**: a presenter is off for the first frame after `pc_hw_history_cut`, a snapshot restore (`pc_hw_resync`), a
   resolution or aspect change, and an element's first frame (age 0). Same as the 3D.
7. **Presentation only**: a stepped value that feeds back (a cursor index, a click's target) is read from the tick's state, never from an
   in-between image's.
8. Photo mode captures before the overlay: unchanged. Charge skip and fast mode present fewer images: the presenters evaluate at phase 1.

## 4. Slices

Estimates are agent time, one worker. Each slice's proof is the three checks of section 3: the picture at the game's instants equals
today's, smooth between (the harness row flips), game state untouched. Slice 0 is done.

| # | Slice | Player feels | Settings (default) | Proof | Size | Risk |
|---|---|---|---|---|---|---|
| 0 | **Harness (done).** `present_steps.py` (the `hit` scene lands an attack), `display_rate_smoke.py` (28 expectations, classic look only; classes GAME 20 to 45 a second, DISPLAY 120 and up, ABOVE 60 and up, and FIELD 48 to 75 unused), `PC_COST_OVERLAY` in `frame_cost.h`, `lua_runtime.h`'s comment fixed | nothing | none | the smoke on the current build is the "before" column of section 1; it passes through `run.py` (the room's lights, prefabs and plugins are isolated by the runs themselves) | done | none |
| 1 | **Battle HUD**: gauges (HP, MP, risk), damage and heal numbers and MISS, the BATTLE MODE badge, the limb figure, the risk readout | the numbers float, the gauges fill smoothly, the HUD no longer ticks at 30; the badge's blink stays a blink | `interp_ui` master (**1**), `interp_ui_hud` (**1**) | the gauge, badge, figure rows of `battle_mode` and the `popups` and `hit` digit rows flip to DISPLAY; the picture at each tick equals today's (classic HUD smokes, `build_compare` fight lane with the display hash); the state hashes equal | 4 to 5 days (the HUD records exist: half the state is lifted already) | a number's bounce evaluated off the game's integer curve; two HUD layers drawn by one element; the damage label's handover timing (it is created and freed by game ticks) |
| 2 | **Classic menus**: the glide cursor, window slides and open/close, list scroll, status words, submenu back-out, the field menu, the options and the other MENU screens | the menus move continuously: the cursor glides, windows slide | `interp_ui_menus` (**1**); the glide's curve and length in data | `menu_classic` rows flip to DISPLAY; `menu_*`, `ui_*` classic smokes and `build_compare --play-menus` display hash at the tick equal; state hashes equal | 6 to 8 days (the largest: many screens; each is lifted chunk by chunk, MENU first) | screens whose state is only in their drawing (lift it first); a window that is two layers; the mouse and request audit does not apply (the game's input path is untouched) |
| 3 | **Text boxes, talk bubbles, the targeting sphere, the map** (cursor, scroll, zoom) | bubbles zoom smoothly, the sphere's wire and the map move continuously; text still appears per game frame | `interp_ui_text` (**1**) | `dialogue`, the sphere (`battle_mode`'s `sphere_left`), `map_screen` and the title cursor rows flip; picture at the tick equals today's | 5 to 6 days | the sphere is geometry computed per tick (lift both ticks' vertices); the map's two modes; `op_feedback` ops (a 2D op sampling what an earlier op drew) |
| 4 | **Fades**: the title's, the menu background's, the screen fades | every transition is a continuous ramp | `interp_ui_fades` (**1**) | the title scene's luminance series changes on every image during a fade (now every 2.4 going out, 4.8 coming in); `transition_fade_smoke.py`, `menu_fade_smoke.py`, `title_fade_smoke.py` with it off equal today's | 1 to 1.5 days (the other worker's classic menu fade has to land first: this builds on its settled function) | fade polygons `record_fade` does not detect stay stepped |
| 5 | **Effects**: measure each on the `hit` route (and a spell route), then fixed-layer particles, vertex morphs, texture animation, the `src/EFFECT` screen-space plugins, one by one | hit sparks and spell effects smooth | `interp_ui_effects` (**1**), per effect | the `hit` sparks row (ABOVE becomes DISPLAY), one row per effect added to `EXPECT`; the picture at the tick equals today's | 3 to 5 days, undecided until measured | the biggest unknowns; some of it is T8 and not worth doing as packets |

Total from here: about 20 to 26 agent days (slices 1 to 5). Order rationale: slice 1 is the cheapest with the most felt (the HUD is
always on screen in a fight) and builds the shared parts (phase, sprite emit, easing data, the handover and its switches) that slices
2 to 5 reuse; slice 2 is the largest and follows MENU's in-place modernization; slice 3 needs slice 2's window and glide parts; slice 4
is small but waits on the other worker's fade; slice 5 starts after its measurements. Slices 1 and 4 touch no common code and can run in
parallel; 2 and 3 share the window parts and run in order.

### Slice 1: the presenter seam, as built (2026-12-01, second form)

One seam for every presenter (the HUD now; gauges, menus, cursor glide, text and fades reuse it). A presenter is **state captured at
the tick, a path evaluated per image**:

1. **State at the tick (game thread, host copies only).** The game's tick builds the piece as it always did (draw items: the sprites,
   their UVs, colours, layout: the game's picture at this frame). The hook that already reads the piece after it is built (for the numbers
   over actors `hud_bridge.c` `pc_hud_element` / `pc_hud_actor_word`, reached from the label loop; rood.classic's draw and the game's own
   go through the same one) copies what the game decided: the label's content, its age, its place, and the point in the world the loop
   placed it over (`pc_hud_label_world`, a weak call from `func_800941FC.zig`). It keeps the same label's copy from the game frame before
   (a ring of 64, keyed by content and `pc_frame_serial()`; nothing is written to the game's memory).
2. **The path (`present_path.h`).** From the two copies the hook builds, for each item of the piece, a path: the game's own curve of the
   piece's age (the bounce table and a digit's rank, a stat change's drift, MISS's half height by step: the game's tables and functions)
   sampled at the ages around the previous frame and this one, for the item's top and bottom edges, and the actor's world position at both
   frames. `pc_frame_present(item, &path)` tags the item (host scratch of the frame, dropped by `pc_frame_begin`, not saved state).
3. **Carrier to the renderer thread.** At `draw_run` the item's path rides with its draw in the renderer attributes (`pc_hw_attr.present`,
   `pc_hwc_set_attr`) like an anchor or opacity, and is recorded for its triangles in the frame's recording (a table of paths, one byte per
   triangle).
4. **Per presented image.** `replay_frame(a, b, t)` (`gpu_hw.c`) is the renderer's per-image pass and `t` is the image's phase (the one the
   camera and the bodies use). For a tagged 2D triangle it evaluates the path at `t` (`present_move`): the curve at the fractional age
   (Catmull-Rom through the game's samples: at whole ages it is the game's own value, between them the curve, not a line) for the top
   and bottom edges, plus the actor's in-between screen shift (its world position lerped by `t`, projected by the image's camera, less
   the one projected by the frame's: how the replay moves a character's triangles), and draws the sprite there. At `t = 1` and for
   every image that shows a frame as drawn (`hw_target` returns the frame buffer itself) the picture is the game's, pixel for pixel. A
   frame of 3 or 4 fields (the 20 and 15 a second scenes) is the same code (`t` spans the longer interval).
5. **Ownership, no double draw.** With the presenter on, the in-between images draw the piece only through the path (the sprite the
   game's tick built is the template the path places; nothing else is drawn at its tick position). With the setting off nothing is
   tagged: the replay is as it was and the piece steps once per game frame.
6. **Switch.** `interp_ui` (master) and `interp_ui_hud`, default 1, in `project_settings.cpp`, the dev panel, the settings RPC; read on
   the game thread when it tags (`pc_present_hud_on`). History resets: no path for a label's first frame, a jump over 40 pixels, a label
   the loop clamps (its world point is dropped, the curve stays), or after `pc_hw_history_cut` and a restore (the renderer shows the frame
   as drawn).

Converted: the damage, heal and MP numbers, a stat change's drift, and MISS. Not yet: the gauges (a fill path: the fill's width at the two
frames, the sprite clipped per image), the BATTLE MODE badge, the figure, risk, the status words, and the digits under `ui_text font`
(drawn from the held-back text overlay, not through this path: still stepped). What a later presenter adds is a new hook that builds
a path for its pieces (and, where a piece is not a translation of its sprite, such as a gauge's fill, a second kind of path evaluated in
`present_move`); the carrier, the recording and the per-image pass are shared.
Proofs: `ui_present_smoke.py`, the `display_rate_smoke.py` digit rows (SMOOTH class), `damage_numbers_smoke`, `miss_stroke_smoke`,
`build_compare --present` against a main build.

## 5. Measuring again

```
ROOD_ARCH=64 taskset -c 10-13 nice -n 19 python3 pc/tools/present_steps.py menu_classic battle_mode fight popups hit \
    --out DIR --card pc/build/test-card1.mcd [--hz 144] [--control]
python3 pc/tests/display_rate_smoke.py [--table]      # the baseline and its table
```

Output: per scene and burst `duty` and `per_second` per region, pixel classes, heat maps (`DIR/<scene>/heat-*.png`, game imagery,
keep out of git). Scenes and what they do are listed by `--list` and in the tool's docstring. 90 Hz is `--hz 90`; real
display numbers (the owner's 90 and 140 Hz) differ only by the images per field (1.5 and 2.3) and are the same
measurement, since the cadence of each category is a property of the game's field and frame, not of the display. The runs isolate the room's
lights, prefabs, plugins and baked maps (they change the picture, and a number tracker read a different white when they were the machine's).

## 6. Owner's answers (2026-12-01) and what is still open

Answered: (1) cursors glide between cells; (2) damage numbers and MISS float; (3) the modern look's glides are out of scope; (4) blinks
and pulses stay blinks; (5) fades are smooth ramps; (6) every setting defaults on; (7) text reveal stays at the game's pace; (8) 20 a
second scenes are presented the same way; (9) hit effects: slice 0 drove a landed hit (the Zombie of zone 9 room 18 put in front of
Ashley, `enemy_near` in `present_steps.py`), which slice 5 uses.

Open, small: how long a cursor's glide is (the plan: the interval of the game frames it moves over, with the curve and a cap in data;
a fixed number of milliseconds is the alternative). It is a tunable either way.
