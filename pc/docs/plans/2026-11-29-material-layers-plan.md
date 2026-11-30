# Material layers in the studio - implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A layer stack per model in the studio (masks with material values, blend and mask modes), painted on the model or the texture, previewed live and baked to the maps the game already reads.

**Architecture:** A pure C++ core (`material_stack`: data, evaluation, no renderer, no game) with ctest unit tests; a file layer (stack.json + PNGs under `pc/user/paint/stacks/`); the studio side (`studio_layers`: RPC, undo, panels, brushes) in the shared studio module, so rood-studio and the in-game studio both get it; the bake writes the user-layer maps and catalog entries the import writes today. Per-texel emissive colour is a new game-side map.

**Tech Stack:** C++20 (studio, materials), Dear ImGui, Vulkan renderer, Python 3 tests over RPC (`pc/tools/rood_rpc.py`), ctest.

**Spec:** `pc/docs/plans/2026-11-29-material-layers-design.md` (read it with this plan; section numbers below are the design's).

## Global Constraints

- Linux 64-bit Vulkan first; the Windows cross-build (`verify.sh --windows`) must link at every landing.
- No game data in the repo; stacks and maps live under `pc/user` (tests write to their own temp user trees via env overrides, never the real `pc/user`).
- Look and feel values (brush defaults, the ID colour palette, the blend mode list) are data in `pc/assets/studio/studio.json`, not constants.
- A model with no stack draws exactly as today (byte-identical frames).
- Lint counts may only fall (`pc/tools/ps1_address_lint.py`).
- Attributes: roughness, metal, emissive (strength + colour), height. No base colour.
- Blend modes: Normal, Add, Subtract, Multiply, Screen, Max, Min. Mask modes: Own (default), Clip to below, Subtract from below, Intersect with below.
- Values are 0..1 (8-bit / 255); height's Add and Subtract act on the offset from 128; its other modes on the 0..1 value.
- Painted work is never dropped silently: an unresolvable model key makes the stack "unplaced", listed with its old key.
- New suites go in `pc/tests/run.py` with `sources=[...]` and a rule in `pc/tests/affected.toml`; landings run only touched suites (20-minute budget).

## Review Focus

1. **A stack whose model's content key no longer resolves** (the 2026-11-29 Ashley incident): expect it listed "unplaced" with its old key, files untouched, no export of a blank stack. Test: Task 2 `test_unplaced_stack_kept`.
2. **A stack with zero layers, or only hidden layers**: the bake must reproduce the game layer exactly (no rounding drift, height stays 128 where flat). Test: Task 1 `empty_stack_is_identity`, Task 4 `bake_of_empty_stack_changes_nothing`.
3. **Soft brush edges** (coverage between 0 and 255) under every blend mode: no overflow, no wrap, results clamp to 0..1. Test: Task 1 `partial_coverage_clamps`.
4. **A texel used in several places** (mirrored UVs): painting one place changes the one texel once (not twice-applied flow). Test: Task 7 `shared_texel_painted_once`.
5. **Two emissive layers with different colours overlapping**: colour blends by coverage, strength by the blend mode; the unlit texels keep the game's colour. Test: Task 1 `emissive_colours_blend_by_coverage`.

---

### Task 0: Measure frame swaps (design 5.5, the open question)

**Files:**
- Create: `pc/tests/texture_frame_keys_probe.py` (a one-off probe, not a suite)
- Modify: `pc/docs/plans/2026-11-29-material-layers-design.md` section 5.5 (replace "Open, to be measured" with the finding)

**Interfaces:** Produces the answer Task 7 and Task 6's frame picker rely on: `frames_share_key: bool`.

- [ ] **Step 1:** In rood-studio (`pc/run-studio.sh --no-build`), summon a character whose texture animates (find one in `pc/tests/texture_animation_smoke.py`'s or the native_model texture-animation steppers' users), play its animation, and at four frames 10 game frames apart export it (`paint_roundtrip.py export model --game pc/build/boot/rpc-studio.sock --model studio --out <tmp>/fN`). Compare the texture keys in each export's `seed.json` and the swapped rectangle's texels.
- [ ] **Step 2:** Record in design 5.5: whether swapped frames keep the page's texture key, which models have frame swaps, and the frames' source rectangles. If keys differ per frame, add to Task 4 "the bake writes one map per frame key, from the layer's coverage of that frame's source texels".
- [x] Steps 1 and 2 done (design 5.5): the keys differ per frame (6 for Ashley's mouth), so Task 4 writes one map per frame key.
- [ ] **Step 3:** Commit the design change (the probe script stays in `pc/tools/` only if it is reused; else delete it — cull rule).

### Task 1: The stack core and its evaluation

**Files:**
- Create: `pc/src/material_stack.h`, `pc/src/material_stack.cpp`
- Create: `pc/tests/material_stack_test.cpp`
- Modify: `pc/CMakeLists.txt` (`add_executable(material_stack_test ...)`, `add_test(NAME material_stack COMMAND material_stack_test)`), the build lists that link the studio (`pc/tools/build_boot.py`: add `material_stack.cpp` wherever `studio.cpp` is compiled, Windows twins included)

**Interfaces:**
- Produces (namespace `mstack`, header has no includes beyond the standard library):
  - `enum class Attr { roughness, metal, height, emissive }; constexpr int ATTRS = 4;`
  - `enum class Blend { normal, add, subtract, multiply, screen, max, min };`
  - `enum class MaskMode { own, clip, subtract, intersect };`
  - `struct Plane { int w = 0, h = 0; std::vector<uint8_t> v; };` (8-bit, row-major)
  - `struct AttrState { bool set = false; float flat = 0; std::vector<Plane> value, touched; };` (per page; `touched` 0/255 marks painted texels, untouched texels use `flat`)
  - `struct Layer { std::string name; uint32_t id_colour; bool visible = true; float opacity = 1; Blend blend = Blend::normal; MaskMode mask_mode = MaskMode::own; std::vector<Plane> mask; AttrState attr[ATTRS]; float emissive_rgb[3] = {1, 1, 1}; };`
  - `struct Page { std::string label, texture_key; int w, h; Plane base[ATTRS]; Plane base_emissive_rgb; };` (`base_emissive_rgb`: 3 bytes per texel; the game layer snapshot)
  - `struct Stack { std::string model_key, model_legacy; std::vector<Page> pages; std::vector<Layer> layers; };` (layers bottom to top above the game layer)
  - `struct Rect { int x, y, w, h; };`
  - `struct Result { Plane attr[ATTRS]; Plane emissive_rgb; };`
  - `Result evaluate(const Stack& s, int page);` and `void evaluate_rect(const Stack& s, int page, Rect r, Result& inout);`
  - `float effective_mask(const Stack& s, int layer, int page, int x, int y);` (mask after the mask modes; a layer below a Subtract layer is cut by it; a Subtract layer itself contributes 0)
  - `float blend(Blend b, Attr a, float below, float value);`

- [ ] **Step 1: Write the failing tests** in `material_stack_test.cpp` (plain asserts, exit code; pattern of `pc/tests/tex_provider_test` in CMakeLists): `empty_stack_is_identity` (base planes of random bytes, zero layers and one hidden layer: every attribute and `emissive_rgb` equal to the base byte for byte); `normal_full_coverage_sets_flat` (mask 255, metal flat 1.0 → metal 255; roughness unset → base); `partial_coverage_clamps` (mask 128 and 1, every Blend on bases 0, 128, 255 with values 0 and 1: results in 0..255, Normal at mask 128 of base 0 value 1 = 128 ±1); `height_add_is_offset_from_flat` (base 128, Add value 0.6 at full coverage → 128 + (0.6·255 − 128) clamp, Multiply acts on 0..1); `clip_limits_to_below` (below mask left half, clip layer mask whole page → contributes only left half); `subtract_cuts_below` (below mask whole page, Subtract layer mask left half → below effective mask is right half only; the Subtract layer's own values never appear); `painted_overrides_flat` (flat 0.2, two touched texels with 230 → those texels 230, others 51); `emissive_colours_blend_by_coverage` (blue layer left 3/4, red layer right 3/4 at 50% opacity: overlap texels colour = mix(blue, red, 0.5), strength by Normal; uncovered texels keep `base_emissive_rgb`).
- [ ] **Step 2:** `cmake --build pc/build -j2 --target material_stack_test && ctest --test-dir pc/build -R material_stack` → FAIL (does not build).
- [ ] **Step 3:** Implement the header and `material_stack.cpp` (evaluation per design 4.2: bottom-up, `out = below + (blend(below, value) − below) × coverage`, coverage = `effective_mask × opacity`; colour: `rgb = mix(rgb_below, layer_rgb, coverage)` wherever the layer sets emissive).
- [ ] **Step 4:** Same command → PASS. Also `python3 pc/tools/build_boot.py --arch 64` links.
- [ ] **Step 5:** Commit `material_stack: the layer stack's data and evaluation (masks, blend and mask modes, emissive colour), unit tested`.

### Task 2: The stack file (save, load, snapshot, unplaced)

**Files:**
- Create: `pc/src/material_stack_io.cpp` (+ declarations in `material_stack.h`)
- Test: extend `pc/tests/material_stack_test.cpp`; create `pc/tests/material_stack_io_test.py` for the unplaced case (ctest cannot ask the catalog)

**Interfaces:**
- Consumes: Task 1 types; `materials::write_png` (`pc/src/materials.cpp:117`) and the PNG reader materials.cpp uses for maps; `prefab::Json`.
- Produces:
  - `std::string stack_dir(const std::string& model_key);` → `<user root>/paint/stacks/<model_key>/` (user root from the same env/override the materials user layer uses, so tests point it at a temp tree)
  - `bool save(const Stack& s, std::string* error);` writes `stack.json` (format 1: model_key, model_legacy, pages [label, texture_key, w, h], layers [name, id_colour "#rrggbb", visible, opacity, blend, mask_mode, attrs {name: {set, flat}}, emissive_rgb]) and PNGs `L<index>_<page label>_mask.png`, `..._<attr>.png`, `..._<attr>_touched.png`, `base_<page label>_<attr>.png`, `base_<page label>_emissive_rgb.png`; atomic (write to `.tmp` then rename)
  - `bool load(const std::string& model_key, Stack* out, std::string* error);`
  - `std::vector<std::string> list_stacks();` (model keys with a stack.json)
  - Layer names/blend/mask-mode strings in JSON: `normal add subtract multiply screen max min`, `own clip subtract intersect`.

- [ ] **Step 1: Tests:** `save_load_round_trip` (a stack with 3 layers, 2 pages, painted and flat values: load(save(s)) equals s field by field and byte by byte); `save_is_atomic` (a failing write leaves the previous stack.json intact: make the dir read-only after the first save); in `material_stack_io_test.py`, `test_unplaced_stack_kept`: in a temp user tree, write a stack for key `ffffffffff` (no such model), start rood-studio with that tree (`ROOD_USER`-style override the materials code reads; find its name in `materials.cpp` `user_layer`), RPC `studio layers {action: list}` → that key with `"placed": false`, the folder's files unchanged (hashes before and after).
- [ ] **Step 2:** Run both → FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run → PASS (the Python test passes after Task 3 adds `list`; mark it expected-fail in this commit, enable it in Task 3).
- [ ] **Step 5:** Commit.

### Task 3: Studio RPC, live preview and autosave

**Files:**
- Create: `pc/src/studio_layers.cpp`, `pc/src/studio_layers.h`
- Modify: `pc/src/studio.cpp` (`pc_studio_rpc` at line 1933: route `action == "layers"` to `studio_layers::rpc(params, out, size)`); build lists as in Task 1
- Test: create `pc/tests/studio_layers_smoke.py`; register `studio_layers_smoke` in `pc/tests/run.py` (disc-gated like `rood_studio_smoke`, sources: `studio_layers.cpp`, `material_stack*.cpp`, `studio.cpp`), rule in `affected.toml`

**Interfaces:**
- Consumes: Task 1, Task 2; the material editor's in-memory map path (`material map_set`/`map_clear`, `pc/src/material_editor.cpp:1395-1420`) called in-process (factor its body into a function `materials_editor::set_live(key, object, channel, w, h, data)` and `clear_live(...)` if it is not one yet).
- Produces RPC `studio {action: "layers", op: ...}` (every reply carries the stack summary: `{model_key, placed, pages: [{label, texture_key, w, h}], layers: [{name, id_colour, visible, opacity, blend, mask_mode, attrs, emissive_rgb}], dirty}`):
  - `list` (all stacks: `[{model_key, placed}]`), `open` (the summoned model's stack; creates it with the game-layer snapshot on first open), `add {name?}` (auto ID colour from `studio.json` `layers.id_palette`, next unused), `duplicate {layer}`, `delete {layer}`, `move {layer, to}`, `set {layer, name?, id_colour?, visible?, opacity?, blend?, mask_mode?, attr?, flat?, set?, emissive_rgb?}`, `preset {layer, id}` (from `paint-presets.json`), `paint {layer, target: "mask"|attr, page, texels: [[x, y, value 0..255], ...], erase?}`, `fill {layer, target, page, rect? | island: [x, y]}`, `get_plane {layer, target, page}` (base64), `bake`, `undo`, `redo`.
  - After every op: re-evaluate the touched rect, push each changed attribute map with `set_live` (emissive colour too, Task 8's channel), autosave the stack (Task 2 `save`).

- [ ] **Step 1: Test** (`studio_layers_smoke.py`, rood-studio with a temp user tree, character 0 summoned): `open` on a fresh tree makes a stack whose pages match the export's labels; `add` twice → two different ID colours from the palette; `fill` a whole page's mask of layer 0 and `preset worn_steel` → RPC `material` state for that texture shows a live metal map of all 255 and roughness 107 (0.42·255); `delete` the layer → the live maps cleared (game's again); `stack.json` exists after each op (autosave); the unplaced case from Task 2 now passes.
- [ ] **Step 2:** Run `python3 pc/tests/run.py --arch 64 --renderer vulkan --out <tmp> studio_layers_smoke` → FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run → PASS; `rood_studio_smoke` still passes.
- [ ] **Step 5:** Commit.

### Task 4: The bake (Save)

**Files:**
- Modify: `pc/src/studio_layers.cpp` (`bake`), `pc/tools/aseprite/channels.json` (emissive row: `{"channel": "emissive", "layer": "Emissive", "blank": 0, "encoding": "gray", "seed": {"image": "emissive"}, "presets": true, "visible": false, "opacity": 255}`; check `paint_roundtrip.py` and `paint_channels.py` accept it, and that the `seed.image` exists in the package or use `"seed": "none"`), `pc/assets/materials/paint-presets.json` (optional `height`, `emissive`, `emissive_rgb` fields; format stays 1)
- Test: create `pc/tests/material_layers_bake_test.py` (suite `material_layers_bake`, disc-gated)

**Interfaces:**
- Consumes: Task 3 RPC; the catalog entry shape `paint_roundtrip.run_import` writes (`PT-<texture key>-m<model>` with `match {key, size}`, `object {models: [<model key>]}`; read the function to copy the exact fields).
- Produces: `bake` writes, for every page and attribute the stack changes from the game layer, `<user layer>/<texture key>/@m<model key>/<channel>.png` and one catalog entry per texture; for emissive colour, `<channel>` `emissive_rgb.png` (Task 8). Unchanged attributes write nothing.

- [ ] **Step 1: Tests:** `bake_matches_import`: paint a layer through RPC, `bake`; separately write the same evaluated maps as a painter's package and run `paint_roundtrip.py import` into a second temp tree; the two trees' PNGs are byte-equal and their catalog entries equal (ignoring `name`/`where`). `bake_of_empty_stack_changes_nothing`: open, bake with no layers → no file written, catalog unchanged. `bake_survives_rebake`: bake twice with a Multiply layer → second bake's maps equal the first's (the game layer is the snapshot, not the previous bake).
- [ ] **Step 2–4:** Run (FAIL), implement, run (PASS); also `aseprite_test.py` and `paint_roundtrip_smoke.py` pass with the emissive row.
- [x] Steps 1-4 done (the bake, `bake` in `studio_layers.cpp`; suite `material_layers_bake`). Choices and what is left:
  - **Per texture, per attribute**: a stack page is one (page, palette) pair; the bake slices each page's evaluated planes by every texture box of the page's picture (`PageSource.slices`) and writes `<texture key>/@m<model key>/<channel>.png` for each slice and attribute whose result differs from the game layer, plus one `PT-<key>-m<model>` catalog entry per slice written (the values of the entry the texture matched, resolved, as the import's `ensure_entries` does; a master's extra parameters are not copied). A map that an earlier bake wrote and that no longer equals the result is rewritten (so deleting layers and baking again puts the game layer's values back); nothing else is written.
  - **Where a texture had no map** the game layer snapshot now holds the matched entry's own roughness and metal (not the channel's blank value), so a bake over such a texture changes only what the layers change. Height without a map still snapshots the blank 128 (flat): an auto-height estimate the game would have made is replaced by flat on a baked texture. A map is a whole image, so "only the covered texels" cannot be written; this is the closest.
  - **Frame swaps are not found**: the studio draws a pose and never steps the actor's texture animation, so the bake writes the keys the picture shows (one frame of Ashley's mouth). Left: find each frame's source rectangle (`vs_actors_textureFrameMove` tables) and write the layer's coverage of each frame's texels under that frame's key; the stack's page model needs a frame list for that.
  - The emissive channel row is in `channels.json` (and `paint_roundtrip.py` carries an `emissive` image beside height); presets may have `height`, `emissive`, `emissive_rgb` (format stays 1). The emissive colour map (`emissive_rgb.png`) is Task 8.
  - `bake_matches_import` compares decoded pixels (the PNG encoders differ) and height is not compared (a painter hands height back only through an .aseprite layer).
- [x] Step 5: committed.

### Task 5: Undo

**Files:**
- Modify: `pc/src/studio_layers.cpp`
- Test: extend `studio_layers_smoke.py`

**Interfaces:**
- Produces: a command stack of `struct Edit { std::string label; Stack before_part; Stack after_part; }`, storing only the touched layers' planes and rects (not the whole stack), limit `studio.json` `layers.undo_limit` (default 200); RPC `undo`/`redo`; Ctrl+Z / Ctrl+Y in the studio screen. If the editor shell's undo stack (`pc/docs/plans/2026-10-30-editor-shell-design.md`) is present in the in-game studio, push the same entries there instead of keeping a second stack.

- [ ] **Step 1: Test:** a sequence add, fill, preset, paint 10 texels, move, delete → undo ×6 returns `stack.json` and every live map to the state after `open` (byte-equal), redo ×6 back to the end state.
- [ ] **Step 2–4:** FAIL, implement, PASS.
- [ ] **Step 5:** Commit.

### Task 6: The layers panel and painting on the texture

**Files:**
- Modify: `pc/src/studio_layers.cpp` (ImGui panels), `pc/src/studio.cpp` (`app_screen`: the right column gains the Layers panel below the controls; the viewport gains Model / Texture / Split and the brush bar, design 5.1), `pc/assets/studio/studio.json` (`layers {id_palette, undo_limit, brush {size, hardness, flow}}`)
- Create: `pc/src/studio_brush.cpp`, `pc/src/studio_brush.h`
- Test: extend `studio_layers_smoke.py` (`--dump` pictures as `rood_studio_smoke` does)

**Interfaces:**
- Produces: `studio_brush::dab_2d(int page, float u, float v, float size_texels, float hardness, float flow) -> std::vector<std::array<int,3>>` (texel x, y, coverage 0..255; nearest texels; size 1 = one texel); `studio_brush::island(const Page&, int page, int x, int y) -> std::vector<std::pair<int,int>>` (texels of the UV island under (x, y): triangles of the model's polygons on that page connected by shared UV edges, rasterised); RPC `layers paint` and `fill {island}` use them; a frame picker in the texture view when Task 0 found frame swaps.

- [ ] **Step 1: Test:** `fill island` at a texel inside a known strap island (find one in the export's UV layout) → the mask covers exactly that island's rasterised texels and no texel outside it; `dab_2d` size 1 hardness 1 → one texel at 255; the Texture view picture (`--dump`) differs from the Model view picture.
- [ ] **Step 2–4:** FAIL, implement, PASS.
- [ ] **Step 5:** Commit.

### Task 7: Painting on the model

**Files:**
- Modify: `pc/src/studio_brush.cpp`, `pc/src/studio_locate.cpp/.h` (a new query), `pc/src/studio.cpp` (`app_screen`: left button paints when a paint tool is active, Alt+left orbits, middle pans; texture animation paused while a paint tool is active)
- Test: extend `studio_layers_smoke.py`

**Interfaces:**
- Consumes: the studio's posed triangles (`render_mesh_posed`) and camera (`put_camera`), `studio_locate` pick/locate.
- Produces: `studio_locate::texels_in_disc(const View&, float px, float py, float radius_px, std::vector<std::array<int,4>>* out)` (page, x, y, coverage: the texels of front-most visible triangles inside the screen disc, depth-tested against the shaded picture's depth, each texel once even when several places use it); RPC `layers paint_screen {layer, target, x, y, radius}`.

- [ ] **Step 1: Tests:** `shared_texel_painted_once`: on a model with mirrored UVs (find one in the catalog: two triangles sharing UVs), `paint_screen` over both places with flow 0.5 → the texel's mask is 128 ±1, not 192; `occluded_texels_unpainted`: a disc over the front of the torso does not touch texels only visible from behind (compare against `studio_locate::locate` footprints facing away); a stroke with the paint tool active changes no camera yaw.
- [ ] **Step 2–4:** FAIL, implement, PASS.
- [ ] **Step 5:** Commit.

### Task 8: Per-texel emissive colour in the game

**Files:**
- Modify: `pc/src/materials.cpp` (channel list line 51 and 532: `emissive_rgb`, 3-channel PNG), the renderer's material sampling where the emissive map is applied (trace from `materials.cpp` channel `emissive` into `render.c` / `pc/shaders/vulkan/`), `pc/src/material_editor.cpp` (`map_set` accepts `emissive_rgb` with 3 bytes per texel), `pc/docs/Emissive.md`
- Test: create `pc/tests/emissive_colour_map_smoke.py` (suite, Vulkan)

**Interfaces:**
- Produces: map channel `emissive_rgb` (RGB8, blank: absent = the emissive entry's colour as today); `map_set {channel: "emissive_rgb", w, h, data: base64 w×h×3}`.

- [ ] **Step 1: Test:** in the save room, `map_set` an emissive strength map of 255 and an `emissive_rgb` map half red, half blue on one texture → the emissive view (view mode 15) shows red on one half and blue on the other (pixel hue check); `map_clear emissive_rgb` → the entry's colour again; with no `emissive_rgb` map anywhere, `emissive_smoke` and `gi_smoke` frames unchanged.
- [ ] **Step 2–4:** FAIL, implement, PASS.
- [ ] **Step 5:** Commit. (Task 3's preview and Task 4's bake start pushing/writing `emissive_rgb` here; extend their tests by one assertion each.)

### Task 9: ID colours and Channel views

**Files:**
- Modify: `pc/src/studio_layers.cpp`, `pc/src/studio.cpp` (viewport toggle Lit / ID colours / Channel)
- Test: extend `studio_layers_smoke.py`

**Interfaces:**
- Produces: `layers view {mode: "lit"|"id"|"channel", attr?}`; the ID view is drawn as a temporary live emissive-free flat colour override (each texel the ID colour of its top layer with effective mask ≥ 0.5, else neutral grey), never written to disk.

- [ ] **Step 1: Test:** two layers with known ID colours on known islands → in the ID view, a pixel over each island has that colour (±2 per channel in the flat look); switching back to Lit gives the same picture as before (byte-equal on the fast path).
- [ ] **Step 2–4:** FAIL, implement, PASS.
- [ ] **Step 5:** Commit.

### Task 10: External editors: one layer at a time, stack mode, PhotoCraft fix

**Files:**
- Modify: `pc/tools/paint_roundtrip.py` (`paint`/`export`: refuse a model that has a stack, message "this model has a material stack: edit a layer (paint_roundtrip.py layer ...)"; new `layer {model, layer, target, painter}` export of one layer's mask or attribute as a single-layer file, and the live link writes strokes back via `layers paint`), `pc/tools/paint_photocraft.py` (`Documents.listing`: stop probing past the last index; use a document count or list call if PhotoCraft's control server has one, else remember the count and probe one past it only when the history changes — no "no document at index N" in PhotoCraft's status bar), `pc/tools/paint_live.py`
- Test: extend `pc/tests/aseprite_test.py`; create `pc/tests/photocraft_layer_test.py` (with the recorded-messages fake the existing PhotoCraft tests use)

- [ ] **Step 1: Tests:** export of a model with a stack is refused with the message; `layer` export of a mask then a simulated stroke → the stack's mask changed by exactly those texels; the PhotoCraft link over 10 polls issues no `document.inspect` for an index past the open documents.
- [ ] **Step 2–4:** FAIL, implement, PASS.
- [ ] **Step 5:** Commit.

### Task 11: Guide

**Files:**
- Modify: `pc/docs/Painting_Guide.md` (a new first section "Painting with material layers in the studio": new layer, paint or fill its mask on the model or texture, apply a preset or paint attributes, blend and mask modes with the "scuffs only on the steel" example, ID colours view, Save; then PhotoCraft and Aseprite as equal detail editors, both for a single layer), `pc/docs/Model_Studio.md` (controls, RPC `layers`)
- [ ] **Step 1:** Write; every RPC op and control named in the guide exists (grep the code for each).
- [ ] **Step 2:** Commit.

---

## Order and landing

Prerequisite: land branch `studio-pan` (a15c05049). Tasks 0–5 have no UI and can land as one batch; 6–7, 8, 9 and 10–11 each land on their own. Each landing: targeted suites only (`material_stack` ctest, `studio_layers_smoke`, `material_layers_bake`, `rood_studio_smoke`, plus `emissive_colour_map_smoke`, `emissive_smoke`, `gi_smoke` for Task 8, `aseprite_test` and the PhotoCraft tests for Tasks 4 and 10) and the Windows build.
