/* The Vulkan hardware rasterizer's targets (vk_hw.c), shared with the native
 * list drawing (vk_render.inc) and the presenter (vk_present.c). */
#ifndef ROOD_VK_HW_H
#define ROOD_VK_HW_H
#include "vk_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A target's translucent layer: the nearest translucent surface in front of what the target holds, with its own
 * G-buffer and depth (the target's formats; colour .a its opacity), so the present pass lights it where it stands and
 * blends it over the lit surface behind it (scaled.frag). The region passes write it (vk_render.inc vk_draw_region:
 * see-through cut walls, the hole around Ashley); the target's depth, which the lighting, ray tracing, probes and fog
 * of the surface behind read, is never touched. Made on first use; depth 1 where there is none. Clearing it is
 * deferred (`clear`) to its next use, so a room list's clear does not break the target's drawing; `held`: where
 * something may be in it (none: the present pass skips it, copies take none). Scaled rectangles x0, y0, x1, y1, empty
 * when x0 >= x1. */
#define VK_LAYER_CLEARS 8
typedef struct {
    vk_image color, normal, albedo, shade, material, depth;
    int clear[VK_LAYER_CLEARS][4], clears, held[4];
} vk_layer;
/* A colour target with its G-buffer and depth (the GL target_fbo set). */
typedef struct {
    vk_image color, normal, albedo, shade, depth;
    /* Material response (emissive.h PC_MATERIAL_*; material_pack.glsl):
     * roughness, specular, metal, cavity and the relief normal, packed
     * (VK_MATERIAL_FORMAT); all 0 where a texel has no material. */
    vk_image material;
    /* The effects record (the colour's format): the share of the colour that is light from adding blends (B + F: a spell, a
     * trail, a hit's puff, a save point's light column), blended with the colour's own blend state, so every blend after them
     * acts on it as on the colour (a half blend halves it, a subtraction leaves it). The present pass lights the rest of the
     * colour (surface, smoke, shadows: everything else the blends made) and adds this over the light at its own value (scaled.frag
     * surface_colour). rgb: the light (in the target's own values, or in light where the linear session drew it: blend_style.glsl
     * fx_light_source); a > 0: a classic blend reached it. Opaque draws, fills and uploads set it to 0. */
    vk_image fx;
    vk_layer layer; /* (no images until a region pass draws into this target) */
} vk_target;
typedef struct {
    int scale_x, scale_y; /* the target's pixels per VRAM pixel, per axis */
    /* The target's size (its pixels): from (0, 0) to the far corner of the frames in use (gpu_hw.c frames_changed), extent_w x
     * extent_h VRAM pixels scaled; past it is texture space, which the target does not hold. full_w x full_h: the whole VRAM
     * scaled, the draws' viewport (the same transform whatever the size: a vertex rounds where it did). */
    int width, height, extent_w, extent_h, full_w, full_h;
    vk_target live, replay, ui;
    vk_image copy; /* scratch for VRAM-to-VRAM copies */
    vk_image scratch; /* the live target's colour over a rectangle, kept while held text is drawn into it for a read and taken out again (pc_vk_hw_scratch) */
    vk_image room_depth, before; /* native surfaces' depth, and before an object list */
    /* The room list's order key (bucket << 10 | sequence) and its own depth
     * (VK_TOKEN_ROOM_KEY, VK_TOKEN_ROOM_ONLY: pc_native_actor_window). */
    vk_image room_key, room_only;
    /* Occlusion's soft look (vk_render.inc vk_draw_soft): the nearest of an object list's blended fragments, so each
     * pixel blends once. */
    vk_image soft_depth;
    vk_image vram; /* the texture resources (T5, tex_provider.h; pc/docs/plans/2026-12-22-t5-texture-space.md), R16_UINT, read by every shader that samples
                      textures (the packet and native paths, the path tracer, the probes, the fog and particle lights) through the binding named `vram`: the decoded
                      pages (VK_TEX_PAGES_Y: an atlas of 256 x 256 physical layers, 12 across; layer l at (l % 12 * 256, l / 12 * 256)), the palettes
                      (VK_TEX_PALETTES_Y: 256 entries a row, a slot a row), both filled from the renderer's texture memory, and the rays' resolved table
                      (VK_TEX_RAYS_X); and the picture of an upload into the target, staged at (VK_TEX_STAGE_X, VK_TEX_TABLE_Y) for the draw that puts it there
                      (pc_vk_hw_upload_rect). Draws carry their layer and slot (packets) or their list's table (native lists). The PS1's VRAM rectangle itself is
                      not on the GPU. */
    vk_image emissive; /* emissive texels' slot map, R8_UINT 4096 x 516 (emissive.h) */
    vk_image variants; /* materials by object: the variants' records and cells, R8_UINT 4096 x rows (emissive.h; grown on demand; image 0 until a variant exists) */
    int variant_rows; /* its height */
    vk_image image_cells; /* the actors' images' key cells (image_cells.h), R8_UINT 2048 x rows (grown on demand; none until an image has a key) */
    int image_cell_rows;
    vk_image detail_tiles; /* material detail: the sets' 256 x 256 tiles stacked, RGBA8_UINT 256 x rows (material_detail.h; image 0 until a tile exists) */
    int detail_rows;
    vk_image dummy_depth; /* 1 x 1 depth for unused depth bindings */
    vk_image dummy_color; /* 1 x 1 colour for unused colour bindings */
    /* MSAA (antialias.h; gpu_hw.c decides when): multisampled twins of a
     * target's colours, G-buffer and depth and of the native surfaces' depth,
     * covering the target from (0, 0) over ms_width x ms_height. */
    vk_target ms;
    vk_image ms_room, ms_before, ms_room_key, ms_room_only, ms_soft;
    int ms_samples, ms_width, ms_height;
} vk_hw_state;
extern vk_hw_state vk_hw;
VkFormat vk_hw_color_format(void);
/* Blend pipelines: [0..3] the PS1's modes as fixed-function blending on the target's own values; [4..7] on a linear-light
 * target (the linear session below): half (source alpha), add, subtract, darken (zero, one minus source). */
#define VK_BLEND_PIPELINES 8
#define VK_BLEND_LINEAR 4
/* The vk_pipeline_desc blend of pipeline m (vk_core.c blend_state). */
static inline int vk_blend_code(int m) { return m < VK_BLEND_LINEAR ? m : m + 3; }
/* The linear pipeline of a PS1 blend mode (0..3); a negative `sub_strength` subtracts, else darkens. */
static inline int vk_linear_pipeline(int mode, float sub_strength)
{
    return VK_BLEND_LINEAR + (mode == 0 ? 0 : mode == 2 ? (sub_strength < 0.0f ? 2 : 3) : 1);
}
/* The linear session (the modern and linear blend styles): the semi-transparent draws of a target are made into a scratch
 * image that holds the region's light (decoded from the target's colours), where add, subtract, half and darken are the
 * pipelines' blend state, and the light is encoded back into the target when the session's scope ends (any other scope
 * beginning, any copy: vk_end_rendering). No read of the surface behind a polygon, no scope broken per polygon.
 * vk_hw_linear_begin: 0 when the target cannot (no HDR colour format, no sample-rate shading when multisampled): draw
 * with the classic blend then. Else the scope is open on the scratch image (the draws' viewport, scissor, depth state and
 * bindings are theirs to set again); vk_hw_linear_cover(x, y, w, h game pixels): the region the next draws land in. */
int vk_hw_linear_begin(unsigned fbo);
void vk_hw_linear_cover(const int* rect);

#include "../shaders/vulkan/tex_layout.glsl" /* (VK_TEX_*: the resources image's layout, shared with the shaders) */
#define VK_VRAM_WIDTH 3072
#define VK_VRAM_HEIGHT 4608
#define VK_TARGET_FORMAT VK_FORMAT_R8G8B8A8_UNORM
/* The material target (material_pack.glsl: packed 16-bit words). */
#define VK_MATERIAL_FORMAT VK_FORMAT_R16G16B16A16_UNORM
/* The shade target (the vertex light the native draw interpolates): 16 bits a channel, as the material's. Its
 * changes between neighbours are the baked light's direction under the relief (scaled.frag relief_gradients):
 * in 8 bits a slow change came in steps of 1/255, and the gradient taken over a footprint jumped at each step's
 * line, streaks along the light's contours across a lit wall. */
#define VK_SHADE_FORMAT VK_FORMAT_R16G16B16A16_UNORM

/* The attachments a token names (live, replay, object, object replay). */
const vk_attachments* vk_hw_attachments(unsigned token);
/* An object token's colours and G-buffer with the soft look's own depth (vk_hw.soft_depth or its multisampled twin);
 * NULL when there are none. */
const vk_attachments* vk_hw_soft_attachments(unsigned object_token);
/* The depth image a token names (live, replay, room depth, before); NULL
 * for 0. */
const vk_image* vk_hw_depth(unsigned token);
/* The translucent layer of the target a token draws into (live, replay, the UI copy; a multisampled token: the target
 * the twins were loaded from), made if need be, for drawing into over `drawn` (a scaled rectangle); its attachments
 * (single-sampled, the target's size) are filled in. NULL when it cannot be (call it outside a rendering scope: a
 * deferred clear is done now).
 * vk_hw_layer_clear: none over a scaled rectangle (its depth back to 1), deferred to the layer's next use.
 * vk_hw_layer_shown: the layer of a target for the present pass to read (outside a rendering scope), NULL when it
 * holds nothing or not in the target's format. */
const vk_layer* vk_hw_layer(unsigned token, const int* drawn, vk_attachments* attachments);
void vk_hw_layer_clear(unsigned token, int x0, int y0, int x1, int y1);
const vk_layer* vk_hw_layer_shown(const vk_target* target);
/* Samples per pixel of the attachments a token names (1, or vk_hw.ms_samples). */
int vk_hw_token_samples(unsigned token);
/* Viewport and scissor (native VRAM clip rectangle) for target draws;
 * returns 0 when the scissor is empty. */
int vk_hw_viewport_scissor(const int* clip);

/* A moving instance (character, weapon, prop) of an object list for the
 * path tracer (vk_render.inc -> vk_rt.inc): its mesh's vertices (render.c's
 * mesh_vertex, four per polygon) and its bone palette at a blend, as the
 * native draw used it; skinned into world-space triangles on the GPU. */
#define VK_MOVER_BONES 64
typedef struct {
    uint32_t mesh; /* render_mesh handle (identity across frames) */
    VkBuffer buffer;
    VkDeviceSize offset; /* of the mesh's first vertex */
    int polygons;
    int bones;
    float palette[VK_MOVER_BONES][12]; /* model -> world rows: r00 r01 r02 t0, r10 .. t1, r20 .. t2 */
    int override_color, override_texture;
    uint32_t color; /* r | g << 8 | b << 16 */
    uint32_t tpage, clut;
    int rigid; /* a room group the room's data moves (render_instance.rigid_mover): kept while it stands still */
    uint32_t contents; /* its mesh's vertex range's count (render.c mesh_slot.contents): new contents, skinned again */
    uint32_t twin, twin_place; /* an actor's twin image (render_instance.twin, 0 none) and its first texel in the page, u | v << 16 */
} vk_mover;
/* The opaque instances of object list `list` at palette blend t (blended
 * instances are translucent: not casters); returns how many were written. */
int pc_vk_movers(uint32_t list, float t, vk_mover* out, int max);
/* render.c's mesh_vertex size (bytes). */
#define VK_MESH_VERTEX_BYTES 44

#ifdef __cplusplus
}
#endif
#endif
