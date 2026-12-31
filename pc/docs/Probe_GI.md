# Probe GI (DDGI)

The indirect light of the Medium and High lighting presets (`gi_method
probes`): a grid of irradiance probes per room, after Majercik et al. 2019,
"Dynamic Diffuse Global Illumination with Ray-Traced Irradiance Fields".
Cheap, stable and smooth, and it runs without ray tracing hardware. The
path tracer (`gi_method path`, Ultra) stays the reference.

    graphics {lighting_preset: "high"}        # or gi_method: "probes"
    probe_gi {dump: "/tmp/field.bin"}          # state, and the field to a file
    python3 pc/tests/run.py probe_gi

## Design

- **Grid** (`probe_gi.inc probe_fit`): fitted to the captured room's bounds
  at cell centres (no probe on the outer shell), `probe_spacing` (world
  units; Medium/High 128, 96 when Ultra falls back to probes) grown by 5 %
  steps until the count fits `probe_budget` (4096). Refitted, atlases and
  probe state cleared, when the room capture changes (`pc_scene_serial`) or
  the spacing/budget setting does.
- **Atlases**: irradiance 8 x 8 octahedral texels per probe plus a one-texel
  border (RGBA16F), visibility 16 x 16 + border (mean and mean square of the
  hit distance in units of the largest spacing, clamped at 2), probe data
  (offset, light scale; RGBA32F). Borders are written by the blend pass from
  shared memory across the octahedron's folded edges.
- **Update, every presented frame** (`probe_trace*.comp`, `probe_state.comp`,
  `probe_blend.comp`):
  1. *Trace*: `probe_rays` rays per active probe (Medium/High 32/64;
     spherical Fibonacci, a new random rotation per update). A hit is shaded
     like a path vertex of the path tracer (`rt_trace.comp`'s `direct` and
     `emitted`: every dynamic light with a shadow ray, one glow picked by its
     unshadowed light, the baked bounce), plus the field itself at the hit
     with `bounces >= 2` (multi-bounce through last update's atlases), and
     the room's sun (its own shadow ray, Vulkan_Renderer.md "Sun and
     sky"). Misses bring the room's sky (nothing in a roofed room). Back faces (the room is NCLIP-culled, so its
     winding is reliable: front faces' `cross(b - a, c - a)` points along the
     ray) store -0.2 x their distance. Characters and props are not in the
     probes' scene (they would make the field flicker); their own contact and
     glow shadows stay with the per-pixel trace.
  2. *State*: during the first 8 updates in a room, relocation (a probe with
     more than 25 % back faces moves through the nearest one; one too close
     to a front face moves away; offsets within 0.45 of the spacing); at
     update 8 classification (inactive: still inside geometry, or no surface
     within its cell's diagonal — they light nothing). Inactive probes are
     neither traced nor sampled. Every update the probe's *light scale* (below).
  3. *Blend*: one 8 x 8 workgroup per probe; this update's rays in shared
     memory; irradiance texels cosine-weighted (back faces left out),
     visibility texels with cosine^50; hysteresis `probe_hysteresis` (0.97),
     but a running mean (1 - 1 / (n + 1)) while the history is shorter, so a
     reset converges in a few updates without a noisy first frame. RTXGI's
     faster adaptation above a change threshold is off: with a few dozen rays
     the noise of dim texels crossed it constantly.
- **Lookup** (`probe_common.glsl probe_irradiance_at`): the eight probes of
  the cell, trilinear x wrapped cosine toward the probe x Chebyshev
  visibility (cubed, floor 0.05, small weights crushed), the point biased
  0.2 x spacing along the normal and 0.3 x spacing toward the eye. It is the
  same quantity as the path tracer's indirect light (the cosine-weighted mean
  of the radiance arriving), so the present multiplies albedo as before:
  - with a traced result this frame (traced shadows or AO): at GI
    resolution into the result's rgb (`probe_apply.comp`; the traced
    indirect light is off with probes), upsampled by the present's joint
    bilateral lookup exactly where the path tracer's light would go;
  - without one (shadow maps, no ray tracing): `probe_surface.comp`
    reconstructs the GI pixels from the G-buffer and writes the field into
    its own images, which the present binds in place of the traced result
    (`gi_on` 256);
  - `ROOD_PROBE_PER_PIXEL=1`: per display pixel in the present shader (`gi_on` 64).
  Glow light and shadow visibility still come from the trace when it runs.
- **Changes**:
  - room change: refit, clear, relocate again;
  - light change (`probe_begin`: a hash of the lights at their *base*
    intensity, the baked bounce, emitter light, bounces, glow shadows, light
    size): convergence restarts from a 3-update history (a dragged light
    stays smooth);
  - animated lights (light actors' flicker and pulse): the probes are traced
    with animation off (`probe_overlay.cpp pc_probe_lights_base`), so flicker
    neither resets nor smears the field; `probe_state.comp` gives each probe
    a per-frame scale, the current / base intensity of each light weighted
    by its unshadowed reach at the probe, applied in the lookup — the bounce
    flickers with the direct light, locally;
  - the game's room tint fades change only the baked vertex colours the
    present already draws; the probes' bounce (dynamic lights) follows the
    dynamic direct light, which the tint does not touch either. The baked
    bounce (`gi_baked_bounce`, 0 by default) uses the captured colours.

## Backends

| Trace | Scene |
| --- | --- |
| Ray queries (backend 1): `probe_trace_rq.comp` | a TLAS over vk_rt.inc's room BLASes (opaque, forced opaque; cut-outs with the per-texel test) and the room's moving groups where they are (the path tracer's rigid movers, its scene built for them when it did not run; the TLAS rebuilt each update while there are any) |
| No ray queries (backend 2; `ROOD_VK_RT=0`, or `ROOD_PROBE_TRACE=bvh`): `probe_trace_bvh.comp` | ptgi.c's binned-SAH BVH of the room, built on the CPU once per room capture, uploaded (moving groups where they were captured) |

A BVH rather than a voxel/SDF scene: ptgi.c already builds it and it is exact (cut-outs, thin walls).
`pc_probe_gi_available()` reports probes on Vulkan; the presets (`lighting_quality.cpp`) fall back to `off`
without them.

Files: `probe_gi.h`, `probe_gi.inc` (end of ptgi.c: settings, grid, resets,
readback), `vk_probes.inc` (end of vk_rt.inc), `probe_overlay.cpp`
(settings panel under the lighting panel's GI method, the probes drawn as
spheres in the editor view with `probe_show`, base lights),
`pc/shaders/vulkan/probe_*`. Hooks: ptgi.c (include), vk_rt.inc
(include), vk_present.c / scaled.frag (bindings 12-15, `gi_on`
bits 64/128/256), lighting_quality.cpp (keys `probe_spacing`, `probe_rays`,
the panel), dev_rpc.c (`probe_gi`, `graphics {probe_hysteresis,
probe_budget, probe_show}`), lights.cpp (the editor drawing).

Settings: `gi_method` (lighting quality key), `probe_spacing`, `probe_rays`
(lighting quality keys, set by the presets), `probe_hysteresis`,
`probe_budget`, `probe_show` (0 off, 1 active probes, 2 also inactive ones,
red outlines; editor view).

## Cost

Probes cost a fraction of a millisecond on a discrete GPU (trace, state, blend and lookup passes together
about 0.04 ms at Medium on an RTX-class card) and a few milliseconds on an integrated GPU, where the blend is the
largest part (bound by per-probe fixed costs, not by the ray loops). The path tracer at Ultra costs far more
(`ROOD_PERF=1` shows the sections: `probe trace`, `probe state`, `probe blend`, the lookup under `gi apply` or
the surface pass). Against the path tracer the probes' indirect light is a little brighter (probe interpolation
spreads light further, and characters neither occlude nor bounce probe light), steady frame to frame, and leaks
little light through walls when the spacing is coarse.
A moving group lights what is near it where it is now (zone 9 room 5's platform beside a pillar, stopped: the pillar's
mean colour 39/62/21 with probes, 39.3/63.8/21.4 path traced; the same with the probes relocated around the platform).

Test: `pc/tests/probe_gi_smoke.py` (run.py suite `probe_gi_smoke`): backend, grid, classification,
convergence (field mean within 3 % over 40 vsyncs), energy vs path traced, stability (< 3 %), the wall leak
(< 20 %), light reset, room change refit, no crash / validation / shader errors.

## Not done

- Blend cost on integrated GPUs: update a rotating subset of probes per frame, or a compacted active list.
- Characters as probe blockers (optional mover BLASes) if their light leak through them shows in play.
- The CPU BVH (backend 2) keeps the room's moving groups where they were captured.
- Open-air probes leak the sky a little more than the path tracer.
