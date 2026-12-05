# Material detail on actors (characters and enemies)

Status: BUILT for the golems, Dullahan and Nightstalker (humanoid `plate_*` bindings), 2026-12-04. Extends `pc/docs/plans/2026-12-04-material-detail.md` (weapons) to skinned models. Nothing here changes a game colour or palette, uses a TextureCan colour or AO map, or touches any light, lantern, candle, emissive or glow intensity.

## Choosing the models by data

The survey decodes every enemy and character file with the studio's own native loader (`pc/src/native_model`), places each triangle in the model's bind pose and samples its texture texels over the triangle's texture coordinates. Per model it measures:

- surface area per palette colour (and the texel count under it, so area per texel: a high number is a stretched texture, which is where a detail map gains most);
- planarity: triangles joined across shared corners when their normals are within 20 degrees; a group of at least 1 percent of the model whose mean spread is under 22 degrees is a "plate". Rigid = every corner of the triangle is on one bone, seam = corners on two or more bones;
- colour fit: metal-fit is a low-saturation neutral or blue-grey (saturation under 0.22), stone-fit a low-saturation grey-brown (hue 15 to 75 degrees, saturation under 0.38, value 0.12 to 0.75).

The picks, in the order they were bound (numbers are shares of surface area; areas in a_pos units, area per texel too):

| model (studio enemy id) | bones | plate share (rigid) | seam share | colour-fit | area per texel |
| --- | --- | --- | --- | --- | --- |
| Iron Golem (129; character 100 is the same mesh) | 30 | 0.38 (0.38) | 0.15 | metal 0.49, in plates 0.24 | 96 |
| Damascus Golem (131; character 101) | 30 | 0.36 (0.36) | 0.19 | low-saturation dark 0.76 | 101 |
| Golem (127; character 55) | 30 | 0.36 (0.36) | 0.19 | stone 0.36, in plates 0.17 | 88 to 102 |
| Dullahan (109; character 52) | 28 | 0.36 (0.36) | 0.07 | metal 0.31, in plates 0.10 | 27 |
| Nightstalker (111; character 95) | 28 | 0.36 (0.36) | 0.07 | metal 0.12 | 19 to 28 |
| Mimic (56) | 20 | 0.77 (0.76) | 0.01 | metal 0.27 | 39 |
| Dark Eye (72) | 7 | 0.37 (0.37) | 0.01 | metal 0.41 | 30 |

The Crusaders (252, 113: one mesh, two palettes) have a plate share of 0.20, metal-fit 0.02 and fine texels (8 to 15 per texel): next, not now. The Gargoyle (50) has stone-fit 0.43 but 78 percent of its area in seam triangles: it needs the bind-pose frame below and comes after it is proven on others.

## The seam problem, and the decision

`a_pos` is the vertex in its own bone's frame, and a triangle's corners are often in different bones. In the survey, 7 to 20 percent of the area of the humanoid and golem models, and 50 to 90 percent of the others, is in such triangles. An object-local projection through `a_pos` is wrong across a seam: the interpolated coordinate jumps by a bone length (tens to hundreds of units) inside one triangle, so the footprint test fades the detail out there, and where it does not the pattern is torn.

**Decision: one object frame per actor, the bind pose.** In the armature's zero pose every bone transform is a pure translation (the chain of parent lengths along the bone axis), so a vertex's place in the bind frame is `a_pos + origin[bone]`. A mesh carries the table of bone origins (`render_mesh_rest`, 64 bones at most, set when a model is built); the draw puts one vec4 for each bone after the palette in the bones buffer and the vertex stage adds it (`g_local`, `native.vert`; the fragment stage is unchanged). Only a detail-active draw of a mesh with a bind pose does anything different: the buffer grows by 16 bytes a bone and a number in the detail uniform tells the shader where it starts. Detail off, no bindings or no bind pose take the old path: frame equal to main.

What this gives:

- continuous across the seams (all corners share one frame), stable under any animation (the coordinate is per vertex, like a texture coordinate: the pattern rides the skin and stretches with it, it does not swim);
- the projection plane per triangle still follows the dominant axis of the local geometric normal (derivatives of the bind-frame position), so a plate facing any way gets a plane that is not edge-on;
- per-bone alignment is per region: a binding names the bind-pose axis its tile's long direction follows (`along`). The bind pose lies along +x (the bones' own axis) for the models surveyed, so limb plates take `along x` and masses (stone, moss) any. A different alignment for another region is another binding of the same set, chosen by the layer.

Units: bindings of `plate_*`, `rock` and `moss` are for humanoid-size parts (one tile spans 256 a_pos units), `golem_*` for the golems, whose bodies are about ten times larger (2560). `tile_units` is an artistic scale chosen so the tile texel is about two pixels at the studio's fitted view.

## Material without a material

A dielectric (stone, moss) has no specular and no metal in the baked maps, and the G-buffer's material target is all zero for such a texel, so a bent normal could not reach the lighting. Where a texel is bound and the detail is on, a texel with no material now takes roughness 1, specular 0, metal 0 and the bent normal; nothing is reflected, only the diffuse shading follows the relief. A texel that already has a material only has its roughness moved, as before. The step runs after every early-out (binding with no gain, no coverage, faded), so the off frame is unchanged.

## Regions as data

`pc/assets/materials/actor-materials.json`: per pick an enemy and layers; a layer is a rule over the colours of the texture as the studio draws them (hue, saturation, value, optional page boxes), a preset (`actor_plate_polished`, `actor_plate_cast`, `actor_plate_worn`, `actor_plate_dented`, `actor_stone`, `actor_moss`: roughness measured from the sets, metal at or below 0.4) and a binding. `pc/tools/actor_materials.py` builds the stack through the studio's layer RPC, bakes it flat (one roughness and metal value per layer, no texture brightness in a map) with the detail planes, and ships the maps keyed like the weapons': `<texture key>/@m<model key>-c<palette key>/`.

## Proof

`pc/tests/actor_detail_smoke.py` runs on an original stand-in, a skinned figure of plate-like and stone-like parts made in `pc/tests/actor_standin.py` (the studio serves it from `ROOD_STUDIO_MODELS` in place of a catalog character; the game's models are never in a test image): detail off is pixel-identical to the same stack without a binding, to strength 0 and to a cache with no tile; detail on changes only the bound masks; the plates with seam triangles show the detail as fully as the one-bone ones.

## Where it applies (scope)

The material-less promotion (a bound dielectric texel takes roughness 1, specular 0, metal 0 and the bent normal) runs only for a texel that has a binding and coverage, and only in a draw whose mesh has a bind pose (`u.detail.w > 0`: an actor drawn by the studio). Every other draw (weapons, rooms, other actors without bindings) takes main's path: with the detail on, a texel with no binding, or any texel of a draw with no bind pose, is unchanged. The smoke checks that no changed pixel falls outside the bound masks.

## Picks and regression cases

| pick | enemy | layers (binding) |
| --- | --- | --- |
| iron_golem | 129 | cast, polished, dented (`golem_*`) |
| damascus_golem | 131 | polished, worn (`golem_*`) |
| stone_golem | 127 | stone, moss (`golem_rock`, `golem_moss`) |
| dullahan | 109 | cast, polished, worn (`plate_*`) |
| nightstalker | 111 | cast, polished (`plate_*`; the worn rule reaches 0.3 percent of its texels, so it has none) |

Mimic (56) and Dark Eye (72) are `regression` picks in `actor-materials.json`: never shipped, stacked in the smoke on the studio's own model to check that a model with no seams shows the detail inside its bound mask and nowhere else (counts only, no picture is kept).

## Next

The Crusaders (252, 113) and the Gargoyle (50), once the bind-pose frame has run on these. The game's own (in-game) actors need the same bone origins from the game's armatures (`actor_native.c` builds meshes from guest memory; the code is in but not yet exercised in a running game): until then the detail shows in the studio and standalone only. The shipped actor maps have no palette key in their folder name (`@m<model>`), so any palette of the model finds them.
