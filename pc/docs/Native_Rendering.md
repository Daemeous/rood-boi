# Native rendering

Game code submits meshes and transforms and the renderer draws them. The room, characters, weapons, props,
drop shadows and particles are drawn this way, with exact per-pixel depth, real near-plane clipping and the
game's own camera. This note describes the API (`pc/src/render.h`, `render.c`) and the users of it
(`room_native.c`, `actor_native.c`, `effect_native.c`). The Vulkan backend is in
[Vulkan_Renderer.md](Vulkan_Renderer.md); the draw items a native list is placed among are in
`pc/src/draw_items.h`.

## API

- **Meshes** (`render_mesh_create(polygons, count)`): immutable vertex buffers of PS1 polygons. A
  `render_polygon` has 3 or 4 model-space positions, a face normal (computed when zero), UVs, baked vertex
  colours (128 = texel as is), texture page and CLUT, the GPU polygon code (textured, raw, semi-transparent)
  and flags (quad, double-sided, split, sprite, smooth, ribbon). Textures are sampled from the renderer's
  texture memory by page and CLUT (nearest texels, clamped to the polygon's UV range).
  `render_mesh_transient` makes a mesh for one frame, `render_mesh_update` gives a live mesh new polygons
  (same count, same handle; the old vertex range is freed when the frames in flight finish).
- **Lists** (`render_list_begin(camera, rules)`, `render_list_add(list, instance)`): per frame. The camera is
  the game's: the GTE view matrix (rows keep the GTE's scales, X carries the pixel aspect), H, OFX/OFY and the
  view's narrowing. An instance is a mesh with a model-to-world transform plus the per-polygon rule inputs
  (ordering-table bias, subdivision level). `render_list_tint` applies the game's colour fade/offset to a
  whole list.
- **Placement** (`render_list_link(list, ot_entry, packet)`): a list is drawn where its draw item
  (`PC_ITEM_NATIVE`) sits in the frame's ordering-table slots, so it keeps its place relative to the items the
  game still submits (backgrounds before it; characters, effects and UI after it) and draws with the drawing
  area, offset, texture window and mask state in effect there.
- **Statistics** (`render_stats_get`): lists, instances, triangles and meshes built in the last frame. RPC
  `render_stats`, editor Diagnostics tab.
- **Bone palettes**: a polygon carries a palette index per vertex (`bone[4]`); an instance carries `bones`
  model-to-world transforms (`palette`) and optionally the same model's palette from the frame before
  (`previous`). The vertex stage moves each vertex through its bone's model-view transform (the room is the
  one-entry case). Instances can override the vertex colour (flat-lit models: the room light at the model) and
  the texture page/CLUT (the model's texture slot; the polygon keeps its own blend bits).
- **Room rules** (`render_rules`, BATTLE/2EA3C.s): a polygon is kept when its sort bucket (largest vertex SZ >> 2
  plus the instance's bias) is in the room's near/far buckets; beyond the LOD bucket its UVs are halved and it
  samples the page before its own, unless the PS1 would subdivide it.
- **Object rules** (`render_rules.objects`, BATTLE/4B16C.s): a polygon is culled when its first triangle's NCLIP
  is <= 0 (no quad fallback, except double-sided records) and it does not face the camera at the positions it
  is drawn at either; sorted by its average depth (quads (SZ0..3) >> 4, triangles AVSZ3 with the game's ZSF3)
  plus its own bias, kept below bucket 0x7c0; non-planar "split" quads pick their diagonal from the GTE OP of
  the projected corners and cull each half. No UV halving, no subdivision. Object lists never reset depth and
  write 0.75 into the G-buffer normal alpha (moving geometry).
- **PS1 order** (`render_list_order(list, entries, count)`): the polygons of a list's instances in the order the
  PS1 draws them this frame (entries `instance << 16 | polygon`). With an order the list paints its polygons in
  that order (only the surfaces drawn before the list hide them) instead of depth-testing them against each
  other (`pc_native_actor_order`, default 1; settings key `native_actor_order`).
- **Translucent polygons** (`render_list_translucent(list, entries, flags, count)`,
  `render_list_link_translucent(list, first, count, ot_entry, packet)`): semi-transparent polygons (code bit 1,
  or every polygon of a blended instance) never draw with their list. The list keeps a translucent sequence of
  entries (`instance << 16 | polygon`), and translucent items in the ordering-table slots draw ranges of it where
  the PS1 would draw those polygons, so they keep their place against everything else (other translucent
  polygons, effects, 2D). A translucent item only draws when its list's own item drew earlier in the same frame.
  Entries can carry `RENDER_TRANSLUCENT_DECIDED` (the game already culled and sorted the polygon: no back-face
  or range test here) and `RENDER_TRANSLUCENT_HALVE` (the game halved its UVs).
- **Blended instances** (`render_instance.blend = RENDER_BLEND(mode)`): the whole instance semi-transparent with
  PS1 mode 0-3, its polygons textured and modulated, the mode's bits replacing the polygon's own. With
  `RENDER_OVERRIDE_TEXTURE` the CLUT is the instance's plus the polygon's (material groups that switch to an
  alternate CLUT keep a 0x480 offset per polygon).
- **Layered lists** (`render_rules.layered`): room rules, but drawn over the native surfaces so far (no depth
  reset, depth-tested and added to them, as object lists are) for room blocks other than the room itself.
- **Effects lists** (`render_rules.effects`, `RENDER_EFFECTS_*`): translucent entries only; see "Drop shadows and
  particles".

### Drawing

Each instance is drawn with one `lines_adjacency` call (four vertices per polygon), so the geometry stage
(`pc/shaders/vulkan/native.geom`) sees whole polygons. It applies the per-polygon rules on real view-space
positions: back faces (NCLIP < 0, with the quad fallback to the 3,2,1 triangle and the double-sided flag), the
ordering-table range, and the distance UV halving. It then projects as the GTE projects (`sx = OFX + H x / z`,
X narrowed about the screen centre in widescreen) into the scaled target, with real near-plane clipping instead
of the PS1's near-polygon subdivision, and writes per-pixel depth as GTE SZ / 65536. The G-buffer outputs
(colour, view-space normal with a = 1 for room surfaces, albedo, shade) are those of the draw shader in
`gpu_hw.c`, so lighting, PTGI, haze, depth of field, picking and anti-aliasing consume native surfaces
unchanged. The draw is recorded in `vk_render.inc`.

#### Smooth positions (`pc_vertex_snap`)

Settings key `vertex_snap` (default 0; RPC `graphics vertex_snap`, `ROOD_VERTEX_SNAP`, Diagnostics checkbox
"PS1 vertex snapping"). The PS1's wobble came from whole-unit quantizations, removed at their root; `vertex_snap 1`
keeps all of them.

1. *Floor of view positions.* The vertex stage evaluates model -> world -> view in float (the world palette
   first, then the camera, so coincident vertices of different groups come out bit-identical); the classic
   geometry stage floored the result to whole units. Smooth: positions stay as they are. The NCLIP test still
   runs on the whole-pixel screen positions, but a polygon that faces the camera at the positions it is drawn
   at is kept (the sliver the PS1's NCLIP 0 keeps fills seams). Sprites project their centre unrounded.
2. *The game's camera.* `vs_render_buildCameraViewMatrix` truncates the camera's 20.12 position and look-at to
   whole units, so the view the game draws with wanders by a few units while the camera it describes moves
   smoothly. The build's hook (`pc_camera_view_built`, `actor_native.c`) keeps the same camera in double from
   the position and look-at it was built from; readers that find the game's matrix unchanged take it
   (`pc_camera_float`). The game's integer matrix stays what the game's own maths uses.
3. *Room group origins.* A group's camera-composed translation (`group + 0x20`) is truncated to whole view
   units, so a world position derived from it is off by up to a unit. A group's own position (`group + 4`) is
   an integer: a group without angles is placed there exactly, so two groups' coincident vertices are the same
   world integers and transform alike. `pc/tests/vertex_seams_smoke.py` holds them integral and counts gap
   pixels at 4x. RPC `vertex_trace {path, count}` writes the camera, each instance's origin and a few vertices'
   view and screen positions, with and without the floor, for the next `count` images.
4. *Character bones.* The game composes each bone with its view, every product and link truncated, so a body moves
   as the camera turns. `photo_world_pose` (`photo_actor_pose.inc`; `world_pose` in `actor_native.c`) composes the
   same operands (the bones' turns, lengths and scales: `photo_actor_pose.h`) in the world in floating point, with no
   camera in them but for a bone made to face it, which faces the view drawn. What an actor holds or carries hangs on
   the same chain. A model no operands were given for is drawn as the game built it.
5. *An actor's position.* The game adds a step to an actor's whole-unit position each tick and drops the
   fraction. Two moves lose a known fraction: a carried step (`vs_actors_moveActorWithCollision` truncates the
   stick's step; its remainder is `pc_analog_st.remainders`, noted by `pc_actor_step_applied`), and an eased
   move (`vs_actors_setActorTranslation` with a frame count; `pc_actor_ease_started` /
   `pc_actor_ease_stepped` put the actor where a uniform move would have it). The fraction is a port record in
   `pc_analog_st` (`analog_move.c`: saved and rewound with the state; the game never reads it, so its position,
   collision, AI and saves are the same), stamped with the position it belongs to: a teleport, knockback, load
   or rewind leaves the stamp behind and the actor stands at its whole position until its next step. It is
   under a unit. The drop shadow and a held weapon or shield take the body's fraction. The animation's root
   track is truncated by the game too; `root_track_fraction` (`actor_prepare.c`) sums it again in float at the
   draw (draw only, nothing kept). The follow camera is drawn at the same fraction where its look-at equals
   the target (`pc_camera_follow_offset`). RPC `state` reports each actor's whole position and fraction.
   `vertex_snap 1` ignores all of this.

`pc/tests/vertex_jitter_smoke.py` and `pc/tools/vertex_jitter.py` (`pan`, `walk`) measure the residual of a
cubic fit to vertex screen paths over presented images.

#### Depth and ordering

The list first resets depth over its drawing area (whatever came before it in the ordering table is behind
it), draws depth-tested, and its depth is copied to `room_depth`. Items drawn after it are hidden where they
are more than a small tolerance behind it (`z > room * 1.02 + 8`, `pc_native_occlusion`, editor checkbox), so
the PS1's per-polygon painter's order becomes per-pixel for characters against the room while decals and drop
shadows on the floor stay.

**Coplanar room surfaces** (`pc_native_room_order`, default 1; RPC `graphics room_order`, settings key
`native_room_order`, editor Diagnostics checkbox). The PS1 had no depth buffer, so a room polygon lying on
another one (papers on a table, notices on walls, rugs) won by the ordering table: the larger table polygon is
in a farther bucket and is painted first. Depth-tested, the two z-fight. A room list therefore draws in three
passes (`vk_draw_room_ordered`, `vk_render.inc`):

1. depth only into the native surfaces' depth: the nearest room surface per pixel, D;
2. colour and G-buffer into the frame, only fragments within the slack of D (`v_z <= D * (1 + 0.004) + 2`,
   `pc_native_room_slack`, RPC `room_slack`, `room_slack_units`), depth-tested on the PS1 draw order key
   `bucket << 10 | sequence` (bucket = largest SZ >> 2 plus the instance bias; sequence = the polygon's index in
   the list's walk, scaled into 10 bits; smaller paints later, so it wins);
3. depth only into the frame with the fragments at D, so the frame's depth, the copy to `room_depth`,
   lighting, PTGI, haze and DoF see the real nearest depth, never the key.

Real occlusion stays per pixel beyond the slack, so walls, furniture and floors that merely meet keep exact
edges. MSAA runs the same passes on the multisampled twins. Objects and other room blocks (layered lists) test
against the native surfaces as if the same slack nearer (`layer_slack`), so a model resting on a table or a
marker on the floor wins there. Effects lists keep their own decal slack. Test: `coplanar_order_smoke`.

**Characters near the room's surfaces** (`pc_native_actor_window`, settings key `native_actor_window`, GTE
units, default 96; RPC `graphics actor_window_units`, 0 to 1024, 0 = depth alone; the developer panel's
"Characters in PS1 order near walls"). A character standing in a doorway has its lower leg behind the door's
plane; the PS1 painted the leg after the door, so it showed whole. The ordered room list keeps pass 2's depth
(the winning polygons' order keys) and pass 3's (the room's own depth) in two more depth images
(`VK_TOKEN_ROOM_KEY` / `VK_TOKEN_ROOM_ONLY` and their multisampled twins). A PS1-ordered object polygon hidden by
the surfaces before its list still draws where (a) that surface is the room's own, (b) the polygon is at most
the window behind it, and (c) its bucket is smaller than the room polygon's (ties go to the room). Further
behind, depth decides. Only the PS1-ordered path (`native_actor_order` 1) has it. Test:
`actor_room_order_smoke`.

**Object lists** (characters) draw into the colour target and G-buffer with `room_depth` (the native surfaces so
far: the room, then earlier object lists) as their depth buffer, so they are hidden exactly by the room and by
each other and add themselves to what later items are occlusion-tested against. With a PS1 order, the list's own
polygons paint in that order instead (a copy of `room_depth` from before the list is the only test). A second
pass writes the visible fragments' depth into the frame's depth (what post effects read).

An object list reached before any room list of its frame (a world-frozen menu's model over 2D, the modern
menu's Ashley tab) finds the surfaces empty: `room_depth` is cleared to far over its drawing area first, so
the model is native (internal resolution, MSAA, interpolated). Such a picture's camera (`pc_hw_view_camera`) is
its object lists' camera. The modern Ashley tab asks for a detail view while it shows (`pc_hw_detail_view`) and
is lit by a studio rig of its own (`pc_hw_present_menu_studio`, `menu_studio.glsl`; the theme's
`menu_model_light` block, `ui/menu_light.h`, handed to the shader as nine vec4s at the end of the present UBO
(`studio_`); RPC `graphics menu_light`, [Modern_Menus.md](Modern_Menus.md)), not by the room's lights, GI and
haze. RPC `graphics menu_studio` 0 gives back the game's colours and the room's light.

**Translucent draws** (`render_draw_translucent`): a range of the sequence draws into the frame target with
depth ALWAYS, in sequence order, each fragment hidden where it is behind the native surfaces drawn before it.
Each run of one instance and one blend mode draws twice: the opaque texels (no STP bit) write colour, G-buffer
and the frame's depth like opaque surfaces, then the STP texels (all pixels when untextured) blend with the
page's mode (`B/2+F/2`, `B+F`, `B-F`, `B+F/4`) into the colour only. Translucent pixels never write the native
surfaces' depth. Consecutive translucent items that continue one range of one list draw as one range.

### Frame interpolation

Always on: a player has no switch for it. Tests that need the game frames alone turn it off for a run
(`ROOD_TEST_INTERPOLATE=0`, or RPC `graphics {interpolate: false}`), never in `settings.cfg`.

A list draw is recorded as an operation of the frame's draw stream (list id, drawing area, offset). The replay
redraws it from the list ring (`render.c` keeps the last 8) with the interpolated camera; world transforms
make that exact. A recording's camera is its room list's camera; lighting and path tracing reconstruct through
the camera of the recording whose picture is presented (`pc_hw_view_camera`).

The game double-buffers: it draws frame B into the buffer that is not on screen while showing the frame before
it, A. When B arrives, A is shown as is, and the vsyncs until the flip show B replayed at t = vsyncs since B
arrived / B's interval, presented from B's own area of the replay target (`pc_hw_present_origin`), so its
G-buffer, camera and object lists are the replay's. This adds no latency, since B is what the game shows next.
Test: `interpolation_smoke`.

Object lists replay with each instance's palette blended between `previous` and the current one (see
"Animation in-betweens"). 2D batches that sample what their own frame drew (`op_feedback`) get the replay
target as replayed so far over their texels (`replay_sample_own`); a page layer or palette slot the game
rewrites after a batch drew is decoded into another one and reached through a table in the VRAM image, which
the replay points at the versions each recorded batch drew with (`tex_use`, `tex_rebind`, `tex_restore` in
`gpu_hw.c`). The sides an extended 2D draw paints beside the 4:3 area are remembered (`side_paint`) and cleared
with the bar they continued. Test: `interp_menu_2d_smoke`.

### Ownership and lifetime

Everything runs on the game thread. Meshes belong to their creator and live until `render_mesh_destroy`;
handles carry a generation, so a list (or a replay of an old list) that names a destroyed mesh skips it
instead of drawing a reused slot. Lists live in a ring of 8: the newest few frames stay replayable. Without a
renderer that can draw them (`ROOD_RENDERER=null`) `render_list_begin` returns 0.

## The room (`room_native.c`)

The room's groups are walked each frame (`vs_render_drawRoomGeometry`: `room_geometry.c`, in Zig
`game/battle/pc/draw_room_groups.zig`), which decides visibility as the game does: the hide flags
(`flags & 0x1100`), the alternate set (`flags >> 15 & mode`) and the cutaway facing masks (for the editor's
free camera: "Seeing into rooms" below). For the current room (the block `pc_scene_room` captured) it calls into
`room_native.c`:

- once per room block, one mesh per distinct geometry block, decoded as `room_geometry.c` and `scene_capture.c`
  decode it (group-local positions, the 0x800 delta shift, colours, UVs, page, CLUT; the double-sided flag in
  bit 0 of the code byte);
- per visible group, an instance whose world transform is the inverse camera times the group's
  camera-composed matrix (`group + 0x20`), so the live frame matches the GTE exactly and a replay can
  re-project it;
- the list's item goes into the room's ordering-table slot at the farthest room bucket, and the game's room
  tint applies to the list too;
- each semi-transparent polygon the game keeps (its own back-face, screen and bucket tests in
  `pc_room_group_packets`, `room_geometry.c`) gets an entry (`DECIDED`, `HALVE` when it halved the UVs) and a
  translucent item at its bucket, i.e. drawn where the polygon would be. A subdivided polygon gets one item at
  its top-level bucket and draws whole. No room packets are built.

Other blocks drawn through `vs_render_drawRoomGeometry`: `vs_field_drawRoomTriggerMarkers` draws one quad per
room section 9 entry (a fading floor marker). Such a block becomes a layered list: its
item one bucket nearer than the room's, depth-tested over the room, its semi-transparent polygons at
translucent items like the room's. The block is rewritten between calls, so its meshes are keyed by a hash of
all of its geometry and kept for 8 frames (replays).

### Flames on their wicks (`room_flames.c`)

A candle or torch flame is a camera-facing room group (flag 0x400): one textured quad in the view's plane about
the group's position, the flame picture a small spot inside it. The data puts that position up to about 4 units
beside the wick, and the quad off it, so at native resolutions the flame floated up to a candle's width beside
its candle (under 2 pixels on the PS1). When a room loads, `room_flames.c` finds each flame's wick: the topmost
vertex within 8 units across of the position and at most 48 below it, and the vertices of its object at that
height (the candle's top ring or tip; the object must be small and reach the flame, as the fixture scan attaches
a body to its emitter, or else a larger one, and either way thin there: nothing of it at that height 8 to 16 units
out, and the polygons that reach that height beside the flame at most 16 units across at it, 24 together, so neither
a bonfire's logs nor the corner of a table top, a floor or a ledge is a wick; the object's parts above that height,
a lantern's roof or a sconce's backplate, are not its top). A wick is the top of a narrow column (its object stays
within 8 units across for 16 below it: a candle, not the tip of a pyramid bracket) with its flame in the open (the
object not above the flame on three or more of eight sides within 40 units: a flame inside a lantern or a cage, whose
bottom tip lies under it, keeps the game's place). A wick is kept in the frame of the group it lies on, so a
candle the game moves keeps its flame. A room is searched again only when its groups' geometry offsets change or a
group is shown or hidden (an event script): the game turns groups while a room is up (a chest lid's swing writes its
angles every frame), and those are followed as drawn. The bright centre of the flame's picture is found in the texture, read
through the texture provider (the brightest texels in its UV box, weighted; the picture's middle while they hold
no picture), and found again only when the game writes the texture memory under the picture or its palette (an
upload, copy or fill, a save state or rewind put back), never after a time, so a rewind places the flames the same.
The game copies a flame's next frame over its picture every frame, so each result is kept by the place it was copied
from: each frame of a room's flames is read once.
`room_instance` then draws the group facing
the render camera with the bright centre over the wick: the position moved onto the wick's vertical line (its
height kept), then moved across the view (its depth kept) until the bright centre is on the wick's line of sight. A flame with no candle under it
(the bonfires of zone 9 room 6) keeps the game's place.

Where the search is wrong, `pc/assets/fixtures/flame_anchors.txt` (`ROOD_FLAME_ANCHORS` names another file)
corrects it per zone, room and group: `<zone> <room> <group> wick <x> <y> <z>` or `<zone> <room> <group> keep`.
RPC `flames` lists the room's flames (position, wick and where it came from, bright centre, where it was drawn,
both in the render camera's view) and edits the corrections (`set`, `keep`, `clear`, `save`).
`candle_flame_smoke.py` checks the pictures.

### Animated materials

A room's texture effects (MPD room section 0xC, set up by `vs_field_initializeRoomEffects`, run every game
frame through `vs_field_textureEffectHandlers`):

| Type | Function | What it changes |
| --- | --- | --- |
| 0 | `vs_field_advanceRoomTextureFrames` | one polygon's UVs: atlas frames |
| 1 | `vs_field_animateRoomTextureImages` | texture memory: a copy of an atlas frame or a vertical scroll |
| 2 | `vs_field_scrollRoomTextureCoordinates` | one polygon's UVs: a scrolling window (the save point's sigil and light column) |
| 6 | `vs_field_updateRoomRotationEffect` | a group's rotation (doors) |

Texture copies reach native draws as the game makes them, and group rotations come with the group's matrix each
frame. Types 0 and 2 move one polygon's texture, `uv = (base uv + offset) & 255` per vertex; the effect's record
holds the offset and nothing writes the polygon. They are animated materials (`room_effects.c`):

- At room load the effect section is parsed (the same walk as `vs_field_initializeRoomEffects`, so effect
  `slot` = the game's slot). Until an effect's first step (its record's `unstepped`, set at the room's setup)
  its polygon keeps its own UVs, as the disc has them; from then on its native mesh keeps the effect's base UVs
  and a per-polygon effect index (`render_polygon.uv_effect`).
- Every game frame (`pc_uv_effects_frame`, from `pc_room_native_begin`) the offset is read from the effect's
  record (the scroll's window position, or the atlas frame), and the room list gets one entry per effect
  (`render_list_uv_effects`: offset, motion since the previous frame, the scroll's window and wrap period). The
  shaders add the offset per vertex with the bytes' wrap, so game frames are exact and the game's own state
  drives everything (timing, pauses, save/load). Nothing is re-uploaded.
- Frame interpolation draws in between game frames at `offset - (1 - t) * motion`; every game frame is exact.
- Ray tracing: `scene_capture.c` keeps the animated triangles' UVs as drawn (`pc_scene_uv_refresh`,
  `pc_scene_uv_serial`); the path tracer rewrites those triangles' UV words in its triangle records
  (`vk_rt.inc` `vrt_room_uvs`), so hits, glows and cut-out tests read the current texels.
- Editor: Details > Inspector shows the probed polygon's effect with per-room overrides, speed multiplier and
  freeze, saved with the room's lights file (`uv_effect <index> <speed> <freeze>`). RPC `uv_effects` lists the
  effects (and sets overrides).
- Anything else rewriting a geometry block is still followed: each mesh compares its block with a copy once
  per frame and re-decodes it on a change (`mesh_follow`, `render_mesh_update`).

Test: `pc/tests/texture_animation_smoke.py`. Every type 2 effect on the disc is a save point's; no room uses
type 0, so atlas frames are modelled but untested.

## Characters, weapons and props (`actor_native.c`)

Every skinned model the battle code draws goes through `vs_render_projectModelVertices` (`actor_vertices.c`:
vertex groups through the per-bone GTE matrices) and then one of four builders, which call into
`actor_native.c`:

- `vs_render_drawModelFlatPolygons` (`weapon_packets.c`): flat-lit textured records, one colour per model (the
  room light at the actor). Characters, their weapons and shields.
- `vs_render_drawModelGouraudPolygons` (`actor_packets.c`): per-vertex coloured records (object flag 8 actors,
  the props of `BATTLE/49268.c`: chests, crates and other placed objects).
- `vs_render_drawModelFlatPolygonsWithOverrides` and `vs_render_drawModelGouraudPolygonsWithOverrides`: the same
  records walked in material groups (a group whose bit is set in object byte 0x64 takes the alternate CLUT,
  +0x480), and, when object byte 9 selects a mode, the whole model semi-transparent (1-6 `B-F`, 7 and up
  `B+F`). Used for actors in special states (fading out, the battle camera transition, alternate CLUTs) and
  for props in states 4-8 (except 6) and 12 and up. The mesh records a CLUT offset per polygon and is keyed by
  the mask and the group counts too; a selected mode becomes the instance's blend.

Semi-transparent polygons (record flag 16 with its blend bits, a coloured record's own code bit, every polygon
of a blended model) are native: each draw computes their buckets from the depths `vs_render_projectModelVertices`
produced (the builders' rules: AVSZ3 or the quad average, the bias, the 0x7c0 limit, NCLIP culling of the
projected positions) and places one translucent item per bucket after the model's items (within a bucket the
later record first). The list's own item goes at the farthest bucket any of the draw's polygons uses.
Additive polygons of a drawn list become PTGI emitters.

- **Meshes**, once per model: the records decoded as the builders read them (vertex offsets, UVs, flags, bias,
  double-sided and split records), a palette index per vertex from the vertex groups. Cached by the model's
  address and a hash of its groups, vertices and records (a reloaded model gets a new mesh); meshes not drawn
  for 120 frames are destroyed.
- **Palettes**, per draw: each bone matrix the GTE used becomes camera^-1 x matrix (world space, the room's
  convention); the same draw's palette from the previous frame (keyed by object, model, matrices and the draw's
  occurrence in the frame) goes along for interpolation.
- **Order**: the PS1 paints a model's polygons in ordering-table order, and the models are built for that:
  shells that intersect (hair over a scalp, a coat over a body). So each draw computes every polygon's
  ordering-table index from the depths just produced (with the bucket rules and the table pointer shift), a
  repeated draw of the same object joins the previous draw's list, and the list paints in the joint order
  (`render_list_order`; ties: the later record first). Depth against the room and other models stays exact.
  `native_actor_order` 0 depth-tests a model against itself.
- **Placement**: one item per draw at the model's farthest bucket, before all of its polygons; a list two
  draws joined has two items and the first one reached draws it.
- **Shadow casters**: a drawn object list's polygons (both faces, every polygon, world space, with their
  surfaces) are the shadow casters (`render_list_triangles`), so PTGI shadows and the editor view see whole
  models, including faces turned away from the camera.

Known differences:

- The culled-record quirk of `vs_render_drawModelGouraudPolygons` (after a culled mixed record the next
  record's flags come from the wrong word) is not reproduced: the native mesh uses each record's own flags.

### Rim light (`actor_rim.c`)

The game lights a character's edge by drawing its body twice (`vs_battle_setActorEdgeHighlight`, companionSlot 1):
the copy is moved a few world units (companionState x, y, z), sorted behind the body (otDepth entries, the menu's
+0xC0 more) and drawn flat in companionColor (texel x colour / 128), so a one- or two-pixel sliver of it shows past
the outline on the offset's side. The status screen's figure always has one (`vs_menu_frameworkResetActorPreviewPose`:
white, 2, -2, 2), and event scripts give one to characters in cutscenes (opcode 0x3E, `set_actor_overlay_pass`: 56
uses in 21 event files, e.g. Ashley's warm rim in event 1, "Before the wyvern"). Drawn as a mesh at the window's
resolution the copy was a second, brighter body behind the first, its outline a crisp band several pixels wide:
around a head it reads as a second head (issue 79, the Ghast's status figure).

The copy is not drawn (the field's `vs_actors_updateAndDrawRoomModels` and the menu's
`vs_menu_frameworkDrawActorPreview` draw a companion only for slots 2 and up, a second body). The body's own draw
carries the rim (`pc_actor_rim_begin` in `vs_actors_drawActorModel`, `pc_actor_rim_take` into `render_instance.rim` /
`rim_offset`). The renderer gives each rim (colour and offset) a slot, 1 to 8 (`pc_actor_rim_slot`, with the offset
through the instance's camera into view space), and the native pass writes the slot's tag into the albedo target's
alpha on the body's pixels (1 elsewhere; MSAA's resolve keeps the representative sample's). The present pass
(`scaled.frag` `actor_rim`) lights a tagged pixel where the copy, moved by the offset from that point, would have
shown: where the picture at the moved point holds neither this body nor anything nearer than the moved point (the
copy's own visibility). That is the copy's sliver drawn inside the body's outline instead of past it, so the outline
stays the body's own; its width is the offset as the camera sees it (the same share of the figure at any resolution;
an offset under a game pixel gives a pixel's band at that share, as the PS1's whole-pixel sliver shows along that
share of the outline), and its inner edge fades over samples along the offset. Something drawn over the body (the
status screen's lines) hides the body under it: a moved point with the body one band further on counts as the body (so
does a gap in the body narrower than the band). The band takes texel x colour / 128 as the copy did, over the lit
surface (never darkened; the menu studio's light likewise). It reads the frame's depth, so display-rate frames carry
it as they carry the body. OpenGL draws it the same way (`render.c` writes the tag, `gl_present.c` `actor_rim` lights
the band).

The look is tunable (settings `actor_rim_strength` 1, `actor_rim_width` 1, `actor_rim_softness` 0.2; RPC `actor_rim`;
the dev overlay's Graphics tab, "Rim light (characters)"): how much of the copy's colour the band takes, its width as a
share of the copy's, and the share of the width its inner edge fades over. RPC `actor_rim` also lists the last game
frame's character bodies (slot, how many times drawn, rim, colour, offset) and the renderer's rim slots (tag, colour,
offset, the offset in view space). Test: `actor_rim_smoke`.

The modern menus' model views (`ui/model_host.c`) turn the preview's rim off while their studio light is on (that
rig has its own rim).

## Drop shadows and particles (`effect_native.c`)

Both use an effects list (`render_rules.effects`): a list of translucent entries only. Every polygon of it
(semi-transparent or not) is drawn at translucent items placed where the game places them, so they keep the
PS1's order against everything else; the list itself has no item. An item draws once the room list of that
frame drew, hidden behind the native surfaces before it with the slack decals get (`z > surface * 1.02 + 8`);
opaque texels draw unlit (G-buffer normal alpha 0) with their depth, semi-transparent texels blend with the PS1
mode. Additive polygons of a drawn effects list become PTGI emitters (`render_list_translucent_triangles`,
sprites with their world-space corners). Frame interpolation replays the items with the interpolated camera.

- **Drop shadows** (`vs_render_drawActorGroundShadow`, `actor_shadow.c` calls `pc_shadow_native`): the disc (18 vertices in the XZ
  plane) and its 24 faces are one mesh per light value (the rings' colours: light, light / 2, black; POLY_G3,
  B-F), cached; the instance's world transform is camera^-1 x the matrix the game built (camera x terrain slope
  x actor yaw x size), with the actor's transform from the frame before for interpolation. The triangles the
  game kept (its NCLIP and bucket tests) are decided entries in the PS1's order (far buckets first, later
  triangle first in a bucket). The drop-shadow modes are those of `pc_drop_shadow_mode` (Auto turns them off
  while traced shadows cover characters, contact-only makes them small and faint).
- **Moving platforms' shadows** (`vs_field_drawMovingPlatformShadows`, `room_shadows.inc` calls
  `pc_platform_shadow_native`): a flat square on the floor under each platform, POLY_F4 after a B-F draw mode,
  its size and grey from the platform's height above the floor. One quad mesh per shade, an instance at the
  square's centre (the frame before's centre for interpolation), one decided entry and item per square, in the
  same effects list kind as drop shadows. Test: `platform_shadow_smoke`.
- **Particles** (`vs_effects_drawAnimatedSpriteParticles`, `effect_particles.c` reports each node): a node's
  centre goes through the view (or a parent's) matrix and its textured quads (POLY_FT4) are placed around the
  projected centre in screen space, sized by projection / depth. Native: `RENDER_POLY_SPRITE` polygons in a
  transient mesh per call, each with the centre's world position, the corners' screen offsets and the depth
  they were measured at; the geometry stage projects the centre as the GTE does, scales the offsets by
  measured depth / depth and tests the sprite at its nearest point (centre depth minus its screen radius), so a
  sprite is hidden only by surfaces in front of all of it. One item per node at the node's bucket, the node's
  last quad first. Nodes on fixed layers (depth modes 5-8: the far end of the table, or in front of all of it)
  are drawn as 2D items. Each node's centre is a palette entry (chunks of 64 nodes, one transient mesh and
  instance each) with where the same node was the frame before (keyed by the node's address; not when it is
  younger or moved 256 units or more), so particles interpolate (`ROOD_PARTICLE_DEBUG=1` logs this per 60
  frames).

`render_stats` reports `shadow_markers` / `shadow_polygons` and `effect_markers` / `effect_polygons`.

The effect renderers in `src/EFFECT` (ribbons, trails, rings, grids, surfaces) submit their own patches as
`PC_ITEM_PRIM` items (`prim_native.inc`, `pc_effect_patch_native`). 2D UI, menus and the HUD are draw items
too, not native lists.

## The editor's free camera

The live free camera drives the game's own camera, so the game builds the frame from it. Where the renderer
owns the geometry it no longer applies the game camera's limits: room lists drop the ordering-table range and
object lists the 0x7c0 limit, so flying close to walls or far away keeps the room and characters; the renderer
clips at its own near plane. Still limited by the game: which groups a room script hides, which actors and
effects the game draws at all, the semi-transparent polygons the game decides (its back-face and bucket tests,
from the free camera) and drop shadows (the game's culling of their triangles).

### Seeing into rooms (`room_editor.h`)

Vagrant Story builds its rooms for a camera inside them looking at Ashley, and hides what would stand
between. Dumping the room's groups (RPC `room_groups`, `scene_dump`) shows what they are:

- **Black shells**: one group per wall side whose every vertex colour is 0, with flag 0x8000 (the alternate set)
  and an ordering-table bias of -12: each wall's thickness, top and outside, drawn black over whatever lies
  beyond the room. The game camera only sees them as the void around the room; from above or outside they are
  front-facing, opaque and nearest.
- **Facing-masked walls** ("cutaway walls"): wall groups whose flags' low byte has one bit per 45 degrees of
  camera yaw; `scene_submit.inc` sets the game camera's left/front/right bits and `vs_render_drawRoomGeometry`
  draws only the groups that have all three. The masks are per wall orientation, not per distance: in rooms
  that are not a simple box a wall can be cut while it stands beside Ashley, and he then walks into a wall that
  is not drawn. The original does the same. RPC `room_groups` reports the mask the latest frame tested
  (`facing`) and which groups it drew (`drawn`); `pc/tests/facing_cutaway_smoke.py` checks it at all eight yaws.
  In play `gameplay_walls` chooses how walls in the way go ("Walls"): by default the game's own mask, narrowed by
  `gameplay_walls_angle` ("Cutaway angle"); or one of the port's ways: whole pieces cut only while in the way
  ("Wall pieces"), those pieces see-through ("See-through cut walls"), a hole around Ashley ("Seeing Ashley through
  walls") or occlusion's circle ("Occlusion in play").

### Walls (`gameplay_walls`)

One way at a time (settings key, RPC `graphics`, Option page Gameplay "Walls", dev tools Graphics "Walls"):

| Value | Option | What goes |
| --- | --- | --- |
| `classic` (default) | Classic | the game's own mask by camera direction, narrowed by `gameplay_walls_angle` (at 45 exactly the original: roofs and ceilings the mask cuts stay hidden) |
| `cut` | Cut whole walls | wall pieces, whole, only while in the way ("Wall pieces"; page Gameplay > Cut whole walls) |
| `fade` | Fade whole walls | those pieces see-through with a window around Ashley ("See-through cut walls"; page Fade whole walls; Vulkan) |
| `hole` | Hole around Ashley | the game's mask, and a soft hole around him with every camera ("Seeing Ashley through walls"; page Hole around Ashley; Vulkan) |
| `circle` | See-through circle | the game's mask, and what hides a subject fades in a soft ellipse ("Occlusion in play"; page See-through circle) |

Nothing else is layered on Classic: the wall pieces decide only with `cut` and `fade` (`pc_gameplay_walls_frame`),
the hole for the game's camera only with `hole`, occlusion's fade only with `circle`. The silhouettes (`occlusion`)
show a hidden character and hide no wall: they stay a switch of their own (Graphics). The retired keys read as a
choice: `gameplay_walls original` / `smart` as `classic` / `fade` (smart also angle 20 unless the file sets it),
`gameplay_walls_see_through 1` and `gameplay_walls_ghost 1` as `fade`, `see_player on` as `hole`; `occlusion fade`
and `fade_silhouette` keep their silhouettes only (`off`, `silhouette`). Test: `pc/tests/walls_classic_smoke.py`
(the workshop of zone 43 room 0 zoomed out: Classic draws the game's mask's groups; no choice draws its roof; faces
seen from behind are not lit by their front's light).

Why: the wall pieces once decided at every setting, and drew every piece the mask cuts but which is out of the way.
A roof is such a piece (the zone 43 workshop's, group 9, mask 0x10: cut from seven of the eight directions), so
zoomed out over the room it was drawn over the back of the room, which the original never shows. Roofs and ceilings
are now covers ("Wall pieces"): no choice draws one where the game's mask cuts it.

While the free camera flies (gameplay never), these switches (in the editor toolbar "See into rooms", the
settings file and RPC `graphics`), each on by default:

| Switch | Effect |
| --- | --- |
| `editor_game_cutaway` ("Cutaway walls") | `vs_render_drawRoomGeometry` tests the facing masks with the bits the game would set for the free camera's own yaw (`pc_room_editor_facing`; straight down: every group) |
| `editor_hide_masks` ("Hide black shells") | groups whose polygons all have vertex colour 0 (and no raw texture) are left out (`pc_room_editor_hidden`) |
| `editor_cutaway` ("Cut to focus", key C; `editor_cutaway_radius`, default 320) | while room surfaces hide a focus point (the selected light or glow, else the middle of Ashley; RPC `editor_view {focus}` fixes one) from the eye, room polygons whose plane separates the two are drawn as ghosts inside the cone from the eye to the focus: `editor_cutaway_opacity` (default 0.3) of their pixels and their polygon edges stay, out to 3/4 of the radius, blending to solid at the radius; opacity 0 cuts a hole |
| `editor_cutaway_auto` ("Only when the focus is hidden") | off: always cut what stands between the eye and the focus, hidden or not |

A cut surface is drawn as a screen-door ghost: an ordered dither keeps `editor_cutaway_opacity` of its pixels
and every pixel within a pixel of the polygon's real edges (the geometry stage passes barycentrics and which of
a triangle's edges are real, a quad's diagonal not). A dither rather than blending keeps the G-buffer exact:
depth, normals and lighting of the pixels drawn are the wall's, the pixels left out show what is behind, lit as
it is, and nothing about the deferred lighting, the path tracer or the probes changes. Ghost pixels carry
G-buffer normal alpha 0.55; picking (`pc_hw_pick`) looks through them.

`editor_view.cpp` decides "hidden" with five rays (to the focus and to four points 12 units around it) against
the room triangles the view draws, ignoring the last 24 units (or 5%) before the focus. The focus counts as
hidden when three rays are blocked; it becomes hidden after 2 game frames in a row and visible again after 10,
and the cut fades in and out over 5 frames (`render_cutaway`'s `amount`). RPC `editor_view` replies `hidden`
and `amount`.

The cutaway is per pixel in the native list shaders (`native.geom` / `native.frag`): the geometry stage tests
the polygon's plane once (floors under the focus and walls behind it never separate the two), the fragment
stage keeps the ghost's share of the pixels inside the cone (`cut_scale.w`) and the polygon's edges. Room lists
only (room and layered blocks). Replays of interpolated frames use the focus of the newest frame.

**A plugin's free camera sees the whole room (`photo_full_room`, default on).** Photo mode and the cutscene
player borrow the editor's free camera. Both select groups from the same retained room and rebuild their
ordering for the moved view.

| Layer (game camera) | With a plugin's free camera |
| --- | --- |
| facing cutaway | whole-room selection skips the facing mask |
| the hide list (group flag 0x1000: room section 11 by Ashley's place, `vs_field_applyCameraGeometryOcclusion`) | ignored |
| the room's own hides (flag 0x100: event scripts) | kept (the room's state) |
| the alternate set (flag 0x8000 with the mode's bit 0) | kept as the game draws it |
| black shells | left out |
| Outliner hides, cut to focus | not applied |
| back faces, the ordering-table range | as the PS1 tests them from the free camera (the native list's range is open) |
| occlusion fades (`occlusion.c`) | suspended |

The black outside a room's walls stays: the walls are single-sided and their outsides are the black shells.
`photo_full_room 0` (settings, the toolbar's "See into rooms" > "Photo camera sees the whole room") gives the
editor's rules back. Test: `pc/tests/photo_full_room_smoke.py`.

**The sky.** The field's only clear is the background sphere (a `PC_ITEM_SKY` item: the game hands over the
colours and the view, `sky_native.inc` in `draw_items.c` builds the triangles): a gradient about the eye,
placed by `vs_field_drawRoomBackground` at the game camera's position. While a free camera flies the sphere
stays centred on its eye. `env sky` describes lighting derived from the scene's sky; see
[Vulkan_Renderer.md](Vulkan_Renderer.md).

The editor's viewport overlays (`editor_overlays.cpp`: room edges and points, snap targets) follow the same
rules on the CPU (`pc_room_editor_groups`). The Outliner's "Room groups" lists every group (polygon count,
flags, black shell, cut by the facing mask, hidden by the room) with a visibility checkbox; RPC `room_groups
{hide: [...], show: [...], show_all}` does the same. Hidden groups reset when the room changes.

The editor reads the groups only from the game's loaded room block (`pc_scene_room_block`, `scene_capture.c`).
While a room loads the editor has no groups (`room_groups` reports `"room": "loading"`, else `"ready"`), and
every group's geometry offset and polygon counts are checked against the section's size
(`pc_room_group_geometry`) before they are read. Test: `pc/tests/editor_roomload_smoke.py`.

None of this touches the ray-traced scene: `scene_capture.c` keeps every group, so the hidden walls and shells
still cast shadows and block light. The haze and ground fog leave the void alone (Vulkan_Renderer.md "The
room's interior and the void").

Test: `pc/tests/editor_cutaway_smoke.py`.

### Cutaway angle (`gameplay_walls_angle`)

The mask cuts a wall as soon as one of the camera's three bits falls in a sector it is cut for. In yaw units (4096
to the turn), with `u = (0x900 - yaw) & 0xFFF`, the bits are the sectors (512 units, 45 degrees) holding `u - 0xC0`,
`u` and `u + 0xC0`, so a run of k cut sectors starting at sector a is cut for u in `[512a - 192, 512(a + k) + 192)`:
an arc about its middle `c = 256(2a + k)` (the camera looking at the wall head-on) of half-width `h = 256k + 192`
(a one-sector wall: 39.4 degrees each side). `gameplay_walls_angle` N (degrees, 0 to 45; settings key, RPC
`graphics`, Option page Gameplay "Cutaway angle", dev tools Graphics; default 45)
narrows each arc about its middle to `[c - hN/45, c + hN/45)`: at 45 that is the game's arc with the same half-open
ends; smaller N keeps a wall until the camera looks nearer straight at it (a one-sector wall at 15: cut within 13
degrees of head-on); 0 cuts none this way. The groups so cut are the candidates wall pieces cut while they are in
the way ("Wall pieces"); the others the mask cuts go only while they hide Ashley. Groups the mask cuts from every
direction (low byte 0) stay cut. The facing is taken from the mask bits, not the geometry.

`vs_field_drawRoomScene` (`scene_submit.zig`) hands the yaw it made the frame's bits from
(`pc_gameplay_walls_view_yaw`, after the save picture's camera and any other change to the view's yaw), and
`vs_render_drawRoomGeometry` narrows only while the facing word still holds that yaw's bits
(`pc_gameplay_walls_yaw`): never the editor's free camera, a first-person view or an event script (cutscenes keep the
game's mask, their shots are framed for it). The angle names the candidates wall pieces may cut; a black shell is
never kept by it. RPC `room_groups` reports the
`yaw`. Test: `pc/tests/facing_cutaway_smoke.py` (with RPC `graphics` `gameplay_walls_reference`, the mask and the
angle without pieces: at 45 the mask's groups at all eight yaws; at 30, 15 and 0 exactly the model's, also while
turning).

### See-through cut walls (`gameplay_walls fade`)

The rooms are built to be seen from inside: a wall's outside is its black shell group (above, "Black shells")
and past it is void. Leaving a cut wall out shows the room; keeping it up with a narrow cutaway angle shows its
black outside as a slab with Ashley behind it. `gameplay_walls fade` (settings key, RPC `graphics`, Option
page Gameplay "Walls: Fade whole walls" with its own page, dev tools beside Cutaway walls; the default is Classic, the
game's cut look exactly) keeps the game's cut set, with the cutaway angle deciding what is cut, and draws the cut walls
instead of leaving them out:

- **Which groups** (`draw_room_groups.zig`, the current room under the game camera; not while an event script
  runs, the editor's or a plugin's free camera flies, or on OpenGL): a group the game's mask cuts and the angle
  cuts too goes into the frame's see-through list instead of the room list (`pc_room_native_see_through`, both
  faces: from out here its inside is a back face). A group the mask cuts but the angle keeps is drawn in the room
  as before and goes into the see-through list for its back faces only (`RENDER_SEE_BACK`): where its black side
  faced the camera its inside shows instead. The black shells of every group the mask cuts are left out, and in
  the see-through list a wall's dark outside (vertex colours at most `gameplay_walls_outside_shade`, "Wall
  pieces") is never drawn. Under wall pieces the pieces in the way are see-through instead of left out, the
  region's strength following their fade (`render_instance.cut`), and a piece out of the way that the mask cuts
  goes in for its back faces. RPC `room_groups` reports `see` (1 both faces, 2 back faces) per group; `drawn` stays
  the room list's.
- **The list** (`render_rules.see_through`: a layered list made with the room list's camera and rules, its own
  animated materials and the room's tint) is linked at bucket 0 of the room's ordering table, so it is drawn after
  everything else there: the room, the characters, effects and the room's semi-transparent polygons. Its
  polygons are the room's own (`render_list_triangles` gives none: the scene capture already holds them; the
  ray-traced scene, probes and shadows are unchanged).
- **The region** (`render.c walls_params`, per draw at its interpolation t): per subject (Ashley; with
  `gameplay_walls_see_enemies`, in battle, the actors within `occlusion_enemy_range` of him, nearest first; at most
  four, `occlusion.c pc_occlusion_bodies` whatever `occlusion` is set to) a cone from the eye around the capsule
  from its feet to its head, of radius `gameplay_walls_see_radius` (150) world units at the subject (scaled with
  its size): constant on the screen. Only wall fragments in front of the subject's body count (eased over 48
  units). The wall keeps `gameplay_walls_see_opacity` (0.2) of its opacity in the middle and all of it beyond
  the edge, which fades over `gameplay_walls_see_softness` (0.5) of the radius.
- **The whole piece** fades too: a piece in the way goes down to `gameplay_walls_see_whole` (0.35) everywhere as
  its fade runs (the instance's strength, `instance_cut.y` in the shader), the window taking it further near the
  subjects. So near blocks that hide the room around Ashley (the play space, "Wall pieces") show the room
  through them, soft-edged, rather than vanishing onto the void beyond them. 1: only the window, the wall solid
  elsewhere (the look before).
- **Drawing** (`vk_render.inc`): the list's own passes (as any layered list: into the surfaces, then the visible
  depth into the frame) draw its solid part, every fragment outside the regions, with its exact G-buffer and
  depth. `vk_draw_region` then draws the regions' fragments into the target's **translucent layer**
  (`vk_hw.h vk_layer`: a second G-buffer and depth, the target's formats, made on first use): A, their depth
  alone into the layer's where they stand in front of the surfaces (the room, the characters, the walls' solid
  part) and in front of what the layer already holds; B, the same fragments where that depth is theirs, their
  whole G-buffer. So a pixel shows only the nearest wall surface however many of the cut walls' polygons, faces
  or edges lie behind it. In the **soft** look (`gameplay_walls_see_style`) B writes the wall's opacity there into
  the layer colour's alpha; in the **dither** look a share of the fragments, opaque (8 x 8 Bayer, or interleaved
  gradient noise with `gameplay_walls_see_dither_noise`, in cells of `gameplay_walls_see_dither_scale` internal
  pixels; fixed to the screen). The present pass (`scaled.frag surface_colour`) lights the layer's surface where
  it stands, with its own normal and material, exactly as it lights the target's (lights, shadows, the traced or
  probe light, glows, fog and haze along its own ray), and blends it over the lit surface behind it by its
  opacity. The target's own G-buffer and depth keep the surface behind, so nothing else lit from them (ray
  tracing, probes, fog, AO, other pixels' smoothing) changes. The layer is cleared where a room list begins and
  where the game fills the target; a copy of the target (the UI copy, a recording's opening, photo mode) takes it
  along. Only the nearest translucent region surface of a pixel is kept.
  Occlusion's fades leave the list alone.
- **OpenGL** does not draw the list and the switch has no effect there: the walls are cut as the game cuts them
  (and the cutaway angle's kept walls keep their black outside). The Option row is greyed.

Settings that still say `gameplay_walls smart` choose this, with the cutaway angle 20 ("Wall pieces"); the
default stays the game's cut look (Classic).

This replaced the smart walls' ghosts (`gameplay_walls_ghost`: a dithered ghost of every polygon with its edges,
whose overlaps and edges stacked into a hatched wireframe): a settings file's `gameplay_walls_ghost 1` reads as
the switch on and `gameplay_walls_opacity` as `gameplay_walls_see_opacity`.

Test: `pc/tests/see_through_walls_smoke.py` (no black where a cut wall was; the window around Ashley before and
after he walks; no black slab at angle 15 at any yaw).

### Seeing Ashley through walls (`see_player`)

A camera that is not the game's (the third-person camera) has no cutaway: the room is drawn from inside, and any
room surface between the eye and Ashley hides him. Instead of pulling the camera in or fading whole wall pieces,
the surfaces in the way open in a soft hole around him (`see_player.c`; Vulkan):

- **The shape** (`render.c hole_params`, per draw at its interpolation t; `native_frag.glsl hole_alpha`): a tube of
  `see_player_radius` (90) world units about the line from the eye to his chest (`see_player_height`, 100, above
  his feet; `occlusion.c pc_occlusion_bodies`, whatever `occlusion` is set to). The eye is the view space's
  origin, so the same code serves any camera that draws the room. A room fragment inside it is cut when it is
  nearer the eye, measured along the line, than his chest less `see_player_stop` (40; what stands at or behind
  him never is), higher than `see_player_floor` (16) above his feet, and its own plane (the face's, from the
  position's derivatives) has his chest at least `see_player_behind` (8) behind it: a wall he walks along or leans
  on and a side seen beside him are never cut, since behind them is the room's outside, not him. The tube narrows
  toward the eye by `see_player_taper` (0.75; 1 a cone from the eye, a circle of one size on the screen). The edge fades over
  `see_player_softness` (0.4) of the radius, and the cut's end in front of him over the same length; in the middle
  the surface keeps `see_player_opacity` (0: a hole).
- **The floor rule is a height**, not the surface's facing. A test on up-facing normals would keep the tops of
  crates, tables and steps in front of him (a lid floating over a cut box) and would cut a ramp or a sloped floor
  he stands on wherever its normal leans past the threshold; one height tied to his feet keeps every floor he
  could be standing on and cuts everything that rises between the eye and him (a step up toward the camera
  included).
- **Who asks**: `see_player auto` (the default) cuts only while a camera that wants it draws the view: it calls
  `pc_see_player_camera(weight)` (`camera_stick.h`, weak) each time it builds the view, with its weight in the
  view drawn, and the request lapses two game frames after the last call. The game's own camera never asks, so
  vanilla keeps its look; `on` cuts for every camera in play. Never in an event script, the editor's or a
  plugin's free camera (no body), nor on OpenGL. The strength is fixed when the room list begins
  (`render_rules.hole_strength`).
- **Drawing**: the current room's list (`render_rules.hole` 1) leaves all of the cut out in all its passes (the
  PS1 order's A, B, C alike), so what is behind (the floor, the far walls, Ashley) is drawn and lit as ever. A
  region list (`render_rules.hole` 2: the same instances, layered, linked at bucket 0 after everything else like
  the see-through walls) draws only the cut fragments in `vk_render.inc vk_draw_region`'s two passes: their nearest
  depth in front of the surfaces, then those fragments drawn back into the target's translucent layer (as the
  see-through walls above: lit where they stand, blended over the lit surface behind). In the **soft** look
  (`see_player_style`) the layer holds their remaining opacity, so the edge is a real alpha falloff of the cut
  surface lit as itself (no dark rim where the surface behind is unlit) and only one layer shows; in the **dither** look a share of them is written whole
  (8 x 8 Bayer, or interleaved gradient noise with `see_player_dither_noise`, in cells of
  `see_player_dither_scale` internal pixels; fixed to the screen). **Never the void**: where the room drew nothing
  behind a cut fragment (the surfaces' depth still clear), a third pass draws the fragment whole, as the room list
  would have: into the room's own targets and depth, which the lighting, ray tracing, probes and fog read (drawn
  with the objects' depth alone, they were lit as the void there: near black), then its depth into the surfaces the
  objects test against. The plane test cannot know
  this alone: with the eye beside a thick wall or pillar (the third-person arm against it), the pillar's faces are
  between the eye and him, but the rays through them leave the room's shell before they reach a floor. The room's
  semi-transparent polygons are never cut. Occlusion's fades leave the region list alone. The ray-traced scene,
  probes, shadows and collision keep every surface.

How it sits with the rest: under the game's camera the cutaway and wall pieces still decide which walls are drawn
(see-through cut walls give a piece in the way its own window); the hole cuts what is left in front of him, only
with `gameplay_walls hole` (then the game's mask, at the angle, decides which walls are drawn). Under the third-person camera the cutaway is off and the hole does that work alone.
Occlusion's fades and silhouettes are separate (subjects other than Ashley, props); where the hole shows him,
occlusion finds nothing of him behind a surface to tint.

Test: `pc/tests/see_player_smoke.py`.

### Wall pieces

The original's cut is per orientation, so in L- and cross-shaped rooms it removes walls that block nothing and opens
the room onto the black outside. In play (`gameplay_walls.c`, called from `vs_render_drawRoomGeometry` for the
current room under the game camera, with `gameplay_walls cut` or `fade`) a wall is cut only while it is in the way,
and always whole:

- **Pieces**, once per room (rebuilt when the room block or its capture changes): the captured scene's triangles
  (world space, on the room's integer vertices: welded exactly) give each group's edges. Groups the mask can cut
  (low byte not 0xFF, the floors, nor 0, cut from every direction; not black shells, the alternate set 0x8000,
  camera-facing planes 0x400 or hidden by the room's flags 0x1100) that share an edge join one piece (union-find)
  when their masks are equal. A ledge, window frame, trim or wall top is built with its wall's mask and goes with
  it; two walls that meet at a corner face different ways, so the game gave them different masks and they stay
  apart. In zone 48 room 4 that gives 9 pieces of 2 to 13 groups (17 / 18 and 22 / 23 / 24, the window ledges
  and their walls, together).
- **Mounts**: things hung on a wall touch it without sharing an edge, so the weld leaves them pieces of their own (zone 48
  room 4: the lamp, groups 34 / 71, on a bracket of group 17; zone 42 room 0, the workshop: the saws and saw rack,
  groups 30 and 31, on the never-cut wall 15 / 42). A piece no larger than `gameplay_walls_mount_size` (384) across,
  standing on no surface within `gameplay_walls_mount_gap` (16) below its lowest points, within
  `gameplay_walls_mount_distance` (32) of a larger wall hangs on it. On another piece, it joins that piece (its own mask
  and faces then decide nothing) and is cut or faded with it. On a wall the mask never cuts (drawn only from its
  front), it keeps that wall's face (its upright faces within reach with the mount in front, area-weighted) and goes
  while the eye is behind it, see-through or not. Only pieces mount: the rooms' furniture is built never cut and
  stays (a lantern standing on a barrel too). RPC `room_groups`: `mount` (the wall group), `joined`, `anchor_gone`.
- **Covers**: a piece most of whose area lies flat (faces up or down: a roof, a ceiling, an archway's underside, an
  overhang) is no piece: it follows the game's mask in every choice. The game's cameras look down on the room, so a
  cover hides the floor under it from every one of them, and the mask keeps it only from the directions where it
  hides nothing; the in-way tests below look for walls between the camera and Ashley or the play floor, and would
  draw a roof solid whenever it hides neither. A wall's own top or ledge shares its wall's piece (equal masks) and
  goes with it. RPC `room_groups`: `cover` 1 on such a group (its `piece` -1). Of 127 rooms surveyed, 33 groups.
- **Candidates**: the pieces the mask cuts this frame and the cutaway angle cuts too ("Cutaway angle").
- **In the way**: the faces a piece draws (both, but its dark outside; below) are rasterised on the CPU into an
  80 x 60 grid over the 320 x 240 screen as the game camera sees them. A candidate is in the way when one lies,
  nearer than the subject, in the subject's screen region: Ashley's body, a capsule from his feet to his head
  widened by `gameplay_walls_radius` (64) plus his half width; in battle the camera's target, and with
  `gameplay_walls_see_enemies` the enemies the see-through window keeps clear (`pc_occlusion_bodies`).
- **The angle's strength**: a piece the mask cuts but the angle keeps is in the way only while it hides a
  subject's body itself (his half width, no clearance), so the angle decides how eagerly walls near the line to
  Ashley go, never whether he is walled in; at 0 only those.
- **The play space**: a wall off Ashley's line can still hide the room around him (zone 48 room 4, the save
  point, the far camera: near blocks framing the view while he stands free in the middle). The floor within
  `gameplay_walls_play_radius` (768) world units of his feet across the ground (groups with low byte 0xFF facing
  up, within a storey of him) is rasterised into the grid with its depth. A piece the mask cuts, even one the
  angle keeps, is in the way too while its faces, nearer than that floor, cover more than
  `gameplay_walls_play_share` (0.04) of it in view; clear again below 0.7 of that share. Walls beside the room
  hide little or none of it and stay. Under 24 cells of that floor in view the rule rests. 0 radius: off.
- **Near the camera**: zoomed in, a wall top or beam close to the camera fills the foreground. A piece the mask
  cuts, even one the angle keeps, is in the way too while a face of it nearer than `gameplay_walls_near` (600)
  world units covers a subject's region or the screen's middle (a disc of that region's size).
- **Hysteresis and fades**, per piece: in the way from the first frame, clear again after `gameplay_walls_clear`
  (10) frames outside a region 1.3 times as wide; the drawn share fades out over `gameplay_walls_fade_out` (4)
  game frames and in over `gameplay_walls_fade_in` (7), an ordered dither (`render_instance.cut`, `cut_previous`
  blended by frame interpolation) or the see-through region's strength.
- **Drawing**: every group of a piece follows it. In the way: left out, or with `gameplay_walls fade`
  drawn see-through ("See-through cut walls"). Out of the way: drawn solid. A group the mask cuts that is drawn
  anyway (a piece out of the way; a group the angle keeps) is a wall whose outside faces the camera: it goes into
  the room list as `RENDER_SEE_SOLID` (`pc_room_native_group_masked`), which draws its back faces too (its inside,
  textured) and leaves out its outside: polygons not raw-textured whose vertex colours are all at most
  `gameplay_walls_outside_shade` (15; the rooms bake a wall's thickness and outside at 12 to 15, `native.geom`).
  The see-through list leaves the same polygons out. So no black slab is drawn and the black shells (where the
  mask cuts them, at any angle) never are: the share of black in the picture is never above the game's own.
- **Faces seen from behind** (those back faces, in the room list or see-through) are capped at the room's wall shade
  (`pc_gameplay_walls_back`: the median of the brightest vertex colour channel over the polygons of the groups the
  mask can cut, their outsides left out; RPC `room_groups` `back_shade`). A room bakes its light into each face's
  front, and the game never shows such a face from behind: a doorway's reveal and lintel lit by the doorway (the zone
  43 workshop's, baked at 158 to 209 where its walls are about 50) seen from behind carried that light as a pale,
  almost white slab beside the door. Capped they read as the wall's unlit inside; darker faces keep their own.
  A lit window keeps its light: its panes are bright in the texture itself.
- While an event script runs, the editor's free camera flies or in a first-person view the game's mask decides
  alone. The ray-traced scene, probes and shadows are unchanged (they always held every group).

This replaced smart walls (`gameplay_walls smart`), which decided group by group from a coarse "in front of the
play area" cell count: it hid walls nowhere near Ashley, split same-mask groups (floating ledges) and flipped with
tiny camera moves. A settings file's `gameplay_walls smart` reads as `gameplay_walls fade` and
`gameplay_walls_angle 20` (unless the file sets the angle).

RPC `room_groups` adds per group `piece` (-1 none; `cover` 1 for a cover) and for a piece's group `shown` (drawn share), `candidate`,
`masked` (the mask cuts it), `in_way` (after hysteresis) and `cells` (this frame's grid cells in the way, near the
eye, of the play floor it hides), and at the top `play_cells` (the play floor in view) and `back_shade`. RPC `graphics` `gameplay_walls_reference` (never saved) turns the pieces off for tests: the mask and the angle
alone. Dev tools: Graphics beside the cutaway angle (clearance, near the camera, play space radius and share, outside
shade, fades); the Option
page Gameplay has the angle, its page Cut whole walls "Cut near the camera". Test: `pc/tests/wall_pieces_smoke.py` (zone 48 room 4 at
four yaws and a fine camera-stick sweep: pieces whole, cut only in the way, still, no more black than the game's
mask; the owner's two views at the save point: the near blocks hiding the play space cut, the walls beside the
room kept; zoomed in, the wall over the middle cut).

The black past a floor's edge (the bottom middle of the save point views: the room's south doorway, whose floor
is the next room's) is the room's exterior: no group of this room lies there, so with the arch over that doorway
cut (it covers Ashley) nothing can be drawn there; the game's mask shows the same. Zoomed out with the camera
stick the view also reaches past the room's outer walls. Neither is a cut piece's back.

## Occlusion in play (`gameplay_walls circle`, `occlusion`)

With `gameplay_walls circle` (Option page Gameplay "Walls: See-through circle") what hides Ashley (a beam across his legs, a pillar, a wall's edge) and, in battle, the enemies near him, fades
in a soft ellipse around each of them while it hides them, the rest of the wall solid.

- **Who** (`occlusion.c`, once per game frame from `vs_render_drawRoomGeometry` for the current room): Ashley;
  in battle (his weapon drawn, or BATTLE's action state, the state the depth of field's camera subject reads:
  `pc_dev_battle_camera`/`_action`, `post_profile.cpp pick_subject`) the targeting sphere's candidate, the
  action's performer and first target, and enemies within `occlusion_enemy_range` (640) of him, nearest first;
  at most four (`occlusion_subjects`). Each has an ellipse of `occlusion_radius` (96) x `occlusion_aspect`
  (1.3) world units at its middle (an enemy's scaled by its footprint against Ashley's).
- **Hidden**: five rays from the game camera's eye to the subject's middle, head, knees and sides against the
  room groups drawn this frame (front faces, opaque; the subject's own last stretch skipped). Any blocked ray
  counts; a subject stays hidden `occlusion_hold` (0.25) s after the rays clear. The fade eases toward hidden
  over `occlusion_ease` (0.2) s of game time, smoothstepped, and is interpolated between game frames; a
  subject that stops mattering eases out.
- **Fade**: per draw, the subjects go to the shaders in the list camera's view space (`render.c
  occlusion_params`; Vulkan `native_ubo`). A fragment is in front of a subject when it is nearer than the
  subject's middle (less half its body) and either its polygon's plane separates the eye from the subject (the
  geometry stage's `v_cut` bits 4-7) or it stands more than 12 units above the subject's feet (`occl_up`,
  `occl_feet`: a pillar's narrow side seen edge on, a step's lip; the floor under the subject never counts).
  Inside the subject's ellipse such fragments keep `1 - fade * (1 - occlusion_visibility)` of their pixels with
  a smooth radial falloff (`occlusion_softness`), the rest discarded. Room lists and props fade,
  semi-transparent texels too except additive light (blend B + F, B + F/4); characters
  (`pc_occlusion_character`) and effects never do.
- **Two looks** (`occlusion_style`, Graphics "See-through look"; default `dither`):
  - **Dither**: the native passes write a G-buffer that is lit afterwards, and room surfaces resolve in the
    PS1's ordering-table order. A discarded pixel shows what is behind it with its own exact depth, normal and
    lighting. The dither is fixed to the screen's pixels at the internal resolution (8 x 8 Bayer, or
    interleaved gradient noise with `occlusion_dither 1`) and the same every frame. Its controls: the cell one
    threshold covers (`occlusion_dither_scale`, internal pixels), the share it leaves out times
    `occlusion_dither_density`, and `occlusion_dither_animate` (every threshold steps on by the golden ratio
    each game frame, so over frames a pixel's share is the cover).
  - **Soft** (Vulkan; OpenGL draws the dither): real alpha, blended the way the renderer already blends the
    PS1's own semi-transparent polygons: into the colour target (and the albedo, so the dynamic light splits
    the same way), lit afterwards as the surface beneath, at the draw's own place in the ordering table. Two
    G-buffer layers lit separately would need a second lighting of everything; this needs none, and its order
    is the PS1's by construction: whichever of the two is drawn second blends over the first. The room is
    always drawn before any character, so it stays solid and **the subject's hidden pixels blend over it**:
    its real colour at the fade's share (`1 - occlusion_visibility`, behind the room's own surfaces only: the
    room list's `room_only` depth, so a character in front never turns see-through) and its tint at the
    silhouette's strength over that, both times the ellipse's falloff (`occlusion_softness`). **A prop drawn
    after a subject** (render.c `occlusion_drawn`: the subjects whose meshes a list of this picture holds)
    blends over it with the kept share as alpha; one drawn before stays solid. Each object list with subjects
    adds two passes (`vk_draw_soft`) after its own: the blending fragments' depth alone into
    `vk_hw.soft_depth` (the nearest per pixel), then the same fragments where that depth is theirs, blended
    (`vk_native_soft`: colour and albedo by the source alpha; the mask bit, normal, shade, material and depth
    kept), so a pixel blends once however many of the subject's polygons lie behind the wall there. Hidden is
    tested against the surfaces before the list and after its own pass, so what the list itself drew (his
    chest in front of his back) is never seen through. What is drawn later (the room's translucent polygons,
    effects, nearer lists) blends over or covers the blend as it would the surface beneath; the depth that
    lighting, haze and the depth of field read is the room's. What lies behind the room's surface other than
    the subjects (the floor behind a pillar) is not shown: drawn in the same list before the occluder, it
    would need that second lit layer.
  - The ray-traced scene and shadow maps keep every surface in both.
- **Silhouettes** (`occlusion silhouette`, whatever Walls is; `pc_occlusion_names`): in the PS1-ordered object
  lists a subject's own fragments hidden by a surface drawn before them (by more than 8 units) are drawn,
  unlit, in a dither of `occlusion_silhouette_*` in the subject's tint at the surface's depth (soft: blended as
  above). `occlusion_silhouette_brightness` scales both tints. Default `off`.
- **Other dithered cuts stay dithered**: the wall pieces' fade (`render_instance.cut`, 4 x 4 Bayer) and the
  editor's cutaway are a room drawn over the room behind it in the same list, the case the soft look cannot blend
  without a second lit layer; the wall pieces' fade lasts 4 to 7 game frames. The cut walls themselves are no
  longer that case: see-through cut walls are their own list drawn after the room and the characters, into the
  translucent layer ("See-through cut walls").
- **Off**: during event scripts (`occlusion_cutscenes` 0) and with the editor's free camera. Wall pieces
  ("Wall pieces") are their own.

`occlusion_smoke.py` and `occlusion_soft_smoke.py` check it. Tuning: the developer overlay's Graphics tab has an
"Occlusion (see-through walls)" header with every key; RPC `occlusion` and `graphics` take every key (the fade is
RPC `graphics` `gameplay_walls` `circle`; RPC `occlusion` reports it as `occlusion_fades`); the player's Gameplay >
See-through circle page has the amount, size, softness, the look (the silhouettes' too) and the dither's size,
density and animation; the Graphics page has Silhouettes, their strength, brightness and colours, then the same look
rows (look, size, softness, the dither's size, density and animation: the circle's settings, shown on both pages).

## Animation in-betweens

How the game animates: every actor with the animating flag is advanced once per game frame by
`vs_actors_updateAndDrawRoomModels` -> `vs_actors_updateActorAnimationBlend` / `vs_actors_advanceSkeletalAnimation`,
which runs `unk5B2` animation ticks (1, or 2 with the SEQ "double speed" flag, doubled again at 4 vsyncs per
frame) and decodes the SEQ tracks for those ticks (`vs_actors_decodeAnimationTrack`). A SEQ track is a stream of
segments, each a constant per-tick velocity for 1-287 ticks, of 13-bit Euler angles per bone (Rz Ry Rx), plus
root offset and per-bone scale tracks; the pose is piecewise linear in Euler space and changes once per tick.
Changing animation crossfades `unk704` toward the new pose (`vs_actors_blendActorPose`).
`vs_actors_drawActorModel` composes the bone matrices (bone i at parent x (-length of the parent, 0, 0)),
plus special bones (head look, spinning, camera-facing billboards). Weapons and shields are drawn from the
holder's bone matrix (`vs_actors_buildWeaponBoneChain`). So every character animates at the game's frame
rate and frame interpolation between consecutive game frames is the right model.

**Tracing** (`render.c` `render_anim_trace`, RPC `anim_trace {path, count}`, `pc/tools/anim_trace.py`): for each
presented image, every object instance of the lists shown (`pc_hw_present_lists`) with its game frame, blend t,
the vsync fraction, whether it had a previous palette, whether the jump test refused it, the carrier it was
attached to, and three palettes (as drawn, the game frame's, the previous one's). The tool reports per
instance: pose change per game frame, distinct drawn poses per second, short holds, cadence, stalls, jump-test
false positives and negatives, bone shrink mid-blend, unmatched instances and attachment drift.

**Blending:**

- *Skeleton blending*: each bone's rotation (its matrix with column scales divided out) is slerped
  relative to its parent's, the rest of the matrix lerped, and each joint carried by its blended parent, so
  limbs swing on arcs at full length (linear matrix blending shrinks fast rotations by up to a third). The
  hierarchy is found in the data (the earlier bone in whose frame a bone's offset stays the same in both
  palettes, within 3 units + 1%), so both palettes come back exactly at t = 0 and 1 and an unchanged bone
  stays exactly as it was. A model's root carried by another model's bone (a weapon or shield in a hand) is
  blended through that bone's blended transform. Lists other than object lists (particles) blend each entry
  on its own.
- *Held poses* (`actor_native.c` `hold_segment`; part of frame interpolation, so a still or a studio render
  shows each game frame's own pose): a pose identical to the frame before is a hold. After two changes in a row that came after
  holds of 1-3 frames, a change is blended from the pose shown at its arrival to the new one over (the shorter
  of the last two holds + 1) game frames (`render_instance.blend_offset/scale`). A change that comes sooner
  starts from the pose shown at that moment, so nothing snaps; anything that changes every frame is
  unaffected.
- *Images per vsync* (`pc_present_rate`, `ROOD_PRESENT_RATE`, RPC/settings `present_rate` 1-8, overlay slider
  "Images per vsync", default 0: one for every refresh of the display): the most images a vsync, each at its own
  moment (`pc_present_phase` added to the replay's t). `present_pace.h` says which refreshes a cap takes.

What still steps: the room's discrete changes (cutaway walls), vertex
morphs (SEQ opcodes 36-39 swap vertex data, not palettes) and particles on fixed layers.

An exact in-between pose instead of the slerp would evaluate the animation at fractional ticks natively: keep
each actor's previous and current `unk704` (post-blend Euler angles), lerp the angles with the +-4096 wrap the
game's own blend uses, and compose the bones with a side-effect-free copy of `vs_actors_drawActorModel`'s maths
(the game's copy mutates spin bones, sway counters and the bone tables, so it cannot be called twice). The
skeleton slerp differs from that only by Euler-lerp vs slerp paths within one tick.

Test: `pc/tests/animation_smoke.py`.
