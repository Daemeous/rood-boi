# Material detail from TextureCan maps - design

Status: DESIGN, 2026-12-04, with the build following in the same branch. Implements the "Optional tiled detail design" of `pc/docs/plans/2026-12-04-texturecan-materials.md`, weapons first. Nothing here changes the game's albedo or palette, uses a TextureCan colour or AO map, or touches any light, lantern, candle, emissive or glow intensity.

## Decisions

1. **Detail = a normal and a roughness modulation, nothing else.** A derived 256x256 repeat tile per TextureCan set holds the normal's X and Y and a roughness offset centred on 0. It composes onto the game's own material (the baked scalar maps and the relief) in the G-buffer step of the native Vulkan draw. Metal, specular, albedo, emissive and the lights are not read or written by it.
2. **Everything is nearest.** The tile is read with `texelFetch` (no filtering, no mips). Shimmer is fought by fading the detail out by the screen footprint of a tile texel (derivatives), as the relief already does (`pc/shaders/vulkan/material.glsl:68`), plus a distance envelope; never by blurring.
3. **Who owns a texel is baked, not guessed.** A baked scalar stack forgets which preset made which texel, so the layer stack carries a binding and the bake writes two more planes beside roughness/metal: `detail` (the binding id, 0 none) and `detail_cover` (its coverage, 0..255). They are ordinary map channels (`pc/src/materials.cpp:50`), at the source texture's box size, and travel through the slot map and the variants' map as planes 7 and 8 (`pc/src/emissive.h:51`, `pc/src/emissive.cpp:1928`, `:2698`).
4. **A layer binds a detail by name, through its preset.** `paint-presets.json` presets gain `"detail_binding": "<binding name>"`; applying the preset copies the name into the layer (`pc/src/studio_layers.cpp:1976`); the stack file stores it (`pc/src/material_stack_io.cpp`). The bindings (which TextureCan set, strength, roughness amplitude, scale, projection, direction) are data in `pc/assets/materials/material-detail.json`, user overlay `material-detail.json` beside the user's presets. The repository ships bindings and the derivation tool; the tiles live in the external cache.
5. **Projection for weapons: object-local, aligned.** The mesh vertex's model-space position (the vertex stage already has it as `a_pos`, `pc/shaders/vulkan/native.vert:12`) goes to the fragment stage as `v_local`. Per triangle the dominant axis of the local geometric normal picks the plane, and the tile's long direction runs along a binding-named axis (`along`). No bone matrix is needed in the fragment stage: the detail slope is carried into view space by the screen-derivative frame the relief already uses (`relief_normal`, `pc/shaders/vulkan/material.glsl:48`), with the local plane coordinates in place of the texture coordinates. A skinned actor's vertices carry bone-local `a_pos`, so characters get "region/bone-local" for free later (below).
6. **Strength is data and off is exact.** `material_detail` (a setting, default on; lighting key beside `relief_footprint`, `pc/src/lighting_quality.cpp:181`) switches the whole feature; per-binding `strength` and `roughness_amplitude` are multiplied by it and by the nearest-sampled coverage plane. Off, a cache miss (the tile is missing: the binding's strength is sent as 0), strength 0 and amplitude 0, and any texel with no binding all take the shader path of today (an early-out before any new read), so the frame is byte-identical to main (checked by `pc/tests/material_detail_smoke.py`).

## Data

### The derived tile (cache, never git)

`texturecan_import.py derive [--cache DIR] [IDS]` writes, next to a set's receipt, `<cache>/<id>/<resolution>/<payload sha>/derived/detail-v<VERSION>/tile.png` and `tile.json`:

- `tile.png`: 256x256, 8-bit RGB, **linear data**, each channel centred on 128 and scaled to use its 8 bits (measured: the polished metals' normal maps carry slopes of about 0.002, below one 8-bit normal step, so a plain `127.5 + 127.5 n` would round them all to flat; set 494's whole-tile slope rms is 0.0004 against a step of 0.008). R, G = the slope `n.xy / n.z` in GL (Y+) convention (a DirectX map has green inverted) as `128 + round(127 s / slope_scale)`; B = `128 + round(127 d / roughness_scale)` with `d` the roughness minus its mean, so the mean decoded modulation is 0. The scales are the 99.9th percentile of |s| and |d| (rarer texels clip). 16-bit normal maps are decoded at their full depth (`read_png16`, pure numpy: Pillow keeps only the high byte of a multichannel PNG16, which left 494 with 2 to 4 distinct levels).
- Downsample 1K to 256 by 4x4 averages: roughness linearly, normals as slopes `n.xy / n.z` (then renormalised), so a texel is a conservative, area-correct value and the fine variance is not aliased in (the offline "mip", chosen once; the runtime has no mips). The tile is the whole 1K map (the sets are seamless tiling textures); a `--crop x y size` flag exists for sets that are not, and is recorded.
- `tile.json`: conversion `version`, `slope_scale`, `roughness_scale`, `slope_rms` and `roughness_modulation_std` of the quantised tile (the runtime reads these to turn a binding's targets into gains), source `asset_id`, `payload_sha256`, resolution, `normal_convention` and its source, `decoded_bit_depth`, the roughness mean before centring, `std` of the modulation, the slope variance, and the residual mean after quantising. The conversion version is part of the path, so a changed conversion never reads an old tile.
- The runtime looks a set up as `<cache root>/<asset id>/*/*/derived/detail-v<VERSION>/tile.png` (cache root: `$ROOD_TEXTURECAN_CACHE`, else `$XDG_CACHE_HOME/rood-boi/texturecan`, the importer's rule, `pc/tools/texturecan_import.py:default_cache`). The cache path is never written into the repository or a document.

### The bindings (`pc/assets/materials/material-detail.json`)

```
{ "format": 1,
  "defaults": { "enabled": true, "fade_start": 0.5, "fade_end": 1.0,       // tile texels per pixel
                "distance_near": 0, "distance_far": 0,                      // GTE view units; 0: no envelope
                "strength": 1.0, "roughness": 1.0 },                        // global multipliers
  "bindings": [ { "id": 1, "name": "hagane", "set": 494,
                  "slope_rms": 0.03, "roughness_std": 0.03, "max_gain": 100, "roughness_min": 0.05, "roughness_max": 0.9,
                  "tile_units": 512, "projection": "object_local", "along": "y", "rotate": 0 }, ... ] }
```

`id` (1..255) is what the baked `detail` plane stores: **ids are never renumbered or reused** (a bake made earlier keeps meaning the same binding); a binding whose `set` has no tile in the cache is still listed but is uploaded with strength 0. `tile_units`: the object-local distance one tile repeat spans (an artistic scale; not the set's physical size). Measured on the Arbalest at the studio's fitted view, 96 units put 4 tile texels in a pixel (all of it faded); 400 shows scratches and glints a pixel or two wide; 512 is the shipped value. `along`: the object axis (`x`, `y`, `z`) the tile's long direction (its V axis, scratches, grain) follows on faces that contain it; faces perpendicular to it use the other two. Defaults are the JSON `defaults`; the settings keys `material_detail`, `material_detail_strength`, `material_detail_roughness`, `material_detail_fade_start`, `material_detail_fade_end`, `material_detail_distance_near/far` override them live (sentinel -1 = "take the data's value"), through the lighting quality RPC and the dev-tools panel, and the studio's Layer properties gets a Detail combo.

**Strength is a target, not a multiplier.** `slope_rms` is the root-mean-square slope the detail has at full coverage, `roughness_std` the standard deviation of its roughness modulation; the runtime scales the tile by `target / tile rms` (capped at `max_gain`, so a set with no real variation is not turned into amplified noise), so strengths mean the same thing for every set (a measured 494 tile is 100 times flatter than 454). The global `strength` and `roughness` multipliers scale the targets.

First bindings (weapons, modest targets, from the sets present in the cache): `hagane` 494 (slope 0.03, roughness 0.03), `damascus` 494 (0.025 / 0.04), `iron` 454 (0.04 / 0.05), `bronze` 497 (0.03 / 0.04), `wood` 499 (0.03 / 0.04). `game_leather` -> 455 is not bound: 455 is not in the cache (24 sets are: 24 146 55 67 73 176 182 188 194 215 240 454 458 475 488 489 494 497 498 499 502 539 545 635); `game_silver` -> 269 likewise (269 is not imported). They are added when those ZIPs are.

### Stack, bake and renderer plumbing

- `mstack::Layer.detail` (a string, "" none). `Result` gains two planes, `detail` and `detail_cover`, computed by `evaluate_rect` after the attribute loop: walking the layers bottom to top, a visible layer with a binding and coverage `c = effective mask x opacity` takes the texel if `c >= cover` (the stronger wins; a tie goes to the higher layer), the binding is then that layer's and `cover = c`; a visible layer without a binding that sets roughness or metal, above, scales `cover` by `1 - c` (a plain oxide layer over a polished one removes the detail under it). No two detail frames are ever blended (the spec's rule); the existing attribute arithmetic is not touched.
- The bake writes `detail.png` and `detail_cover.png` (`pc/src/studio_layers.cpp:1747`) only where some binding is used; the catalog entry is unchanged. An older bake or shipped map set has no such files: the channel is blank (0), which is "no detail".
- `make_stamp` reads the two channels (the same box-size rule as roughness, `emissive.cpp:1932`) into cells 7 and 8; `PC_MATERIAL_PLANES` becomes 9, so every place that stacks planes (the slot map `emissive.h:54`, the variants' blocks `emissive.cpp:2675`, `vk_hw.c:273,503`, the tint row `emissive.glsl:121`) grows by two planes of 512 rows (image 8196 -> 9220 rows of 4096 bytes, +4 MiB).
- Vertex/geometry: `a_pos` -> `g_local` -> `v_local` (`native.vert`, `native.geom emit`, `native_frag.glsl` input location 12). Fragment (`native_frag.glsl:315`, after the relief): if `u.detail.x != 0` and the fetched plane gives a binding with strength or amplitude, compute the footprint and the faces' plane, sample the tile, then `bent = normalize(bent - detail_gradient)` and `material.r = clamp(material.r + amp x keep x cover x mod, min, max)`; the relief flag is set so the pack step stores `bent` where the texel had no relief. A descriptor set grows by two bindings: 11 the bindings' table (SSBO, 2 vec4 per binding) and 12 the tile atlas (RGBA8, 256 wide, 256 rows per set; `texelFetch` only). Both are dummy when the feature has nothing to show. The packet path (`pc/shaders/vulkan/hw_frag.glsl:175`) and OpenGL keep the scalar maps only, as the survey required.

### The fade rule

`f` = the longer side of the pixel's footprint in tile texels = `256 x max(length(dFdx(st)), length(dFdy(st)))` with `st` the tile coordinate (repeats). `keep = 1 - smoothstep(fade_start, fade_end, f)` (data 0.5 to 1.0), times `1 - smoothstep(distance_near, distance_far, view z)` when the envelope is set, times the grazing guard of the relief (`relief_keep`'s anisotropy limit, reused so a face edge-on to the view loses the detail with the relief). Normal and roughness both fade to zero, leaving the base response. The result is "what the game draws today" wherever the footprint is large, so the unresolved range never shows.

## Budget

- Tile: 256x256 RGB8 on disk (192 KiB), RGBA8 on the GPU (256 KiB). Bindings in use share their set's tile: weapons use five sets -> 1.25 MiB. The atlas is sized to the sets the table names (at most 32: 8 MiB).
- Planes: +4 MiB of slot-map image; the variants' map grows by 2/7 of its blocks (it already packs by shelf up to `VARIANT_MAX_ROWS`, `emissive.cpp:2538`).
- Per fragment, enabled: one binding fetch and one cover fetch for materialised texels (the existing material fetches are 5 to 7); for a bound texel one SSBO read, three derivatives already available, one tile fetch. Disabled or unbound: one uniform test.

## Fallbacks and what must not change

Off, `material_detail 0`, a missing cache or tile, strength and amplitude 0, no `detail` plane, the packet and OpenGL paths: the frame equals main's. Missing files never error, only log once. The scalar presets (`game_*` roughness) stay the permanent base.

## Proof

`pc/tests/material_detail_smoke.py`: (a) `material_detail 0` frame identical to the same scene on a stack with no binding; (b) a synthetic detail set in a temporary cache and a binding on a layer: the weapon's pixels change only inside the bound layer's mask (and a tiny halo of the relief's own neighbours is not allowed: the check is on the mask); (c) the same with the cache pointed at an empty directory is identical to off. `pc/tests/texturecan_import_test.py` covers `derive` on a synthetic set. Studio before/after images of weapons are kept out of git.

## What characters and rooms need next

- **Characters/enemies**: the same planes and bindings, bound per material region by a mask layer (`pc/docs/plans/2026-12-04-texturecan-materials.md`, "Characters and enemies"). `a_pos` is bone-local, so projection in the bone's frame (`rotate`, `along` per binding) is stable under skinning; what is new is a per-region choice of projection and `tile_units` in the model's units (costume scale differs from weapons), and cloth/leather/chain bindings (396/408/455/420...) which need the sets imported. Boundary seams between bones need a blend or a per-bone alignment decision; not designed here.
- **Rooms**: world/room-space triplanar for stone and plaster (`v_local` is the room mesh's position, i.e. world), a smooth blend by weight (rooms have large curved surfaces and the spec asks for each projection blended in its own frame before combining), per room-group bindings from the level materials workflow (`pc/docs/plans/2026-12-04-level-materials-workflow.md`), and the ray-hit paths (reflections, probes) which would need the same coordinates and set identity: G-buffer detail does not appear in secondary bounces.
- A larger tile (512) only after a close-up shows a need; more than 255 bindings or 32 sets would widen the id plane and the atlas.
