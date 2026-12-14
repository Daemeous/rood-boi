# Glows: the game's glowing sprites as light sources

The game draws its lamps, flames, the save point and many effects as additive translucent polygons. The
lighting paths (Vulkan ray tracing, probe GI, haze) turn them into small light sources: *glows*
(`emitter_pos` / `emitter_col` / `emitter_shape`, at most 32 per update). This page covers how glows are found,
how they are kept stable, smoothed and editable (`pc/src/glows.c`, `glow_overrides.h`).

Glows are tracked, not re-derived each frame. Clustering the glowing triangles of every update from scratch
makes the emitter count and positions jump with whatever texels pass under the sample points (the save point's
scrolling column, window panes that a cutscene brightens with lightning, embers that live a fraction of a
second), and an override or a selection has nothing stable to attach to. So every glow has an identity and is
smoothed over time.

## Design

`ptgi.c update_emitters()` collects the glowing triangles (room ones from the captured scene, effects and
objects from `gpu_hw.c`'s emissive list) and their colour from texture memory. Each carries its source
(`pc_glow_fragment.source`: origin << 28 | tag), and `pc_glows_update()` (`glows.c`) turns them into glows:

| Origin | Source tag | One glow per |
| --- | --- | --- |
| room | the room triangle (grouped once per capture) | room polygon group: polygons whose bounds come within 24 units (a fixture: the save point's column, caps and sigil); groups wider than 384 units split into 160-unit pieces in polygon order |
| particles | `effect_particles.c`: the node's sprite script, its table and the matrix it is attached to (`render_polygon.source`, passed through `render_emit_tag`) | compact system: the glow its triangles are nearest to (192 units), else a new one; *spread* system (its triangles span > 384 units in a frame: embers, sparkles): a fixed 512-unit (x, z) grid, one glow per cell |
| object | the instance's mesh handle (`render_emit_tag`) | as compact particles, 96 units |
| packet | texture page and CLUT (effects drawn as 2D items) | as compact particles, 96 units |
| baked | the estimate's index | estimate (`baked_estimate`, off by default) |

- **Identity**: each glow has an id (stable for the room visit; a new room capture starts over) and a
  persistent key, `origin:tag@x,y,z` (home position: a room group's fixed centre, a particle glow's first
  position, a cell's centre). Keys match exactly, else the same origin and tag nearest the key's home (96
  units), else the same origin there (mesh handles and particle tags may differ between runs).
- **Observation** per update: weighted centroid (a room group sits at its area-weighted centre, independent of
  its texels), mean colour, emitting size (0.15 x sqrt(area), 2-8), strength. Room triangles sample their
  texels on a 15-point barycentric grid, so a scrolling texture gives its mean rather than whatever passes under
  the corners.
- **Strength**: a glow's light is multiplied by the number of 96-unit pieces it spans (the save point's column:
  4; a cell of embers: the embers' clusters this frame, smoothed), and the traced glows together are capped at
  32 pieces. Overrides scale on top.
- **Smoothing** (per category, see below: fixtures and magic 0.15 s, effects 0.1 s; RPC `glows {smoothing}` sets
  all): exponential towards the observation in game time (vsyncs / 59.94, so stepping and pauses are
  deterministic): position, colour, size, strength. A jump of more than 192 units snaps (a respawned effect).
  Presence fades in with the smoothing and out three times slower (at least 0.3 s), so blinking sprites give a
  steady light; a glow with nothing drawn for 1 s (5 s for grid cells) and faded out is dropped; room groups
  stay for the visit.
- **Tracers**: up to 32 glows, the strongest (power x presence; glows traced last update count 1.5x, so two of
  similar strength do not trade places), passed in id order. Consumers: Vulkan `vk_rt.inc` (glow light and glow
  shadows), probe GI (`probe_gi.inc`, `vk_probes.inc`), haze.
- **Overrides** (`pc_glow_override`): bound to a glow id once per visit (by key; a line without a key binds by
  position, taking the glow's key), then applied by id: enabled, intensity, tint, size, reach, shape. Mute, solo
  and light-actor links (`pc_lights_glow_drive(key, ...)`) are by id/key too.

### Categories (fixtures, magic, transient effects)

Glows also come from attacks, spells, hit sparks and other short-lived battle effects, which cannot be tweaked
one at a time. Every glow has a category (`pc_glow_info.category`), from its source:

| Category | What | From |
| --- | --- | --- |
| fixture | candles, torches, lanterns, braziers, flames in room polygons | room polygon groups (not magic), baked estimates; a non-room glow that stayed (promoted) and is warm |
| magic | persistent magic glows: the save point | room groups with the save point's texture effect (type 2), or cool coloured; a promoted cool glow |
| effect | attacks, spells and ability effects, hit sparks, particles | particles, object meshes, packet effects; *promoted* to fixture/magic when seen 80% of at least 4 s (a fire's embers, a brazier's sprites), never when the particles are attached to a character's or effect's matrix (`PC_GLOW_ATTACHED`, `effect_particles.c` flags 0x20000: attacks and spells) |

- **Effects never cast shadows**: `pc_glow_casts` (bit i: traced emitter i may be shadowed; fixtures and magic
  glows when their category's *cast shadows* is on, baked estimates always) reaches every tracer: `rt_lights.glsl`
  `i3.x` / `glow_casts_shadow(i)` in `rt_trace.comp` (glow light shadows, glow shadows on the baked light,
  lighting-signature bits), `rt_haze.comp` (in-scattering shadow rays) and `probe_trace.glsl` (probe GI). An
  effect's light still adds, unshadowed, with an attack/decay envelope (in with the effects' smoothing, out
  three times slower, at least 0.3 s).
- **Category controls** (`pc_glow_category[3][5]`): enabled, intensity multiplier, reach multiplier, cast
  shadows (effects: always off, shown disabled with the reason), smoothing seconds. Room settings
  `glow_fixtures_*`, `glow_magic_*`, `glow_effects_*` (`room_settings.cpp`: project default in
  `pc/lights/defaults.txt`, per-room override in the room file, Details > Lighting > *Game glows by kind*); RPC
  `graphics` takes and reports the same keys. Defaults: everything on at 1, except effects at intensity 0.5.
- **Per-glow overrides, selection, solo and actor links are for fixtures and magic glows only**; effects are one
  Outliner row, "Effect glows (N active)", with the kind's switch, and are not drawn or picked in the view. RPC
  `glows` refuses `select`/`set` on an effect.

### Room file format

    glow x y z muted intensity r g b size reach [key=KEY]

A line without a key loads and binds to the glow nearest its position; saving writes the key. Light actors save
their link as `glow=x,y,z glowkey=KEY` (without `glowkey` the actor links the glow nearest `glow=`).

### Editor

Outliner > Glows (from the game): one row per glow, by name ("Save point glow", "Flame (candle) #2", "Flame
(torch)", "Fire", "Embers #3", "Sparkles", "Magic glow", "Room glow", "Baked estimate"), greyed while its source
draws nothing; the checkbox mutes, S solos, the tooltip shows the id, key and triangle count. The view draws a
diamond at each glow's smoothed centre (hollow when out); a click selects by id and the selection stays on that
glow. Details: name, origin, key, whether it is traced, the overrides and its kind (and where the kind's
settings are). *Light this fixture*, *Light all fixtures* and *Link nearest glow* store the glow's key on the
actor.

RPC `glows` (README): list, select, set, reset, solo, smoothing, fragments (this update's triangles with their
glow ids).

Tests: `pc/tests/glow_stability_smoke.py` (the save point is one glow with one id, holds still, stays selected
by id, an intensity override halves its energy, is saved with its key and applies after a relaunch, and a line
without a key still binds).

### Fixture types

The generated lighting layer lists each game glow that belongs to a catalogued fixture as
`glow <key> fixture_type=T...` ([Fixture_Catalog.md](Fixture_Catalog.md)). The override carries the type
(`pc_glow_override.fixture_type`). A type whose glow treatment is `suppress` (cobwebs, scrolling floor arrows,
floor/ceiling glow decals, fake light shafts) mutes it with `muted` 4, so it is not traced and adds no light.
The check runs every update (`pc_fixture_glow_mode`), so a catalog edit applies at once. RPC `glows` and
`fixtures` report the type. The candle and torch flame sprites are camera-facing room planes (flag 0x400),
which the scene capture skips, so they make no glow at all; their light comes from the generated actors.

## Enclosing glows: standing in a save point

A glow that is a small sphere at the area-weighted centre of the save point's polygons sits inside a character
standing in the circle: every shadow ray to it hits him, so the room goes dark around him. The save point's
glowing polygons are an octagonal column 128 units wide and 224 high around a 128-unit sigil quad on the floor
(34 triangles); its light comes from the column's side, and a character in it hides only the part of the side
behind him.

- **Shape** (`glows.c fit_column`, once per room capture): a room group's upright polygons (normal within 45
  degrees of horizontal) give a vertical column. The axis runs through the middle of their bounds, from their
  lowest to their highest corner, and the radius is their corners' mean distance from the axis. A group of
  mostly flat polygons fits a solid disc of its area. A column encloses when a character fits in it and it
  stands on the floor: radius at least 24, at least 96 high, upright polygons in at least 6 of 8 sectors around
  the axis, and a room polygon under the middle of its foot (`pc_scene_triangle_at`). Such a glow is a column
  without being asked. In practice this is the save points (fixture types T053-T055); nothing else on the disc
  qualifies.
- **Choice**: `shape` of a glow override (`auto`, `sphere`, `column`; room file `shape=`, editor Details >
  Shape, RPC `glows set {shape}`), else its fixture type's `glow_shape` (the catalog's `save_point` class says
  `column`), else auto. An override's emitting size is the column's radius. RPC `glows {shapes: 0}` (or
  `ROOD_GLOW_SHAPES=0`) makes every glow a sphere (comparisons), and 2 makes the columns solid.
- **Tracers**: a third array beside `emitter_pos`/`emitter_col`, `emitter_shape` (half axis, radius: > 0 the
  column's side, < 0 a solid disc or cylinder, 0 a sphere), at the end of `rt_lights.glsl`'s Trace block
  (`vrt_trace_ubo`, `probe_trace_ubo`). `emitter_sample` picks a point on the shape for the glow light, the glow
  shadows on the baked light, the haze and the probes. The emitter position is the column's centre. The light's
  sample sets its cosine and falloff; its shadow ray is `emitter_shadow`'s (below), and so is the lighting
  signature's noise-free ray (`emitter_shadow_nearest`).

The column's side is the default: it is the glow's real shape and it keeps the most light of the shapes the size
of the save point. Its shadows are as soft as a 128-unit-wide light makes them; `shape=sphere` plus a size, or a
smaller column radius, give crisper shadows for less light.

### Shadows of a column

So that a character beside the save point still casts a visible shadow (`rt_lights.glsl emitter_shadow`; the
haze and the probes use the same):

- **Core**: a shadow ray aims at the same point of a core a quarter of the column's radius (16 units) as the
  light's sample. The light (its cosine and falloff) still comes from the whole side. Beside the column, a
  character hides most of what a point behind him sees: a soft shadow with a real middle.
- **Clear middle**: the ray stops where it enters a cylinder 0.4 of the radius (25 units) round the axis. A
  character standing in the middle of the circle blocks none of the light: the room stays lit. One anywhere else
  in the circle shadows the floor beyond him.
- **Baked share**: a column's weight in the baked light's shadow term is `3 x` its presence and category
  intensity instead of its colour (the `emitter_shadow_.y` channel), so near it the term reaches its full
  `1 - baked_ambient`.

Knobs: RPC `glows {shadow_core, shadow_clear, column_baked}` (fractions of the radius, and the weight; 1 / 0 / 0
is the plain column's shadows, except that a character in the middle never darkens the room). A fixture type can
set its own `glow_shadow_core` (the catalog).

Test: `pc/tests/save_point_glow_smoke.py` (run.py suite `save_point_glow_smoke`, with the pinned card): the
column, a shape override saved by key, and, at High and Ultra, the floor's visibility and the frame's light with
Ashley at the centre, and his shadow behind him at the edge and outside.

## Emissive texels as glows

Texels marked emissive in the emissive catalog ([Emissive.md](Emissive.md)) with a `light` weight join the
glows: their room triangles become room polygon groups as additive polygons do (one glow per window, stable
keys), and light texels on characters, props and other room blocks become object glows by mesh. Their colour is
the texels' emission times the weight; the budget, smoothing, categories and shadows are the glows' own.

Object glows from emissive texels: each sits `glow_emissive_lift` (10) units in front of its surface, one glow
per side it faces (the source tag carries `PC_GLOW_EMISSIVE`, bit 26, and the side in bits 23-25 above the
mesh's hash, `glow_overrides.h`; other object glows keep both clear), and is a solid disc facing that side,
`glow_emissive_disc` (0.8) of the radius of a disc of its area. Both are room settings (Glows page of the
lighting panel, `set <key>` in the room's lighting layers or a pack's defaults.txt) and RPC `glows
{emissive_lift, emissive_disc}` (the reply's `emissive`). They never shadow the baked light (`emitter_shadow` y
< 0: no weight in `baked_visibility`): the PS1's baked light never came from them. A side whose front points
down (a crate's bottom, on the floor) makes no glow. An emissive entry's `light_reach` is its glows' reach (the
room's `glow_reach` otherwise; the fragments carry it, `pc_glow_fragment.reach`, and a glow takes its
fragments' largest) and its `light_lift` moves a room group's centre out of its surfaces along their mean front
(a floor glyph's light 48 units over its tile) or replaces `glow_emissive_lift` for its object glows
([Emissive.md](Emissive.md), "Glow sweep").

## Limits

- Categories come from the source: a spell drawn with unattached world particles that lasts more than 4 s would
  be promoted to a persistent glow; long-lived effects owned by an actor never are. There is no battle state
  check (the game's battle flag could keep everything in an active fight an effect).
- Particle sources are identified by their sprite script; two systems with the same script close together are
  one glow (within 192 units). Effects drawn as 2D items only have their texture as source.
- A spread source's grid cells do not follow a moving fire; a carried torch is a compact source and is
  followed.
- Long room groups are a single point light at their centre (strength 4), except enclosing columns (the save
  points), whose light comes from their whole side.
- Names are a guess from colour and size (warm: candle/torch/fire by size; blue: magic glow).
