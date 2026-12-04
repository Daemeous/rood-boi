# Level material authoring workflow investigation — 2026-12-04

Investigation and proposed experiment only. No tool, renderer, level, material assignment or game data was changed. No game/studio session, build or test was run.

The recommended first step is **author one real room live**, using the existing picker, room/group assignments and external painter bridge. Reuse TextureCan sets by surface type, with independent scale and masks. Evaluate whether a room-focused layer workspace is useful before building an offline room loader for rood-studio.

The [TextureCan survey](2026-12-04-texturecan-materials.md) and [manifest](../../assets/materials/texturecan-manifest.json) contain the licence evidence, 56 verified asset pages and the proposed detail design. Level candidates there number 26. “Verified” refers to public HTML pages and published download links, not archive contents or rendered results.

## What a level is in this checkout

### Rooms, zones and texture ownership

A zone is not one mesh with an independent material set per room. `pc/tools/fixture_lib.py:137` reads `MAP/ZONE%03d.ZND`, its MPD room list and texture section offset. `zone_vram` decodes the zone's TIM pack into VRAM (`pc/tools/fixture_lib.py:149`). The runtime room catalogue likewise follows ZND room records to MPD data (`pc/src/room_catalog.c:148`). This establishes a **zone texture pool shared by room geometry**, not a per-room atlas assumed by a modern asset pipeline.

MPD room geometry is decoded into meshes of groups. One distinct geometry block can be instanced by several groups (`pc/src/room_native.c:188`, `pc/src/room_native.c:256`). Each polygon carries its texture page and CLUT (`pc/src/room_native.c:240`). Native room draws follow the same visibility and ordering decisions as the game's builder, with opaque and semi-transparent handling separated (`pc/src/room_native.c:1`). Texture coordinates point at rectangles of these shared pages; many different polygons and groups can reuse the same rectangle.

The sampled colour path supports 4-bit and 8-bit indexed textures, not only 8-bit indices. It fetches a page index then a palette entry (`pc/shaders/vulkan/tex_pages.glsl:6`), with the equivalent offline decoder in `pc/tools/fixture_lib.py:177`. All proposed material work retains this nearest-sampled colour path and its palette.

A material texture key hashes the UV box's indices and extents; it is independent of the room and VRAM destination (`pc/docs/Materials.md:11`). Thus content-identical uses can share material identity across rooms and zones. This is reuse of content, not proof that every zone physically shares one texture allocation. Same page address is not durable identity; different box extents can also produce different keys for overlapping portions of the same art.

Three different sharing issues must be distinguished:

1. **Same texture, different rooms:** a global texture/palette assignment may affect all of them. Use room scope until reuse is intentional.
2. **Same texture, different surfaces in a room:** a damp wall and a dry prop can share pixels. Use object/group assignments and variants to keep their response independent.
3. **Same texel, repeated on polygons within one group:** a texture-space map changes all those occurrences. A group split alone cannot paint just one occurrence; polygon-level ownership or a projected local modifier is required.

The current maps are exact box-sized 8-bit planes (`pc/docs/Materials.md:26`). They describe roughness, metal and height independently of colour. Maps can be global by key or object-specific under `<key>/@<object>/`, with user/shipped/baked precedence. Group and polygon selectors use byte offsets in room geometry and require room scope; model selectors use content keys (`pc/docs/Materials.md:899`). Object entries win over texture and palette entries on their polygons, through Vulkan variant records and cell atlases (`pc/docs/Materials.md:910`, `pc/shaders/vulkan/native_frag.glsl:75`).

Palette-level assignment is a powerful broad starting point, but a palette is not a semantic material. The documented Keep example has 218 wall boxes and 49 floor boxes grouped by palettes; the same docs warn to scope assignments because palettes can be reused (`pc/docs/Materials.md:125`). A special texture entry can override a palette default, as the printed council-table pages illustrate (`pc/docs/Materials.md:152`). Do not turn an entire shared palette to stone without inspecting props and small exceptions.

### Animation and coordinate stability

Room effects can advance atlas frames or scroll UVs by rewriting the polygon data. The native path models known effects as base UVs plus draw offsets and follows other rewrites as a fallback (`pc/src/room_native.c:319`). Existing texture-space planes move with the sampled texel. A future object/world-space detail pattern may remain fixed while the painted pattern scrolls; that relationship must be an explicit choice for each animated surface.

Palette animation is already tracked through per-room CLUT variants (`pc/docs/Materials.md:181`). A material should not change when a palette flashes. UV-frame changes and palette animation are different problems: changing source texels can change texture keys even if the page stays fixed.

Stable triplanar coordinates are also not free. Room native code explicitly avoids reconstructing group placement from rounded camera-composed transforms because that produces motion and seams (`pc/src/room_native.c:589`). Future detail coordinates must use the exact group/world placement or a deliberately frozen room frame. Do not derive the tiling anchor from camera-space positions each frame. Doors and moving props should use object coordinates where world anchoring would slide.

## Existing authoring routes

| Route | What exists | Limits and implication |
| --- | --- | --- |
| Live Details / Materials panels | Pick texture/object, assign a preset to its texture or whole object, edit scalar response and relief, save/revert user entries; 2D channel painting. `pc/docs/Materials.md:1258`. | Suitable for first room work today. This is channel painting on the texture canvas, not the standalone studio's 3D mask brush. Verify the selected object/map scope before painting shared art. |
| Room survey | `material survey` provides texture/palette coverage, facing and object cells; `material_survey.py` captures four views in its own isolated game. `pc/docs/Materials.md:411`. | Coverage prioritizes work; it does not classify material reliably. Survey includes characters/props, not only static walls. View-dependent coverage cannot prove complete room coverage. |
| External painter round trip | `paint_roundtrip.py export/paint room`, PhotoCraft/Aseprite channel editing or mesh painting, live map bridge and saved import. `pc/tools/paint_roundtrip.py:2`, `pc/docs/Materials.md:1065`. | Existing room workflow, though it exposes channels rather than one mask+material stack. Keep all exported game references local. |
| Geometry-derived room bake | `room_blender.py` exports, bakes cover/wear/cavity, derives height/roughness and makes comparison shots. `pc/docs/Materials.md:921`. | Useful for geometry-related relief. It is not a TextureCan importer or the main proposed authoring UI. Source comments warn of view/capture omissions. |
| rood-studio model layers | Standalone summoned-model stacks, mask and attribute painting, presets, undo and bake. `pc/docs/Model_Studio.md:97`. | No verified whole-room/MPD scene mode. Room props that are summonable models can use it independently. |
| In-game Studio window | Summoned model's layer panel and model inspection. `pc/docs/Model_Studio.md:101`, `pc/docs/Model_Studio.md:140`. | Does not currently provide the standalone painting/fill/views. It is not the live room's material painting workspace. |

### Live room assignment and painting

The existing live loop is already close to what level work needs:

1. Visit the room with dev tools enabled. Inspect it from the game camera and a free camera, keeping a local baseline.
2. Use **Textures in this room** and the picker to identify a wall, floor, door or prop by key, palette, box and group/polygon. `material survey` reports per-texture share and facing, and `material pick` reports its object (`pc/docs/Materials.md:452`, `pc/docs/Materials.md:1280`).
3. Assign a broad room-scoped preset only where the palette really represents one surface. Give exceptional props or wet areas a texture/group/polygon-specific assignment. `material new` accepts the current pick and preset, applies object fields and installs a pending entry (`pc/src/material_editor.cpp:1434`). Master-instance assignment can also target groups or polygons (`pc/docs/Materials.md:907`).
4. For a partly metal wooden door, mask iron studs and straps separately from planks. The existing Details canvas paints channel PNGs; for more complex masks export the room to a painter and edit its channel groups. A future room-layer tool should let one mask drive several channels at once.
5. Preview changes live, then save both the map data and its material assignment. Entry `material save` and an external painter's document save are distinct operations; an in-memory preview does not establish durable map installation. Reopen/revisit later to verify persistence.

The RPC bridge supports `material map_set {key, object, channel, w, h, data}` in memory and `map_clear` to remove the preview (`pc/src/material_editor.cpp:1395`). It validates known live channels; this is not a general arbitrary normal/detail-image upload API (`pc/src/materials.cpp:50`). Use the existing painter import for normal handling. `material texture` requires the texture to be in view (`pc/src/material_editor.cpp:1418`), so automation must not assume an unseen surface can be exported from an arbitrary camera.

### External painter workflow: useful now, with scope caveats

The current room export can connect to a running game's RPC socket using `--game` or launch its own scratch game (`pc/tools/paint_roundtrip.py:507`). For room targets it captures `scene_dump`, groups, texture uses and current textures (`pc/tools/paint_roundtrip.py:554`). The export then calls `split_shared(..., always=True)` for rooms (`pc/tools/paint_roundtrip.py:595`).

That split matters: each group gets its own copy of a shared texture in the painter. `room_blender.py:123` labels those copies `<key>@g<offset>`; the metadata keeps the original texture key and group offset. Exporting an already shared source without this split would let the last imported map win for every surface using it. The geometry bake splits only sources used by multiple groups; the painter route requests group ownership for every mapped group.

The package's base colour is locked/reference-only. Imports accept changed material maps and ignore base-colour edits (`pc/docs/Materials.md:1071`). Outputs are applied per object, leaving unpainted seed channels unchanged. Higher-resolution painting is averaged down to the source texture dimensions and normals renormalized (`pc/docs/Materials.md:1059`). Consequently pasting a 1K normal image into that route will **not** create 1K runtime detail within a PS1 texel.

Explicit user-painted normal planes replace height-derived slopes; the game accepts those normal planes only from the user layer (`pc/src/emissive.cpp:1941`). The import also preserves AO for other tools, but runtime does not read that AO map (`pc/docs/Materials.md:1088`). These are important boundaries for a TextureCan converter: normal import is possible, external AO is not a ready-made level shading channel, and height still governs the existing per-texel relief/cavity path.

PhotoCraft can author channel groups with masks, fill layers and blend modes, and its bridge sends changed groups to the game (`pc/docs/Painting_Guide.md:369`). Aseprite has a Material-swatch layer that can set several channel values together (`pc/docs/Painting_Guide.md:227`). These are usable alternatives while a room mask-stack UI remains unimplemented.

The texel link needs a separate room investigation. The Aseprite bridge can translate a room sprite's pixel to texture coordinates, but calls **`studio locate`** (`pc/tools/paint_live.py:264`). The documented inverse projection and overlay operate on captured posed model triangles in the studio (`pc/docs/Model_Studio.md:144`). That does not establish a room-wide, occlusion-correct locator in the live editor. PhotoCraft explicitly has no texel locator (`pc/docs/Painting_Guide.md:415`). Reuse the pure clipping/picking mathematics, but verify room capture, selected-group identity, hidden surfaces and shared-texel highlighting before advertising room 3D painting.

### What “offline room studio” would require

The current **Open in Studio** commands resolve a selected character, enemy, weapon or prop to a summonable model file by content key. They do not load an MPD room as a model (`pc/docs/Model_Studio.md:26`). Standalone rood-studio decodes models from the disc, not a live room simulation (`pc/docs/Model_Studio.md:180`). A decorative room object that is a model can be treated there; the wall containing it cannot simply inherit that workflow.

The layer evaluator itself is reusable: masks and attributes are pure data/math (`pc/src/material_stack.h:1`), with effective masks and blending in `pc/src/material_stack.cpp:37`. However its current `Stack` identity is model/palette and its pages refer to that model (`pc/src/material_stack.h:58`, `pc/src/material_stack.h:69`). The UI/autoload also follows the summoned model (`pc/src/studio_layers.cpp:860`). A room mode needs explicit room/group/polygon ownership; substituting a fabricated model key would hide scope problems.

Two plausible offline routes:

- **Room snapshot workspace:** capture a local room package from the game, including geometry, group/polygon ids, UV boxes, texture/palette identities, variant assignments, seed maps and relevant lighting. Open it in a room-oriented studio mode. This reuses actual runtime decoding and establishes a reference picture. It must state incomplete visibility and support merging additional views without overwriting authored maps.
- **Native MPD/ZND loader:** decode the complete room and zone textures independently, reconstruct group visibility, effects, props and lighting. Better eventual coverage and repeatability, but substantially more parity work; it cannot be claimed complete just because meshes render.

If an offline workspace is justified, start with a snapshot. Add a generic “surface scope” to the shared layer engine and keep the room editor's selection context. Store assignments in the same runtime catalog format and bake per-object maps. Reopen the same package without recapturing copyrighted game pixels into git. The original design chose the studio to match the game's lighting (`pc/docs/plans/2026-11-29-material-layers-design.md:137`); an offline room mode has to preserve that benefit rather than display materials under unrelated preview lighting.

## Proposed level material layers and reusable detail sets

Keep two separate pieces of data:

- **Surface library:** material response and optional CC0 detail source, independent of any room/model. Examples: fine iron 494/454, wood 535/488, stone 240/253, leather 455, cloth 396, moss 182.
- **Assignment/layers:** the region covered, object/room/palette identity, mask, local scale/orientation, wetness/wear and overrides. These are authored using the game's own art as local reference.

A stone golem and catacomb wall can share the same derived 240 pore tile and base roughness statistics. Their normals need different projection frames and amplitudes. A weapon haft and wine-cellar barrel can share 535 grain, but the grain direction follows each object; a barrel's plank seams come from its painted art, not the pine texture. An iron guard and a level grate can share a pit tile without making the gap between bars metal or cutting new holes.

For level-layer UX, the proposed stack is: locked current/base response, stone or wood material region, a clipped metal/fittings region where needed, then optional wetness/wear modifiers. A stone layer sets M 0 and roughness; a wetness mask reduces roughness locally; a rust layer sets M 0 and raises roughness over painted corrosion. Keep all masks nearest at source texel resolution. Choose a material before adjusting its optional microdetail, and use the same preset picker as model layers.

A future identity sketch (illustrative, not accepted by today's stack parser):

```json
{
  "format": 3,
  "target": {
    "kind": "room_surface",
    "room": [29, 3],
    "groups": [1234],
    "texture_key": "<captured 10-hex key>",
    "palette_key": "<captured palette key>"
  },
  "layers": [
    {
      "name": "Stone",
      "preset": "tc_stone_pores",
      "mask": "stone-mask.png",
      "detail": {
        "set": "tc240_pores_v1",
        "projection": "room_triplanar",
        "anchor": "room_origin",
        "tile_game_units": 128,
        "normal_strength": 0.04,
        "roughness_amplitude": 0.03
      }
    }
  ]
}
```

1234 is an example offset, not a discovered group; real offsets and keys must come from the pick/export. Schema version, room coordinate convention, units, mask ownership and overlapping detail rules require design before implementation. Keep the runtime assignment separate from this authoring record, using existing room scope and group/polygon matching rather than expanding a global texture entry.

The runtime currently reads source-texel planes and has no tiled detail binding (`pc/shaders/vulkan/material.glsl:26`). A detail-set reference must survive layer evaluation into either a uniform object-variant binding or a per-source-texel id/coverage sidecar; scalar PNGs cannot preserve it. Detail tiles and generated GPU packs belong in the external TextureCan cache, shared across weapons and rooms. Game masks and snapshots remain local authoring data. Neither images nor private game art belong in the manifest.

Use the same conversion version, verified normal convention and response semantics everywhere. Local assignments can override scale/orientation and wetness without duplicating a 1K source ZIP. Cache misses fall back to base values. Keep every strength, scale, fade, crop, wetness value and resident budget in JSON. No TextureCan albedo or AO should be multiplied over the game's colour.

## Decisions and open questions

| Decision | Why it matters / recommendation |
| --- | --- |
| Live editor or offline studio as the main room workspace? | Start live, because it supplies actual lighting, effects and selection. Try one room before funding an MPD loader. |
| Default authoring scope: room, group, polygon or shared texture? | Start room+group+texture. Allow palette defaults only after inspecting exceptions. Offer an explicit “share across rooms” operation. |
| What happens to overlapping/mirrored texels within a group? | Show every affected occurrence. Decide whether polygon-specific overrides justify duplicated maps; do not imply a per-face brush can escape UV sharing without new storage. |
| Are group byte offsets stable across asset revisions? | They are runtime identities for the current data. Record a room/geometry signature and refuse mismatched imports; define a rebind workflow rather than silently applying stale offsets. |
| Can two rooms with the same texture key and `@g<offset>` overwrite one map folder? | Existing group map filenames omit room coordinates; room scope protects entries, not necessarily shared filesystem names. Audit collision cases before a multi-room authoring rollout; a future namespace may need room identity or a stable assignment id. |
| Which broad presets are inherited live versus copied when applied? | Current studio Apply preset copies values. Preserve painted work, version source provenance, and make any bulk reapply explicit. |
| Do room stacks snapshot the base or follow later library updates? | Prefer a fixed base snapshot and explicit refresh, as model layers do, so a bake cannot become its own input. |
| Does detail follow scrolling UVs or stay fixed to geometry? | Stone usually stays fixed; animated effects may need a different choice. Define this in assignment data. |
| How is scale defined across game/model/room exports? | Record units, projection frame and orientation. The existing glTF room exporter uses 1 unit = 512 game units (`pc/docs/Materials.md:930`). A fixed pixel-to-metre assumption would be wrong. |
| How should wetness interact with existing “wet stone” response? | Use separate scalar roughness and optional normal strength overrides; avoid a second glossy layer applied everywhere. Transmission/refraction is a separate feature. |
| What does the room texel link highlight? | All occurrences, the selected group, or only visible occurrences? Provide visible/hidden distinction and preserve the selected room/object id in every RPC. |
| What complete-room capture is sufficient? | Decide how camera-cull groups, cutaways, doors, animated frames and palette variants are enumerated and merged. Current view exports do not prove complete MPD coverage. |
| What must show in reflections, probes and other renderers? | Native Vulkan variants are the first target. Set explicit fallback expectations for packet/GL and secondary ray-hit detail; G-buffer detail alone is not whole-renderer parity. |
| Which derived maps can ever ship? | This proposal ships manifest and numeric presets only. Keep masks/exports and derived tiles out of git; decide release fetching and any publication checker changes separately. |

## Recommended first experiment, when implementation work is authorized

Choose **The Keep, zone 29 room 3**. It already has documented rough-stone walls, flagstone floor, a glyph tile and wood doors with metal fittings (`pc/docs/Materials.md:164`). This makes it useful for both broad material response and shared-texel exceptions. The documentation reports high coverage there, but that is historical repository evidence; no current capture was taken here.

1. **Capture and ownership audit.** Use a scratch user catalog/maps root and the live game's RPC, not the real user's authored maps. Record game-camera and three additional views, survey shares, texture keys, palette identities, group/polygon offsets and the room geometry signature. Inspect the same texture in at least two groups. Enumerate what the capture misses before judging coverage.
2. **Scalar-only pass.** Inspect the selected archives for 240 (rock), 350 (limestone), 535 (wood) and 454 (iron), using 1K downloads and an external cache. Compute statistics. Apply proposed values only to reviewed wall/floor/door regions, keeping the existing masks and authored relief. Do not import a new rock-block, tile or plank layout.
3. **Live mask authoring trial.** Start with Details assignments and the existing room PhotoCraft/Aseprite export. Create one wet patch on a stone group and isolate iron fittings from wood. Confirm which other surfaces change. Save, leave/re-enter and reload to establish that assignments and maps persist. Evaluate whether channel editing is cumbersome enough to justify a shared room-layer workspace.
4. **Shared-source comparison.** Use the same 535 source definition on a weapon haft and cellar/door wood, and 240 on a stone creature and room wall. Keep separate scale/orientation. This demonstrates reuse without assuming the original textures match.
5. **Optional detail prototype, only after scalar review.** Add 256² fine-pore detail from 240 on one wall group, strength about .04 and roughness modulation .03, behind an off-by-default JSON binding. Keep the neighbouring use of the same source texture unchanged. Anchor it to stable room coordinates; fade it by projected footprint. No brick seams, albedo, extra AO or geometry displacement.
6. **Visual acceptance.** Compare baseline, scalar-only and detail-enabled views at game resolution and close-up, then move the camera past the surface and a group seam. Inspect normals/roughness/material ids. Look for sparkle, projection sliding, repeating blocks, darkened painted art, unintended shared-surface changes and different lighting between studio and live play. Zero-strength/disabled/missing-cache paths must return to the scalar picture. These are future observations to collect, not tests run here.
7. **Choose the next tool investment.** If live selection plus an external painter is enough, improve presets and scope visibility. If masks need repeated channel work, prototype the room-scoped layer engine in the live editor. If offline isolation is essential, capture a room snapshot and build a room workspace around that; defer full native MPD/ZND loading until snapshot parity is established.

Keep snapshots, references, extracted TextureCan sources, receipts and derived maps outside git. A later numeric preset diff should include measured source statistics and visual evidence before expanding beyond this room.

## What remains unverified

No live room/studio/RPC behaviour was exercised. The actual visible geometry and texture coverage of 29/3, group-offset stability, cross-room `@g` map collisions, complete animation coverage, room-wide texel locator behaviour and current visual/performance results remain open. The standalone studio has no documented whole-room workflow in the inspected code/docs; absence of a documented path is not proof that no experimental code exists elsewhere.

TextureCan ZIP payloads, per-asset normal formats, physical scales and measured statistics remain unverified; public pages and published links are the evidence collected. Automated downloading permission, robots directives and numeric site rate limits were not verified. No build, test, game launch, export, download cache creation or implementation was performed.

