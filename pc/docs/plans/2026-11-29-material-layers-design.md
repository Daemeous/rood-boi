# Material layers in the studio - design

Status: DESIGN, 2026-11-29. Written from a conversation with the owner. Nothing built. Lines marked **(my call)** are the writer's decisions, not the owner's; the owner may overturn them.

## 1. Intent and why

Painting material maps today means one image layer per channel (Height, Metal, Roughness) in Aseprite or PhotoCraft (`pc/docs/Painting_Guide.md`). To make a region "worn steel" the painter bounces between layers and paints the same shape two or three times. The owner found this hard in practice (2026-11-29): the external editors are fine for detail work, but the main way of painting should not be channel by channel.

What the owner wants instead is the Photoshop way of working, thought about the way one would in Houdini (masks and attributes combined): a stack of **material layers** in the studio. Each layer is a mask (where it applies) carrying material values (what it sets there). You make a mask, paint or fill it on the model or on the texture, then fill or paint values into it, as a preset or channel by channel. Layers combine with the ones below by blend modes and mask modes. The stack bakes down to the maps the game already reads.

Why it matters: the mask is drawn once and the material is a choice made after. Changing "this is steel" to "this is bronze" is a change of values, not a repaint. And it all happens under the game's own renderer, so what the painter sees is what the game shows.

## 2. What the owner decided

- **Material layers with masks, in the studio.** A layer = a mask + material values + blend settings.
- **A new mask gets an ID colour automatically**, which can be changed later. The ID colour is only for telling layers apart (an "ID colours" view of the model).
- **Paint or fill a mask on the model or on the texture**, both. Brushing on the model in the studio is the main way.
- **Values are painted or filled in two ways**: a preset (several attributes at once: roughness, metal, ...) or each attribute on its own. The same brush works on the model and on the texture for values too.
- **Attributes now**: roughness, metal, emissive, height. **Not base colour** (the owner withdrew it, 2026-11-29). The game's texture colour stays untouched, as today.
- **No node graph.** The workflow is a layer stack, like Photoshop.
- **Combining**: duplicate a layer and use math operations against the layer directly below.
- **The external editors stay**: PhotoCraft and Aseprite both remain supported (the owner's own preference is PhotoCraft) for detail work. Blender is not the primary tool; it was considered and the studio chosen (section 9).

The owner accepted the writer's recommendation for one point (2026-11-29): **two settings per layer, not one** (section 4.3).

## 3. Goals, non-goals, anti-goals

Goals:
- Paint a whole material region in one pass: mask once, values by preset.
- Paint masks and values on the model (3D brush) and on the texture page (2D), with the same tools and the same result.
- Change a region's material later without repainting its mask.
- Combine masks with operations (subtract, intersect, clip) without a graph.
- The stack bakes to the game's existing maps (`pc/user/lighting/materials/<texture key>/@m<model>/<channel>.png` and catalog entries in `materials.json`), so the game and paint packs need nothing new to show the result.
- One undo stack for every edit (the editor's existing undo).
- Everything is data: the stack is a file the owner owns, readable by tools and Lua, reachable over RPC (rule: tunable, not hard-coded).

Non-goals (for this design):
- Base colour (withdrawn; a later design may add it as an attribute).
- Procedural generators (noise, edge wear from curvature, ambient-occlusion masks). The layer model should leave room for a "generated" mask source later; none is built now **(my call)**.
- A node graph, now or later.
- Replacing PhotoCraft or Aseprite; they become optional detail tools (section 7).

Anti-goals (failure even if it works):
- What the studio shows differs from what the game shows for the same baked maps.
- Painted work disappears silently (the 2026-11-29 incident: Ashley's 11-22 maps stopped matching when his model id changed, and the export opened blank with no warning). The stack must say when it cannot find its model or texture, and never overwrite or drop a layer it cannot place.
- A painter has to visit layers one by one to make one material region (the problem being solved).
- The stack becomes a format only the studio can read: the baked maps stay the interchange; the stack file is documented JSON plus images.

## 4. The model

### 4.1 Layer stack

One stack per **model** (by content key, `model_key.h`), covering all its texture pages **(my call: per model, not per texture page; a mask can then span pages the way a brush on the model does)**. Bottom to top:

- **Game layer** (locked, always at the bottom): the maps the model had when its stack was made (shipped, the user's earlier painted maps, the bake), **snapshotted into the stack folder at creation** **(my call)**. The bake writes the user-layer maps, so it never reads its own output back as the base, and deleting every layer restores the look from before the stack. Anything no layer covers keeps that look.
- **Material layers**, each with:
  - **Name** and **ID colour** (auto-assigned from a palette of distinct colours on creation; editable).
  - **Visible** and **opacity** (0..1, scales the layer's contribution).
  - **Mask**: a per-texel coverage, 0..1 (8-bit), painted or filled. Partial coverage blends (soft brush edges).
  - **Mask mode** (4.3).
  - **Attributes**: for each of roughness, metal, emissive, height: *unset* (the layer leaves it alone), a *flat value*, or a *painted* map (per texel, only meaningful inside the mask). An attribute can start flat and be painted over **(my call: "painted" is a flat value plus a per-texel override, so filling a preset after painting keeps the strokes unless the painter clears them)**.
  - **Blend mode** for its values (4.3).
- **Presets** (`pc/assets/materials/paint-presets.json` and the user file) fill a layer's flat values: "Apply preset" sets every attribute the preset has. Today presets carry only metal and roughness; they gain optional `height` and `emissive` values; the file's format stays compatible.
- **Emissive is strength plus colour** (owner, 2026-11-29): a layer's emissive attribute is a strength (flat or painted, 0..1) and a glow colour (flat per layer **(my call: one colour per layer; a gem blue and a rune red are two layers)**). The bake writes the strength as the emissive map and the colour as a new per-texel map, `emissive_rgb`: the game's emissive catalog has one colour per entry (`emissive.cpp`, `color`), not per texel, so this is a game-side change (plan Task 8); a texture without that map keeps its entry's colour as today. Where layers with different colours overlap, the colours blend by the layers' coverage. Emissive is new as a painted channel: the game's `material map_set` accepts it, but the channel table (`pc/tools/aseprite/channels.json`) has no emissive row; one is added (8-bit grey strength, blank 0) so the bake, packs and the external editors carry it.

### 4.2 Evaluation

Values are 0..1 (the 8-bit map / 255). Height's Add and Subtract work on the offset from flat (128); its other modes on the 0..1 value **(my call)**. For each texel of each page, for each attribute, start from the game layer's value and go up the stack. For a layer that sets the attribute, the effective coverage is `mask (after the mask mode) x opacity`; the result is `mix(below, blend(below, value), coverage)`. Unset attributes pass the value below through. The result is the attribute's map. Heights stay in the channel table's encoding (128 flat).

### 4.3 Two settings: blend mode and mask mode

Decided (owner accepted the recommendation, 2026-11-29): they answer different questions, so they are separate.

- **Blend mode** (how this layer's values combine with the result below): Normal, Add, Subtract, Multiply, Screen, Max, Min **(my call: this list; Overlay can come later)**. Almost every layer is Normal.
- **Mask mode** (how this layer's mask relates to the layer directly below's mask):
  - **Own** (default): the mask as painted.
  - **Clip to below**: own mask x the mask of the layer below (Photoshop's clipping: "scuffs only on the steel").
  - **Subtract from below**: makes this layer a cut-out of the one below; the layer below's effective mask becomes `below x (1 - this)` and this layer contributes nothing itself **(my call: a subtract layer is a modifier of the layer below; it carries no values)**.
  - **Intersect with below**: like clip, kept as a distinct name for masks without values **(builder may merge it with clip if they prove identical in use; see section 10)**.

"Duplicate a mask layer, then use the math operations with the layer below" (the owner's workflow) is: Duplicate (copies mask, values, modes), edit the copy's mask, set its mask mode.

## 5. The studio

The studio is rood-studio (standalone) and the game's in-game studio; both share `pc/src/studio.cpp`. The layer work goes in both **(my call; the standalone is the main target, the in-game one comes for free if the code lives in the shared studio module)**.

### 5.1 Screen (the mockup shown to the owner, 2026-11-29)

- **Viewport** with Model / Texture / Split views, and a display toggle: Lit (the game's renderer) / ID colours (each texel coloured by its top covering layer's ID colour) / Channel (one attribute's baked map as grey).
- **Brush bar**: what the brush paints (Mask, or one attribute of the selected layer), size, hardness, flow, Add / Erase, and fill tools: **Fill island** (a whole connected UV island in one click: a buckle, a strap) and fill by selection.
- **Layers panel**: the stack with eye, ID colour swatch, name, mask summary, blend mode; buttons to add, duplicate, delete, reorder.
- **Layer properties**: ID colour, blend mode, opacity, mask mode, each attribute's state (unset / flat value / painted) with a brush button to paint it, Apply preset.

### 5.2 Painting on the model and on the texture

- On the **texture**: a 2D brush in texel space on the selected page, nearest texels (the textures are small; a brush of size 1 is one texel).
- On the **model**: the brush is cast from the pointer onto the mesh; what it covers is mapped to texels with the texel locator that exists (`pc/src/studio_locate.cpp`, the texel's footprint on the surface; Painting_Guide section 8). A texel used in several places on the model (mirrored or shared UVs) is one texel: painting one place paints all of them, and the viewport should show that **(my call: show the other places with the locator's existing marker)**.
- A brush stroke changes the layer's data; the studio re-evaluates only the touched texels and pushes the maps in memory through the path the live bridge uses today (`material map_set`, `pc/src/material_editor.cpp`), so the lit view updates while painting. Nothing is written to the user's maps until Save (the bake); the stack itself (stack.json and its images) is autosaved after each edit, so a crash or quit loses nothing **(my call)**.
- **New work, not a reuse:** the texel locator (`studio_locate.h`) answers one pixel to one texel (`pick`) and one texel to its places (`locate`). A brush disc on the model needs a new query: the texels of the visible triangles under the disc, occlusion-aware (for example a render of triangle ids and UVs, or rasterising the visible triangles' UVs inside the disc).
- Middle drag pans (built 2026-11-29 on branch `studio-pan`, commit a15c05049, not yet on main), drag orbits, wheel zooms; the left-drag orbit handler (`studio.cpp` `app_screen`) is unconditional today and must be gated: **(my call: left button paints when a paint tool is active, Alt+left orbits)**.

### 5.3 Undo

Every stroke, fill, value change, layer add/remove/reorder and mode change is one undo entry. **This is new work:** the studio has no undo, and the only paint undo is the material editor's per-map stroke stack (`material_editor.cpp`, 64 whole before-images by texture and channel), which knows no layers. The stack gets its own command-based undo in the studio **(my call)**; it should join the editor's undo stack where the editor shell has one, rather than become a third.

### 5.4 RPC and Lua

The stack is reachable as the rest of the studio is: RPC `studio layers {action: list|add|duplicate|delete|move|set|paint|fill|bake|save|load}` and the same from Lua, so tests and plugins can build and inspect a stack without the mouse. The test harness drives everything through it.

## 5.5 Animated textures

The stack lives in texel space, so it follows the texture wherever the game moves or recolours it. By kind:

- **Scrolling UVs** (room effects, the save point's sigil: `room_effects.c`, `texture_animation_smoke`): the texels stay, the UVs move; the maps sample with the same UVs, so masks and values scroll with the texture. Nothing to do.
- **Palette animation** (a CLUT that cycles): the texels stay, their colours change; the catalog already matches a texture under any of its palette variants (`materials.cpp` `find_match` with `cluts`). Masks and values are unaffected. The texture view shows the texels with one palette (the current one) **(my call)**.
- **Frame swaps on models** (the model texture animations: `native_model_formats.h`, the game's `vs_actors_stepTextureAnimations` and `vs_actors_textureFrameMove`, `game/battle/vs_actors_textureFrameMove.zig`): each step queues a VRAM copy (`pc_frame_move`, an item of kind COPY) of one frame's rectangle from the model's off-screen frame strip into the slot's overlay rectangle, so part of the page is overwritten with other frames' texels as the model plays (Ashley's mouth: slot 1, started by animation events 32 to 35 and by text boxes). **Measured (2026-11-29, in the running game, Ashley, character 0, in the save room; 70 vsyncs, `emissive uses keys` read after each, 734 uses): a swapped frame does not keep the texture key.** The use's page and box stay the same (page 17, clut 14517, box u 0..14, v 160..190, the one polygon region that holds the swapped rectangle; the other 733 uses never changed key) but its key, which is the hash of the texel indices under the box (`emissive.cpp content_key`), takes **6 values** that cycle in order (the animation's 6 frames, 4 vsyncs each; the first sample's key comes back after the 6th). So each frame is a texture of its own as far as the catalog and the maps go: one stack page keyed by the model's page would not match the frame being shown, and a map made for one frame is not found for another. Consequence for the stack: a layer that touches a frame-swapped region must be baked **per frame key** (Task 4: "the bake writes one map per frame key, from the layer's coverage of that frame's source texels"), and the texture view's frame picker (below) chooses which frame's texels are painted; "all frames at once" means the layer's mask is applied to each of the frames' source texels, the maps written under each frame's key. Not measured: enemies and other characters (which models have swaps: every actor whose `unk183E` is not 0xFF; the table rows are `D_800E909C` for slot 0 and `D_800E916C` for slot 1), and the studios: rood-studio draws a pose and never runs the actor's texture steps, so it shows no frame swap at all, and the in-game studio's actor exists only inside its renders (the render's rewind removes it), so the animation does not step there either. The probe was a script over the game's RPC (`field` for the slot state, `emissive {action: uses, keys}` per vsync), not kept (the cull rule). Painting on the model while such an animation plays paints whatever frame is shown; the studio pauses texture animation while a paint tool is active **(my call)**.

## 6. Storage and the bake

- **The stack file**: `pc/user/paint/stacks/<model content key>/stack.json` (layers in order, names, ID colours, modes, flat values, the model's content key and its legacy id, and for every page its texture key and its page/CLUT label as the export names it, `m<key>_p<page>_c<clut>`) plus one 8-bit PNG per layer per page for the mask and for each painted attribute **(my call: the folder and names)**. Plain JSON and PNG, documented in the guide.
- **Save** writes the stack and **bakes**: evaluates every page and writes the attribute maps and catalog entries in the format the import of a painter's file writes today (`paint_roundtrip.py` import: `<texture key>/@m<model>/<channel>.png` and a `PT-<texture>-m<model>` entry with `object.models`; the builder confirms the exact fields from that code), so the game, paint packs and the census see ordinary maps.
- **Not finding the model or a texture is loud**: a stack whose model key no longer resolves (the id changed) is listed as "unplaced", with the old key, and never dropped or overwritten. A future rekey moves stacks with the maps **(my call)**.
- Stacks are user data under `pc/user`; nothing of the game's own data is written into them beyond texture keys.

## 7. External editors (PhotoCraft, Aseprite)

They stay for detail work, both supported equally (owner, 2026-11-29). **A model with a stack is in stack mode** **(my call)**: the per-channel export of that model is refused with a message saying to edit a layer instead, so a bake and a per-channel save can never overwrite each other. The link moves from "one layer per channel" to **one material layer at a time**: export a layer's mask (and optionally one of its painted attributes) as an image to edit in PhotoCraft or Aseprite, and the live link writes strokes back into that layer of the stack. The existing per-channel files keep working until the stack covers them **(my call: no forced migration; existing maps become the game layer)**. The current PhotoCraft link's problems found on 2026-11-29 are separate fixes: the "no document at index N" status-bar spam from its document listing (`pc/tools/paint_photocraft.py`, `Documents.listing`).

## 8. Constraints

- Linux 64-bit Vulkan first; the Windows build must keep building at every landing.
- No game data in the repo; stacks and maps live under `pc/user`.
- Look and feel values (brush defaults, the ID colour palette, the blend mode list) are data, not constants.
- The game's frames do not change when no stack exists (a model with no stack draws exactly as today).
- Lint counts may only fall.

## 9. Why the studio, not Blender

Considered on 2026-11-29. Blender with a layer add-on would give a mature painter quickly, but its viewport does not show the game's lighting and materials, it fights the PS1 textures' small, palette-based, nearest-texel nature, the stack would live in add-on node setups only Blender reads, and contributors would need Blender plus that add-on. The studio already has the game's renderer and the texel link. Blender remains possible as another detail editor through the same one-layer export (section 7).

## 10. Left to the builder

- The brush's falloff curve, spacing and the 3D brush's projection (screen-space disc onto the surface is enough to start).
- How "Fill island" finds islands (connected UVs on the page, by shared edges in the model's polygons).
- Whether "intersect" and "clip" are one mode after all.
- Performance: per-texel evaluation is small (pages are 256 x 256 at most), so a full re-evaluation of a page per stroke is fine unless measured otherwise.
- The phase order. A suggested order: (1) stack data, evaluation, bake and RPC with tests, no UI; (2) layers panel and texture-view painting; (3) model-view painting through the locator; (4) mask modes and blend modes beyond Normal; (5) external-editor layer link; (6) guide.
