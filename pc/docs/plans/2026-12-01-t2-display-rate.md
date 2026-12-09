# T2: the classic UI at the display's rate, by native presenters (plan, 2026-12-01, revised with the owner's decisions)

Continued by [2026-12-06-t2-native-ui.md](2026-12-06-t2-native-ui.md): published state per tick, evaluated per image by the renderer, in place of per-element fixes and bridges. Its slice 1 (the screen fade layer) is built.

Status (2026-12-08). The harness, first HUD and menu presenters, bubble and map presenters, native targeting sphere, and
screen fades are in use. Slice 5 now includes particles, vertex morphs, texture motion and projected lines. The table
below records the new 144 Hz inventory. Classic and modern UI work continues in the UI pass. Ties: `pc/docs/PS1_Ties.md` T2; the earlier line of this plan is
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

Measured on 2026-12-08 on main `df770f07d` with the three T2 effects runs applied. The native 3D, classic
damage and heal digits, bubble outline, hit sparks, and the isolated effects tracks move between ticks. The projected
spline lines rebuild coverage at image time, and the room palettes ramp when the field command menu closes. The modern
look still follows the field or game tick in the measured menus and labels. The classic menu, HUD, map, title and story
artwork have the mixed rates listed below. Text reveal and flipbook frame selection follow game time.

## 1. Inventory, measured

### Method

`pc/tools/present_steps.py` (ROOD_ARCH=64, Vulkan, headless EGL on this machine's NVIDIA GPU, the pinned test card
`pc/build/test-card1.mcd`, main at df770f07d with the T2 effects changes): the game runs on a simulated 144 Hz display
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

| Category | Route (suite scene) | Changes per second at 144 Hz | Verdict |
|---|---|---|---|
| Characters, props, weapons, room, and camera | `field_walk` idle, walk and turn, `battle_mode` idle | 144.0 in all four bursts. The walk route's field-rate control was 30.5 in all three bursts. | Display rate |
| Ashley's 3D model in the modern menu | `menu_modern`, Equipment/Ashley | Model crop 144.0 at rest and during cursor movement, 128.0 during opening. | Display-rate animation |
| Classic menu, cursor, submenu, and map | `menu_classic`, `map_screen` classic | Whole frame 103.9 opening, 36.0 one cursor step, 116.9 submenu entry, 36.3 submenu cursor, 127.4 back out, and 114.7 closing. Held hand 50.9. Map 131.0 opening, 115.7 scrolling, 119.2 turning, 67.9 zooming, and 69.8 centring the next room. | Mixed cadence. Menu and map UI. |
| Modern menu glides | `menu_modern` list crop | 55.5 held cursor, 50.6 single step, 62.3 submenu cursor. | About field rate |
| Modern open slide, info box, and footer | `menu_modern` opening crops | 32.0 list, 31.3 info, 10.7 footer. | Stepped UI and short transitions |
| HP and MP gauge region | `battle_mode` attack with `native_sphere 0` | 30.6 in the attack and 28.8 on the second press. The combined crop at battle idle changed at 144.0 and includes the 3D behind the gauges. | Stepped attack region |
| BATTLE MODE badge | `battle_mode` with `native_sphere 0` | 28.3 at idle, 28.1 in the attack, 26.8 on the second press. | About 30 |
| Limb figure | `battle_mode` attack with `native_sphere 0` | 144.0 for the lower-left crop, which also contains a text presenter. The figure stays static at idle. | Mixed HUD and text; crop alone cannot isolate the figure |
| Lower-right panel | `battle_mode` with `native_sphere 0` | 25.7 at idle, 42.8 in the attack, and 37.8 on the second press. | Stepped UI region |
| Targeting sphere | `battle_mode`, left wire rim while aiming | 103.8 with the native sphere, 30.4 with the tick lines. | Above tick rate |
| Damage and heal digit over Ashley | `popups`, poison and regen | Classic 126.0 damage and 123.1 heal. Modern 28.8 for both. | Classic smooth, modern stepped |
| MISS popup | Same poison route with the label changed to style 2 at age 0 | Classic squash-in moves on 13 of 15 active pairs (124.8), squash-out 11 of 12 (132.0). Modern steps on three pairs in both stretches, roughly 30. The plateau is held in both looks. | Classic smooth, modern stepped |
| Talk bubble zoom and text | `dialogue`, `first_bubble` with no card | Outline 144.0 during zoom, typed ink 36.0 in the settled bubble. | Classic text reveal follows the game tick |
| Title menu cursor | `title` | 31.6 whole-frame during the cursor move. | About 30 |
| Title to New Game fade | `title`, mean luminance | Fade-out 144.0. The later opening card changes about 15 times per second above the luminance threshold. | Title fade smooth, opening image UI stepped |
| Risk gauge | `battle_mode`, classic, recovery after setting risk to 80 | The risk value dropped once (80 to 79). The bar crop changed on five consecutive image pairs during that one transition (144.0). | Smooth in the observed fill movement, rate based on one value change |
| **Landed hit: damage number** | `hit`, zone 9 room 18, Zombie in range | 122.7. Field-rate control 23.1. The strike took the Zombie from 134 to 102 HP. | Classic label presenter |
| **Landed hit: badge, gauges and figure** | `hit`, strike and the sphere before it | Badge 28.1 in the strike and 26.7 while the sphere opens. Gauges 32.3 and lower-left region 144.0 while aiming. | Mixed UI and the sphere behind it |
| **Landed hit: strike picture** | Same, centre crop | 144.0. Field-rate control 30.7. | Display rate |
| **Landed hit: red sparks** | Same, mask in the lower-right crop | 130.5 across the 32 adjacent pairs with sparks. Field-rate control 27.2. | Display-rate particle motion |
| Fixed-layer particles, SEQ vertex morph, animated textures, projected ribbons | `fixed_particles`, `vertex_morph`, `actor_texture`, `room_texture`, `projected_ribbons` | Fixed ring 133.7 on / 25.7 off, morph 144.0 / 36.0, actor atlas orb 144.0, room water 144.0 / 30.0, Thunderburst ribbons 144.0. | Display-rate presenters. Tick-selected flipbook images still change with the game. |
| Field lighting after Items closes | `items_out`, central room crop after the closing fade | 135.7, compared with 27.2 at field rate. The command menu was still open and the room palette transforms were idle. | Smooth on this tree |
| Room palette restore after closing the field command menu | `field_palette_restore`, wall crop | 26.5 before, 117.5 with interpolation in Vulkan and 113.7 in OpenGL. | Above tick rate |
| Projected spline line fallback | Gaea Strike Lv.1 with the existing projected fallback selected in a debugger | Visible line mask against a hidden-line control changed at 114.2 before and 138.9 after. The matched segments changed on all 130 adjacent pairs where the presenter altered coverage. | Display-rate coverage between matched ticks |

The HUD crop rates include any other drawing behind or through the measured rectangle. The sphere-off control isolates the attack more clearly. Measurements use the 144 Hz Vulkan display simulation unless a row names another backend or the field-rate control. The popup and palette controls include a source-specific crop or mask so the 3D behind them cannot determine the rate.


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

### Slice 1: the seam, as built (2026-12-02: phase lists; replaces the sprite-placing presenter)

Two earlier forms of this slice moved or stretched the sprites the game's tick had built (a per-triangle path in the replay; a lerped gauge
quad). Both are gone: nothing the tick built is moved. The native presenter already existed: rood.classic's draw functions
(`M.draw.gauges(e, d)` ...) draw a classic element from a small record `e` through `d.*`. The seam evaluates **that** function per presented
image, with the record at the image's time.

1. **The element's time function.** Next to its draw function, in Lua data: `rood.hud.claim(kind, draw, { flavour = "classic", at = fn })`
   with `fn(previous record, this record, t) -> record at t` (`M.at.gauges`, `M.at.damage`, `M.at.actor_word`). A value that exists per tick
   (HP, MP, risk) is lerped as a value and the draw function computes the bar's width and colour by its own rules, including a bar
   that appears (maximum 0 before) or empties (0 now); a curve of its own (the number's bounce, the stat drift, MISS's squash) is evaluated at the
   fractional age (`curve_at`, the game's tables, in `look`); a discrete thing holds (the numerals and RISK ZERO: below). `fn` returns nil when
   the two records are not one continuing element (another value, a label that jumped); then there is no list in between.
2. **Phases, not per image.** The game thread runs the claim's `at` and draw at `ui_phases` (default 0: four for each image a vsync can show at the display's refresh: 4 at 60 Hz, 8 at 90 Hz, 12 at 120 to 175 Hz, 16 from 180 Hz; or 2 to 16; settings and dev panel) moments
   of the way from the previous game frame to this one, once per game frame, only while the element changed. The phase of an image is not known
   at the tick (the renderer thread paces its images by the real vblank after the tick: 90 Hz gives 1, 2, 1, 2 images a frame, 144 Hz 2, 3, 2, 3,
   and the image's `t` is `present_display_images`'s), so a fixed set it is: the image takes the nearest, `round(t * phases)`; `phases` itself is
   the tick's own list, so at the game's frame and at `t` of 1 the picture is today's.
3. **What is kept, where.** Each phase's commands become draw items built into a private arena and ordering table (the parity gate's shadowing),
   are copied out as host memory (`draw_items.c` `variants`) and the frame is put back as it was (`pc_frame_scratch_begin / end`: items,
   markers, counts: snapshot hash equal). They are never in the frame's list, in the guest's packets or in anything saved. At draw each phase's
   items are lowered where the tick's items of their depth are, tagged with the phase; the tick's items of the element are tagged `phases`.
   A phase's quad (`d.quad` while the claim's `at` is evaluated) keeps the fraction of a game pixel its place has (the draw function computes
   `y + curve(age)` in floats; the tick's pass still rounds): the item carries it (`pc_item.sub`: x, the top's y, the bottom's y) and the renderer
   adds it to the vertices, so a bounce moves at the image's rate and not in whole game pixels.
4. **The renderer.** The recording keeps every phase's triangles; the live target is drawn without the phases that are not the tick's
   (`flush`: the frame as drawn is the game's), and `replay_frame(a, b, t)` draws, for an image at `t`, the triangles of the phase it is at and
   leaves out the others of the element (`phase_pick`). An element over an actor (a damage number, MISS) carries the actor's world point at both
   frames (`present_path.h`, now nothing else) and its triangles follow the 3D in-between like a character's. The held-back text overlay
   (`ui_text` font) filters by the same tags.
5. **Text.** What the game's printers set and `ui_text` takes over (`d.value`, `d.digit`, `d.text_raw`, a font text: the numerals of a gauge,
   RISK ZERO) is not in the phase lists: ui_text builds its font text from the printers' reports at the tick, per game frame, and a list built
   without reports would draw the PS1 glyphs beside it. Those items stay the tick's in every image (they hold: a numeral is a discrete value).
   To vary per image (a count-up) ui_text would need the reports tagged with a phase (`pc_text_glyph`'s command words, the held pieces
   `text_run_flush` makes, then `overlay_triangle.tag`): the tags are already carried by the overlay, the reports are not.
6. **Off.** `interp_ui`, `interp_ui_hud` 0, interpolation off (no replay), no hardware path or rood.classic off: no claim draws, no list is
   made, nothing is tagged; a first appearance, a record with no previous one, a cut (a history cut shows the frame as drawn) hold the tick's list.

Converted: the HP, MP and risk gauges (bar fill, colour by the game's own function of the fill), the damage, heal and MP numbers and stat
changes, and MISS. Deleted with them: the sprite-placing presenter (`present_move`'s curve, the per-triangle `top / bottom` samples,
`hud_bridge.c`'s per-label copies, `number_history` and the game's-curve duplicates) and `pc_frame_present`. Not yet on the seam: the battle
mode badge, the limb figure, status icons, combat labels (the words other than MISS), the text boxes, menus, cursor, sphere, fades: each is an
`at` function and its record: see the go / no-go below.
Go / no-go for the rest. **Go** (an `at` function and its record each; the draw function exists): the battle badge (slide lerped, the pulse a curve
of the frame), status icons (`offset`, `slide`), the limb figure (discrete: holds, no phases), the menu cursor (its cell's place lerped), window and
band slides, list scroll, menu fade levels, the map's cursor and scroll. Watch the cost: a phase is one Lua draw and its items, per changed
element, so a menu of twenty rows that all move is 20 x `ui_phases` draws a game frame; the phases follow the display (`ui_phases` auto); leave still elements out (they are: no change, no list). A claim whose draw
calls a game routine that steps state (`d.menu_row`'s emit, `d.frame`) must keep to the copy of the record it is given: the gate is the snapshot hash.
**No-go for this seam**: the targeting sphere and anything the game's C builds as lines or polygons from 3D at the tick without a claim (the
sphere's wire, a fade's screen quad, the effects): there is no element and no record to evaluate, the geometry is the tick's; those need their
inputs lifted into a record first (slices 3 and 4) or the renderer's 3D replay. Text that varies per image (ui_text font): the reports are the tick's
(point 5). The numerals of a gauge hold, which is the rule.
Proofs: `gauge_present_smoke.py` (drain, appear, empty), `ui_present_smoke.py`, `display_rate_smoke.py`, the classic HUD smokes and
`classic_parity`, `snapshot_equivalence`, `build_compare --present --interp N` against a main build with the setting off.

### Slice 3: as built (2026-12-04) and what is open

**Done: talk bubbles and text windows** (`interp_ui_text`, default 1; the switch also covers the sphere's, the map's and the title cursor's pieces when they land). rood.classic's
`M.at.text_frame` and `M.at.text_band` evaluate the box's record between two game frames (the game's own `func_800CB83C` writes the box's place and size per tick, the zoom's
rsin curve included, and the frame is drawn by the game's `vs_menu_drawTextBoxFrame` on a copy of the box; the band's grown rows likewise): a straight line between the two ticks'
values, so the in-between images show a zoom the tick's own curve already shaped. Shape, flip and tail that differ from the game frame before give nothing in between (a jump).
The text is the game's: it is printed only once the box has settled (`state == duration + 1`), per game frame, and holds. The kinds' switches (`interp_ui_hud`, `interp_ui_menus`,
`interp_ui_text`) are read per kind in `hud_bridge.c` (`phase_kind_on`) under the master (`pc_present_phases`), so `interp_ui_hud 0` no longer turns the menus off. The vector talk
bubbles (`ui_bubbles vector`) redraw the tick's frame from its geometry (`pc_bubble_frame`): they keep it and get no phases, or the game's polygons of a phase would show beside the
vector frame (found by looking). A phase's frame is whole pixels (the game's routine places the shape's points as integers); the finer path is the vector bubbles' 16.16 rectangle
(`pc_bubble_rect`), left for an owner decision below.
Measured (144 Hz, `present_steps.py dialogue`, no card): the bubble's outline 32.4 a second before, 144.0 after; the typed text 36 a second, the game's pace (`display_rate_smoke`'s rows
`bubble` SMOOTH and `ink` GAME). Proof: `text_present_smoke.py` (the game's memory the same, before and after the move every image the game's, the image at a game frame the game's,
only the bubble's box differs, the outline changes on most images, off it only at the game's frames; interpolation off: every whole image the same), `build_compare --menus dialogue
--present --interp 3` with `interp_ui_text 0` against main: 0 of 154 frames differ; `--states --menus dialogue,title`: images equal, drawing stream equal.

**Done: the map's rooms** (`interp_ui_map`, default 1). MENU5's `_renderMap` draws the rooms through the classic claim (`PC_CLASSIC_SITE_MAP_ROOMS`) with a record of the camera
(`pc_classic_map_rooms`: yaw, pitch, distance, the screen pan, the sum of the centring's steps `_pcPan` and an epoch that counts jumps, a snap to a room or the scale). rood.classic's
`M.draw.map_rooms` calls the exported `pc_menu5_map_rooms`, which runs the game's own room draw (`_renderRooms`) again from a camera of the caller's (`_buildCamera`, the game's `_setCamera`
arithmetic, taking the vertices' remaining shift through the GTE) and puts back what the draw keeps (labels, the camera's view, the geometry offset, the scratchpad rows); `M.at.map_rooms`
is a straight line between two game frames' cameras (the yaw the short way round), a frame that jumped (epoch), or a step past `look.map_rooms` gives nothing in between. The draw is
the game's own, so the picture at a game frame is its own. To carry about 900 items a list at 12 phases the phase lists attach in O(log n) (`attach_nearest`, a depth index), the caps
grew (`PHASE_ITEMS` 16384, the scratch keep `PC_FRAME_SCRATCH_MAP` 3072) and a recording may hold 12288 ops (`MAX_RECORDED_OPS`: a recorded op is 76 bytes, so 8192 more ops are 608 KiB a recording slot and 1.8 MiB for the three, static; at 4096 the map's recording overflowed and the whole frame
stepped); a map bigger than the caps falls back to stepping. Measured (144 Hz, `present_steps.py map_screen`, classic, before with `PRESENT_STEPS_SETTINGS="interp_ui_map 0"`): scroll 31.0
a second before, 115.7 after; rotate 31.1 and 119.2; zoom 31.4 and 67.9 (the game steps the zoom every other frame); the next room 29.7 and 69.8. `display_rate_smoke`'s `map_screen`
rows. Proof: `map_present_smoke.py` (scroll, turn and zoom: the game's memory the same, before and after the move every image the game's, images at game frames inside the move the game's,
the picture changes on more than twice the images, off it only at the game's frames; interpolation off: every whole image the same). **Found and fixed: the afterimage's screen copy read the replay's own last output.** The map's afterimage (ops 5 to 8 of the frame: the game's previous picture blended over this one) samples the
other buffer. A replay copies only the buffer it redraws from the live target, so the other buffer held what the last replay left there: its in-between image, with the rooms interpolated
(with `interp_ui_map 0` that image was the game's picture, so the two runs differed by a level, and only with 3 or more phases, which add in-between images). A feedback path through the last
frame's output. Found by dumping the capture's strip at ops 5 to 8 in both runs (the strips of ops 5 and 6, the buffer's own side, were the same; those of 7 and 8 differed by up to 255 in the
rooms' area while the base copy of the buffer and every draw before them were equal) and fixed at the source: `replay_frame` also copies from the live target, which holds the game's own previous
picture, the texels of every screen-copy op (capture, direct-colour page, or one sampling what the frame drew) that lie outside the area it redraws. Second cause, found by comparing the
recorded vertices of the tick's own images (a thin room line of the small diagram at a sub-pixel place that differs): the polygon edges a joined line reaches (`edge_note`) were also noted
for the triangles of the phase lists that are not drawn, so a diagram line along such an edge was widened in the phase-list run only; they are noted for what is drawn now. `map_present_smoke.py`
is exact (every image outside the move, and at a game frame inside it, the same pixel for pixel) with `ROOD_SCREEN_COPY` 1 and 0; the zoom scene's change rate is checked at 1.9 times (the
game steps the zoom every other frame, and the PS1-resolution copy's afterimage changes the held picture on every frame).

**Done: the field's area map (the minimap in the corner)** (`interp_ui_map`, the map's switch). Found by a user report ("the map in the corner doesn't rotate smoothly with the camera"):
the 3D view turned at the display's rate (the replay's camera lerp) while the minimap's rooms stepped at the game's 30 a second (measured: its pixels changed on one image pair in 4.8).
Its frame (the box, Map Right set to Frame) was checked in the same pass and is drawn in every image on today's main (bisect and probes in the save room and eleven others, at 1x to 6x,
widescreen, path-traced lighting on, the weapon drawn, menus opened and closed, camera turns by the stick and L1 / R1: the box is there), so no frame bug was found; the test holds it.
`vs_field_drawRoomScene` (game/battle/scene_submit.zig) draws the rooms through the classic claim `PC_CLASSIC_SITE_MINIMAP` (kind 47; the status panel's capture-only kind moved to 48) with a
record of the yaw it drew from and the slide; the game's own draw (`vs_field_drawMinimapScene`, game/battle/pc/draw_area_map.zig: draw items at the table's slots 4 and 5) is called again by
`pc_field_minimap_draw` from a yaw between the two game frames' (rood.classic `M.draw.minimap`, `M.at.minimap`: a straight line the short way round, the 3D view's camera turn; a slide in or
out, or a turn past `look.minimap.max_turn`, gives nothing in between). A phase list's items go into the menu shadow's table (slots 4 and 5 are its words). The frame and the drawing areas stay the
game's (not part of the claim). `minimap_present_smoke.py`: the box in every image, the game's memory the same, before and after the turn and at the game's frames every image the game's, the corner
changes on twice the images or more while the camera turns (82 a second against 28.6, at 144 Hz), nothing above the corner differs.

**Open, with what was found** (each needs a decision before more work):

- **The targeting sphere's wire: done, as a world object** (`native_sphere`, default 1; owner's decision 2026-12-04: not a lift of the asm's projection). The game still makes its line items
  per tick (the game's memory is the same on and off: the items and their ordering-table slots are what they were), but `drawMenuTargetShape` also hands the renderer each shape's state
  (`pc_sphere_begin`: the model points, the matrix that turns them, the place, the colour and the brightness rule) and names each line item as the segment of a shape (`pc_frame_sphere_next`;
  the tag lives beside the frame's items, not in them, so the saved state is unchanged). The tag and the segment's own copy of the shape travel down the draw stream (`C_SPHERE`, `pc_hw_sphere_seg`), the
  recording keeps each segment and the triangles of its line (the ends as drawn, each corner's end and offset), and `replay_frame` draws a segment again at an image's moment (`sphere_wire`): its two
  points are the two game frames' shapes lerped (the opening, the turning), put in the world and projected by the image's camera, so the sphere follows a moving camera too; its brightness
  moves with the depths by the game's own rule. At a game frame it is the game's picture (the replay at t = 1 changes nothing). A sphere that is new, of another kind or size, or has moved 256
  units follows the camera only. Measured (144 Hz, `present_steps.py battle_mode`, `attack`, `sphere_left`): the lines changed on 21% of the image pairs (30.4 a second where they moved) before, on 72% (103.8)
  after; `sphere_present_smoke.py`: the wire changes 144 a second against 35, the memory and the pictures at a game frame equal. Costs: 288 segments of the full sphere, 1728 triangles recorded a frame.
- **The map (MENU5): done** (`interp_ui_map`, default 1; below). The first idea (a flag on the layer so the renderer moves the rooms) was left: a claim re-draws them.
- **The title's cursor: not what the first note said.** There is no pointing hand on the title's first menu (NEW GAME / LOAD): TITLE's code (22C.c) shows the choice by sliding
  text strips, drawn with `vs_now_sprite` immediate draws, from `_menuItemStates` (a state per item: its place, a timer, a slide). So `M.at.menu_cursor` has nothing to apply to; a
  presenter would be a record of the items' states and a claim over the strips' draws (the map's way, below), which is its own piece of work (about 2 days, not half a day) and is left for later; it is not in this branch. `display_rate_smoke`'s `title cursor` row stays GAME.
- **The in-between of a vector bubble.** With `ui_bubbles vector` the zoom still steps. The vector path takes the rectangle at 16.16 from `pc_bubble_rect` once per tick; giving each phase its
  own rectangle (and not muting the shape report) would make that look smooth too and subpixel. Optional.

### Slice 4: as built (2026-12-04)

`interp_ui_fades` (default 1, under the master `interp_ui`; Dev tools panel, Graphics: "Fades"; settings RPC). Three mechanisms, one per kind of fade the game has, and
the picture at a game frame is the game's in all of them (a fade between two frames is a line between the two frames' amounts; `t = 1` is today's).

1. **The renderer's screen fade** (`gpu_hw.c hw_target`): `record_fade` already gave each frame its fade amount, and a replayed 3D frame lerped it, but the value reached the grade
   pass from the frame header (filled once per game frame on the game thread), so every image of a game frame showed the same one. The grade pass now asks the renderer for the
   image's own (`pc_hw_present_fade_now`, read after `pc_hw_target` on the render thread: `post_profile.cpp pc_post_gpu_pack`; `vk_present.c` turns the grade on when it is not 0). Where
   the value comes from, by case: a replayed frame (a door over the room: A and B match) lerps A's and B's amount by the replay's `t` (as before, now per image); two frames the picture
   cannot be replayed between (a camera cut) with a fade already going on in A lerp the level alone by the phase of the game frame; a frame that draws nothing but the fade quad
   (the title's 64 tiles over a picture it no longer redraws: the fade accumulates in the target, a step a game frame) takes `t` of the tile's amount in the grade pass, so the
   picture falls one step over the game frame instead of at its start (`recording.fade_triangles`: every triangle of the frame is the fade's). The setting reaches the renderer in the
   stream's settings record (`hw_cmd.c`, six ints now). The RPC `post` fade and the header keep the game frame's value (`fade_image` is the image's alone). A 60 Hz display with a one-vsync game frame shows no image between: the setting changes nothing there.
2. **The menu background's fade** (the Items screen and the other MAINMENU screens): `M.at.menu_background` (rood.classic) evaluates the claim's draw at the fractional fade step
   (`a.fade + (b.fade - a.fade) * t`; brightness `step * 8`, the frame behind it `128 - that`, and menu_fade plain's two opacities by `pc_menu_fade_levels`'s maths with
   `menu_fade_dip`, all functions of the step). The kind's switch in `hud_bridge.c phase_kind_on` is `interp_ui_fades` (it was the menus').
3. Nothing is derived from the last image: both evaluate the game's frame values at a phase.

Measured (144 Hz simulated display, `present_steps.py title fades`: the picture's mean luminance per image, the share of image pairs of the fade's stretch, the picture not
black, in which it changed; `interp_ui_fades 0` is the "before", today's):

| fade | before (0) | after (1) |
|---|---|---|
| the title's fade-out (64 game frames) | 0.43 of the pairs, 62.6 a second | 1.00, 144.0 a second |
| a door's screen fade (room_goto, save room's zone) | 0.42, 61.0 | 0.92, 133.0 |
| the Items screen's background fade in (plain) | 0.52, 75.3 | 0.89, 128.3 |

Proof: `fade_present_smoke.py` (fails on a stepped fade: with the setting on the luminance must change on at least 0.9 / 0.85 / 0.8 of the pairs, off at most 0.6; the game's memory, the first
and last pictures equal; the title only falls; on a 60 Hz display every image is the game's but the one between in the fade's first two-vsync game frame); `transition_fade_smoke.py`,
`menu_fade_smoke.py`, `title_fade_smoke.py` pass with it on and off (the slice's report: all three pass with the setting at 0 and at 1; `snapshot_equivalence`, `interpolation_smoke`, `present_pacing_smoke`, `hw_calls_smoke`, `text_present_smoke` pass with it on). **Not mine, found while testing:** `display_rate_smoke.py`'s `battle_mode / attack / figure` (expects GAME, measures 114 to 118 a second) fails with the setting 0 and 1 alike.

**Stays stepped, and why:** (a) the first image of a fade that starts from nothing (the frame before has no fade: a lerp from 0 would show the next picture unfaded) and the step at which the
menu background's element is gone (fade step 0: nothing is drawn, so no record to evaluate); (b) fades that are not polygons the renderer recognises (`record_fade` takes a flat full-screen
subtract or add quad): the field command menu's dimming of the field (measured 31.8 a second: no fade quad is recorded (`fade` 0) and the room's own tint changes the picture by under a level. **Found since:** the game scales the room's texture palettes (CLUT rows 224 to 237 from x 768, a 256 x 14 upload a game frame), so the dim is a scale of those: each recording keeps the sum of each channel of them (`palette_sum`) and a replay between two frames scales the native lists' vertex colours by what lies between (`render_gain`, the native shader's `gain`), when the step is under 10 percent: `fade_present_smoke` `menu_dim` measures 0.912 of the image pairs change over the dim, 0.233 with the fades off), flashes drawn as shaded or textured polygons, the in-battle `fade` of status labels and rows (their own `at`s: slice 1 and 2); (c) a fade over
two frames the picture is replayed between but whose amount is the same in both (nothing to lerp) is a constant by definition. **Found by looking, and since fixed:** the Items screen's closing fade: the claim was refused on the field command list's screen (currentMenu 0, where the screen is left) so the last fade steps (6, 4, 2) were the game's own draw; `menu_background` is now claimed there too, and `fade_present_smoke` `items_out` measures it (0.969 of the image pairs change with the fades on, 0.333 off). `menu_present_smoke.py`'s
`rows_items_in` check "without it only at the game's frames" (menus 0) counts the Items screen's background fade, which now ramps by default: 40 image pairs change against 19 with
`interp_ui_fades 0` (it passes with the fades off; the existing check was not changed: pinned off in both of its runs now, with a comment: pinned in the menus-0 run alone the two runs would differ over the whole screen).

On 2026-12-08 the actual room lighting after Items closed measured 135.7 changes a second in a central crop while the
command menu stayed open and the room palette transitions were idle. Closing the command menu starts a separate
palette restore. Its native presenter uses the existing palette gain in both Vulkan and OpenGL (section 1).

## 5. Measuring again

```
ROOD_ARCH=64 nice -n 19 taskset -c 5-19 python3 pc/tools/present_steps.py field_walk menu_classic menu_modern battle_mode \
    popups map_screen title fades dialogue hit fixed_particles vertex_morph actor_texture room_texture projected_ribbons \
    field_palette_restore --out DIR --card pc/build/test-card1.mcd --hz 144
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
