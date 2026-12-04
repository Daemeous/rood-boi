# A native renderer: draw the game's state, not the PS1's GPU

Status: plan, revised 2026-11-27 (second version: PS1 pixel parity dropped, Kagero's approach taken where it fits). Written from the
code at 8ba6ecc75 by reading it (nothing built or run). Sizes are agent-days (one worker, `-j 1`), not calendar time.

## What changed in the brief

1. **PS1 pixel parity is not a goal.** Classic mode need not be bit-exact; the pixel lanes and `classic_parity` are not gates. The bar is
   "does not fundamentally break the game", plus screenshots for the user's eye wherever a picture visibly changes.
2. **Kagero's shape** is the target: the game publishes typed data once per fixed step, the renderer reads only that and interpolates
   between the last two; assets are converted offline; screen effects are typed quads; 2D is typed sprites and text; logic that tests
   the screen never asks the renderer; correctness is a state trace plus paired frames, with the original's look values as defaults.

The first version of this plan (VRAM replaced by a runtime image registry, steps N0 to N8, 36 to 52 days) is superseded below.

## 1. What exists, and what each piece still lacks

- **rood-studio, `native_model`**: SHP, WEP, ZUD decoded from the disc with no game. Lacks: the decoded texture is written back into the
  emulated VRAM image because the renderer samples by page and CLUT.
- **Native room, character and effect meshes** (`room_native.c`, `actor_native.c`, `effect_native.c`): world-space instances with the
  game's matrices. Lack: ids that survive from one step to the next (interpolation matches triangles by "nearest with the same surface",
  `replay_frame`, `op_feedback`), and a texture reference that is not a VRAM address.
- **Draw items** (`draw_items.c`): typed (tile, sprite, polygon), ordered by depth, no ordering-table packets left (`ordering_table` 0,
  `gpu_packet_writes` 0). Lack: they carry what the GTE returned (screen pixels) and a page plus CLUT, so they are a typed copy of a
  packet, not a description of what is shown. Widescreen anchoring is a hint the game sends the renderer (`pc_hw_anchor_packets`,
  about a dozen call sites in battle and field code), not a field of the item.
- **Modern menus, HUD, `ui_text`**: native layout and fonts; the game decides rules. Lack: nothing structural, they already read a state
  and draw it.
- **RT/GI** (Vulkan, probes, shadows, NRD, post): needs a sampler that returns a colour and a stable content key for materials; no more.
- **The post stack already works in display-referred values until step 3** (`Post_Processing.md`: "into linear light (the PS1's
  display-referred colours: a 2.2 power)"), which matters for the screen quads below.

## 2. Snapshot plus typed draw data: what changes in rood-boi

Today the renderer's input is the stream of what the game drew: recorded ops (`record_vertices`, `record_fill`), a write log and a
replay VRAM so an interpolated frame can redraw the old stream with moved 3D (`replay_frame`, `replay_sample_own`, `op_feedback`,
`replay_unwrite`: the interpolation section of `gpu_hw.c`, about 1,000 to 1,500 lines). Interpolation is the renderer's job already and
logic never reads it; what is missing is identity and a typed description.

Change: each fixed step the game publishes a **snapshot value** (the T1 renderer thread already takes a finished frame as a value; this
is that value with ids, kept two deep):
- the camera and the room (id, group matrices, flags that hide groups);
- actors and props by id: model id, pose (bone angles or matrices), palette selection, colour/blend state;
- effects by id: kind, position, size, colour, blend, texture frame; shadows and particles likewise;
- HUD and menu values (numbers, bar fractions, selected row), which the modern UI already consumes;
- typed 2D items in logical coordinates with an anchor (left, centre, right, stretch) in place of the packet-position hints;
- screen effects (below) and palette writes (below).
The renderer reads only this. It interpolates entities present in both of the last two snapshots by id, draws entities in only one as
they are, and never touches game structs: today it still does, at record time (`ui_text`, `emissive.cpp`, `environment.cpp`, `ptgi.c`,
`ui_upscale.c`, button prompts read `native_vram`; the `vram_pointer` lint shows 11 sites). Logic never reads an interpolated value
(it does not today). Lint rule to add in the first step: no file under `game/` or `pc/src/game` names a renderer symbol (found now:
`pc_hw_anchor_packets` and `pc_hw_opacity_on` and `pc_hw_opacity_packets`, all hints or settings going the other way, which become
snapshot fields).

## 3. Assets converted offline, and what that does to the registry

A converter reads the disc and writes native files (cached under the user's data directory from their own disc, never committed or
shipped): room geometry and textures, models with clips, menu and effect sheets cut into named sprites, movies. Palettes are resolved to
RGBA at conversion; textures are keyed by the content hash of the converted pixels, so a material or emissive file keys the same way at
run time as it does now (today it keys by the md5 of VRAM texels plus palette; the converter computes that key once).

**Palettes that must stay live data.** Most CLUTs are fixed once loaded and are baked: models' and rooms' palettes, the alternate
palette of a material group (`+0x480`, a second baked palette chosen by a flag in the snapshot), UI palettes. What the game rewrites
while it runs stays a palette object (id plus 16 or 256 RGBA entries) written by a typed "set palette" in the snapshot, with the texture
kept as indices for those slots only: enemies' flashes and colour cycles (`Materials.md`, "Animated palettes"; the emissive palette
animation smoke covers them), the room gimmick palette block (`vs_field_setGimmickPaletteTable`, 0xE0 bytes, animated by gimmick
instances), effect plug-ins that run a colour ramp, and the memory card screens' CLUT swap for save thumbnails. `vs_main_loadClut` has
33 call sites in 18 files; the first step lists which are one-shot and which run every step. Room texture effects: types 0, 2 and 6 are
UV or matrix changes already; type 1 (544 effects in 325 rooms, `MoveImage` of atlas frames or a scroll) is converted to frame images
and runtime is a frame index or offset in the snapshot, so it needs no image operation.
What does not convert: textures the game composes itself at run time (text boxes drawn into VRAM and read back by `StoreImage`:
`render_text_immediate`, `render_image`, the card thumbnails, a menu's frame backup). These stay **dynamic images**, but small and
named: typed text replaces the first, a snapshot item the frame backup (section 5).

**Offline against the runtime registry (N1 and N2 of version one).** The registry (ids from content hashed at `LoadImage`) and the
converter produce the same ids, so they are not alternatives: the registry is the cheap bridge that works for everything the game
uploads, converted or not; the converter replaces its source class by class. Net: the converter replaces N1 (3 to 4 days) and most of N2
(3 to 4) with more work up front (about 10 to 16 days) but that work is also N5 (menu sheets), the movie step and rooms' texture
animation (N4 shrinks from 4 to 5 days to about 2), and models are nearly free because `native_model` already decodes them. Models
first, then room textures, then sheets. The step list keeps a small registry (hash a rectangle at `LoadImage`) as the bridge for
assets not converted yet.

## 4. Screen effects as typed quads, and the colour space

PS1 tints, wipes, fades, flashes and semi-transparent overlays (screen fade `pc_renderer_frame_state.fade`, `vs_field_beginScreenFadeOut`,
`draw_screen_transition`, `vs_render_drawGimScanlineWipe`, MENU5's darkening, damage and spell flashes) become **typed screen quads**
in the snapshot: rectangle, colour, blend mode (add, average, subtract, add-quarter, opaque), depth order among 2D items. They are
blended in one place, the final composite. The PS1's add, average and subtract operate on display-encoded values (5-bit, a 2.2 curve
applies on the display). So the quads are composed in display-referred space, before the post stack's "into linear light" step, and
clamped as the PS1 clamps. Added in linear light after that step they come out too dim: a flash adding 0.5 to a 0.5 pixel is 1.0 in
display space but 0.22 + 0.22 = 0.44 linear, 0.69 when encoded back. Scene-space translucency (window glass, particles in the 3D pass)
keeps its present treatment. Bloom and grade then see the same values as today.

## 5. 2D, menus, text, screen copies

- **Sprites and text** are typed items naming a sprite in a converted sheet (cut by the converter from the original sheets: TITLE, MENUF,
  ENDING, MENU5/7/E, MAINMENU, HUD) and text items (`ui_text` fonts). Classic UI keeps the original sprites and layout.
- **Screen copies** (cross-fades, backdrops sampled as textures, the TITLE and MENU5 `StoreImage` frame reads, `WINDOW_CAPTURE`):
  a **snapshot item** ("keep the frame so far as image N") and items that sample N. The game's three frame readers ask for N instead of
  pixels in a buffer.
- **Movies**: the decoder (`mdec.c`) writes a video image the presenter shows, not 24-bit VRAM; offline re-encoding to a modern video
  format is possible later and not needed.

## 6. Logic that tests the screen

The game already does this on its own integer projection and never on the renderer. Found by reading: the rain drops
(`func_8008F440.zig`, `func_8008FDC4.zig`: `gte.project`, then x in 0..320 (minus or plus a widescreen margin of 54), y in 1..239, depth
5..2047), particles (`func_80090434.zig`: x < 320, y < 240) and the "centred" test of `compute_step_and_displacement.zig` (the
projection's x and y against 61..259 and 60..180, which sets `notCentered`). 65 files use the GTE projection. All stay as they are:
the integer GTE at 320x240, the original's, with the widescreen margin where the game already has it. The renderer may show more than
that (wider, supersampled) without changing what the game decides. What to confirm in the first step: no game code reads the target or
VRAM for a decision (the lint above, and the `StoreImage` sites: the survey lists frame readers in TITLE, MENU5 and MENU7 and two glyph-cell readers; each is to be read to confirm it feeds a display, not a decision).

## 7. Correctness without pixel lanes

- **State trace as the routine check.** `build_compare` already compares game state per step (the fight lane reports "120 steps, every
  named field of every actor equal"; RPC `snapshot hash`, `record` and `replay` exist). Make it the first gate of every change: recorded
  input runs (fight, 8 rooms, casts, menu routes, title to a battle) replayed on the previous binary and the new one with
  `ROOD_RENDERER=null` and fast stepping, comparing the per-step state digest. It needs no picture, no GPU and runs in minutes;
  nothing the renderer does can change it, so a mismatch is a logic or snapshot-publishing bug. A `--states` lane for `build_compare` that
  does only this.
- **Paired frames.** A tool that takes the same state (a snapshot of the reference build at a route step), renders it with the reference
  binary (the last exact build, kept) and the new one, writes the pair side by side and the mean luminance and per-channel means of
  regions (sky, floor, HUD, a lit actor); anything a step changes visibly is listed with its measured brightness ratio and goes on a
  sheet for the user.
- **Defaults are the original's look values.** Kagero's rooms drifted to a third of the original's brightness unnoticed. Rule: the
  default look preset equals the measured original (reference screenshots from the current build on the build_compare routes; mean
  luminance per frame within 3 per cent, flagged otherwise); GI, bloom, tone mapping, supersampling and the rest are enhancements that
  the player turns on. This is also the check for the colour-space point in section 4.

## 8. Classic mode

The same native renderer with its original look: nearest filtering, 15-bit quantization on, PS1 draw order, no GI or post, 4:3. It is
checked by the state trace and by paired frames against the reference screenshots (brightness and layout), not by pixels, so dither and
the GPU's rounding may differ; the classic UI promise (original sprites and layout with modern UI off) stays.

## 9. Steps, each leaving main playable

| Step | What | Proof | Days | Removes |
|---|---|---|---|---|
| K0 | The state-trace lane (`--states`), the paired-frames tool, the reference screenshots and brightness table; the lint rule "no renderer symbol in game code"; inventory of every `LoadImage`, `MoveImage`, `ClearImage`, `StoreImage` and `vs_main_loadClut` writer (one-shot or per step), and of dynamic-image producers | the lane passes on the current binary against itself and against the previous commit; the inventory is a table | 3-4 | nothing; every later step gets a cheap gate (state trace in minutes in place of 40-minute pixel lanes) |
| K1 | Typed screen quads and fades (section 4) in the snapshot; final-pass composite in display-referred space | state trace; paired frames on fades, flashes, wipes, MENU5 darkening; user sheet | 3-4 | fade and wipe items drawn as 2D polygons, the screen fade special case in `pc_frame_state` |
| K2 | Content ids: a rectangle's hash at `LoadImage` gives an image id; meshes and items carry the id next to the page | state trace, materials and emissive smokes (same keys) | 2-3 | the texel hashing at match time (~1,100 hashed texels a vsync in the field) |
| K3 | Converter, models and clips: native_model's output written to files and loaded in place of the loader's upload; palettes baked | state trace; paired frames on 8 actors and weapons | 3-4 | the texture-slot machinery for models (slot origins, row offsets, the VRAM fill by the loader) |
| K4 | Converter, rooms: geometry, textures, baked palettes, type 1 effects as frames; gimmick and flash palettes as live palette objects | state trace; paired frames on 8 rooms; palette-animation smoke | 5-7 | the 128 KB room upload bursts, `MoveImage` room animation, CLUT row uploads for those palettes |
| K5 | Shaders sample images and palette objects instead of the R16UI array (4-, 8-, 15-bit paths gone for converted assets; texture window and mask bit where still used by the game) | paired frames on every route, reviewed differences; user sheet | 5-8 | the VRAM texture upload bands (`upload_bands`), upload KB, own-copy compute pass |
| K6 | Converter, sheets: menu, HUD and effect sheets cut into named sprites; items name sprites; text items from fonts; widescreen anchors as item fields | state trace; menus lanes by paired frames at 4:3 and 16:9; user sheet | 6-9 | the remaining sprite-sheet uploads, `StoreImage` glyph reads (`render_text_immediate`, `func_800C7EBC`), anchor hints |
| K7 | Snapshot publication with ids for actors, props, effects, camera, HUD; renderer interpolates by id between the last two; screen copies as snapshot items; the TITLE and MENU5 frame readers ask for an image | state trace; interpolated fight and menus by paired frames; TITLE and MENU5 routes | 8-12 | the recordings, `replay_frame`, `op_feedback`, `replay_unwrite`, `replay_vram` and the write log, `WINDOW_CAPTURE`, own copies, `pc_hw_capture_read`, `pc_hwc_fence_sync` |
| K8 | Movies into a video image | the intro and one in-game movie, by eye and the end-of-movie state | 3-4 | `pc_display_rgb24`, the 24-bit VRAM display |
| K9 | Delete the array, the scaled VRAM-sized target, the stale marks and read-back code; `vram_*` lint meters at 0; save states and rewind (decision below) | whole gate once: state trace, paired frames, save-state and rewind smokes | 4-6 | `vram` and its mirror (1 to 2 MB), the target (4096 x 2048 RGBA8 at scale 4: 32 MB, plus its multisample set), 600 to 900 lines of stale and own-copy code, ~1,000 to 1,500 lines of replay |

Total **42 to 61 agent-days**, against 36 to 52 in version one. The basis: the T5 lane's pace (this session's removals each took 0.5 to
1.5 days with a gate), the 2026-11-12 survey (about two weeks for the VRAM stream), and read sizes (`gpu_hw.c` 6,545 lines; `vk_hw.c`
1,263; `ui_text.c` 3,545). K0, K1, K2 and K3 are the cheap ones and leave the picture as it is; K5, K6 and K7 carry the uncertainty (no
exact reference for K5; K6 has many screens; K7 is a rewrite of how interpolation finds an entity).

**What got smaller.** Texture and palette work (N1 + N2 + N4 of version one, 10 to 13 days) is about 10 to 14 as K2 + K3 + K4, but it
carries models, rooms and part of the sheets with it; the shader step falls from 8 to 12 to 5 to 8 (no texture-window or mask-bit
exactness to chase); proofs fall from a 40-minute pixel gate to a state trace in minutes plus reviewed pairs, which is the CPU cost the
user is tired of; palettes shrink to the live subset (a handful of animated palettes instead of every CLUT); room texture animation
becomes frame indices.
**What got bigger.** The snapshot with ids and interpolation by id (K7, 8 to 12 days) is new work: version one kept the current recorded
streams; the converter is real code (K3, K4, K6: 14 to 20 days for three asset classes), including its own coverage test; the
paired-frames tool and look table (K0) are new tooling.
**CPU cost removed**, by step: K2 the per-frame texel hashing; K4 and K5 the upload work (room-load bursts, band uploads, own-copy passes
26 passes and 83 barriers a vsync on interpolated sphere before 89e244e7b, now 26 and 59); K7 the replay of recorded frames; K9 the
VRAM-sized target's bandwidth and its state hashing in snapshots.

## Decisions for the user

1. **Save states** (decided by the worker that did it, 2026-11-28, once the user lifted the hold on formats; the user has not reviewed this): format 3 holds the texture
   memory as a chunk of its own and no longer as the game's array inside the saved statics. See "Save state format 3" below. K9 no longer waits on this.
2. **Converted data is local.** The converter writes files from the user's own disc into the data directory; nothing derived from the disc is
   committed or shipped (assumed here; say if a different arrangement is wanted).
3. **Start with K0 to K3**, which leave the picture as it is and change what every later step costs to prove; K5 is the first step that
   can change a picture and the plan stops there for the user's eye.

## K1 done (2026-11-28): typed screen quads and adding fades

- `PC_ITEM_SCREEN` (draw_items.h, appended after `PC_ITEM_NATIVE` so the saved kinds keep their numbers): a flat quad over the view that the renderer composes after
  lighting. Producers so far: the battle's `fadeBlack` and `fadeWhite` (draw_screen_transition.zig, through `vs_battle_screenItem`); the wipe stays polygons.
  The attribute reaches the renderer as `pc_hw_attr.screen`; `gpu_hw.c` classifies a typed quad explicitly (the old shape test `screen_fade()` stays for
  untyped quads, the other fade producers, until they are typed).
- The present fade is signed: positive subtracts, negative adds (`BLEND_FADE_ADD`, the grade pass clamps as the PS1 does, in display values). An adding fade
  is drawn into the 2D under it once; it is not repeated at far depth (that second draw, meant for what fills and uploads leave, added to the black bars
  twice, because the presenter's own add reaches them too).
- Measured (paired_frames, pre-K1 build against this): door fade out and in, black half, wipe, the nine ordinary views and the materials view all ratio 1.000.
  White fade at alpha 128: mean luminance 141.8 -> 156.1 (ratio 1.10). The PS1 adds the grey to the display values and clamps: 29.5 (the room) + 128, less
  the clamp, is about 157, which the new picture matches. Before, the add was drawn into a target in which the 3D was flat UI, so the 3D under a white fade
  lost its lighting and came out darker. That is an intended change (the 3D stays lit under an additive fade). White at alpha 40 (a HUD word 255 stays
  255; the black bars 13 -> 52 against 53 expected).
- States lane against the pre-K1 build: every state equal (151 s), the drawing stream's chain equal on all 15 routes.
- Not yet typed: spell and effect flashes (the effect plug-ins draw them as polygons), MENU5's darkening, the scanline overlay and the other
  fades; the wipe's gradient. Each is one producer and one line in `vs_battle_screenItem`'s successors.

## K2 done (2026-11-28): content ids at the writes

- What was there: the VRAM stream's digest already mixed every write's payload (`stream_event`, ROOD_VRAM_STREAM_LOG logs each with the payload's FNV hash), and the texture provider
  already versions each 64 x 16 cell (`pc_tex_versions`). What was missing was a queryable id per write that survives from a build to another.
- RPC `images {on, reset, from, limit}` (boot_runtime.c `image_note`, off by default: no cost when off): every upload, fill and copy with the FNV-1a id of its payload (a copy: of its source's
  place), the counters, and a digest that adds the events' mixed ids (order and frame do not matter). The state lane turns it on in every route and compares the counters and digest, old against
  new: "images equal (584 uploads, 1718 KB)" on the title, 19 uploads on items, 1938 on data. This is what K3 needs: a converter is right when the id of its model's texture is the id the loader's
  upload had.
- What it does not do, measured: the plan expected ids to remove the texel hashing at match time (1,108 texels a vsync on the field). The log of that hashing shows it is two boxes of the
  save room's animated texture page (17: 63 x 63 and 15 x 31 texels), rehashed on every logic step, 53 times in 120 vsyncs: the room texture effect (type 1) copies a frame over them each
  step. That is about 4,500 texels (9 kB) of MD5 a step, a few microseconds: not a cost worth removing. An id per upload cannot help it either (the content arrives by `MoveImage`, not
  `LoadImage`); a frame index in the snapshot (K4) is what removes it.

## K3 done as far as it can go before K5 (2026-11-28): the decoders are the converter, proven by content id

- `pc/tests/model_ids_smoke.py` (8 s, no pictures): for 12 models (5 characters, 6 enemies, a weapon) the game's studio shows the model through the game's own loaders and rood-studio loads it from
  the disc through `pc/src/native_model`, each writing the VRAM stream log (`ROOD_VRAM_STREAM_LOG`: every write with the FNV id of its payload). Every upload of rood-studio's run is among the uploads the
  game made while the model was summoned: same size, same id, texture and palettes (the slot they land in is the loader's choice: the game puts Ashley's texture at (704, 128) and rood-studio at (704, 0), the
  ids are equal). The ids tell models apart (a model's texture is not another's). A weapon's palettes go through the game's CLUT stager and arrive inside its 256 x 14 commit: counted (1 or 2 a model), not
  compared.
- What this makes true: a texture and palettes baked from the decoders' output are exactly what the loader would have put into VRAM, so the converter's content id for a model texture is the id K2's
  log shows for the loader's upload. The decoders have no file writer yet and the plan does not add one: the game's own loader still reads the disc file, copies the model block to the heap (the
  game's code draws from those records: game state) and uploads the texture, and nothing could use a baked texture until the shaders sample images (K5). A writer now would be code with no reader.
- The slot machinery (`vs_actors_textureSlotOrigins`, `vs_actors_textureSlotRowOffsets`) is not removable at this step: the game's loader chooses the slot and adds its rows to the records' texture
  coordinates in the heap.

## K4/K5 status (2026-11-28, stopped for the editor): the live path already samples resources; what is left is small and named

Measured with the new counters in the `[tex] check` line the game prints at exit (gpu_hw.c: textured vertices by what they sample), over the 14 menu routes from the save room (`build_compare
--play-menus ... --renderer vulkan`, not a gate):
- Textured vertices from the texture resources (`tex_resources.glsl`: decoded page layers, palette slots; T5-7b): 99.4 to 99.9% on every route (0.8 to 14 M a route). From a capture of the frame (15-bit
  screen copies): 0.3 to 1.2%. From the VRAM image: about 10,000 vertices a route (3,458 in `manual`), the same in nearly every route (10,374): the VRAM path is, for the live frame, already a
  start-up and exceptions path, not a way of drawing.
- Who they are (ROOD_SYNC_DEBUG and a temporary log, route `manual`): tpage 9c / 9a with clut 38f0 (8-bit pages at x 768 / 640, y 256, the same CLUT) and tpage 2d with clut 37bb / 37b8 (4-bit),
  drawn with no own copy planned (`own_count` 0), the renderer ready and the image the frame's: they are draws `tex_note` was called for and `tex_ensure` refused (the only refusals counted: an own copy
  under the sampled bands, 1,586 draws a route), so these are pure-upload pages whose bands an own copy of the same primitive's earlier triangle still holds (`own_bands`), until the next textured
  primitive folds them. One more look (which primitive made the own copy, whether the bands can be narrowed to the rows) would take them to the resources.
- Not counted and the reason K5 cannot delete the VRAM path yet: the replays of interpolated frames (`replay_frame` clears WINDOW_RESOURCE: a replay samples the VRAM image as it rewrites it,
  which K7's snapshots remove), the ray readers' own page words (`rt_tpage`), the CPU-side readers of the renderer's copy (`ui_text`, `ui_upscale`, emissive, environment, ptgi).
- So K5 as a shader change (texel_choice becomes texel_res) is a deletion after three things: the start-up and own-band draws above (small), the replay (K7) and the CPU readers (K6/K2's ids).
  K4's pieces (converted room textures, baked palettes, frame indices, live palette objects) are sources for the same resources; they change nothing visible until the loaders stop uploading,
  and the loaders still do (the writer inventory: 105 sites).

## K7a findings (2026-11-28): ids for the packet triangles have no consumer in the fights; the replay's real use of VRAM is its 2D ops

- Interpolating by id already exists where the things move: a native actor or prop is an instance with an `owner` (the actor) and its previous pose (`render.c`: `has_previous`,
  `render_blend_palette`), blended at the replay's `t`. The packet-path triangles that carry a world position (`recorded_triangle.has_world`) are matched to the frame before by surface and
  nearest place (`find_match`); those are what an id would replace.
- Counted (`[replay]` line at exit: gpu_hw.c `replay_tri`): in the interpolated fight (`--interp 4`, 120 samples) and in 12 casts of spells and arts there are no replayed world triangles at all (the
  line is not printed: zero): the room, the actors, their shadows and the effects are native lists, so nothing is matched by surface in a fight. The matching is for the few packet effects with a world
  position (rain, weather, particles drawn as packets) and costs nothing there either way; giving them ids would change no fight picture, so there is no K7a to prove against 0 of 120.
- What the replay does with VRAM is in its 2D ops: each recorded batch is redrawn on the replay target from `replay_vram`, the VRAM image as it was when B drew (`op_rewritten`, `replay_unwrite`,
  the write log of 16 writes a frame), because a batch may sample texels the game has since rewritten (room texture animation, palette effects, the card screens' CLUT swap). A snapshot with ids
  would not change that: it is the 2D items' texture history. The step that removes it keeps two frames of resources (the page layers and palettes of the frame before and of B, versions
  already per cell: `pc_tex_versions`), draws the replay's 2D ops from them, and then needs neither `replay_vram` nor the write log; the replay's 3D (native lists) already needs only the camera,
  `t` and the instances' previous poses. That is the real K7 (call it K7b), and it needs no ids.

## K7b design (2026-11-28): the replay's 2D ops draw from versioned resources

What is kept. A page layer or a palette slot is no longer overwritten when its version moves on: the new version is decoded into another physical layer (a pool of 144 against the 96
logical pages: tpage depth x 32 + x/y) or another palette slot (1,024 rows, one per CLUT key and version), and the shader reaches both through a table in the VRAM image (`texel_page`: a
logical layer to its physical one, as a CLUT already names its slot). A version is kept for as long as the current binding or a kept recording refers to it. Each recording has a sequence number;
a layer or slot is stamped with the number of the newest recording that drew with it (at record time, `record_vertices`) and may be given to a new version once it is not bound and the stamp is older than
B, the newest finished frame (the frame before, A, is never drawn in 2D by a replay: only its 3D positions are read, so only B's versions are kept; the frame being recorded is newer than B and keeps
what it draws by its own stamps). Memory: 48 more layers (6 MB of texels on the GPU, 128 kB each), the palettes unchanged. A pool or slot table that is full makes the draw a VRAM-image draw, as a page
under an own copy already is (`tex_why`).

How a replay op picks. Each recorded 2D batch lists the (logical layer, physical layer) and (CLUT key, slot) pairs its resource triangles used (deduplicated per batch; kept in the recording, 16,384 an
op set per frame, past which the batch is drawn with the current bindings). `replay_frame` rewrites the table entries that differ from the current binding before an op draws (a 1-texel upload each,
in the stream's order) and restores them when the replay is done, so the ray readers and the next live draw see the current table. A native list in a replay reads the current resources (its list
is checked as a live list is): it has never had a history. Recorded vertices keep WINDOW_RESOURCE. A triangle that is not a resource draw (a page under an own copy of the frame, a capture)
samples the VRAM image as it is now: nothing undoes later writes for it.

What goes when it is proven: `replay_vram`, the write log (`wlog`, `wold`, `pc_hw_before_write` and its record), `op_rewritten`, `replay_unwrite`, `write_hits`, the stats `rewritten`, `unwritten`,
`fell_back`, the clearing of WINDOW_RESOURCE in recorded vertices and lists, and the CPU fall-back of `replay_sample_own` (a GPU copy of the replay target is the only way now). The CPU readers
(`ui_text`, `ui_upscale`, emissive, environment, ptgi) and the held-text overlay, which draws later at the window's resolution, still read the renderer's VRAM copy: out of scope here.

Step flag: `ROOD_REPLAY_RESOURCES=1` (default off at first): the recorded batches keep their resource flag and bindings and the replay draws from them; off, the old undo.

## K7b done (2026-11-28): the replay's 2D ops draw from versioned resources; the write log and the replay's VRAM copy are gone

Built as designed above (the flag was default off in the first commit, then on, then deleted with the old path). What went: `replay_vram` (a 2 MB copy), `replay_vram_from_native`, `replay_unwrite`, `op_rewritten`, `write_hits`, the
write log's old-data arena (`wold`, 8 MB) and ring (`wlog`), `pc_hw_before_write`, `pc_hwc_before_write` and its `C_BEFORE_WRITE` record, `upload_tiles`, `upload_tiles_from`, the CPU fall-back of
`replay_sample_own`, the clearing of WINDOW_RESOURCE in recorded vertices and replayed lists, the stats `rewritten`, `unwritten`, `fell_back` and `recorded_op.cluts`: 291 lines out, 60 in (gpu_hw.c
-283, hw_cmd.c, boot_runtime.c, docs and two test docstrings). What stayed of the write log: each recording keeps the rectangles of its writes of 64 halfwords or more (256 a frame), which
`finish_recording` needs to refuse a frame whose picture a write rewrote (that is validity, not undo).

Measured against main's build (OLD; interpolation 4 images a vsync unless noted): states lane every state equal in the fight, the images and the drawing stream equal on all 15 routes (the menu routes'
statics differ at 9 words, each a pointer into the engine's read-only data shifted by 0x1000 because the new engine's rodata is a page smaller: `ranges` dump of state_data at the save room, 13 bytes; not a game
difference, but a states lane against a build whose engine rodata moved cannot say "statics equal"); interpolated fight 0 of 120 frames differ; 7 rooms of the 8-room gate (40,3; 10,1; 9,0; 22,0; 53,1;
32,3; 24,4) 0 of 120 each; 15 menu routes 0 differ in every sampled frame (6,300 frames); casts (14 spells and arts) 0 actions differ; `interp_menu_2d_smoke` (the card screens' CLUT swap, 16:9, present_rate 1
and 3) passes, and fails with 69,818 differing pixels on every in-between image when the table is not pointed at the batch's palette (a control: the test sees the difference); `save_menu_smoke` and
`emissive_palette_anim_smoke` pass; `paired_frames` 0 regions drifted (every ratio 1.000); `frame_cost_smoke` passes, 0 copies and 0 read-backs a vsync, passes 12.07 / 10.07 live and 26.07 / 22.07
interpolated (sphere / Status), barriers 24.6 / 20.6 and 58.6 / 50.7: the same as before; game-thread ms a vsync 0.83 / 0.57 live and 0.89 / 0.68 interpolated against 0.86 / 0.56 and 0.86 / 0.65 before
(noise at this size). The card screens repoint 13,307 table entries over the data route; the fights and casts none (a frame does not rewrite a palette between two batches there), room texture
animation and enemy palette effects rewrite between frames, never between B's draws and a replay of B, so a replay finds the current versions are B's.

What is left before the VRAM array can go (from the replay's side): (1) the live draws that are not resource draws: pages under an own copy of the frame and the 15-bit screen copies (`WINDOW_CAPTURE`,
about 10,000 vertices a route), and the translucent native lists (`draw_translucent` never sets WINDOW_RESOURCE: effects sample the VRAM image live and in a replay); (2) the held-text overlay
(`overlay_hold`) and the readers of the renderer's copy (`ui_text`, `ui_upscale`, emissive, environment, ptgi); (3) `replay_sample_own`'s copy of the replay target into the sampled VRAM (op_feedback batches
read the target as the replay drew it: a capture would do it, as `WINDOW_CAPTURE` does live); (4) OpenGL, which has no resources, now draws a replay's batches from the VRAM image as it is (no undo of
later writes: the card screens' title shines again there).

## K7c done (2026-11-28): translucent lists and the indexed pages over the frame read resources and captures

What changed. (1) `draw_translucent` sets WINDOW_RESOURCE when every page and palette of its list is a current resource, as `draw_native` does (translucent effects no longer sample the VRAM image, live or in a replay).
(2) An indexed page (4 or 8 bits) that lies over the frame is sampled from the render-target capture, as a 15-bit screen copy already was: the texel's index is its bits of the halfword the captured target holds
(`hw_frag.glsl`: the centre sample of the native pixel, 5 bits a channel, as `vram_from_target.comp` makes them; the texture window applied as `texel_res` does), its colour the palette resource's
(`texel_palette`, `tex_palette_ready`); a primitive whose CLUT also lies under the frame, or whose palette has no free slot, keeps the own copy. The title and every menu route do this twice a frame (pages 0x9a and 0x9c, CLUT 0x38f0:
the screen as 8-bit indices through a ramp stored by StoreImage), 1,586 to 2,224 draws a route. Recorded batches note the palette pairs of such triangles (`tex_use`), so a replay points the table at them.
(3) With (2) every Vulkan replay batch that samples the frame is captured: `replay_sample_own` ran 0 times in 11 menu routes, the fight and 8 casts (counted: `[tex] replayed batches that sampled a copy of the replay target`);
it stays for OpenGL (no captures) and the fallbacks above.

`[tex] check`, vertices from the VRAM image / draws that fell under an own copy, before and after (per route: title, mainmenu, data, status, map): 15,012 / 2,224, 10,374 / 1,586, 12,021 / 1,586, 10,374 / 1,586, 10,374 / 1,586 became
1,668 / 0, 858 / 0, 2,505 / 0, 858 / 0, 858 / 0. What is left is not the VRAM image sampled by a copy: text glyph triangles (ui_text atlas, CPU readers: out of scope) that carry no tex_note.

## K6b done (2026-11-28): the CPU readers read the texture resources, not the VRAM image

What changed. `tex_provider` holds the CPU side of the texture resources: `pc_tex_layer(view, tpage)` is a page's decoded 256 x 256 texels (CLUT indices, or colours at 16 bits), kept per versions block (the renderer's copy, the game
side's copy and the emissive published copy are three) and decoded again only for the 16-row bands whose cells were written (the versions' epoch short-circuits a page when nothing was written since); `pc_tex_clut` copies a CLUT's colours;
`pc_tex_colour_at` is one texel's colour. gpu_hw.c's `tex_fill_page` / `tex_fill_palette` take the GPU layer and slot from the same calls, so a page is decoded once for the GPU and every CPU reader. Converted: `ui_text` (7 entry
points take a `pc_tex_view`), `button_prompts` and `ui_emotes` (the readers ui_upscale chains), `ui_upscale`'s decode, `emissive` (the raw `vram_at`, the `pc_native_vram` fallback and the unused `pc_hw_emissive_vram` are gone; the published
copy is made only when the epoch moved, not every frame), `environment` (the panorama's and the solid backdrop's colours), `ptgi` (`vram_texel`) and the ray scene's cut-out test (`vk_rt.inc` `vrt_solid`: one layer and one CLUT a
triangle). None of them indexes an image; tex_provider.c is the one place that reads it for a reader (the day the renderer owns layers and palettes this decode is what K9 replaces). New lint meter `vram_reader` (the raw-texel helpers
of `vram_texels.h` outside the provider, the renderer and the VRAM module): 18 -> 1 (`button_roles.c`: the polygon walk's ○ / × swap reads the game's own array, on the game thread); `vram_pointer` 11 -> 9; `vram_readback` stays 16
(those are the captures' fences, not readers).

Glyph triangles. A glyph or icon drawn from distance texels samples `ui_atlas`; all it reads of VRAM is its CLUT (`text_dist.glsl` `text_colour`). They were counted as resource draws when `tex_note` succeeded, or as VRAM-image draws when an
own copy was outstanding (the 858 to 1,668 vertices a route), but the shader fetched the CLUT from the VRAM image either way. `text_colour` now takes the palette from the palette resource (`texel_palette`) when the vertex carries
WINDOW_RESOURCE, which `pc_hw_triangle` sets for a distance triangle when `tex_palette_ready` says the CLUT's palette is a current resource (an own copy under the page does not matter: the page is not read). The held-text overlay and OpenGL
still fetch the CLUT from the VRAM image. `[tex] check`, textured vertices from the VRAM image (title, mainmenu, status): 1,668, 858, 858 -> 0, 0, 0.

Measured against the build before: `build_compare --menus --present` (Vulkan, 4:3) 10 routes after the ui_text step (title, mainmenu, status, items, data, manual, map, score, setup, loot; 3,700 frames) and 7 after the
ui_upscale step: 0 frames differ; paired_frames 0 regions drifted (every ratio 1.000), also with the path tracer on; ui_text, ui_upscale, button_prompts, emissive, glow, sky, atmosphere, gi, probe_gi, frame_cost, vk_validation_menu and
interp_menu_2d smokes pass.

Left. The decode itself still reads the renderer's VRAM image (and the game side's 2 MB copy and the emissive published copy of it); K9 feeds the layers from the converter or the loader instead. `button_roles.c` reads the game's array.
`ui_emotes`, `button_prompts` and `screen_owner` were not on the plan's list and went with ui_text's chain (the first two) or already read through the provider (the third). The OpenGL text shader still reads the CLUT from the VRAM image (OpenGL has no texture
resources, so its text shader has no palette to read but the VRAM image's; the 64-bit OpenGL build is a contributors' to maintain).

K6b leftover done (2026-11-28): the held-text overlay reads the palette resource. A held triangle is drawn at present, after the frame's draws, so `pc_hw_text_overlay` asks `tex_palette_current`
(no fill, no flush: the CLUT's slot exists and holds the palette's current version) once per CLUT and sets WINDOW_RESOURCE on the vertices it hands to `text_overlay.frag`, which includes `tex_pages.glsl`
and passes the flag to `text_colour`; a palette that is not current at present keeps reading the VRAM image, as before. `[tex] held text overlay` (ROOD_TEX_CHECK) counts them: ui_text_snap_smoke at 1080p and 1440p,
about 240,000 held triangles a run: 0 from the VRAM image, all from the palette resource (the overlay is off at 4:3 1x, where the menu routes never hold text). The presented pictures of old and new at both
sizes (snap off and on) are the same, pixel for pixel.

## K9 design (2026-11-28): who writes VRAM, counted; what can feed the layers and what stays a VRAM write

Method. `ROOD_VRAM_STREAM_LOG` (boot_runtime.c `stream_event`) writes a line per event of the VRAM stream; since this section each line also carries the call's return addresses, and
`pc/tools/vram_upload_census.py BINARY LOG... [--from F] [--to F] [--groups]` names the innermost caller that is not the walk's plumbing from the binary's symbols (it is not position independent) and counts events and
kilobytes by source and kind. Measured on the 64-bit build, null renderer (the stream does not depend on the renderer): the 15 menu routes of the state lane (title, map, storage, manual, setup, score, items, status, data, loot,
mainmenu, magic, arts, abilities, levelled) and 8 fight rooms (48,10 40,3 10,1 28,0 24,1 56,22 13,9 52,5), each from a boot to the save room; the boot (frames below 1,613: title, memory card, load screen, the first room) is counted
apart. Source names are the functions of `pc/tools/vram_writers.py` plus the host's (`pc_nm_*`: the native model decoder).

By what the source is for (events / KB; menu routes together, then the 8 rooms together; routes' boots left out):

| source | menu routes: uploads | menu routes: other | 8 rooms: uploads | 8 rooms: other |
|---|---|---|---|---|
| CLUT stager and palette pulses (`vs_main_commitClut`: 256 x 14 blocks of rows, `vs_main_loadClut`, the title's item palettes) | 785 / 4,564 | | 428 / 2,748 | |
| zone and room textures (`loadZndTims`: a zone's TIM pack, 13 to 14 a room load) | 105 / 2,621 | | 101 / 2,464 | |
| HUD, system and menu sheets (`vs_boot_initializeGameplayOverlay`, `vs_menu_frameworkInitGameInterface`, `vs_mainMenu_unpackMenubg`, MENU5, MENUE, the manual) | 229 / 4,482 | fills 55 / 1,110 | 72 / 1,458 | |
| model and weapon textures (`pc_nm_shp_load_texture`, `pc_nm_wep_load_texture`: native decode already) | 57 / 536 | | 47 / 496 | |
| effect textures (`vs_effects_updateEffectTextureLoading`) | | | 4 / 98 | |
| title, load screens, memory card (`vs_title_exec`, `_initMemcard`, the card menu's glyph cells) | 3,363 / 3,076 | StoreImage reads 1,645 / 909, fill 2 | 16 / 79 | |
| dynamic text and images (`renderTextImmediate`, `blendGlyphIntoPixels`, MENU7 `_renderImage`) | 14 / 94 | StoreImage reads 1,866 / 929 | | |
| frame copies (`draw_packet`: the copy items of `pc_frame_move`: actor texture frames, room texture animation) | | copies 2,616 / 338 | | copies 1,789 / 184 |

A route's own total (menus, after the boot): 51 to 120 uploads and 0.4 to 1.6 MB (setup, the heaviest, 202 uploads and 2 MB; the memory card routes storage and data re-upload the card menu's glyph cells: 1,441 and 1,980 uploads,
0.7 and 1.0 MB, each paired with a StoreImage read); a fight room 42 to 111 uploads and 0.4 to 1.0 MB, 140 to 340 copies. The boot to the save room (once): 1,608 uploads (2.0 MB: the title's pictures 1.3 MB, the card menu's
cells 1,326), 9 fills (4.7 MB), 1,330 reads. So the CLUT stager is the largest source in every route that does not show the card menu, by events and by kilobytes; zone textures are second by kilobytes in a room and
a route that loads one (13 to 14 events, 345 KB at most); the sheets of the HUD and menus come in a handful of big events at the start.

What each class does under K9 (the layers and palettes fed from the data, the image no longer the thing they decode):

1. **Loader and stager uploads with their pixels in hand** (the CLUT stager, zone TIMs, model and weapon textures, effect textures, the HUD and menu sheets, the title's pictures; every `LoadImage` of the 105 sites, which reach the renderer
   as one stream event with the rectangle's rows): **can feed the layers directly.** The payload is the loaded data; a layer band or palette made from it needs no read of the image. This is the first K9 step (below).
2. **Fills** (`ClearImage`, 57 in the menu routes: the main menu's background, the card screens): the stream carries the filled rectangle, so they feed the same way.
3. **Copies** (`MoveImage`, the copy items: 1,789 to 2,616, the actor texture frames, the room's texture animation and the trigger markers): they stay a VRAM operation on the renderer's image (the source is
   already there) until K4's frame indices replace them; each costs a re-read of the 16-row bands it touches (243 bands in `mainmenu`). Feeding them would mean reading the source words from the same image, which is no gain.
4. **Render-to-VRAM and screen captures** (the 8-bit screen the title and menus draw through a ramp, the map's and the card menu's reads of the frame, the GPU read-backs `pc_hw_sync*`): they must stay VRAM writes (the target
   is the source); the layers over them are fed from the pixels the read-back writes (the same call as an upload), so a read-back does not make the next read decode the image. The frame readers (TITLE and MENU5) leave with K7's captures
   as images.
5. **Game code that writes or reads VRAM itself**: `StoreImage` reads (3,515 in the menu routes: 1,641 the card menu's glyph cells and 225 `renderTextImmediate` and `blendGlyphIntoPixels`), `button_roles.c`'s array reads,
   the walk's resyncs (`pc_hw_resync`: a whole array after a save state is loaded) and save states themselves (`snapshot.c` holds the array). These need the game side's 2 MB copy until K6's typed text and the save-state
   decision; none is a reason to keep the renderer's layers decoded from an image.

What keeps the layers reading the image after class 1 to 4 feed them, measured (the table in "K9 first step" below): the first read of each band (350 to 400 a route: a layer allocated at the first
write instead would remove them, at 12 MB a view for all 96 layers; or the converter's baked layers, K3/K4), the copies (K4's frame indices), and the other two views of the image: the game side's copy and
the emissive published copy (K9 proper: they follow the save-state decision).

## K9 first step done (2026-11-28): writes feed the renderer's resident layers and palettes from their pixels

What changed. `pc_tex_uploaded(versions, x, y, w, h, pixels)` (tex_provider.c) replaces `pc_tex_written` where the renderer's copy takes a rectangle with its pixels in hand (gpu_hw.c `rvram_put`: the stream's uploads and fills, and
the GPU read-backs): the versions move as before and every layer band the rectangle touches that was current before the write is patched from the pixels (4-, 8- and 15-bit texels cut from the halfwords, a band
patched at the new version), instead of being read from the image on the next `pc_tex_layer`. Palettes are now kept by the provider too (`pc_tex_clut` reads a CLUT row once, keeps it at its cells' version, and an upload
patches the entries it covers and carries the palette's neighbours in its 64 x 16 cells along, since a cell is shared by 4 x 16 palettes of 16 colours). A write whose pixels are not in hand (a copy, a resync) or that wraps
the image is a plain write: the bands and palettes it touches are read from the image next time, as before. `ROOD_TEX_FEED=0` turns the feeding off (every write plain), for measuring.

Proof. `ROOD_TEX_CHECK=1` compares, after each such write, every band and palette it made with a decode of the image at that moment (`pc_tex_feed_verify`): 4,518 to 88,176 writes verified per route, 0 differ
(the `[tex] layers:` line at exit). The first-read and copy counts come from `[tex]` too (`read again, by what last wrote them`). Bands read from the image and palettes read from an image row, by route
(before: ROOD_TEX_FEED=0):

| route | bands read before | now | of which first reads | after a copy | palettes read before | now |
|---|---|---|---|---|---|---|
| title | 797 | 240 | 240 | 0 | 970 | 10 |
| mainmenu | 2,347 | 595 | 352 | 243 | 1,939 | 38 |
| status | 2,417 | 603 | 384 | 219 | 2,102 | 47 |
| items | 2,367 | 579 | 368 | 211 | 1,997 | 47 |
| map | 2,527 | 715 | 400 | 315 | 2,409 | 47 |
| data (card menu) | 4,622 | 675 | 352 | 323 | 10,868 | 38 |
| fight 48,10 (4 s) | not measured | 854 | 384 | 470 | | 51 |
| fight 40,3 (4 s) | not measured | 643 | 368 | 275 | | 47 |

(Before is this build with the feeding off: its palettes were already kept by the provider, so the old code, which read the CLUT row from the image at every call, read more than these numbers say.) What is left in
every route is the first read of a band or palette and the bands a copy touched: nothing else makes the renderer's layers read the image. Two findings on the way: a first version fed only uploads and fills and left 1,437 bands
a route (the card menu's cells, pages 12, 13 and 9, band 14) read from the image; feeding GPU read-backs too (they are also writes with their pixels) made all of them go away, so a read-back of the same cells before each upload is the likely cause (inferred from that, not traced).
And a palette read again because a neighbour in its cell was written (956 in the title) is gone with the neighbours carried along.

Gate (Linux 64-bit, Vulkan, headless): `ps1_address_lint` counts unchanged (`vram_reader` 1: the provider is outside the meter); ui_text, ui_text_snap, ui_upscale, button_prompts, emissive, emissive_palette_anim, gi, probe_gi,
frame_cost, vk_validation_menu and interp_menu_2d smokes pass; `build_compare --menus --present` 0 frames differ on title, mainmenu, status, data, map; the presented pictures at 1080p and 1440p (ui_text_snap, snap off and on) are the old build's pixel for pixel; `paired_frames` 0 regions drifted (every ratio 1.000), also with
the path tracer on. Left undone: the first read (an eager layer per upload or the converter), copies as frame indices (K4), the game side's and the emissive copies, and the images themselves (the image still holds every
pixel; only what the provider decodes from it no longer waits for a read of it).

## K9 second step done (2026-11-28): the renderer's layers and palettes are filled by its writes; nothing is decoded from the VRAM image

What changed. `pc_tex_eager(versions, image)` (called at renderer init) makes the renderer's store resident: a layer is allocated (zeroed) the first time a write reaches its page, and a band no write has touched since the start counts as current at zero
(the image is all zero at init; an image that is not is fed whole as an upload). Every write the renderer takes now goes through `pc_tex_uploaded` with its pixels: uploads, fills and read-backs as before, plus VRAM-to-VRAM copies (the destination's words as the
copy left them, mask bit included, gathered from the renderer's array after the copy), the wrapping copy's non-wrapping re-mark (`RVRAM_CURRENT`), resyncs without pixels (the game's array rows), and rectangles that wrap (split into up to four). A write that covers a
band whole makes it current whatever it was. Palettes are no longer read from an image row: an eager store's `palette_ptr` reads them from the 16-bit layers (a word is in the layer of the page whose x is its column's 64-block, the 16-bit layers hold every word of
the image), so the first read of a palette needs no image either. The provider's own readers of palette entries (`pc_tex_texel`, `pc_tex_colour_at`, `pc_tex_palette_colours`) read the kept palette. Other views (the game side's copy, the emissive published copy) keep
the lazy store and decode from their images as before; their counters are now apart (`[tex] other views`): 0 bands and 0 palettes in every run below (nothing asked them in these routes).

Memory (measured: `[tex] renderer store at exit`): all 96 layers resident on every route, 12,288 KB, plus 38 to 58 palettes (up to 512 bytes each). Sparse allocation saves nothing on a real route (uploads reach every page); a layer is 128 KB (inferred: 4-bit and 8-bit layers could be bytes, 6 MB less; not done).

Proof. `ROOD_TEX_CHECK=1`: every fed write verified against the image (up to 201,446 per run, 0 differ), and at exit every band and palette the store holds as current equals the image's decode (`pc_tex_resident_verify`): 0 differ on all runs. `ROOD_TEX_FEED=0` still makes every write plain (the layers then read the image).

`[tex]` before (main, first step) and after, renderer store, bands read from an image / palettes read from an image row:

| route | before | after |
|---|---|---|
| title | 240 / 10 | 0 / 0 |
| mainmenu | 595 / 38 | 0 / 0 |
| status | 603 / 47 | 0 / 0 |
| items, loot, magic, setup, storage | (loot not measured) | 0 / 0 |
| map | 715 / 47 | 0 / 0 |
| data (card menu) | 675 / 38 | 0 / 0 |
| fight 48,10 (5 s) | 894 / 51 | 0 / 0 |
| fight 40,3 (5 s) | 643 / 47 | 0 / 0 |
| casts (8 spells) | not measured | 0 / 0 |

Gate (Linux 64-bit): `ps1_address_lint` counts identical to main; ui_text, ui_text_snap, ui_upscale, button_prompts, emissive, emissive_palette_anim, gi, probe_gi, frame_cost, vk_validation_menu, interp_menu_2d, menu_list_end_fade and tex_resources smokes pass;
`build_compare --menus --present` 0 frames differ on title, mainmenu, status, map, data, items, storage, loot, setup, magic; fights 48,10 and 40,3 and 8 casts 0 differ; `paired_frames` 0 regions drifted (also with PAIRED_GI=1).

Left. The copy's source words come from the renderer's image array (the destination is gathered from it after the copy); feeding a copy from the layers' own bands (16-bit layers give the words, the mask bit lives only there) is not built, and is the one place a feed reads the
image: the day the array goes, the copy must read its source from the 16-bit layers (inferred, not tried). The game side's and the emissive copies' stores are still lazy and read their images. The array itself is untouched.

## Save state format 3 (2026-11-28): the texture memory is a chunk, the array is not state

What a state held. The 1 MB game array (`boot_runtime.c` `vram`, 1024 x 512 16-bit texels) sat inside `rood_state_bss`, so it was saved and restored as part of the statics (not
as "the renderer's array": the renderer's image is a separate array in `gpu_hw.c` that no state ever held). The renderer's side was rebuilt on every load by `pc_hwc_resync_picture`
(`pc_hw_resync`: `pc_hw_upload` of the whole game array, the saved picture over the target). The picture chunk (the target's own RGBA8 pixels, 2 MB, for what the primitives drew)
and the array were both written raw. Rewind marks (`state_rewind.c`) took the array as a range (`pc_state_ranges` appends it when it lies outside the saved sections) and the picture raw.

What it holds now (`snapshot.c` VERSION 3, `state_cells.h`):

- `CHUNK_TEXMEM`: the texture memory as 64 x 16 cells (the texture provider's grid), a 512-bit map and the cells that are not all zero. `CHUNK_PICTURE` the same at 4 bytes a pixel.
  Both are blobs a reader can check before it writes anything (`state_cells_check`; `prepare` refuses a damaged one before a byte of the process changes).
- The array is no longer one of the saved statics (`.bss.rood_host`, which `build_boot.py` leaves out of the state sections). The statics' layout therefore moved (the layout key says so).
- The one place a state meets the owner of the texture memory is `pc_texmem_state_view()` (what to save) and `pc_texmem_state_restore(image)` (put a saved one back), both in `boot_runtime.c`.
  Today the owner is the game array; the day it is the provider's layers and palettes these two change (the provider side needs: a view that materialises the 1024 x 512 halfword image from
  its layers, as `state_cells_pack` takes it, and a restore that feeds the cells as uploads, `pc_tex_uploaded`, after a reset of its layers) and nothing in the files or in `snapshot.c` does.
  The restore still ends with the existing resync, which uploads the whole image into the renderer: that is the part that goes when the renderer has no image.
- Rewind marks (the RPC's, the photo mode's, the cutscene player's ring of up to 512) hold the same two blobs in their own buffers instead of the array range and a raw picture, so they
  shrink with what the game has loaded, and they meet the owner through the same two functions.
- Old states: refused, not shimmed, with `made by an older save state format (the texture memory is a chunk of its own now): not resumable, make a new state`. A shim would have to cut the array out
  of a version 2 file's `state_bss` range at an offset the old build's symbols give, and a state is already valid for exactly one build of the game's code (the code key), so every game-code edit
  refuses older states today. The player's slots (`pc/save/states/slot<N>.snap`) from before this change are refused with that message; the Load state notice says why.

Measured (Linux 64-bit, Vulkan, test checkpoints; before is the build before the change): the state file 13,013,453 bytes (title) / 13,015,773 (save room) became 11,575,763 / 11,673,803; a
fight room (48,10) 11,867,262. The rest is guest RAM, the heap and port arenas and the statics, not touched here. snapshot_equivalence (title, first bubble, opening, save room: game state and frames
exact), snapshot_resume_smoke and engine_rewind_smoke pass; a save, resume in a new process and 60 vsyncs on gives the same state hash and the same pictures in the save room and in the fight room
(the resumed picture at the instant of the resume differs from the original's in the old build too, 26,000 bytes of a screenshot: the first presented frame).

## K9 step 2 (2026-11-28): the game array's readers, what each reads it for, and what left it

The array is `boot_runtime.c` `vram` (1 MB, 1024 x 512 texels); it is no longer saved with the statics (format 3, above). The game side's *other* copy, `hw_calls.c` `vram_copy` (the renderer's image
copied for the game thread's provider decode, with its versions), is the provider owner's to retire with eager layers; it is not touched here. Who reads the array, by site, with what for and what the narrowest native
replacement is (measured with ROOD_VRAM_STREAM_LOG over the title, main menu, data and map routes, `pc/tools/vram_upload_census.py` plus a count of the kind 2 events by rectangle):

| reader | reads | for | status |
|---|---|---|---|
| the card menu's file elements (`_drawFileMenuElement`, MENU7's, the classic draw's `image_store`) | CLUT row 768,227 (256 x 1): 2,940 reads in the four routes, 99% of all | read the staged palette, change colours, upload it again | **left the array**: window |
| MENU7's file menu | CLUT row 640,511 (256 x 1), once | restage the palette (`vs_main_loadClut`) | **left the array**: window |
| `vs_render_blendGlyphIntoPixels` (battle font, dynamic text) | 3 x 12 words of a glyph cell, x 832 to 894, y 0 to 143 | the glyph's pixels blended into a 16-bit image | **left the array**: window |
| `button_roles.c` `pc_button_roles_texels` (the polygon and sprite walk) | the two 16 x 16 button cells of page 12 (words 776 to 783, rows 128 to 143) | whether both cells hold a picture (the sheet can hold something else) before the ○ / × swap | **left the array**: window (lint `vram_reader` 1 to 0) |
| `vram_take` (hw_cmd.c: the renderer's record of a fill or an upload) | the rectangle the array holds after the write | the renderer's layers are fed from the write's pixels | **retired**: the record takes the upload's rows or the fill's colour; only the undrawn-debug fill (the target alone) still reads the array |
| TITLE `vs_title_exec` (4 rectangles: 192,448; 352,448; 678,376; 688,256), MENU5 (768,227 and 672,256 96 x 240), `renderTextImmediate` (the frame behind a text box) | the drawn frame (the renderer's read-back lands in the array first) | the title's pictures and the map background are held, faded and uploaded again; the text box blends over what it hides | stays: needs the target's pixels. The narrowest replacement is `pc_hwc_capture_view` (the target's own pixels of a rectangle, in the reply alone). Not proven equal: it reads every cell from the target, the array path takes the target's words only for stale cells and the array's elsewhere (sticky bit 15, 5-bit rounding), so each of the seven would need a byte comparison on its routes first |
| the MoveImage walk (`stream_commands_now`: 1,789 to 2,616 copies in the routes) | source rows and destination rows | keeps the array exact for its later readers | stays until the array has none left: the renderer applies the same copy to its own image; once the windows and the state's texture view come from the provider the array copy is dead weight |
| `pc_vram_transfer_digest` (oracle), `vcheck` (ROOD_VRAM_STREAM_CHECK), the RPC's vram poke and `pc_native_vram` users in the hw_cmd resync | the whole array | tests and the restore's upload into the renderer | go with the array (the digest needs the provider's cells; the resync needs layer feeding) |
| the null renderer (`pc_renderer_vram`, the present and capture paths) | the whole array as the only texture store | there is no provider there | needs the provider's layers fed without a GPU before the array can go |

The windows (`boot_runtime.c`, `win_*`): four rectangles, 19.7 KB (the array is 1 MB), filled from what each write's own pixels say (an upload's rows, a fill's colour); a copy into one takes its rows from
the array (counted: 0 in the routes); a read of a rectangle wholly inside one is served from it unless a primitive's pixels have been in that window since the last write that covered all of it
(`win_hit`: a cell-level mask would hold every CLUT row back, the cells of band 14 are flagged by draws elsewhere in them), and any other read goes to the array as before. A restore reloads them from the
restored texture memory (`pc_texmem_state_restore`) and holds back a window in cells the restored mask says were drawn in. `ROOD_VRAM_WINDOW_CHECK=1` compares every served read with the array and prints
`[vram] windows: N reads served, M fell back to the array, K differ from it, C words copied in from the array` at exit.

Proof. With the check on: data route 3,228 reads served, 4 fell back (the title's pictures: frame reads), 0 differ, 0 words copied in from the array. The routes' picture and stream: see the gate below.
What is proven is "the windows equal the array on these routes", not "no game code can write a window another way": the read-backs that land in the array (`pc_rq_readback_apply`) do not update the windows,
which holds because no primitive draws into them (an area the game never draws in; `win_hit` guards the day one does for the primitives it sees, not for a read-back).

Gate (Linux 64-bit, Vulkan, headless, against the build before): `build_compare --menus` title, main menu, status, map, items, manual, setup, score, loot, storage, magic, arts, abilities, levelled with
`--present`: 0 frames differ in all 14 (the check on: 1,326 to 2,706 reads served a route, 4 to 8 fell back, 0 differ, 0 copied in from the array) and the fight lane 0 of 80 frames differ, every actor field,
casts, drops and the room's sound equal; `paired_frames` 0 regions drifted (every ratio 1.000); snapshot_equivalence, snapshot_resume_smoke, engine_rewind_smoke, button_roles_symbols_smoke,
ui_text_smoke, menu_list_end_fade_smoke and vk_validation_menu_smoke pass; a state saved in the save room and in fight room 48,10 resumes in a new process to the same state hash, and 60 vsyncs on to
the same pictures; `ps1_address_lint` `vram_reader` 1 to 0, the rest unchanged; the Windows cross-build links.

Left before the array can be deleted, in order: (1) the provider holds every page and palette eagerly and exposes a halfword read of a rectangle (the inverse of `pc_tex_uploaded`) and a rows-feed, so
`pc_texmem_state_view` / `pc_texmem_state_restore` and the four windows' sources move there (the windows themselves can stay: they are the game's own read-modify-write staging); (2) the seven frame reads
(TITLE x4, MENU5 x2, `renderTextImmediate`) read the target through `pc_hwc_capture_view` into the caller's buffer, each proven byte for byte against the array path on its route, and `pc_rq_readback_apply`
stops writing the array; (3) the MoveImage walk stops copying rows in the array (the renderer's copy is the only one; the walk keeps the drawn-mask bookkeeping and the mask test, which needs the destination's
bit 15, so it needs the provider's mask bit too); (4) the oracle's digest and `vcheck` move to the provider's cells or go; (5) the null renderer feeds the provider without a GPU; (6) the restore's resync stops
uploading a whole image (it feeds cells from the chunk instead), and `pc_hw_init` has nothing to copy.

## K9 step 3 (2026-11-29): the game's array is gone; the texture memory has one owner, the renderer's provider

What changed, in order (each its own commit, each checked before the next):

1. The renderer's copies read their source words from the provider's 16-bit layers (mask bit included), not the image (`rvram_copy`).
2. Provider: `pc_tex_read` copies whole layer runs; `pc_tex_reset` and `pc_tex_feed_cells` (a reset store given an image as its non-zero 64 x 16 cells, each fed as an upload).
3. A state or a rewind mark holds the texture memory as the provider's layers give it (`pc_hwc_texmem_view`), and a restore rebuilds the renderer's store from the state's cells
   (`pc_hwc_resync_texmem`); the renderer is no longer started from, or resynced from, the game's array. The read windows load from the state's image.
   Photo mode's camera steps (found by bisect, 2026-12-04: render 10-11 ms before `6271a1f38`, 17 after, 19-20 on main): each step replays the held frame between two rewinds, and the eager layers made
   the rewind's whole-store rebuild and every replayed write cost three decodings of their words. The fix keeps the layers exact and writes less: `pc_tex_feed_cells_over` feeds an eager store only the
   cells that differ from the image its layers equal; a whole-image resync from the renderer's own VRAM writes nothing; `rvram_put` and `rvram_copy` return when the rectangle already holds the
   words (no version moves); the rows of a copy come from one kept buffer. `tex_provider_test` proves the cells-over layers equal the rebuild's; `photo_pace_smoke` holds the pictures a second.
4. The game's reads of the drawn frame (`pc_vram_transfer` read, fenced: TITLE's and MENU5's StoreImage, the HUD draw's `image_store`, the text box's) take the capture's reply rows
   (`pc_hwc_frame_read`); `pc_rq_readback_apply` and `pc_hwc_fence_sync` are gone. That the reply is what the array gave is by construction (the old path copied the same reply's rows into the
   array and read them out again); checked by `build_compare` against main below.
5. The null renderer keeps the texture memory without a GPU (`pc_hw_store`: upload, fill, copy and resync apply to the provider and its image, `pc_hw_init` runs, no draws), so every mode has
   an owner; reads that no window serves ask it (`pc_hwc_texmem_read`, a request). Then the array itself went: transfers, fills and the MoveImage walk no longer write it (the walk keeps
   the drawn-mask bookkeeping and the windows; a copy into a window reads the window back from the provider after the renderer applied it, none in the routes), `vcheck`
   (`ROOD_VRAM_STREAM_CHECK`, a shadow of the array against the stream) and the windows' array check (`ROOD_VRAM_WINDOW_CHECK`) are deleted with it, the oracle's digest and the state view
   come from the provider (the digest leaves out the cells a primitive drew in and, new, the cells a frame read brought into the texture memory: `vram_readback`, saved state, cleared by a
   transfer that covers a cell whole, carried by copies), the display's pixels (a checkpoint's `loading.ppm`) read a row at a time, the presenter's native image (movie frames) is the
   game-side copy of the renderer's, the engine reload carries the texture memory as an image (`texmem` in the carry store) and feeds it back, and the photo mode's mark restore feeds
   the renderer's texture memory from the mark (`pc_hwc_texmem_feed`; its sampled-copy resync is from the renderer's own VRAM now). A screenshot or checkpoint capture is a view (mode 3): the renderer's
   texture memory does not take it (it did, and the array digest did not see it). `ROOD_VRAM_RENDERER=native` (the renderer sampling the game's array) is gone.

Measured: `ps1_address_lint` `vram_pointer` 9 to 0, `vram_readback` 16 to 10 (`renderer_symbol` 17 unchanged, `vram_reader` 0).

Proof (Linux 64-bit, Vulkan headless, against main's binary): `build_compare --states` (null renderer) title, map, data, main menu, storage, setup, loot, items, fights 48,10 and 40,3: every state
equal, images (the stream's uploads) equal; `--menus title,map,mainmenu,data,storage,loot,setup --present` 0 frames differ in all; the fight lane with `opacity_2d 0` 0 of 80 frames differ, casts and drops equal;
`paired_frames` 0 regions drifted; snapshot_equivalence (all four checkpoints), snapshot_resume_smoke, engine_rewind_smoke, engine_reload_smoke, engine_reload_render_smoke, photo_engine_reload_smoke, photo_foundation_smoke,
photo_mode_smoke, photo_full_room_smoke, photo_savepoint_smoke, photo_pose_smoke, photo_firstmove_smoke, tex_resources_smoke, button_roles_symbols_smoke, menu_list_end_fade_smoke, hw_calls_smoke, player_state_smoke,
cutscene_player_smoke, ui_text_smoke, vk_validation_menu_smoke pass. While the array was still kept, a compare of every read the provider served against it (title, map, data, main menu, storage, setup, loot, the fight rooms; null
renderer and hardware) found 0 differ; and the first version of the digest from the provider failed photo_foundation_smoke twice, both real: captures wrote the renderer's texture memory, and a photo mark's restore did not feed it.
Not exercised: the `opacity_2d 0` text-box read in a fight (no box closed in the 20 s run).

Left. The renderer's own image (`gpu_hw.c` `rvram`, 1 MB) is still there: the provider's image-mode readers (`ui_text`, `ui_upscale`, `button_prompts`, `emissive`, `screen_owner`, the RPC's prompt tools) read `view.image`,
and `hw_calls.c` makes a game-side copy of it for them. Taking it out means those readers go through the provider's layers (`pc_tex_read`, `pc_tex_texel`) or the converter's baked data: K9 proper.
