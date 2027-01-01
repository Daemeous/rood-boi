# Vulkan renderer

The whole frame on Vulkan, with hardware ray tracing (`VK_KHR_ray_query`) for shadows, indirect light and haze.
64-bit only (`build_boot.py --arch 64`). Vulkan is the supported renderer; the OpenGL renderer
(`ROOD_RENDERER=gl`, `gl_present.c`) is retired: contributors maintain it, it is untested and not kept up with
the features below.

    pc/build/boot64/rood_battle_probe --window
    python3 pc/tests/run.py                      (64-bit Vulkan is the default)

| Variable | Effect |
| --- | --- |
| `ROOD_RENDERER=vulkan` | the default; `null` runs without pixels |
| `ROOD_VK_DEVICE=N` | GPU by enumeration index (lists them); default: the first discrete 1.3 GPU |
| `ROOD_VK_RT=0` | no ray tracing (GI/shadow passes unavailable) |
| `ROOD_VK_VALIDATE=1` | Khronos validation layer (needs `VK_LAYER_PATH`; messages as `[vk] validation:`) |
| `ROOD_VK_HEADLESS=1` | render offscreen even with a window system (the SDL offscreen driver always does) |
| `ROOD_PERF=1` | adds `[perf] Vulkan GPU time per presented frame` (timestamps) |
| `ROOD_VK_PIPELINE_CACHE=path` | the pipeline cache file (default `$XDG_CACHE_HOME` or `~/.cache`: `rood-boi/vulkan-pipelines-<vendor>-<device>.bin`); `0` for none |
| `ROOD_NRD=off` / `build_boot.py --arch 64 --nrd off` | build without NVIDIA NRD (see "NRD") |

## Architecture

Files:

- `vk_core.c/.h`: Vulkan loaded through SDL (`SDL_Vulkan_GetVkGetInstanceProcAddr`, no link against libvulkan),
  instance/device (1.3: dynamic rendering, synchronization2, push descriptors, geometry shaders, independent
  blend; ray query and acceleration structures when present), two frames in flight, per-frame host-visible
  upload arenas (vertices, uniforms, palettes, staging; chunks of 16 MB with device addresses for AS builds),
  deferred destruction, pipelines, readbacks. Every pipeline (ours, NRD's, the overlay's) is created through
  one `VkPipelineCache` whose data is kept between runs (see `ROOD_VK_PIPELINE_CACHE`). The data's header
  (vendor, device, the driver's cache UUID) is checked before use; a new driver version or shader set
  (`VK_SHADERS_DIGEST`, `vk_shaders_digest.h` from `vk_shaders.py`) starts it afresh. It is saved 120 frames
  after the last new pipeline, and only when it grew. Pipelines that still compile after the first frame log
  `[vk] pipeline created after frame N`.
- `vk_hw.c/.h`: the scaled target and G-buffer (colour, normal, albedo, shade, material (RGBA16, packed:
  `material_pack.glsl`, [Materials.md](Materials.md)), depth; a replay set for interpolation; room depth, the
  "before" depth, texture memory as R16_UINT) and the operations of `gpu_hw.c`: draw batches, fills, uploads,
  texture copies, depth copies, replay copies, dumps, picking.
- `gpu_hw.c`: the renderer's frame logic (batching, native and object ranges, effects, frame recording and
  interpolation, statistics). It calls `vk_hw.c` when `pc_vk_active`; its framebuffer and texture names are
  tokens (`VK_TOKEN_LIVE`, `REPLAY`, `ROOM_DEPTH`, `BEFORE`, `OBJECT`, `OBJECT_REPLAY`, `VRAM`, the MSAA twins and
  the room order keys; `vk_hooks.h`). `vk_hooks.h` is the interface between `gpu_hw.c`, `render.c`,
  `boot_window.c`, `dev_overlay.cpp` and the backend.
- `vk_render.inc` (included at the end of `render.c`): native lists, the translucent and effect sequences,
  sprite meshes; meshes suballocated from 16 MB vertex blocks. See [Native_Rendering.md](Native_Rendering.md).
- `vk_present.c`: window, swapchain (FIFO when `vsync` is on, else MAILBOX, else IMMEDIATE, else FIFO; the frame
  loop paces itself) or none (headless), the present passes (lighting, GI, haze, depth of field, tilt-shift,
  fog, FXAA/SMAA) into a window-sized image, `present_dump` (bursts read back asynchronously when the frame slot
  comes round), then a blit to the swapchain image.
  On a display faster than the game's fields a field's images are drawn when it is posted, and a thread of its own (`rood-show`, `boot_window.c`) presents
  each at its time (`present_pace.h`): one picture at a time, never one behind another, for a full queue is two refreshes between the player's hand and the
  picture. With `VK_KHR_present_wait` the display says when each was seen, and the presents keep half-way between two of its refreshes. Without it nobody
  knows where the refreshes are: the images go to even places in the field, the first as soon as it is ready, and two refreshes a second are left free so that
  what waits runs off. `ROOD_TEST_PRESENT_WAIT=0` is a driver without it; `ROOD_TEST_DISPLAY_HZ=143.86` tells the pacing and RPC `input_latency` of a display with
  refreshes at times of its own instead of the real one (a headless compositor shows a picture when it comes).
- `vk_overlay.cpp`: Dear ImGui's Vulkan backend (`imgui_impl_vulkan`) on dynamic rendering; `dev_overlay.cpp`
  builds the UI.
- `vk_rt.inc` (included at the end of `ptgi.c`): ray-traced GI, shadows and haze; `vk_probes.inc`,
  `vk_fogvol.inc`, `vk_particles.inc`: probe GI, the fog volumes' renderer and the dust motes; `vk_shadows.c`:
  shadow maps where nothing is traced; `vk_nrd.cpp`: the NRD denoiser.
- `pc/shaders/vulkan/`: GLSL 450/460 sources; `pc/tools/vk_shaders.py` builds the vendored glslang
  (`pc/third_party/glslang`, 16.6.0, BSD/MIT/Apache; see its `UPSTREAM.txt`) once into `pc/build/glslang` and
  compiles them to SPIR-V in `pc/build/boot64/vk_shaders.h` (only when a source changed).

### Recording and synchronization

One command buffer is open between presents; everything records into it in
the order `gpu_hw.c` issues its calls. A dynamic-rendering scope stays open
across draws to the same attachments (most draw batches, fills and native
lists share the live target's scope); a transfer, an upload or other
attachments end it, and scopes and transfers are separated by full memory
barriers. All images live in `GENERAL` layout. Readbacks (`gpu_dump`,
picking, single `present_dump`) submit and wait. Per-draw state (the native lists' ~220 bytes of
uniforms, bone palettes) goes into the arena with push descriptors; draw
batches use push constants. Blend modes are pipeline variants; depth
test/write/compare are dynamic state.

The target's image row is the texture-space row, so fragment coordinates and texel fetches agree; the window
passes use top-down rows, and FXAA and the blur mirror their sample patterns in y.

### Hot reload (`shader_reload.cpp`, `shader_compiler.cpp`, `vk_core.c`)

Saving a stage (`.vert`, `.geom`, `.frag`, `.comp`) or an included `.glsl`
under `pc/shaders/vulkan` (or `$ROOD_SHADERS`) shows in the running game,
with no rebuild or restart. glslang is linked into the game as a library
(`vk_shaders.glslang_libraries`: the vendored source, the standalone's
options, built once into the shared build cache; MinGW for Windows), and
`shader_compiler::compile` runs it as `vk_shaders.py` runs the standalone
(`-V --target-env vulkan1.3`, includes from the stage's folder and
`pc/third_party/smaa`): every stage compiles to the build's SPIR-V byte for
byte (suite `shader_compiler`).

- **What reloads**: the source folder is polled every
  `shader_reload_poll_ms`; a file (a stage, or a file a stage's last
  compile read, includes of includes too) is acted on once it differs from
  the version last compiled and has stayed the same for one poll (an editor
  saving in several writes is compiled once, complete). What a stage reads
  is found at start from its `#include` lines (followed into the includes;
  no compile) and then taken from each compile. A change compiles the
  stages that read the file, one job at a time on an SDL thread; a job whose inputs changed again meanwhile is dropped and the
  newer version's job follows, so a stale result never lands after a newer
  one.
- **How it applies**: every shader module the renderer makes goes through
  `VK_SHADER(name)` (`vk_shader_named`), which takes the override set for
  the name (`vk_shader_lookup.c`), else the embedded SPIR-V (`vk_shaders.h`,
  now one definition with a table by name). Each pipeline made from named
  stages (`vk_pipeline`, `vk_compute_pipeline`) keeps its recipe; between
  frames (after the present) the pipelines that use a changed stage are
  made again from their recipes and bound wherever the original is
  (`vkCmdBindPipeline`), destroyed with it (`vkDestroyPipeline`). The passes
  that own the pipelines do not know; nothing else is torn down (the GI's
  history, the overlay, the device all stay). A stage whose SPIR-V is the
  embedded one again drops its override, and a pipeline whose stages are
  all built-in again is the original pipeline again: restoring a file gives
  the first frame back byte for byte. A comment changes no SPIR-V and makes
  nothing again.
- **Errors**: a stage that fails to compile keeps the code it had (the game
  never blacks out); its errors (`file:line: message`) stay until it
  compiles, in RPC `shaders` and a banner at the bottom of the window
  (overlay open or not) with the first one and the count.
- **The layout contract**: the descriptor set layouts, push constant ranges
  and attachments are the C code's, made for the built-in stage. Before a
  stage applies, its SPIR-V is read (`shader_compiler::reflect`: set,
  binding and kind of each resource, the push constant block's size, vertex
  input and fragment output locations) and compared with the built-in
  stage's: it may use less, never more or other. A stage that needs a
  binding the layout lacks (or another kind at one), larger push constants
  or an output with no attachment is refused with the reason as its error,
  and the last good code stays. A pipeline made later (a pass made lazily:
  brightness, MSAA) that fails with an edited stage is made from the
  built-in code instead, so the pass never turns itself off.
- **Reset** (RPC `reset`, Back to built-in) drops every override, any
  compile running and any save not compiled yet: the built-in shaders until
  the next save.
- **Off**: with no stage files in the source folder (a shipped build, or
  `ROOD_SHADERS` pointing at an empty folder) the service never starts, no
  recipes are kept and binds go straight through; `shader_reload 0` stops
  polling. With no edits the frames are the ones without the service.
- **Settings** (settings.cfg, Graphics > Shader hot reload, RPC `settings`):
  `shader_reload` 0/1 (default 1), `shader_reload_poll_ms` (default 500,
  100..5000). With files not watched (`watch_files 0`, the Windows default)
  the folder is polled only while the developer overlay (F1) or the editor
  is open; an edit made before is found then.
- **RPC `shaders`**: `{action: "status"}` (default) gives `on`, `dir`,
  `generation` (applied jobs), `pending`, `scanned`, `last_ms` (the last
  job's compile and apply), `errors` [{stage, file, line, message}],
  `overridden` [names], `last_stages` (what the last applied job compiled)
  and `pipelines` {recipes, replaced, live, live_modules}; `reload`
  compiles every stage now and applies them only if all compile; `reset`
  drops every override (the built-in shaders and the original pipelines
  again, until the next save). Lua gets these with the `rood.imgui` /
  dev-RPC bridge. Graphics > Shader hot reload shows the same as lines (the
  folder watched, reloads and the last one's time, the edited stages in
  use, the errors).
- **Cost**: glslang compiles a stage in about 20 ms and the pipelines are made again in a few; from the save
  to the picture is one to two polls. A new variant of a large stage (an edit to `scaled.frag`'s lighting)
  costs the driver's pipeline compile on the main thread, a few seconds once per variant.
- **Leaks**: `pipelines.live` and `live_modules` count what the device has
  made minus destroyed while recipes are kept; `shader_reload_smoke`
  checks they stay the same over 5 reloads and that `reset` leaves none
  over.

### Anti-aliasing

`pc/README.md` "Anti-aliasing" describes the methods. On Vulkan: MSAA's
twins are `vk_hw.ms` and `vk_hw.ms_room` (tokens `VK_TOKEN_MS`,
`VK_TOKEN_MS_OBJECT`, `VK_TOKEN_MS_ROOM_DEPTH`; `vk_hw_token_samples`), with
draw-batch pipelines per sample count (2D ones with every sample at the pixel
centre through `VkPipelineSampleLocationsStateCreateInfoEXT`; depth twins
are created `SAMPLE_LOCATIONS_COMPATIBLE_DEPTH`) and a multisampled set of
the native list pipelines (`vk_native_set_for`). Loading the twins is a
fullscreen pass (`ms_load.frag`, `ms_depth.frag`), resolving another
(`ms_resolve.frag`); the native surfaces' depth twin is copied into the
single-sampled one by a rendering scope with a `SAMPLE_ZERO` depth resolve
and nothing drawn. Usable counts: `vk.msaa_counts` (framebuffer and sampled
colour/depth counts). The present chain (`vk_present.c`) is lit image ->
FXAA or SMAA (`smaa_edges/weights/blend.frag`, the reference
`SMAA.hlsl` with `SMAA_GLSL_4`; `vk_shaders.py` adds `pc/third_party/smaa`
to the include path) -> blur -> downsample (`downsample.frag`) -> window,
each pass into the next of two lit-sized images or, last, the window's
view. `ROOD_PERF` sections: `draw` (everything before the GI: the VRAM
target, native lists, MSAA load/resolve), `aa`, `blur`, `downsample`.

### Semi-transparency styles (`blend_style.h`, `blend_style.glsl`, the linear session)

`blend_style` (world) and `blend_style_2d` choose how the PS1's four blend modes (B/2 + F/2, B + F, B - F, B + F/4) are
drawn: `classic` (fixed-function blending on the target's own values), `alpha`, `opaque`, and the two that blend in
linear light, `linear` (plain arithmetic) and `modern` (tunable: `blend_modern_half_alpha`, `_sub_strength`,
`_add_gain`, per-effect overrides such as the save point's through `pc_blend_apply_effect`). A weapon's trail has a setting of its own, `trail_blend`: `classic` (default, whatever `blend_style`
is) or `world`.

Linear light and fixed-function blending: the target of those styles is a float format (`hdr_target`: its values are
the encoded colours, above 1 where light adds up), and `blend_decode` / `blend_encode` are not a blend state. So a
**linear session** (`vk_hw_linear_begin`, vk_hw.c) holds the region a draw lands in as light in a scratch image
(`blend_background`, `ms_blend_background`): the first draw decodes the 32-pixel tiles it covers (`vk_hw_linear_cover`,
`linear_decode*.frag`), the draws are made into the scratch image (colour 0; the G-buffer and depth are the target's),
and when anything else begins a scope or ends one (a hook in `vk_end_rendering` / `vk_begin_rendering`) the tiles are
encoded back (`linear_encode*.frag`). The encode keeps a channel the draws left alone as the target had it: the decode
also stores the tiles as they were (`linear_before`, `ms_linear_before`, a storage image: no copy pass), and a channel
whose light is still within half a 16-bit step of the light decoded from that store is written back from it, not
encoded. (A session needs fragment stores, and multisampled storage images for a multisampled target; without them
the draws blend classic.) The round trip through 16-bit light is not exact (a dark value's light has fewer steps than the value),
and repeated at every session it moved every pixel of a covered tile a little: a picture the game keeps from frame to
frame then depended on its history, and a replayed frame (the cutscene player, a repro) differed from the frame
played. Where the session ends must not depend on the host either. A read of the target (a capture, a present) writes the light back and *holds* the session: the next draw in light goes on with the same
light, tiles and copy, as if nothing had read it, unless something drew in the target meanwhile (a scope over it, a copy
into it: `linear_begin_hook`, `copy_image`). And no session spans the game's vsync boundary
(`pc_hwc_vsync_boundary`, `C_VSYNC_BOUNDARY`, `pc_vk_hw_linear_break`), where marks and save states are taken and
restored: a run from a restored state starts its sessions where the run that saved it did. Inside it the arithmetic is the pipelines' blend state (`blend_state` codes 7-10:
`VK_BLEND_LINEAR` + half = source alpha, add = one one, subtract = reverse subtract, darken = zero, one minus source
colour), the shader only scaling its source: the gain, the half-blend weight, the darkening strength and the wall
occlusion coverage (`blend_source`). Polygons of one draw blend in order, so a run is one draw: no read of the surface
behind a polygon, no copy of it, and no scope broken per polygon (a spell of 50 effect markers was 340 scopes a frame,
now about 60; classic is about 45). A multisampled pipeline of these styles shades every sample (`sample_shading`), as
the shader that read the background per sample always did: the picture is the same to a level or two (with SMAA on, a few single pixels can differ by more where its edge detection flips on that level). A target
without a float format, or without sample-rate shading when multisampled, draws these styles as classic.

### Ray tracing (`vk_rt.inc`)

The scene is `ptgi.c`'s (the captured room, the frame's characters, weapons
and props, emitters, glow overrides and lights, gathered by the same code),
with acceleration structures instead of the CPU BVH:

- **Room**: its captured triangles (one static mesh per room geometry
  block) in a device buffer, split once per room (and re-checked a second
  later, as textures may still be arriving) into fully opaque triangles
  (untextured, or no clear or translucent texel under their UVs, tested
  against the CPU's VRAM) and texel cut-outs (fences, grates, glass). Two
  BLASes; the opaque one is a `FORCE_OPAQUE` instance, so rays never run
  shader code for it.
  Decals floating a few units off a surface are still skipped: a committed
  opaque hit within the skip distance restarts the query past it.
  Room texture effects (the save point's scrolling sigil; animated
  materials, `Native_Rendering.md`) rewrite their triangles' UV words in
  the buffer in command order (`vrt_room_uvs`, `vkCmdUpdateBuffer` between
  barriers) when the scene's UVs change, so hits read the current texels.
- **Movers**: the object lists of the frame being presented
  (`pc_hw_present_lists`), each instance at the palette blend the image
  was drawn with (replays interpolate). `rt_skin.comp` skins each instance
  from its bone palette on the GPU into world-space shading triangles (two
  per polygon; non-casters inactive, the same ones every frame) in a
  two-slot mover buffer, and writes each triangle's position in the
  previous traced frame. Each instance (mesh, occurrence) keeps its own
  BLAS: built once, refit while the topology stays, rebuilt every 32
  updates.
  The room's own moving groups are movers too: the groups the room's data
  moves (section 12 platforms, the texture effects' kind 6 swings, section
  D scripts' objects: `dev_state.c` `pc_room_group_moves`) leave the room
  BLASes and come from the presented room list (`pc_hw_present_room_list`,
  `render_instance.rigid_mover`), one bone, their semi-transparent polygons
  kept as the room's are. Their pixels are marked moving in the G-buffer.
  One that stood still since its last skinning is kept: its triangles and
  (zero) motion are copied into the slot, its BLAS neither refit nor
  rebuilt, until its place, mesh contents (`mesh_slot.contents`) or
  overrides change. RPC `gi_dump {motion: true}` (also with `count`) dumps
  the surface pass's positions and previous positions;
  `room_mover_motion_smoke` reads a platform, a door and a script's object.
- **TLAS** per update: room opaque (mask 1), room cut-outs (mask 1), one
  instance per mover (custom index `MOVER_BIT` | first triangle): characters
  and props mask 2, the room's moving groups mask 4.
  Shading triangles are 64 bytes whose first three vec4s are the
  positions, so BLASes read them in place (stride 16, indices 4t..4t+2).

Passes (compute):

1. **Surface** (`rt_surface.comp`): world position and normal per GI pixel
   from the G-buffer, and its *previous* position: static surfaces stay;
   on moving G-buffer pixels a short ray from the eye (mask 2) finds the
   mover triangle under the pixel and takes the same barycentric point on
   its previous pose (previous-pose reprojection).
   The camera is the one the *presented picture* was drawn with
   (`pc_scene_camera_get` -> `gpu_hw.c` `pc_hw_view_camera`: the room list
   camera of the recording that drew the display area), and the movers are
   that recording's object lists. The game builds a frame's ordering table
   with that frame's camera, draws it into the off-screen buffer and shows
   it a frame later, so the GTE camera captured for the scene runs up to
   two game frames ahead of the picture; reconstructing through it slid
   every surface (and so every shadow) along and across the view rays
   whenever the camera turned or followed Ashley (tens of units, 40 % of
   the pixels mid-turn), settling only when the camera stopped.
2. **Trace** (`rt_trace.comp`): shadow visibility of the shadow-casting
   lights (spherical or rect area lights; any number of them: *Many
   lights* below), indirect light, light from the
   glows (small spherical emitters, one picked per pixel in proportion to
   its unshadowed light; shadowed when "Glows cast shadows" is on),
   baked-light visibility (contact and glow shadows of characters) and the
   lighting signature. Bit 31 of the signature marks a pixel whose
   visibility a *moving* blocker touched.
3. **Haze** (`rt_haze.comp`, `rt_haze_integrate.comp`): a froxel volume
   (`haze_cell` x `haze_cell` display pixels per cell, 64 logarithmic depth
   slices, the slices side by side in 2D images): one blue-noise jittered
   sample per froxel with one light or glow picked by its unshadowed
   in-scattering and one shadow ray (light shafts, volumetric shadows of
   characters), one ray to the sun's disc and one to the sky (below, "Haze,
   ground fog and sun shafts"), blended with the reprojected previous
   volume (`pc_haze_history`, 0.1), then integrated front to back through
   the room's medium (Beer-Lambert; distances in world units through the
   scaled GTE view matrix). It depends only on the camera, so nothing drawn
   can cut holes into it.
4. **Temporal** (`rt_temporal.comp`): reprojects the previous position;
   nearest strict history, kept only where the signature matches;
   visibility and glow light touched by a moving blocker (now or in the
   history) keep a short history (`pc_shadow_motion_history`, 6 frames);
   the visibility's history is also held to the mean +- `pc_shadow_motion_clip`
   (setting `shadow_motion_clip`, 2) standard deviations of this frame's
   visibility around the pixel on the same surface, because the blocker bit
   is set only where a ray of this frame hit a mover, which a penumbra's far
   side rarely does: its 48 frames of history trailed the shadow for a
   hundred frames (pc/tests/studio_ghost_smoke.py);
   second moments of indirect luminance, visibility and glow luminance
   give each signal's variance (short histories count as uncertain).
5. **Filter** (`rt_atrous.comp`): four a-trous iterations (3x3 at steps 1,
   2, 4, 8), SVGF style: geometry stops on normal and plane distance (the
   tolerance grows with the pixel footprint), and each signal (indirect,
   visibility, baked visibility, glow light) stops on its own difference
   over its standard deviation (variance carried through the iterations):
   noise is blurred, converged shadow edges are kept.

The present pass (`scaled.frag`) upsamples GI from its 2x2 GI pixels
weighted by surface match (best of the 3x3 when none matches), adds
indirect + glow light, and applies the haze to every 3D pixel at its depth,
unlit ones (effects, particles, glows) included.

Probe GI (`gi_method probes`, Medium/High): [Probe_GI.md](Probe_GI.md);
its field replaces the traced indirect light (`probe_apply.comp`, or
`probe_surface.comp` when nothing is traced).

Denoiser (`gi_denoiser`): **NRD** (default where built with it) runs NVIDIA
NRD's RELAX diffuse on the indirect light and keeps the filter above for the
other signals; **filter** is the filter above for everything; **raw** shows
single samples (no history). See "NRD" below.

Without ray tracing (`ROOD_VK_RT=0`, or a device without ray queries), or
with traced shadows off, lights use shadow maps (`vk_shadows.c`):
`shadows.c`'s cube maps of the room and casters as an atlas of four slots of six 512x512 faces, looked up as a
cube sampler does (8 taps on a small cone). The room's moving groups are casters: their captured triangles drawn
where each group is now (`pc_ph_scene_motions`, the present header's copy of `scene_capture.c` `pc_scene_motions`),
a map redrawn when one moves. RPC `scene` reports each moving group's captured centre where captured and now;
`room_group_follow_smoke` follows a platform through its loop.

Editor: the inspector's GI probe reads the last result back (RPC `gi_probe {u, v}` too), the CPU trace behind
its source list traces the room and casters by brute force. The free camera drives the live view, which has
GI, haze, picking and gizmos. Seeing into rooms from it (cutaway walls for the free camera's yaw, black shells
left out, the cutaway to the focus in `native.geom`/`native.frag`, per-group visibility):
Native_Rendering.md, "Seeing into rooms"; the traced scene keeps the whole room.

Light actors (README "Lighting the room's fixtures"): lights
come from `pc_lights_world` once per frame with their animation (flicker,
pulse) already evaluated from a per-present clock, so the trace and present
passes agree. Two per-light values ride in unused lanes: `light_right.w` is a
point/spot light's own emitting radius (`point_size(i)`, else
`light_size`), `light_up.w` how far short of the light shadow rays stop (a
lit fixture's polygons cast no shadow from it; ptgi.c the same). Animated
lights and history: direct light is computed per frame in the present pass
from the frame's lights (no smear); the accumulated signals (shadow
visibility weighted by light luminance, indirect bounce, glow light of a
driven glow, the haze volume) average the flicker over their history (6-48
frames), which reads as a steady bounce/haze under a flickering direct light;
the lighting signature is unaffected (it tests visibility, not intensity).

Settings: the GI panel's controls drive the same variables; on Vulkan
"Moving-shadow history" and "Haze history blend" replace "Haze march
steps". Lighting quality presets (README "Lighting quality presets",
`lighting_quality.cpp`) choose what runs: `gi_method` path sets
`pc_gi_enabled` (the trace's `indirect`), `shadows` traced sets
`pc_rt_shadows`, haze High enables the froxel volume
(`pc_lighting_traced_haze_density`), and with `ao` on a ray-query device the
trace adds two short AO rays per GI pixel into the baked-light visibility
(`rt_trace.comp` `traced_ao`, UBO `f2`), so the passes also run for AO alone
(Low and Medium on a ray-tracing GPU). Without ray queries the present pass
does screen-space AO, PCF/PCSS shadow-map filtering and the unshadowed Low
haze (`scaled.frag`). Integrated GPUs start at GI resolution 1.5 (3 on discrete GPUs).
`ROOD_PERF=1` also prints GPU time per section (`vk_section`): gi scene
(skinning, BLAS refits, TLAS), surface, trace, haze, temporal, filter,
present.

#### ROOD_PERF: where the present path spends its time

For a stall that only shows on one machine (the frame's wall time in the `[perf] slow frame N:` lines, greppable):

- Per-call sections on the CPU, in the slow-frame line and RPC `perf` `cpu_sections` (each is also inside `draw` or
  `present`): `acquire` (vkAcquireNextImageKHR), `submit` (vkQueueSubmit), `queue_present` (vkQueuePresentKHR),
  `fence_wait` (a frame slot's fence before its resources are reused), `gpu_alloc` (vkAllocateMemory/vkFreeMemory),
  `pipeline` (pipeline creation), `idle` (vkDeviceWaitIdle/vkQueueWaitIdle), `pool_reset` (vkResetCommandPool and
  vkBeginCommandBuffer), `swapchain` (a swapchain recreated, idle wait included).
- `[perf] fence wait 31.2 ms: frame slot 1 (frame reuse), serial N, in flight 33.0 ms` for each fence wait of 4 ms
  or more (`flush` is a mid-frame submit-and-wait); how long that slot's frame had been in flight tells a slow GPU from a
  slow wait.
- `[perf] swapchain #2 (resize): mode mailbox, supported fifo,mailbox,immediate, images asked 3 got 3 (surface min 2
  max 8), extent 2560x1440, window borderless, vsync 0` at every swapchain (re)creation; the reason is the first of:
  initial, resize, vsync setting changed, suboptimal or out of date (acquire or present), window image size differs.
- `[perf] present image 31.2 ms: sync_swapchain 0.1, lit_pass_record 0.3, queue_present 29.4` for each presented image that
  took `ROOD_PERF_STALL_MS` (default 12) or more, the first 300: its steps in order (`pc_cost_mark` in `vk_present.c`,
  `vk_core.c`, `boot_window.c`), each of 0.2 ms or more, and `after the last mark` for what no step names. A stall the
  sections above do not name (the slow-frame line shows `present` without a call under it) shows as the step it follows.
- The `[perf] GPU sections per frame:` line splits the presenter: `present` (the lit scaled pass), `aa`, `dof`, `grade`,
  `post`, `downsample`, `text` (held-back UI text and the backdrop copy), `brightness`, `photo`, `overlay` (Dear ImGui
  and the in-game panels), `capture`, `blit` (to the swapchain image); `vram` is a frame presented from native VRAM.
- `[perf] vk objects (live, +created since start): images 310(+9120) views ...` with each `frame work` line: live and
  ever-created images, views, buffers, memory, pipelines, samplers, descriptor pools, layouts, shaders, semaphores, fences,
  swapchains, acceleration structures, plus the arena's chunks, descriptor sets allocated and pool resets; the presenter
  uses push descriptors and dynamic rendering (no framebuffers). A count that climbs per room is a leak.

### The path-traced picture follows the game's frames

The picture the path tracer presents for a game frame does not depend on how many times the machine
presented it or how long it took. A paused game redraws at 60 Hz and after every served request, and
the interpolation draws several images per vsync, so the inputs are the game frame and the image's place
in it, never the present count or the wall clock:

- The GI frame index (the trace's random numbers), the temporal history and NRD's `frame_index` advance
  once per distinct (vsync, phase) image. `vrt_run` hashes everything the trace and the accumulation read
  (its uniforms, the lights, the camera, the accumulation settings) with the header's `vsync_count` and
  the phase; the same signature again is the same image, and the trace, the filter and NRD are all
  skipped together (`vrt.result` keeps the picture).
- Light animation runs on game seconds, `(vsync + phase) / 59.94` (`pc_frame_vsync_count`,
  `pc_frame_phase`: the present's own, 0 for what the game thread works out at a header fill, since
  `pc_present_phase` belongs to the render thread). The dev-panel setting `light_clock` ("Lights animate
  on the wall clock", `project_settings`) restores the wall clock for lights the game does not drive.
- The light budget's hysteresis counts game frames, the game's sky (read from VRAM and the game's tables)
  is read once per game frame, and NRD's `timeDeltaBetweenFrames` is a game frame (1/60 s per image
  interval).
- Test: `gi_repeat_smoke` (the GI target is bit-identical after many redraws of one game frame).

### Radiance cache (`rt_cache.glsl`, `rt_cache_update.comp`, `rt_cache_resolve.comp`)

The path-traced GI traces one ray a pixel and one bounce, so every pixel's light is one random hit's direct light and the denoiser
averages thousands of such speckles into a blotchy picture. The radiance cache (lighting key `gi_cache`) keeps the light in a hash table
instead, written from the published technique (spatially hashed radiance caching) and nothing else, and the pixels read it.

- **The table** is a storage buffer of `2^gi_cache_size` slots (48 bytes each: a check word, this frame's deposits as fixed point
  with a sample count, the resolved mean, its sample count, the frame it was last used in, the first hits' mean distance). A cell is
  keyed by the quantised world position of a surface point, the face its normal looks along (6 directions) and its distance level: the
  cell is `gi_cache_cell` world units wide up to `gi_cache_lod` from the eye and doubles every doubling of that distance, so detail is
  where you look. The key hashes to a slot (eight linear probes, 32-bit check word); deposits are atomic adds. A table that fills
  drops the deposits (the pixels fall back to tracing).
- **Two kinds of cell.** A *radiance* cell holds the light that leaves a surface point (its direct light from the lights, glows, sun and
  baked light, plus the albedo times the light the next vertex sends back), found by path vertices. An *irradiance* cell holds the light
  that arrives at a point the camera sees, from the paths that start there.
- **Update** (`rt_cache_update.comp`): each frame one pixel of every `1/sqrt(gi_cache_update)` tile (`gi_cache_update`, default 1/16
  of the pixels; a different pixel each frame) starts a cosine-weighted path of up to `gi_cache_bounces` vertices. At a vertex the
  path takes its direct light exactly as the GI's bounces did (`direct()`: the dynamic lights with shadow rays, the glows -- the
  game's torches and lanterns, `emitted()` -- the sun, and the baked light's bounce), and goes on. A path ends at the sky (the
  sky's light), after its last vertex (the light of the cell it meets next, if the cache has it), at a character or prop (a leaf, no
  cell), or at a *settled* cell (`gi_cache_settle` samples): the bounces past it are in the cache, so the path stops with the cache's
  value, except for `gi_cache_refresh` of the visits, which go on and sample the cell again. Then backwards: each vertex's light is
  its own plus the albedo times the next one's, deposited in its radiance cell, and what the first vertex returns is a sample of the
  pixel's own irradiance cell. Every frame's light therefore goes one more bounce round through the cache: many bounces for the price
  of a short path.
- **Resolve** (`rt_cache_resolve.comp`, one thread a slot): each cell's deposits join its running mean with weight `n / (min(seen,
  gi_cache_history) + n)`, so `gi_cache_history` samples is its memory (a light that changes still shows); a cell unused for
  `gi_cache_evict` frames is freed. The whole table is emptied when the room (scene serial) or a history cut changes.
- **Read** (`rt_trace.comp`): a pixel of the room (not a character or prop) reads its irradiance cell with no ray at all; each of
  `rays_per_pixel` reads is shifted along the surface by a random part of `gi_cache_jitter` cells (a stochastic filter between cells;
  its own cell when the shifted one is empty) and averaged. Pixels whose cell has fewer than `gi_cache_min` samples (the first frames
  of a room, characters) trace as before, their first hit read from a radiance cell when it has samples. The first-hit distance NRD
  wants comes from the cell. Shadow visibility, the baked-light visibility, AO and the signature are traced per pixel as before:
  only the indirect light comes from the cache.
- Not used by the progressive (studio) renderer, which stays the unbiased path tracer. The frame counter the update uses is the
  trace's frame index, so it follows the game's frames like the rest (`vrt_run` skips a repeated image before the cache runs).
- Settings (lighting quality keys; all but `gi_cache` are not part of a preset): `gi_cache` (Ultra: on), `gi_cache_size` (log2 slots,
  20), `gi_cache_cell` (32), `gi_cache_lod` (300), `gi_cache_update` (0.0625), `gi_cache_bounces` (3), `gi_cache_history` (32),
  `gi_cache_evict` (240), `gi_cache_settle` (4), `gi_cache_min` (2), `gi_cache_jitter` (1), `gi_cache_refresh` (0.1). RPC `graphics`
  takes them like every lighting key; the dev panel has the main ones under the GI settings. `gi_trace_debug 4` shows which pixels read
  the cache (green) and which trace (red).

### NRD (`vk_nrd.cpp`, `rt_nrd_in.comp`, `rt_nrd_out.comp`)

The "Ultra" denoiser, following NVIDIA's RELAX sample usage: NVIDIA NRD
4.18 RELAX diffuse over the path-traced indirect light, on the same Vulkan
device and command buffer as the rest of the frame (no readback):

- **Inputs** (`rt_nrd_in.comp`, at GI resolution, after our temporal and
  a-trous passes): the raw indirect irradiance of this update (albedo stays
  out: `scaled.frag` multiplies the nearest-sampled textures back, as for
  the filter) with the mean first-bounce hit distance (`rt_trace.comp`
  writes it, binding 10); world normals packed as
  `NRD_FrontEnd_PackNormalAndRoughness` (R10G10B10A2 encoding, roughness 1);
  linear view depth; world-space motion (previous - current: 0 on the room,
  characters and props through their previous pose, `rt_surface.comp`). No
  surface: view depth beyond the denoising range (NRD skips it).
- **Camera**: the GTE camera's rows carry different scales (X stretched for
  the pixel aspect) and NRD inverts view matrices as orthonormal, so NRD gets
  the normalized rows (Gram-Schmidt from the forward row) with the scales
  folded into its projection (`clip.w` = view depth; NRD's uv convention
  `clip.xy / w * (0.5, -0.5) + 0.5`). GI positions project back to their
  own pixels.
- **Output** (`rt_nrd_out.comp`): RELAX's radiance replaces the rgb of the
  filter's result; the shadow visibility (alpha) and the extra term (baked
  visibility, glow light) stay the filter's. With `nrd_glow` the glows'
  light goes through NRD too (and the extra term's glow becomes 0).
- **History**: reset (`CLEAR_AND_RESTART`) on a resize, a new room capture,
  a change of the lights (which lights, their type, reach and shadows, a
  position moved by 32 units or more: not their flicker or sway) or of the
  amounts that change the signal (baked bounce, emitter light, bounces), a
  camera cut (eye moved > 256 units or turned > ~37 degrees between
  updates), and after any update without NRD (denoiser switched). NRD's own
  timer reads the wall clock; it gets the monotonic time between updates
  (1-100 ms) instead.
- **Settings**: RELAX defaults (30 frames, fast history 6, anti-firefly on);
  `nrd_frames` sets the history (overlay "NRD history"). RPC `nrd_tune
  "key=value,..."` (or `ROOD_NRD_TUNE`) overrides RELAX settings for
  experiments (fast, phi, clamp, prepass, iterations, minlum, antilag,
  hitweight, fix, firefly).
- **Vulkan objects**: NRD's pipelines from its embedded SPIR-V; its
  descriptor sets (resources; constant buffer + immutable samplers)
  allocated per dispatch from a pool per frame slot; the constants in the
  frame's upload arena. Not push descriptors for the constants/samplers set:
  with them, history stopped accumulating (length stuck at 1, no validation
  message) whenever NRD's images were re-created after it had run once (a
  GI resolution change); the first instance was fine. The device enables
  `shaderStorageImageRead/WriteWithoutFormat` and extended storage formats
  when present (DXC declares NRD's storage images without formats).

Toggle: overlay Graphics > GI "Denoiser" (Off / Temporal + a-trous filter /
NVIDIA NRD RELAX; with NRD: "Glow light through NRD", "NRD history"), RPC
`graphics {gi_denoiser: "nrd" | "filter" | "raw"}` (the reply reports
`gi_denoiser`, `gi_denoiser_active`, `nrd_built`, `nrd_available`; the old
`gi_denoise` bool maps to nrd/raw), project settings key `gi_denoiser`
(0 raw, 1 filter, 2 NRD). "NRD" is the default (`pc_gi_denoise` 2); where
NRD cannot run (built without it, no ray queries, or NRD failed to
initialize) it means the filter.

Other signals: SIGMA (NRD's shadow denoiser) wants one light's penumbra per
input; our visibility is a weighted mix of every shadow-casting light (and
the baked visibility a mix of contact occlusion and glow shadows), so they
keep the filter. The glows' light through RELAX was less steady when still
and further from the reference while walking, so `nrd_glow` is off by
default. Light sampling: direct
light sums every dynamic light (no selection noise) and one glow is picked
per pixel in proportion to its unshadowed contribution (power x falloff x
cosine), which already acts as a power-weighted emitter CDF.

**Building it.** NRD is under the NVIDIA RTX SDKs license (redistribution
under terms "at least as protective" as NVIDIA's), so it is never vendored
or committed: `pc/tools/nrd/CMakeLists.txt` (ours) downloads it with CMake
`FetchContent` at commit `7033ffbc48dbd74713194555abc13da8d7de4bcb` (the
archive's SHA-256 is checked) into `pc/build/nrd` and
builds `libNRD.a` + `libShaderMakeBlob.a` (static, oct-packed normals,
linear roughness, no quad intrinsics, SPIR-V only). NRD's CMake fetches
ShaderMake (pinned commit), MathLib (tag v11) and DXC (v1.9.2607), which
compiles NRD's HLSL shaders to SPIR-V embedded in the library: our vendored
glslang (`vk_shaders.py`) only compiles our GLSL, including the two NRD
adapter passes, and never sees NRD's shaders. `build_boot.py --arch 64`
calls `pc/tools/nrd.py`: the first build needs network access (NRD ~5 MB,
DXC a ~500 MB download unpacking to ~1.7 GB) and a few minutes; DXC is
deleted after a successful build (`pc/build/nrd` keeps ~40 MB), and later
builds reuse the libraries without running CMake (a stamp of the pin and
options). `--nrd auto` (default; `$ROOD_NRD`): build without NRD when the
fetch or build fails (warned once, remembered until `--nrd on`); `--nrd
on`: fail instead; `--nrd off`: without NRD (`vk_nrd.cpp` compiles to a
stub, the denoiser setting falls back to the filter). Log:
`pc/build/nrd/rood-nrd-build.log`.

Test: `pc/tests/nrd_smoke.py` (run.py suite `nrd_smoke`; skipped without NRD):
the first room with a light in view; NRD runs, history accumulates, energy is
kept, consecutive updates are far steadier than the raw samples, switching
to the filter and back restarts the history, a GI resolution change
re-creates NRD and it recovers, no validation messages. RPC `gi_dump {path, light: true}` dumps the raw and
displayed indirect light and NRD's history length per GI pixel.

### Many lights (`light_list.h`, `rt_lights.glsl`, `scaled.frag`)

A room's fixtures can be dozens of lights (the octagonal candle hall, zone
26 room 0, has 67 candles; a town square a dozen lanterns). On Vulkan
with ray queries every light counts, at a cost that stays nearly flat:

- **One list**: `pc_lights_list` (lights.cpp) packs every enabled light of
  the frame (plain lights, every light of every actor, the editor's ghosts)
  into `pc_light_gpu` records (position and reach, colour times intensity
  and type, direction and cone, rect extents and the light's own size, the
  fixture's shadow skip, shadow flag), up to `PC_LIGHTS_MAX` (1024). Its
  order is stable (the room file's), so per-pixel bits keyed on it (the
  lighting signature) stay put from frame to frame. The present pass and
  the trace each get it as a storage buffer from the frame arena (binding
  16 of the present, 11 of the trace, 10 of the haze).
- **Textured windows** (`window_pattern.glsl`, `window_pattern.h`): generated
  rects carry texture-key/UV triangle references, not extracted mask grids.
  CPU packing conservatively integrates the live emissive map into a 256-cell luminance CDF,
  preserves its mean radiance in the light colour, and supplies a directional
  aperture's incident vector/angular spread. `pc_light_gpu` is **1152 bytes**:
  the original 112-byte prefix, 64 `vec4` CDF values and one `vec4` direction.
  Conservative source-texel integrals are cached by mapping/grid, catalog/map
  generation and live texture content; changing a painted channel invalidates
  the cache, and palette-qualified identities never choose an unrelated use.
  Keep the present, trace and particle shader strides identical. The present
  now uses the same packing function as tracing. Pattern/mode/mean/direction
  changes invalidate NRD history. A receiver's finite angular footprint
  is integrated over the mask and shadow samples are conditioned on its bright
  area, giving projected structure with distance-dependent softness; diffuse
  mode only changes source distribution. See [Emissive.md](Emissive.md#patterned-window-apertures-vulkan)
  for controls, intensity semantics and the visual/perf harness.
- **Direct light, unshadowed** (`scaled.frag`): every light's falloff,
  cosine and cone per pixel (ALU only; most lights are out of reach of a
  given pixel and cost a compare).
- **Light shapes** (`light_shape.glsl`):
  a spot fades from its inner cone to its cone (inner 0: the outer quarter
  of the cone's cosine range, the old edge); a rect lights only in front of
  it, times its barn doors: per axis, the share of its width a point sees
  past the two doors (length and angle from its facing). They travel in
  slots the list had free: a spot's `right.x` (cos of the inner half angle),
  a rect's `dir.w` and `right.w` (length x cos and sin of the doors' angle).
  Every evaluation (present, trace, GI bounces, haze, probes) multiplies the
  falloff by it, so traced and mapped shadows need nothing new. The fog
  volumes' own renderer (`fog_volume.glsl`, three vectors per light) keeps
  the old spot edge and has no barn doors.
- **Shadows** (`visibility()` in `rt_trace.comp`): the present multiplies
  the shadow casters' unshadowed sum by one traced visibility, the ratio
  `sum(w_i V_i) / sum(w_i)` with `w_i` each caster's unshadowed luminance at
  the pixel. When at most `EXACT_LIGHTS` (8) casters reach the pixel each
  is traced `shadow_samples` times, as before (zone 9's rooms trace the
  same rays). Past that, `8 x shadow_samples` shadow rays go to
  casters picked in proportion to `w_i` (inversion of the running sum): an
  unbiased estimate of the same ratio whose noise the temporal accumulation
  and filter average out. Rays per pixel are bounded whatever the count.
- **GI bounces** (`direct()`): up to 8 lights each traced; past that one
  light per bounce hit, picked in proportion to its unshadowed light
  (weighted reservoir sampling in one pass, weight `all / w_pick`).
- **Haze** (`rt_haze.comp`): every light and glow is a candidate for the
  froxel's single shadow ray, picked the same way in one pass.
- **Signature**: one bit per caster that reaches the pixel, the first 12 in
  list order (with 12 or fewer lights in the room, one bit per caster).
- **Flicker**: the visibility is a ratio of the same lights' weights, so a
  candle's flicker changes the unshadowed sum (exact, every frame) but
  hardly the ratio; nothing is reused across frames that would smear it.
  No reservoir reuse between pixels or frames (ReSTIR) is needed at these
  counts; it is the next step if rooms ever hold hundreds of shadowed
  lights.

Paths without ray queries keep a budget (`lights.cpp`): the present takes every light unshadowed and renders
shadow maps for the most important casters (`pc_lights_shadow_pick`). Past a budget the most important are
kept: brightness x (reach / distance from the camera)^2 (1 inside its reach), x 0.3 for a light whose sphere is
outside the view cone, x 1.5 for lights kept last frame (hysteresis: no popping as the camera moves).

### Sun and sky (`environment.cpp`, `environment.glsl`)

Outdoor rooms have a directional **sun** (the moon, mostly) and a **sky**
(per room: `env sun` / `env sky` items of the lighting layers,
lighting/README.md "Environment"; generated for rooms open to the sky by
`pc/tools/outdoor.py` + `generate_lighting.py`; README "Sun and sky").
The renderers read one packed record per frame, `pc_env_gpu_get`
(environment.h): the direction toward the sun (world, y down) and its
angular radius, its colour x intensity and whether it casts shadows, the
sky's zenith / horizon / ground radiance x intensity, its sun tint and the
ambient fallback's strength. It is appended to the trace UBO
(`rt_lights.glsl` `Trace`: the path tracer, the haze, the probes), the
present UBO;
`pc/shaders/vulkan/environment.glsl` is the shared GLSL. A room without them:
the record is zeros and nothing changes.

- **Not one of the lights.** The sun stays out of the light list and its
  many-light sampling (`light_list.h`, `direct()`, `visibility()`), so it
  always gets its own rays and never competes with a candle for one.
  `rt_trace.comp`:
  - *Direct light*: the present adds `sun colour x max(n.L, 0) x
    visibility`. `visibility_with_sun()` folds the sun into the traced
    visibility as one more term of the same ratio `sum(w V) / sum(w)` (its
    weight: its unshadowed luminance at the pixel), with `shadow_samples`
    rays to points of its disc (uniform over the cone of its angular
    radius: soft shadows that widen with distance from the blocker); so the
    present's single traced visibility covers the lights and the sun, and
    where only the sun reaches (a street with no lantern) it is exactly the
    sun's. The signature gets bit 19 (the sun's centre ray), so a moving
    sun shadow (Ashley's) rejects history like a light's.
  - *Bounces*: every path vertex gets `sun_light()` (one ray to its disc)
    besides `direct()`; every probe ray's hit too (`probe_trace.glsl`).
  - *Sky*: a GI ray that leaves the room returns `env_sky(d)` (zenith ->
    horizon -> ground, plus `sun_tint` x the sun's colour around it; never
    the sun's disc, which is sampled directly) times its throughput, so a
    floor under an arch or a canopy sees less sky: sky occlusion is the
    trace. NRD's hit distance counts such a miss as 4096 units. The probes'
    misses store the sky's radiance, and `probe_state.comp`
    gives the sun and sky a steady share of the probe's flicker scale (they
    never flicker). The NRD and probe history hashes include the record, so
    an edit restarts them once.
- **Without traced shadows** (Low/Medium; no ray queries): the sun's **shadow map**, one 1024 x 1024 orthographic
  map along the sun covering the room's bounding sphere, with the room and
  this frame's casters (`shadows.c` `pc_shadow_sun_matrix` +
  `pc_shadows_sun_update`; a tile below the cube rows of
  `vk_shadows.c`'s atlas, drawn with the cube pipeline). The cube maps'
  shader is reused: the "light" is a far point along the sun, and distance
  to it grows monotonically along each texel's ray, so it compares as a
  depth. Lookup: 8 rotated taps (`env_sun_map_visibility`), radius from the
  sun's angular size, slope-scaled bias. Redrawn only when the room, the
  casters or the sun change. Shadows Off: unshadowed.
- **Sky without GI** (no path tracing and no probes): `env_ambient(n)`, a
  hemisphere term (sky mean for upward faces, ground for downward, x
  `ambient`, 0.5-0.6) times the screen-space AO where it is on. Subtle by
  design: there is no occlusion beyond the AO.
- Energy: a GI pixel's indirect light is the cosine-weighted mean radiance
  arriving, so an open floor under a uniform sky of radiance L gets L x its
  albedo; `pc/tests/sky_smoke.py` checks that no surface exceeds the brightest
  sky, that NRD's displayed light keeps the raw samples' mean and that the
  probes bring the sky too.
- **Haze**: the sun and the sky light it with their own rays (next section).

### The game's sky (`environment.cpp` `game_sky`)

The sky's colours come from what the game itself draws behind the room
(`env sky source=game`, the default) instead of hand-picked gradients; the
generated and authored zenith / horizon / ground stay as the `manual`
colours, used where the game draws no sky or when a room picks
`source=manual`.

**What the game has, per room.** Every room's MPD section B
(`_mpdRoomSectionB`, 146C.h) starts with five colour words (`0x00BBGGRR`)
and a rotation (`unk14`, three angles; zero in every room). On room load
`vs_field_initializeRoomBackgroundColors` sorts the room into one of:

- **the gradient sphere** (the five not all equal): `vs_field_setRoomBackgroundColors` copies
  them to `vs_field_backgroundGradientColors` and writes them into the 34-vertex mesh `vs_field_legacyBackgroundGradientPackets`
  as five rings (the renderer's own mesh, `pc/assets/environment/sky_dome.txt`): the zenith pole (y -409), a ring of 8 at 26.5 degrees up,
  16 on the horizon, 8 at 26.5 down, the nadir pole. `vs_field_drawRoomBackground` places
  it about the eye each frame: it hands the renderer one `PC_ITEM_SKY` item (`sky_native.inc` in draw_items.c) that builds and draws
  it as 64 Gouraud triangles, untextured, without perspective, behind
  everything: the field's only clear. Colours are 0..255 as drawn.
- **a flat backdrop** (all five equal and non-zero): a 320 x 240 `POLY_FT4`
  of one texel (u,v 248, tpage 0x11, CLUT 0x38B1), tinted `128 + 4 x
  vs_field_roomTintState` while `vs_field_roomTintState.unk6` is set.
- **nothing** (all five black): the black sphere; the set fills the view.

Scripts change the colours at run time: the background fades of main.c
(`vs_render_transformBackgroundGradient` / the `_clutState.bg*` animation) rewrite `vs_field_backgroundGradientColors`
through `vs_field_setRoomBackgroundColors`, frame by frame. A **panorama** replaces the sphere
while a script turns it on (`vs_field_setTiledBackgroundEnabled` sets `vs_field_isTiledBackgroundEnabled`) and its two
files (section 0x10: a TIM uploaded at texture page `vs_field_legacyBackgroundTexturePage`, its CLUT
at row 238 (0x3BB0), and a tile layout, `vs_field_loadedBackgroundLayout`) are loaded:
`vs_field_drawRoomBackgroundTiles` draws up to 31 x 31 tiles of 32 x 32 screen pixels, each a
texture rectangle (`uv`) modulated by four corner colours, wrapping every
1024 pixels across, scrolled by the camera's yaw and pitch (x: yaw x
`vs_field_backgroundParallaxScaleXFixed12` / 4096 - `vs_field_backgroundOffsetX`, y: `vs_field_backgroundOffsetY` - pitch x `vs_field_backgroundParallaxScaleYFixed12` /
4096; scripts set those with `vs_field_setBackgroundParallaxScale` / `vs_field_setRoomBackgroundOffset`), rolled
with the camera, over a black TILE.

Over the disc: 48 rooms have a gradient sphere (the town in zone 32: light blue above, black from the horizon
down; the ending's blues and greens; the prologue's dark ones), 29 a flat backdrop (Snowfly Forest, zones 40 and
41: grey 128), 344 black, and 6 panorama files (the prologue, shown while the opening's scripts turn them on).

**Derived sky.** `game_sky()` reads the live state each frame (weak
imports `vs_field_backgroundGradientColors`, `vs_field_isSolidBackground`, `vs_field_roomTintState`, `vs_field_isTiledBackgroundEnabled`,
`vs_field_legacyBackgroundTexturePage`, `vs_field_loadedBackgroundLayout`; VRAM through `pc_native_vram`):

- the panorama when it is on: the mean colour, as drawn (CLUT texels x
  corner colours / 128), of its top, middle and bottom tile rows (zenith,
  26.5 degrees, horizon), black below;
- else the flat backdrop: its texel through the CLUT, tinted, for all five;
- else the sphere's five rings from `vs_field_backgroundGradientColors`;
- all black: no game sky.

zenith = the first ring, horizon = the third; the ground stays the room's
own `ground` (light from below the horizon is the terrain's: the lower rings
are only what the game draws past the set, and the forest's flat grey there
lit shadowed air from below and washed out its sun shafts).
Radiance = colour / 255 x `game_scale` (0.25)
x `intensity`. The sun, `sun_tint` and `ambient` are unchanged.

Everything downstream is the existing record: `pc_env_gpu_get` fills
`zenith/horizon/ground` from the derived colours, so the path tracer, the
probes, the haze and the non-traced ambient all take it, and
`pc_env_hash` (NRD's and the probes' history keys) changes exactly when the
derived colours do (a script fade restarts history each frame it changes
them, as an edit does). A room without `env sky` gets zeros whatever the
game draws; one with `env sky` but no game sky gets its manual colours.

Tunable: `env sky source=game|manual game_scale=0.25` in the lighting
layers (lighting/README.md "Environment"), the Atmosphere tab (Colours
from, the game's rings as swatches, Game scale, Copy to manual), RPC
`environment {sky: {source, game_scale}}` (the reply's `sky.game`: kind
`sphere | flat | panorama | none`, its rings and the derived three;
`sky.using`). Test: `pc/tests/game_sky_smoke.py`.

### The baked shadow (`scaled.frag` `baked_shadow`)

It applies only in rooms open to the sky (the environment defines a sun/moon or a sky, `pc_env_open_sky`): there the traced light has nothing above to stop it and the baked darkness stands in for the missing occluders. Indoors the ceiling already shadows the sky, GI and glows, and a glow's light on a dark-baked floor stays (emissive_smoke).

The PS1's vertex light is the artists' answer to how much light reaches a
room surface. The light we add (the sun and sky, the indirect light and the
glows, the dynamic lights) does not know it: in a set open to the sky
(2/0, the opening's courtyard) nothing above the far floor slab occludes
the moon, the sky or the path tracer's rays, so a slab the original shows
barely visible, in shadow, would be lit into a floating plane. The present pass
lets the baked light shade the added light: where a textured **room**
surface (G-buffer normal alpha 1: never characters, props or effects) is
baked darker than `baked_shadow_level` (1: the neutral 128; its brightest
channel, so a coloured lantern-lit wall counts as lit), each added term
fades as `(baked / level) ^ baked_shadow_curve`, by its own strength:

| Room setting | Default | Fades |
| --- | --- | --- |
| `baked_shadow_level` | 0.8 | the baked light from which a surface is open to the added light (0: off) |
| `baked_shadow_curve` | 1.5 | how fast it fades below the level |
| `baked_shadow_sky` | 1 | the sun's direct light and highlight, the sky's ambient term |
| `baked_shadow_indirect` | 1 | the traced or probe indirect light and the glows' light |
| `baked_shadow_lights` | 0.5 | the dynamic lights (lanterns, the user's lights: half, so a light placed by a dark wall still shows) |

They are room settings (`room_settings.cpp`: per room in the lighting
layers as `set baked_shadow_level value=...`, project defaults, the editor's
Lighting page; RPC `room_settings {baked_shadow_level: 0}` and `"default"`).
The traced shadows, AO and haze are unchanged; the haze in front of a
surface is the air's (the courtyard's moonlit haze still greys the far slab
a little). View mode 11 (editor: View > Baked shadow) shows the three
factors as rgb.

### Haze, ground fog and sun shafts (`atmosphere.cpp`, `medium.glsl`)

The air of a room is one participating medium, packed per frame by
`pc_medium_gpu_get` (`atmosphere.h`: 165 vec4s, plus one small 3D texture, `pc_medium_texture`: the detail noise and the interactive fog's fields, binding 11 of `rt_haze` and 17 of `scaled.frag`; `medium.glsl` reads them
through the includer's `MEDIUM(i)`; appended to the haze's and the
integrate pass's UBOs and the present UBO):

- the **haze**: uniform inside the room's bounds (room setting
  `haze_density`; the lighting quality picks the traced or the Low density),
  `haze_outside` of it (default 1) above the floor grid's cells without a
  floor, and fading out within `haze_under_floor` units under the floor
  (below, "The room's interior and the void"; with `haze_interior` 0 the
  whole bounds);
- the **ground fog** (`env fog`): `density x exp(-(base y - y) / height)`
  above its base (y down), its base `offset` units above **the floor under
  the point** (`scene_capture.c` `pc_scene_floor_grid`: a 24 x 24 top-down
  grid over the room's bounds, per cell the lowest up-facing level face,
  each cell the lowest of its 3 x 3; cells without a floor (no up-facing
  face up to `haze_interior_slope` degrees that is not a black shell)
  stay empty: no fog over them (the void outside the walls); holes up to
  twice `haze_interior_fill` cells across count as floor (a closing,
  `floor_grid.c`); every cell still has a height (the lowest of its 3 x 3,
  then grown outward); packed two 12-bit steps per float, the height (with
  `haze_interior`: 11 bits of height and a no-floor bit), bilinear in
  `medium_floor`; below, "The room's interior and the void"), and under
  its base fading within one more scale height
  (no column holds an unbounded depth of it), times drifting **wisps**:
  three octaves of gradient (Perlin) noise with a quintic fade and an
  integer hash, the coordinates domain-warped by one more slow octave
  (curling wisps, not round blobs), squashed vertically into sheets, mean
  1, `noise` its amount; the field drifts with the wind in world units per
  *game* second (`atmosphere.cpp` `medium_time`: vsyncs / 59.94, so it
  stops with the game, follows fast-forward and never depends on the
  presented frame rate; default wind 4,0,1.5, the moods 1-3 units/s), the
  finer octaves a little faster, the warp evolving slowly;
- up to 16 **fog volumes** (`fog <id>`): boxes (turned about y) or
  ellipsoids, a smoothstep edge over `edge` of their half size, their own
  wisps; the first 8 are drawn by their own renderer (record 4.w: the
  first volume the haze passes include; below, "Fog volumes' own
  renderer"), the rest by the haze;
- per point: extinction, a scattering colour (density x albedo) and an
  emission (each part's `fill` light, and where nothing traces the sky its
  mean radiance x `sky` x 0.5 for the cover it does not see);
- **limits** (record vec4 88; room settings, `atmosphere.h`), applied by
  every integrator (froxel integrate, `low_haze`, ptgi.c's march): the ray's transmittance never falls below
  1 - `haze_max_opacity` (`medium_step` ends the step where it reaches it,
  so the light stays consistent with it), the light scattered toward the
  eye passes a soft knee at `haze_max_light` (`medium_limit_light`, luminance),
  the phase function peaks at `haze_max_forward` (`medium_phase`), and the
  sun's in-scattering in shadowed air keeps 1 - `haze_shafts` of it
  (`medium_sun_visibility`: the shafts' contrast).

`pc/tools/atmosphere_sweep.py` checks every room with a haze or a ground fog from the game camera and from a
free camera orbiting Ashley at 8 yaws, alternately looking down and level, and toward the moon: detail is the
Weber contrast of the gradients with / without the atmosphere (it must stay >= 0.5), veil the share of pixels
where the atmosphere's light is over 40/255 and brighter than the scene (<= 0.3). The `atmosphere_sweep` suite
runs four rooms.

#### The room's interior and the void

The game cuts away the camera-side walls (as on the PS1), so the void around the room (the black shells, each
wall's thickness, top and outside, every vertex colour 0: Native_Rendering.md "Seeing into rooms") is in view.
The air must not glow there: the ground fog would follow a floor grid whose empty cells grow from their
neighbours, the haze would fill the room's bounds box, and the shells would take the haze like any wall. Three
layers keep the medium to the room, each a room setting (data, the
Room settings panel's Atmosphere page, RPC `environment {haze: {interior,
interior_fill, interior_slope, interior_edge, outside, under_floor, void,
void_level}}`, booleans or numbers, and the reply's `haze` object), on by
default; with `haze_interior` and `haze_void` 0 the grid has 12-bit heights over every cell and there is no
void test:

1. **The floor grid knows where the room is** (`scene_capture.c`,
   `floor_grid.c`; `pc_scene_floor_cells`): a cell has a floor where an
   up-facing face covers it no steeper than `haze_interior_slope` (37..89
   degrees, default 60; heights still come from the level faces, |n.y| >=
   0.8 |n|). With `haze_interior` on, black shells (room groups whose every
   captured triangle has vertex colour 0 and no raw texture: `room_native.c`
   `group_is_black`'s test, per group, so a black face in a lit group still
   counts) count for neither, so the fog no longer lies on black wall tops;
   off, they count as before. A closing with a square of radius
   `haze_interior_fill` cells (0..4, default 1) fills holes up to twice
   that across (past the grid's edge counts as floor while eroding only
   next to an edge cell with a floor, so a floor reaching the bounds keeps
   its edge and an empty strip along the edge stays empty; a concave corner
   is never filled). The RPC reply's `fog.floor_grid.occupied` lists the
   cells (0 empty, 1 floor, 2 a filled hole).
2. **The medium keeps to the interior** (`haze_interior`, default 1;
   `medium.glsl` `medium_room_air`, one look-up of the grid per sample):
   the cells pack their heights in 11 bits plus a no-floor bit (the cells
   without a floor keep the heights grown from their neighbours'). The
   ground fog is multiplied by the cells' bilinear floor share through a
   smoothstep around a half (`haze_interior_edge`, 0 hard .. 0.5 a cell
   each side, default 0.2; the edge is at most one cell, bounds / 24, off
   the true wall). The uniform haze keeps `haze_outside` (0..1, default 1)
   of itself above the cells without a floor: the game camera usually sits
   outside the room's walls (that is why they are cut away), and that air
   between it and the room is part of every room's tuned mood; 0 confines
   the haze to the interior too. Under the floor the haze fades out within
   `haze_under_floor` units (0..256, default 32): under the column's own
   floor over the interior, under the room's lowest floor (record 165.w)
   over the cells without one, so the void below the room is clear but the
   air down to the floor is not. The grid is packed for the ground fog,
   for the haze with the interior on, and for `haze_debug 2`; a haze
   without the interior needs no grid look-ups (`medium_maybe` returns at
   once). `fit_to_floor` and `atmosphere_sweep.py`'s `floor_at` read the
   heights, unchanged.
3. **Void pixels keep the room's air only up to where their ray leaves the
   interior** (`haze_void`, default 1; `medium_void_pixel`,
   `medium_void_reach`, `scaled.frag`): a present pixel is
   void when nothing is drawn there (depth 1), or its G-buffer shade is a
   lit 3D surface (shade alpha 0.5 flat or 1 textured; never 0.25 emissive
   or 0 unlit) whose vertex colour is at most `haze_void_level` (0..32 of
   255, default 0: exactly black): what the PS1 draws black whatever its
   texture. Such a pixel's ray is sampled at 16 points from its surface
   back toward the eye; the last one in the room's interior air (inside
   the bounds, over the cells with a floor, at most `haze_under_floor`
   under it) is its reach, and the haze (the traced froxels at that depth,
   or haze Low's march to that point) stops there. The void past a cut-away wall, whose ray
   never crosses the room, keeps none of it: clean darkness. A black
   doorway, pit or prop seen across a fogged floor keeps the fog in front
   of it, so it is never cut out of the fog with a hard edge. Without the
   interior the reach is 0 (void pixels keep none of the room's air). Depth
   1 pixels never had the haze in the present (only its debug view). This
   works without group ids in the G-buffer. The present fills its medium
   record every frame, so every haze path reads the switch.

**Fog volumes keep to the room too** ("Confine to room", per volume, on
by default). A confined volume's
density (`medium.glsl` `medium_confine`: in `medium_volume` and
`medium_volume_coarse` for the haze passes, in `fog_volume.glsl`
`fv_density` for its own renderer and its light grid) is multiplied by the
room's interior exactly as the ground fog's is: inside the room's bounds,
the cells' bilinear floor share through the same soft edge
(`haze_interior_edge`), fading out within `haze_under_floor` units under the
column's floor. And on a void pixel (`medium_void_pixel`) the confined
volumes stop at the ray's reach (`medium_confined_reach`, the haze's
`medium_void_reach`; a pixel with nothing drawn at once, as the haze never
lies there), in the own renderer's march too
(`fv_march`'s `t_confined`: `fogvol_march.comp` reads the shade target,
binding 7), so a volume over the floor seen in front
of a black doorway keeps its fog there but none shows over the void. The
record: the volume's fill.w + 16 (`medium_volume_confined`; + 8 a sphere,
the field's layer + 1). The floor grid is packed whenever a drawn volume is
confined and the interior is on (with no haze and no ground fog too). With
`haze_interior` 0 a confined volume has no grid look-ups and no
void stop; `haze_void` 0 keeps the clip to the interior but drops the void
stop, as for the haze. Off (a lighting item's `confine=0`, the Details'
Basics "Confine to room", RPC `environment {volumes: [{id, confine}]}`, the
reply's `confine`): the volume draws wherever it is, for one meant to sit
outside the room (over a pit, beyond a window); the volumes past the first 8
(the haze passes) still stop at a void pixel's reach either way.
**Fit to floor area** (Details; RPC `environment {fit_volume: id}`) and the
**Library's fog drop** (`editor_library` `volume_drop`, RPC
`editor_library {action: floor}`) fit to the floor grid's cells with a floor
(`pc_scene_floor_cells`) connected to the one under the volume (a cell
without a floor starts from the nearest one with a floor) within 12 units of
its height, and of those the largest box of cells around the start whose
cells lie at least 90 % on that area (a ragged or L-shaped floor's bounding
box would hang over the void). The
drop's fallback (no level area there) is the extent of the cells with a
floor, not the bounds.

The record: 90.w the switches (`PC_MEDIUM_GRID` 1, `PC_MEDIUM_INTERIOR` 2,
`PC_MEDIUM_VOID` 4; `medium.glsl` `MEDIUM_FLAG_*`), 6.w
`haze_under_floor`, 7.w the void's level, (level + 0.5) / 255, 165 the
room's air (x `haze_outside`, y z the interior's edge, w the room's lowest
floor): 166 vec4s (`PC_MEDIUM_VEC4S`, every shader's `medium_[]`).
`pc_medium_hash` includes the interior's settings and the scene serial
(the haze's history restarts when the interior changes).
**`haze_debug 2`** (RPC `graphics {haze_debug: 2}`, Atmosphere tab "Show
where the room's air is") paints red where a pixel is void, green the
interior share at the surface, blue a void pixel's reach.

Left as they are: dynamic lights may still add a little light to a black shell; the post profile's depth fog
(`depth_fog_*`, off by default and in no room's profile; a camera-distance tint over every pixel, the far plane
included) is a separate effect; `ptgi.c` still marches the haze on void GI pixels.

Tests: `pc/tests/void_fog_smoke.py` (warps to the Undercity spot; the void from the vertex colours, `view_mode 4`)
checks that the room's fog and haze leave the void black while still dimming the floor, that `haze {interior:
false, void: false}` brings the old mist back, that `haze_debug 2` marks the void red and the floor green, that
a fitted, confined fog volume is black over the void and a volume with `confine` off shows there, and that Fit
to floor area and the Library's drop stay on the cells with a floor. The CTest probe `floor_grid_probe` checks
the floor cells (an L-shaped room, holes, fill 0..2, empty strips along the grid's edge).

Traced (haze High; ray queries):

- `rt_haze.comp` stores, per froxel, the light arriving per unit of
  scattering times the phase (Henyey-Greenstein, g = `haze_anisotropy`):
  the picked light or glow with its shadow ray, **the sun** (one ray to a
  point of its disc: shafts behind arches, branches and characters) and
  **the sky** (one ray in a direction over the sphere, `env_sky` x `sky`
  where it escapes: the air under a canopy, an arch or a roof loses the
  sky, which keeps the shafts' contrast). Samples: interleaved gradient
  noise over the froxels offset by the R2/R3 sequences per frame (blue-noise
  jitter, stratified in time) inside the cell and over the disc; froxels
  where the medium cannot be (`medium_maybe`, its noise at its peak) skip
  everything. History: the reprojected previous volume; it restarts when
  the medium's items or the sun change (`pc_medium_hash`, `pc_env_hash`).
  Every random choice (the jitter, the light picked, the point on it, the
  sun's and the sky's rays) cycles through 16 frames and the history keeps
  96 % a frame while the froxel stays put (`pc_haze_history` 0.04; up to
  30 % new as it moves over 1.5 cells): a still picture converges to the
  cycle's average and stays still.
- The froxel stores the medium's own contribution, not just the light:
  rgb = scattering x the light arriving + emission per unit length, a =
  extinction (both x 1000 for half floats; a + 1 marks valid history),
  evaluated at the froxel's jittered point and blended over frames with the
  reprojected history, so each froxel converges to the medium's **average
  over its cell**.
- `rt_haze_integrate.comp` walks each column front to back, one
  Beer-Lambert step per slice with that average (a 3 x 3 tent over the
  neighbouring cells and a 1-2-1 over the neighbouring slices first): `T x L x (1 - e^(-ext d)) / ext`,
  transmittance `e^(-ext d)`, the limits applied. The present samples it at
  each pixel's depth (bilinear in the cell, linear between slices):
  depth-aware by construction, and the PS1 texels are never filtered.

Fog volumes' own renderer (`vk_fogvol.inc`, `fog_volume.glsl`; every
quality with haze on; design: `pc/docs/plans/2026-10-14-fog-volume-renderer.md`):

- `fogvol_light[_rt].comp`: per volume (up to 8) a 32^3 grid over its
  turned box, two RGBA16F 3D images (32 x 32 x 256: one 32-slice slab a
  volume) of the transmittance toward its six lights (a: 0-3, b: 4, 5), the
  sun or moon and an ambient term (b.zw): 8 steps of its full density
  toward each, 6 in two of eight mostly-upward directions a frame for the
  ambient; with this frame's acceleration structure (the path tracer ran)
  an any-hit ray to each light and the sun. Half the cells a frame (a
  checkerboard), each at a jittered point, blended (35 %); a volume's change
  or a light changing slot restarts its cells (`pc_fogvol_info`).
- `fogvol_march.comp`: an RGBA16F image at `fog_volume_resolution` of the
  internal resolution (light, transmittance) and an RGBA32F one (the scene
  depth it marched to, where its light comes from): the ray's parts inside
  the volumes (box/sphere intersections, merged), `fog_volume_steps`
  samples spread over them, offset by interleaved gradient noise + the
  golden ratio x (frame mod 16), up to the depth under the pixel (the
  scaled target's; 2D and nothing drawn: the volumes' far side); per
  sample each volume's density (`fv_density`), its lights through the grid
  (`fv_shade`: Schlick phase, a multiple-scattering octave with g / 2 and
  the square root of the transmittance, a halo near each light, the
  ambient x (0.5 + 0.5 its grid term), fill, glow), Beer-Lambert, its own
  opacity cap; it stops under 0.3 % transmittance.
- `fogvol_temporal.comp`: the march filtered over its 3 x 3 neighbours of
  a similar depth; the fog point reprojected into the previous camera; the
  history there (bilinear) unless the scene depth behind it is not what
  this pixel's scene point had (6 % + 6 units: disocclusion, a character
  moving across), clamped to the neighbourhood's mean +- 1.25-4 sigma
  (wider while still), weight max(1 / frames, `fog_volume_history`) up to
  64 frames; ping-pong images.
- `scaled.frag` `fogvol_at`: the 2 x 2 march pixels around each pixel,
  bilinear x exp(-|depth difference| / (3 % + 4)), the closest depth when
  none matches; `c x T + L` before the haze (bindings 18, 19).

Low (Medium preset; Vulkan without ray queries; nothing traced this frame):
`low_haze` in `scaled.frag`, 8 IGN-jittered steps of the
medium per pixel, every light unshadowed, the sun through its shadow map
(`env_sun_map_point`, one tap) or unshadowed, the sky as the emission above.

Debug: RPC `graphics {haze_debug: 1}` (editor: "Show the haze alone") draws the haze's light alone over black;
`environment {fog_time}` stops the drift (tests). `pc/tests/atmosphere_smoke.py` checks that fog light follows its
height, volumes light only their bounds, save and reload, the forest's generated fog, the moon's shafts and
steady frames.

**Particles** (`vk_particles.inc`, `particles_main.glsl`; pc/docs/Particles.md):
the port's dust motes are one compute pass after the fog volumes' passes
(perf section `particles`), only when a room's emitters draw motes (Dust Off:
no pass, nothing bound). Two pipelines: `particles.comp` (motes lit
unshadowed) and `particles_rt.comp` (`PARTICLES_RT`: a ray query per light
source and the sun, against this frame's acceleration structure, when the
path tracer built one). Bindings: 0 the UBO (`particle_math.h`
`pc_particles_gpu`: emitters, camera, sun and sky, glows, the floor grid), 1-3
and 9 `rt_common.glsl`'s (the TLAS, triangles, VRAM, movers; declared but
unused without ray queries), 4 the light list (`pc_light_gpu`), 5 the key
image (R32_UINT, a texel per game pixel of the display, cleared to
`0xFFFFFFFF` with `vkCmdClearColorImage` first), 6 the colour image (RGBA32F,
256 x 64, a texel per mote). One invocation per mote evaluates its closed form
(`particles_sim.glsl`), lights it, writes its colour and, when it is lit,
`imageAtomicMin`s `depth << 16 | mote` into its game pixels. The present pass
binds the two images at 21 and 22 and `scaled.frag` composites them
(`particles.glsl`: whole game pixels, depth-tested, before the fog volumes
and the haze).

## Open issue: single sub-pixels change with the binary's layout

A build that differs from another only in code that never runs can draw a handful of pixels differently on the
Vulkan renderer: isolated sub-pixels on the edges of upscaled, sheared text glyphs (the "/" of the DP/PP bars),
a coverage flip, not a texel. The same pair is identical on the null renderer and the same binary twice is
identical. `python3 pc/tools/build_compare.py OLD NEW --menus items` finds it.

Ruled out: heap garbage and addresses, stack garbage, Vulkan and synchronization validation, uninitialised
images, padding in the draw structures, CPU/GPU timing at frame granularity (a `vkQueueWaitIdle` after every
submit). Every batch, upload and atlas buffer the pair issues is byte for byte the same, and several layouts
give different counts, so it follows the layout, not one object.

Not tested: the dispatches in `prepare_vulkan` (`ui_upscale.c`; the entries of one level run with no barrier
between them), the driver's rasterization of the sheared glyph quads, and the other draw paths (native lists,
post effects, emissive and material uploads), which were not hashed. Next step: compare a GPU capture of the
pair.
