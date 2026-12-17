// Per-draw parameters of the native list shaders (render.c's uniforms; the
// C side is vk_render.inc's native_ubo, std140 offsets in comments).
layout(std140, binding = 0) uniform Draw {
    mat3 normal_matrix; // 0: room: inverse transpose of the model-view rotation
    vec4 projection; // 48: H * (3/4 in widescreen), H, OFX + draw x, OFY + draw y
    vec4 tint; // 64: dr, dg, db, fade (func_80098D6C)
    vec2 offset; // 80: OFX, OFY (screen space, for the PS1 area test)
    vec2 clip_z; // 88: near, far planes (view z)
    ivec4 rules; // 96: near bucket, far bucket, LOD bucket, instance bias
    ivec4 override_color; // 112: rgb, 1 replaces the vertices' colours, 2 tints them (128: as they are; cloth, native_frag.glsl)
    ivec4 override_texture; // 128: tpage, clut, on
    ivec2 split; // 144: subdivision switch, instance subdivision level
    ivec2 instance_blend; // 152: on, tpage blend bits
    ivec2 forced; // 160: room translucent entries: decided by the game, UVs halved
    int objects; // 168: object rules (characters)
    int zsf3; // 172
    int translucent; // 176: 0 opaque polygons only, 1 semi-transparent ones only, 2 all (effects)
    int perspective; // 180
    int filtering; // 184
    uint window; // 188
    int mask_set; // 192
    float surface; // 196: G-buffer normal alpha: 1 room, 0.75 moving (objects)
    int depth_pass; // 200: objects, pass 2: depth of the visible fragments only
    int painter; // 204: objects drawn in PS1 order
    int semi_pass; // 208: translucent draws: 1 opaque texels only, 2 translucent texels only
    int surface_test; // 212: translucent draws: hidden behind surface_depth (1 exact, 2 room tolerance, 3 decal slack);
                      // 4: a room list's ordered pass (near-coplanar slack, room_slack)
    int uv_count; // 216: entries of the animated materials' table (binding 5; 0 is none)
    int order; // 220: room lists: the instance's first polygon in the list | sequence shift << 24
    // 224: the editor's cutaway (room lists, free camera): the focus in view
    // space with the rows' scales divided out (xyz), radius (w; 0: off)
    vec4 cut_focus;
    vec4 cut_scale; // 240: 1 / the view rows' scales (xyz); share of a cut surface's pixels kept (w; 1 none cut)
    vec4 instance_cut; // 256: render_instance.cut: share of the instance's pixels left out (x; see-through walls: the region's strength, y the whole piece's opacity at full strength)
    vec2 room_slack; // 272: surface_test 4: relative, absolute (GTE units)
    int room_order; // 280: a room list's ordered pass: depth is the PS1 draw order key
    int layer_slack; // 284: objects, other room blocks: tested room_slack nearer (1), and written so into the surfaces (2)
    int emissive; // 288: emissive texels: the slot map (binding 6) is read
    int materials; // 292: material response: the slot map's material planes are read (material.glsl)
    vec2 relief_fade; // 296: the relief fades where the texture is stretched (material.glsl relief_keep)
    // 304: occlusion in play (render.c occlusion_params): the subjects in view
    // space with the rows' scales divided out (xyz), the fade (w)
    vec4 occl_subject[4];
    vec4 occl_shape[4]; // 368: ellipse half axes, depth margin (world units), silhouette strength
    vec4 occl_params; // 432: visibility kept, softness, subject count (0: off), dither (0 Bayer, 1 noise)
    vec4 occl_instance; // 448: a character's mesh (x: never faded), its silhouette strength (y), rim weight (z)
    vec4 occl_tint; // 464: its silhouette's colour
    vec4 occl_up; // 480: the world's up in the same view space (xyz)
    vec4 occl_feet; // 496: each subject's middle above its feet (world units)
    // 512: objects in PS1 order: how far behind the room surface in front of
    // it (GTE units, x) a polygon the PS1 painted after that surface still
    // wins (render.h pc_native_actor_window; 0: off, depth decides)
    vec4 actor_window;
    vec4 cam_rows[3]; // 528: the camera: each row's rotation (xyz) and translation (w); the vertex stage views world positions through it
    int vertex_snap; // 576: 1 the PS1's whole-unit view positions, 0 smooth (render.h pc_vertex_snap)
    // 592: material detail (material_detail.h pc_material_detail_uniforms): x 1 the detail planes are read, y, z fade start and end
    // (tile texels per pixel), then the distance envelope in view units (near, far; far 0 none)
    vec4 detail;
    vec4 detail_distance; // 608
    vec4 gain; // 624: render_gain: the vertex colours' gain (1: none)
    int composite_mode;
    float add_gain;
    float half_alpha, sub_strength;
    vec4 occl_style; // 656: occlusion's look (x: 0 dither, 1 soft), the dither's cell in pixels (y), density (z), animated offset (w)
    // 672: the soft look's passes (vk_render.inc vk_draw_soft): x 0 none, 1 the depth of the list's blended fragments, 2 their
    // blend; y the subjects drawn so far in this picture (bits); z the room's own depth (room_only) is bound
    ivec4 occl_soft;
    // 688: see-through cut walls (render.c walls_params, vk_render.inc vk_draw_region): x the pass (0 not such a list,
    // 1 its solid part, 2 the region's nearest depth, 3 the region's blend or dither), y the look (0 soft, 1 dither),
    // z the subjects, w the instance's faces (1 both, 2 back faces only)
    ivec4 see;
    vec4 see_params; // 704: the wall's opacity in the region's middle, the edge's share of the radius, the dither's cell, its pattern
    vec4 see_a[4]; // 720: each subject's feet in view space (rows' scales divided out, as v_view), w the region's radius at it
    vec4 see_b[4]; // 784: its head, w its body's depth margin
    // 848: seeing Ashley through walls (render.c hole_params, vk_render.inc vk_draw_region): x the pass (0 none, 1 the
    // room list: its cut left out, 2 the region list's nearest depth, 3 its blend, 4 its fragments with the void behind them, whole), y the look (0 soft, 1 dither), z the
    // world units his chest must stand behind a surface's plane for it to be cut
    ivec4 hole;
    vec4 hole_axis; // 864: his chest in view space (rows' scales divided out, as v_view; the eye at the origin), w the tube's radius
    vec4 hole_up; // 880: the world's up in the same view space (xyz), w the floor: nothing lower above his feet is cut
    vec4 hole_params; // 896: the surface's opacity in the middle, the edge's share of the radius, the cut's end in front of his chest, strength
    vec4 hole_look; // 912: the dither's cell (pixels), its pattern (0 Bayer, 1 noise), his chest's height above his feet, the taper
    // 928: a character's rim light (actor_rim.h): x its slot's tag (1..8, / 255) for the albedo target's alpha (the
    // present pass draws the rim from it: scaled.frag actor_rim), 0 none
    vec4 rim;
    // 944: x a classic blend's pipeline (0 B/2 + F/2, 1 B + F, 2 B - F, 3 B + F/4: native_frag.glsl fx_out)
    vec4 fx;
    // 960: an actor's twin image (render_instance.twin, S2): x its id (0 none: the page is read), y, z its first texel's u, v in the page,
    // w its width | height << 16 (texels). Only the texel fetch reads it (native_frag.glsl list_texel); every key stays the page's.
    ivec4 twin;
} u;
// Animated materials (render_list_uv_effects), entry 0 none: the UV offset
// the game's effect writes this frame (offset.xy), its window (base u, v,
// size u, v) and, between game frames, the part of the offset still to come
// with the wrap period (shift.xy, shift.zw).
struct UvEffect { ivec4 offset; ivec4 window; vec4 shift; };
layout(std430, binding = 5) readonly buffer UvEffects { UvEffect uv_effects[]; };
