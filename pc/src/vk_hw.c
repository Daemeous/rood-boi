/* Vulkan hardware rasterizer: the scaled VRAM target, its G-buffer and the
 * operations gpu_hw.c performs on them (vk_hooks.h). gpu_hw.c decides what
 * to draw; this file only draws it, in the order it is asked to. */
#define _POSIX_C_SOURCE 200809L
#include "vk_hw.h"
/* ROOD_VK_VALIDATE/ROOD_VK_CHECKS: every graphics bind is compared with the open pass's sample count (vk_core.c). */
#define vkCmdBindPipeline(cmd, point, pipeline) (vk_check_bind((point), (pipeline), __builtin_return_address(0)), (vkCmdBindPipeline)((cmd), (point), (pipeline)))
#include "blend_style.h"
#include "emissive.h"
#include "image_cells.h"
#include "vk_hooks.h"
#include "vk_shaders.h"
#include "ui_upscale.h"
#include "ui_text.h"

extern float pc_hw_native_per_output_now(void); /* gpu_hw.c: PS1 pixels per output pixel */
#include <SDL3/SDL_timer.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

vk_hw_state vk_hw;
extern int pc_hw_draw_perspective, pc_hw_draw_filter; /* the renderer's copies of the settings (gpu_hw.c) */

/* gpu_hw.c's vertex (the layout must match; checked by size at init). */
typedef struct {
    float x, y, z;
    uint8_t r, g, b, flags;
    uint16_t u, v;
    uint16_t tpage, clut;
    uint32_t window;
    int8_t nx, ny, nz, lit;
    uint8_t uv_min[2], uv_max[2];
    int16_t ui[2];
    uint16_t res[2];
} hw_vertex;

static VkDescriptorSetLayout draw_set, upload_set;
static VkPipelineLayout draw_layout, upload_layout;
typedef struct {
    VkPipeline opaque, blend[VK_BLEND_PIPELINES], cover, text_solid, text_add, text_sub, upload;
    VkPipeline floor; /* max(B, 0): the floor a subtracting fade leaves in a float target */
} packet_pipelines;
static packet_pipelines packet_sets[2];
static packet_pipelines* packet = &packet_sets[0];
static int hdr_target;
VkFormat vk_hw_color_format(void)
{
    return hdr_target ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_TARGET_FORMAT;
}
static vk_image blend_background, ms_blend_background;
/* The linear session's copy of the target over the tiles it decoded, as they were (the target is not drawn in while the session is
 * open): the encode keeps a channel the session's draws left alone exactly as it was (linear_hook). */
static vk_image linear_before, ms_linear_before;
static void linear_let_go(void); /* the targets go: a held linear session with them */
/* Host pictures (pc_vk_hw_picture_set): full-colour images a draw shows in place of a sprite's texels (hw_frag.glsl
 * WINDOW_PICTURE; the save list's pictures), one array layer each, with their mipmaps; kept as they came too, so the array
 * can be made again at another size. */
enum { PICTURE_LAYERS = 8, PICTURE_SIDE_MAX = 2048 };
static vk_image host_pictures, dummy_pictures;
static int host_picture_mips;
static struct {
    uint8_t* rgba;
    int w, h;
} host_picture_source[PICTURE_LAYERS];
/* Text from distance texels (gpu_hw.c BLEND_TEXT): its solid pixels' G-buffer
 * and depth (colour untouched), its colour added / subtracted by coverage
 * ("over": packet->cover). */
static int text_colour_only; /* text drawn for a read (pc_vk_hw_text_colour_only): colour only, the G-buffer and depth untouched */
void pc_vk_hw_text_colour_only(int on) { text_colour_only = on; }
static vk_attachments ui_attachments;
static vk_attachments live_attachments, replay_attachments, object_attachments, object_replay_attachments;
/* MSAA: the twins' attachments, the packet pipelines at their sample count
 * ([1]: 2D, every sample at the pixel centre), and load/resolve. */
static vk_attachments ms_attachments, ms_object_attachments;
static VkPipeline ms_opaque[2], ms_blend[2][VK_BLEND_PIPELINES], ms_cover; /* ms_cover: BLEND_COVER, at the pixel centre */
static VkPipeline ms_text_solid, ms_text_add, ms_text_sub; /* BLEND_TEXT, at the pixel centre */
static VkPipeline ms_floor; /* packet_pipelines' floor, at the pixel centre */
/* The text overlay (pc_vk_hw_text_overlay): into the window image ([0]) or
 * the brightness input ([1]), over / added / subtracted by coverage. */
static VkDescriptorSetLayout overlay_set;
static VkPipelineLayout overlay_layout;
static VkPipeline overlay_pipelines[2][3];
typedef struct {
    float rect[4];
    int pass, ui_scale;
    float text_factor;
    float darkening[3]; /* stem darkening (pc_ui_text_darkening) */
} overlay_push;
static VkDescriptorSetLayout ms_set;
static VkPipelineLayout ms_layout;
static VkPipeline ms_load_pipeline, ms_depth_pipeline, ms_resolve_pipeline, ms_sync_pipeline;
static int ms_pipeline_samples, ms_pipeline_hdr;

typedef struct {
    float occlusion_rect[4];
    int perspective, filtering, occlusion, pass;
    int ui_scale; /* the UI atlas's magnification (ui_upscale.c), 0: none */
    float text_factor; /* text's translucent pass: the PS1 mode's alpha factor */
    int emissive; /* emissive texels: the slot map (binding 3) is read */
    int materials; /* material response (material.glsl) */
    int composite_mode; /* 0: none; 1..4: a semi-transparent texel for the linear target (blend_source); 5: an opaque one there */
    float half_alpha, sub_strength, add_gain;
    float darkening[4]; /* text's stem darkening (pc_ui_text_darkening), the target's pixels per output pixel */
    int scale[2]; /* the target's (and the capture's) pixels per VRAM pixel */
    float fx_mode; /* pass 2 with a classic pipeline: its blend (0 B/2 + F/2, 1 B + F, 2 B - F, 3 B + F/4; hw_frag.glsl fx_out) */
} draw_push;
typedef struct {
    int rect[4];
    float scale[2];
} upload_push;

static void make_attachments(vk_attachments* a, const vk_target* t, const vk_image* depth)
{
    memset(a, 0, sizeof *a);
    a->colors[0] = t->color.view;
    a->colors[1] = t->normal.view;
    a->colors[2] = t->albedo.view;
    a->colors[3] = t->shade.view;
    a->colors[4] = t->material.view;
    a->colors[5] = t->fx.view; /* (none for a layer: its draws' records dropped) */
    a->color_count = 6;
    a->depth = depth->view;
    a->width = vk_hw.width;
    a->height = vk_hw.height;
}
static int make_target_attachments(vk_target* t)
{
    VkImageUsageFlags color = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                            | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImageUsageFlags depth = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                            | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    return vk_image_create(&t->normal, vk_hw.width, vk_hw.height, VK_TARGET_FORMAT, color)
        && vk_image_create(&t->albedo, vk_hw.width, vk_hw.height, VK_TARGET_FORMAT, color)
        && vk_image_create(&t->shade, vk_hw.width, vk_hw.height, VK_SHADE_FORMAT, color)
        && vk_image_create(&t->material, vk_hw.width, vk_hw.height, VK_MATERIAL_FORMAT, color)
        && vk_image_create(&t->fx, vk_hw.width, vk_hw.height, vk_hw_color_format(), color)
        && vk_image_create(&t->depth, vk_hw.width, vk_hw.height, vk.depth_format, depth);
}
static int make_target(vk_target* t)
{
    VkImageUsageFlags color = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                            | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    return vk_image_create(&t->color, vk_hw.width, vk_hw.height, vk_hw_color_format(), color)
        && make_target_attachments(t);
}
static void destroy_layer(vk_layer* l)
{
    vk_image* images[6] = { &l->color, &l->normal, &l->albedo, &l->shade, &l->material, &l->depth };
    for (int i = 0; i < 6; i++)
        vk_image_destroy_later(images[i]);
    l->held[0] = l->held[2] = l->clears = 0;
}
static void destroy_target(vk_target* t)
{
    vk_image_destroy_later(&t->color);
    vk_image_destroy_later(&t->normal);
    vk_image_destroy_later(&t->albedo);
    vk_image_destroy_later(&t->shade);
    vk_image_destroy_later(&t->material);
    vk_image_destroy_later(&t->fx);
    vk_image_destroy_later(&t->depth);
    destroy_layer(&t->layer);
}
static void ms_destroy(void);
/* The one rule for the MSAA twins outliving a change: they go when nothing will be drawn into them (`samples` 0: AA off, or a scale
 * change, after which none fits) or when they are not the target's size. The next scope that wants them makes them again
 * (pc_vk_hw_ms_make). The images are freed after the frames that use them. */
void pc_vk_hw_ms_fit(int samples)
{
    if (!vk_hw.ms_samples || (samples && vk_hw.ms_width == vk_hw.width && vk_hw.ms_height == vk_hw.height))
        return;
    vk_end_rendering();
    ms_destroy();
}
static void attach_targets(void)
{
    make_attachments(&live_attachments, &vk_hw.live, &vk_hw.live.depth);
    make_attachments(&replay_attachments, &vk_hw.replay, &vk_hw.replay.depth);
    make_attachments(&object_attachments, &vk_hw.live, &vk_hw.room_depth);
    make_attachments(&object_replay_attachments, &vk_hw.replay, &vk_hw.room_depth);
}
static int make_targets(int scale_x, int scale_y)
{
    vk_hw.scale_x = scale_x, vk_hw.scale_y = scale_y;
    vk_hw.width = vk_hw.extent_w * scale_x;
    vk_hw.height = vk_hw.extent_h * scale_y;
    vk_hw.full_w = 1024 * scale_x;
    vk_hw.full_h = 512 * scale_y;
    VkImageUsageFlags depth = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                            | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!make_target(&vk_hw.live) || !make_target(&vk_hw.replay)
        || !vk_image_create(&vk_hw.copy, vk_hw.width, vk_hw.height, vk_hw_color_format(),
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)
        || !vk_image_create(&vk_hw.scratch, vk_hw.width, vk_hw.height, vk_hw_color_format(),
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)
        || !vk_image_create(&vk_hw.room_depth, vk_hw.width, vk_hw.height, vk.depth_format, depth)
        || !vk_image_create(&vk_hw.before, vk_hw.width, vk_hw.height, vk.depth_format, depth)
        || !vk_image_create(&vk_hw.room_key, vk_hw.width, vk_hw.height, vk.depth_format, depth)
        || !vk_image_create(&vk_hw.room_only, vk_hw.width, vk_hw.height, vk.depth_format, depth)
        || !vk_image_create(&vk_hw.soft_depth, vk_hw.width, vk_hw.height, vk.depth_format, depth))
        return 0;
    attach_targets();
    return 1;
}

const vk_attachments* vk_hw_attachments(unsigned token)
{
    switch (token) {
    case VK_TOKEN_UI:
        return &ui_attachments;
    case VK_TOKEN_LIVE:
        return &live_attachments;
    case VK_TOKEN_REPLAY:
        return &replay_attachments;
    case VK_TOKEN_OBJECT:
        return &object_attachments;
    case VK_TOKEN_OBJECT_REPLAY:
        return &object_replay_attachments;
    case VK_TOKEN_MS:
        return vk_hw.ms_samples ? &ms_attachments : NULL;
    case VK_TOKEN_MS_OBJECT:
        return vk_hw.ms_samples ? &ms_object_attachments : NULL;
    }
    return NULL;
}
int vk_hw_token_samples(unsigned token)
{
    return token == VK_TOKEN_MS || token == VK_TOKEN_MS_OBJECT || token == VK_TOKEN_MS_ROOM_DEPTH
            || token == VK_TOKEN_MS_BEFORE || token == VK_TOKEN_MS_ROOM_KEY || token == VK_TOKEN_MS_ROOM_ONLY
        ? vk_hw.ms_samples
        : 1;
}
const vk_image* vk_hw_depth(unsigned token)
{
    switch (token) {
    case VK_TOKEN_LIVE:
        return &vk_hw.live.depth;
    case VK_TOKEN_REPLAY:
        return &vk_hw.replay.depth;
    case VK_TOKEN_ROOM_DEPTH:
        return &vk_hw.room_depth;
    case VK_TOKEN_BEFORE:
        return &vk_hw.before;
    case VK_TOKEN_MS:
        return vk_hw.ms_samples ? &vk_hw.ms.depth : NULL;
    case VK_TOKEN_MS_ROOM_DEPTH:
        return vk_hw.ms_samples ? &vk_hw.ms_room : NULL;
    case VK_TOKEN_MS_BEFORE:
        return vk_hw.ms_samples ? &vk_hw.ms_before : NULL;
    case VK_TOKEN_ROOM_KEY:
        return &vk_hw.room_key;
    case VK_TOKEN_ROOM_ONLY:
        return &vk_hw.room_only;
    case VK_TOKEN_MS_ROOM_KEY:
        return vk_hw.ms_samples ? &vk_hw.ms_room_key : NULL;
    case VK_TOKEN_MS_ROOM_ONLY:
        return vk_hw.ms_samples ? &vk_hw.ms_room_only : NULL;
    }
    return NULL;
}
/* The target the MSAA twins were loaded from (pc_vk_hw_ms_load): whose translucent layer a multisampled token's draws
 * write. */
static unsigned ms_owner = VK_TOKEN_LIVE;
static int clamp_rect(int*, int*, int*, int*);
static void copy_image(const vk_image*, const vk_image*, int, int, int, int, int, int);
/* Scaled rectangles (x0, y0, x1, y1; empty when x0 >= x1): r grown to hold o. */
static void rect_join(int* r, const int* o)
{
    if (o[0] >= o[2])
        return;
    if (r[0] >= r[2]) {
        memcpy(r, o, 4 * sizeof *r);
        return;
    }
    r[0] = o[0] < r[0] ? o[0] : r[0], r[1] = o[1] < r[1] ? o[1] : r[1];
    r[2] = o[2] > r[2] ? o[2] : r[2], r[3] = o[3] > r[3] ? o[3] : r[3];
}
/* r cut to o (empty when they do not meet). */
static void rect_meet(int* r, const int* o)
{
    r[0] = o[0] > r[0] ? o[0] : r[0], r[1] = o[1] > r[1] ? o[1] : r[1];
    r[2] = o[2] < r[2] ? o[2] : r[2], r[3] = o[3] < r[3] ? o[3] : r[3];
    if (r[0] >= r[2] || r[1] >= r[3])
        r[0] = r[2] = 0;
}
/* No layer over a scaled rectangle, when it is next used (layer_flush): its depth back to 1 (the present pass reads
 * none there). Only what it holds needs it; rectangles kept apart (VK_LAYER_CLEARS), not one around them all, which
 * would clear what lies between. */
static void layer_clear(vk_layer* l, const int* rect)
{
    int r[4] = { rect[0], rect[1], rect[2], rect[3] };
    rect_meet(r, l->held);
    if (!l->depth.image || r[0] >= r[2])
        return;
    for (int i = 0; i < l->clears; i++) {
        int* c = l->clear[i];
        if (c[0] <= r[0] && c[1] <= r[1] && c[2] >= r[2] && c[3] >= r[3])
            return; /* (already) */
    }
    if (l->clears < VK_LAYER_CLEARS)
        memcpy(l->clear[l->clears++], r, sizeof r);
    else
        rect_join(l->clear[VK_LAYER_CLEARS - 1], r); /* (rare: more clears before a use than kept) */
}
/* What it holds shrinks by a cleared rectangle where that takes a whole side of it (the display buffers side by
 * side in VRAM are drawn, so cleared, on alternate frames). */
static void held_cut(int* h, const int* c)
{
    if (c[1] <= h[1] && c[3] >= h[3]) {
        if (c[0] <= h[0] && c[2] > h[0])
            h[0] = c[2];
        if (c[2] >= h[2] && c[0] < h[2])
            h[2] = c[0];
    } else if (c[0] <= h[0] && c[2] >= h[2]) {
        if (c[1] <= h[1] && c[3] > h[1])
            h[1] = c[3];
        if (c[3] >= h[3] && c[1] < h[3])
            h[3] = c[1];
    }
    if (h[0] >= h[2] || h[1] >= h[3])
        h[0] = h[2] = 0; /* (all it held) */
}
/* The deferred clears, done (outside a rendering scope). */
static void layer_flush(vk_layer* l)
{
    if (!l->depth.image || !l->clears)
        return;
    VkClearRect rects[VK_LAYER_CLEARS];
    for (int i = 0; i < l->clears; i++) {
        const int* c = l->clear[i];
        rects[i] = (VkClearRect){ { { c[0], c[1] }, { (uint32_t)(c[2] - c[0]), (uint32_t)(c[3] - c[1]) } }, 0, 1 };
    }
    vk_attachments a = { .depth = l->depth.view, .width = l->depth.width, .height = l->depth.height };
    vk_begin_rendering(&a);
    VkClearAttachment clear = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, { .depthStencil = { 1.0f, 0 } } };
    vkCmdClearAttachments(vk_cmd(), 1, &clear, (uint32_t)l->clears, rects);
    vk_end_rendering();
    vk_barrier(); /* (before it is drawn into, read or copied) */
    for (int pass = 0; pass < 2; pass++) /* (twice: a side one rectangle takes may make another's a side) */
        for (int i = 0; i < l->clears; i++)
            held_cut(l->held, l->clear[i]);
    l->clears = 0;
}
/* A layer in the target's formats (its colour's `color_format`), with none in it. */
static int make_layer(vk_layer* l, VkFormat color_format)
{
    VkImageUsageFlags color = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                            | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImageUsageFlags depth = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                            | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!vk_image_create(&l->color, vk_hw.width, vk_hw.height, color_format, color)
        || !vk_image_create(&l->normal, vk_hw.width, vk_hw.height, VK_TARGET_FORMAT, color)
        || !vk_image_create(&l->albedo, vk_hw.width, vk_hw.height, VK_TARGET_FORMAT, color)
        || !vk_image_create(&l->shade, vk_hw.width, vk_hw.height, VK_SHADE_FORMAT, color)
        || !vk_image_create(&l->material, vk_hw.width, vk_hw.height, VK_MATERIAL_FORMAT, color)
        || !vk_image_create(&l->depth, vk_hw.width, vk_hw.height, vk.depth_format, depth)) {
        destroy_layer(l);
        return 0;
    }
    int all[4] = { 0, 0, vk_hw.width, vk_hw.height };
    rect_join(l->held, all);
    layer_clear(l, all);
    layer_flush(l);
    return 1;
}
static vk_target* layer_target(unsigned token)
{
    if (token == VK_TOKEN_MS || token == VK_TOKEN_MS_OBJECT)
        token = ms_owner;
    switch (token) {
    case VK_TOKEN_LIVE:
    case VK_TOKEN_OBJECT:
        return &vk_hw.live;
    case VK_TOKEN_REPLAY:
    case VK_TOKEN_OBJECT_REPLAY:
        return &vk_hw.replay;
    case VK_TOKEN_UI:
        return &vk_hw.ui;
    }
    return NULL;
}
const vk_layer* vk_hw_layer(unsigned token, const int* drawn, vk_attachments* attachments)
{
    vk_target* t = layer_target(token);
    int r[4] = { drawn[0], drawn[1], drawn[2], drawn[3] };
    if (!t || !t->color.image || !clamp_rect(&r[0], &r[1], &r[2], &r[3]))
        return NULL;
    if (t->layer.depth.image && t->layer.color.format != t->color.format) /* (the blend style changed the colour format) */
        destroy_layer(&t->layer);
    if (!t->layer.depth.image && !make_layer(&t->layer, t->color.format))
        return NULL;
    layer_flush(&t->layer);
    rect_join(t->layer.held, r);
    const vk_target as_target = { .color = t->layer.color, .normal = t->layer.normal, .albedo = t->layer.albedo,
        .shade = t->layer.shade, .material = t->layer.material };
    make_attachments(attachments, &as_target, &t->layer.depth);
    return &t->layer;
}
void vk_hw_layer_clear(unsigned token, int x0, int y0, int x1, int y1)
{
    vk_target* t = layer_target(token);
    int r[4] = { x0, y0, x1, y1 };
    if (t)
        layer_clear(&t->layer, r);
}
const vk_layer* vk_hw_layer_shown(const vk_target* target)
{
    vk_layer* l = (vk_layer*)&target->layer; /* (a target of vk_hw's own) */
    layer_flush(l);
    return l->depth.image && l->held[0] < l->held[2] && l->color.format == target->color.format ? l : NULL;
}
/* A copy of a target's rectangle takes its layer with it: what the source's holds there, none elsewhere in it. */
static void copy_layer(const vk_target* src, vk_target* dst, int x0, int y0, int x1, int y1)
{
    vk_layer* from_layer = (vk_layer*)&src->layer; /* (a deferred clear done is no change to what it holds) */
    int rect[4] = { x0, y0, x1, y1 }, r[4] = { x0, y0, x1, y1 };
    layer_flush(from_layer);
    rect_meet(r, from_layer->held);
    layer_clear(&dst->layer, rect);
    if (!from_layer->depth.image || r[0] >= r[2]) {
        return;
    }
    if (dst->layer.depth.image && dst->layer.color.format != from_layer->color.format)
        destroy_layer(&dst->layer);
    if (!dst->layer.depth.image && !make_layer(&dst->layer, from_layer->color.format))
        return;
    layer_flush(&dst->layer);
    rect_join(dst->layer.held, r);
    const vk_image* from[6] = { &from_layer->color, &from_layer->normal, &from_layer->albedo, &from_layer->shade,
        &from_layer->material, &from_layer->depth };
    const vk_image* to[6] = { &dst->layer.color, &dst->layer.normal, &dst->layer.albedo, &dst->layer.shade,
        &dst->layer.material, &dst->layer.depth };
    for (int i = 0; i < 6; i++)
        copy_image(from[i], to[i], r[0], r[1], r[0], r[1], r[2] - r[0], r[3] - r[1]);
}
const vk_attachments* vk_hw_soft_attachments(unsigned object_token)
{
    static vk_attachments a;
    const vk_attachments* o = vk_hw_attachments(object_token);
    const vk_image* d = vk_hw_token_samples(object_token) > 1 ? &vk_hw.ms_soft : &vk_hw.soft_depth;
    if (!o || !d->view)
        return NULL;
    a = *o;
    a.depth = d->view;
    return &a;
}
static const vk_target* target_of(unsigned token)
{
    return token == VK_TOKEN_REPLAY || token == VK_TOKEN_OBJECT_REPLAY ? &vk_hw.replay : &vk_hw.live;
}

int vk_hw_viewport_scissor(const int* clip)
{
    int x0 = clip[0] * vk_hw.scale_x, y0 = clip[1] * vk_hw.scale_y, x1 = (clip[0] + (clip[2] > 0 ? clip[2] : 0)) * vk_hw.scale_x,
        y1 = (clip[1] + (clip[3] > 0 ? clip[3] : 0)) * vk_hw.scale_y;
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > vk_hw.width ? vk_hw.width : x1, y1 = y1 > vk_hw.height ? vk_hw.height : y1;
    if (x1 <= x0 || y1 <= y0)
        return 0;
    VkCommandBuffer cmd = vk_cmd();
    VkViewport viewport = { 0, 0, (float)vk_hw.full_w, (float)vk_hw.full_h, 0, 1 };
    VkRect2D scissor = { { x0, y0 }, { (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) } };
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    return 1;
}

static VkPipeline target_pipeline_ms(VkShaderModule vs, VkShaderModule fs, VkPipelineLayout layout,
    const VkVertexInputBindingDescription* binding, const VkVertexInputAttributeDescription* attributes, int count,
    VkPrimitiveTopology topology, int blend, unsigned masks, int samples, int centre, int sample_shading)
{
    const VkFormat formats[6] = { vk_hw_color_format(), VK_TARGET_FORMAT, VK_TARGET_FORMAT, VK_SHADE_FORMAT,
        VK_MATERIAL_FORMAT, vk_hw_color_format() };
    vk_pipeline_desc d = { .vertex = vs,
        .fragment = fs,
        .layout = layout,
        .topology = topology,
        .binding = binding,
        .attributes = attributes,
        .attribute_count = count,
        .color_count = 6,
        .color_formats = formats,
        .depth_format = vk.depth_format,
        .blend = blend,
        .samples = samples,
        .centre = centre,
        .sample_shading = sample_shading };
    for (int i = 0; i < 6; i++)
        d.write_masks[i] = (masks >> (i * 4)) & 15;
    return vk_pipeline(&d);
}
static VkPipeline target_pipeline(VkShaderModule vs, VkShaderModule fs, VkPipelineLayout layout,
    const VkVertexInputBindingDescription* binding, const VkVertexInputAttributeDescription* attributes, int count,
    VkPrimitiveTopology topology, int blend, unsigned masks)
{
    return target_pipeline_ms(vs, fs, layout, binding, attributes, count, topology, blend, masks, 1, 0, 0);
}

static const VkVertexInputBindingDescription binding = { 0, sizeof(hw_vertex), VK_VERTEX_INPUT_RATE_VERTEX };
static const VkVertexInputAttributeDescription attributes[9] = {
    { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(hw_vertex, x) },
    { 1, 0, VK_FORMAT_R8G8B8A8_UINT, offsetof(hw_vertex, r) },
    { 2, 0, VK_FORMAT_R16G16_UINT, offsetof(hw_vertex, u) },
    { 3, 0, VK_FORMAT_R16G16_UINT, offsetof(hw_vertex, tpage) },
    { 4, 0, VK_FORMAT_R32_UINT, offsetof(hw_vertex, window) },
    { 5, 0, VK_FORMAT_R8G8B8A8_SNORM, offsetof(hw_vertex, nx) },
    { 6, 0, VK_FORMAT_R8G8B8A8_UINT, offsetof(hw_vertex, uv_min) },
    { 7, 0, VK_FORMAT_R16G16_SINT, offsetof(hw_vertex, ui) },
    { 8, 0, VK_FORMAT_R16G16_UINT, offsetof(hw_vertex, res) },
};
static int make_packet_pipelines(packet_pipelines* set)
{
    VkShaderModule vs = VK_SHADER(hw_vert),
                   fs = VK_SHADER(hw_frag);
    set->opaque = target_pipeline(vs, fs, draw_layout, &binding, attributes, 9,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, -1, 0xffffff);
    for (int m = 0; m < VK_BLEND_PIPELINES; m++)
        set->blend[m] = target_pipeline(vs, fs, draw_layout, &binding, attributes, 9,
            VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, vk_blend_code(m), 0xf0000f); /* (colour, and the effects record: hw_frag.glsl fx_out) */
    /* gpu_hw.c's BLEND_COVER (anti-aliased 2D shapes): "over" by coverage,
     * colour only (the mask bit in alpha and the G-buffer kept), and the effects record covered as the colour is. */
    set->cover = target_pipeline(vs, fs, draw_layout, &binding, attributes, 9,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 4, 0xf00007);
    set->text_solid = target_pipeline(vs, fs, draw_layout, &binding, attributes, 9,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, -1, 0xffff0);
    set->text_add = target_pipeline(vs, fs, draw_layout, &binding, attributes, 9,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 5, 0x0007);
    set->text_sub = target_pipeline(vs, fs, draw_layout, &binding, attributes, 9,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 6, 0x0007);
    set->floor = target_pipeline(vs, fs, draw_layout, &binding, attributes, 9, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 11, 0x0007);
    VkShaderModule uvs = VK_SHADER(upload_vert),
                   ufs = VK_SHADER(upload_frag);
    set->upload = target_pipeline(uvs, ufs, upload_layout, NULL, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
        -1, 0x000f);
    vkDestroyShaderModule(vk.device, vs, NULL);
    vkDestroyShaderModule(vk.device, fs, NULL);
    vkDestroyShaderModule(vk.device, uvs, NULL);
    vkDestroyShaderModule(vk.device, ufs, NULL);
    if (!set->opaque || !set->upload || !set->cover || !set->text_solid || !set->text_add
        || !set->text_sub || !set->floor)
        return 0;
    for (int m = 0; m < VK_BLEND_PIPELINES; m++)
        if (!set->blend[m])
            return 0;
    return 1;
}

int pc_vk_hw_init(int scale, size_t vertex_size)
{
    if (vertex_size != sizeof(hw_vertex)) {
        fprintf(stderr, "[vk] gpu_hw.c's vertex is %zu bytes, vk_hw.c expects %zu\n", vertex_size, sizeof(hw_vertex));
        return 0;
    }
    if (!make_targets(scale, scale)
        || !vk_image_create(&vk_hw.vram, VK_VRAM_WIDTH, VK_VRAM_HEIGHT, VK_FORMAT_R16_UINT,
            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)
        || !vk_image_create(&vk_hw.emissive, PC_EMISSIVE_MAP_W, PC_EMISSIVE_MAP_H + PC_MATERIAL_MAP_H + PC_TINT_H, VK_FORMAT_R8_UINT,
            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)
        || !vk_image_create(&vk_hw.dummy_depth, 1, 1, vk.depth_format,
            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)
        || !vk_image_create(&vk_hw.dummy_color, 1, 1, VK_FORMAT_R16G16B16A16_SFLOAT,
            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)
        || !vk_image_create_array(&dummy_pictures, 1, 1, 1, 1, VK_FORMAT_R8G8B8A8_UNORM)) /* (bound until a picture is set) */
        return 0;
    /* hw_frag.glsl reads the capture and the blend background through separate bindings. */
    VkDescriptorType draw_types[7];
    for (int i = 0; i < 7; i++)
        draw_types[i] = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    draw_set = vk_push_layout(draw_types, 7);
    upload_set = vk_push_layout(draw_types, 1);
    VkPushConstantRange draw_range = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(draw_push) };
    VkPipelineLayoutCreateInfo layout = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &draw_set,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &draw_range };
    if (!vk_check(vkCreatePipelineLayout(vk.device, &layout, NULL, &draw_layout), "vkCreatePipelineLayout"))
        return 0;
    VkPushConstantRange upload_range = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
        sizeof(upload_push) };
    layout.pSetLayouts = &upload_set;
    layout.pPushConstantRanges = &upload_range;
    if (!vk_check(vkCreatePipelineLayout(vk.device, &layout, NULL, &upload_layout), "vkCreatePipelineLayout"))
        return 0;

    return make_packet_pipelines(packet);
}

void pc_vk_hw_idle(void) { vkDeviceWaitIdle(vk.device); }
static vk_image kept_frames[PC_VK_KEPT_FRAMES]; /* game-frame pictures composed again at their own moment (gpu_hw.c keep_frame), one a slot */
static int kept_scale[PC_VK_KEPT_FRAMES][2];     /* (the scales each was kept at: a new scale reads it resampled) */
static void destroy_targets(void)
{
    vk_end_rendering(); /* (a linear session writes its light back first) */
    destroy_target(&vk_hw.live);
    destroy_target(&vk_hw.replay);
    destroy_target(&vk_hw.ui);
    vk_image_destroy_later(&vk_hw.copy);
    vk_image_destroy_later(&vk_hw.scratch);
    vk_image_destroy_later(&blend_background);
    vk_image_destroy_later(&linear_before);
    linear_let_go();
    vk_image_destroy_later(&vk_hw.room_depth);
    vk_image_destroy_later(&vk_hw.before);
    vk_image_destroy_later(&vk_hw.room_key);
    vk_image_destroy_later(&vk_hw.room_only);
    vk_image_destroy_later(&vk_hw.soft_depth);
}
/* Image `from` scaled whole into `to` (each at its own size: the same VRAM rectangle at two resolutions): a blit where both formats
 * allow one, filtered when `filtered` and the format allows it (colour; a G-buffer's packed values are taken nearest). A depth image
 * that cannot be blitted is cleared to the far plane instead (the frame that draws next clears it before it draws its surfaces). */
static void scale_image(const vk_image* from, const vk_image* to, int filtered)
{
    if (!from->image || !to->image)
        return;
    VkFormatProperties source, target;
    vkGetPhysicalDeviceFormatProperties(vk.gpu, from->format, &source);
    vkGetPhysicalDeviceFormatProperties(vk.gpu, to->format, &target);
    if ((source.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) && (target.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT)) {
        const int linear_ok = filtered && from->aspect == VK_IMAGE_ASPECT_COLOR_BIT
            && (source.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);
        VkImageBlit blit = {
            .srcSubresource = { from->aspect, 0, 0, 1 },
            .srcOffsets = { { 0, 0, 0 }, { from->width, from->height, 1 } },
            .dstSubresource = { to->aspect, 0, 0, 1 },
            .dstOffsets = { { 0, 0, 0 }, { to->width, to->height, 1 } }
        };
        vkCmdBlitImage(vk_cmd(), from->image, VK_IMAGE_LAYOUT_GENERAL, to->image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit,
            linear_ok ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
    } else if (to->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) {
        const VkClearDepthStencilValue far = { 1.0f, 0 };
        const VkImageSubresourceRange range = { to->aspect, 0, 1, 0, 1 };
        vkCmdClearDepthStencilImage(vk_cmd(), to->image, VK_IMAGE_LAYOUT_GENERAL, &far, 1, &range);
    }
}
/* A target's colour, G-buffer, effects record and depth scaled into another's (scale_image). */
static void scale_target(const vk_target* from, const vk_target* to, int colour)
{
    if (colour)
        scale_image(&from->color, &to->color, 1);
    scale_image(&from->normal, &to->normal, 0);
    scale_image(&from->albedo, &to->albedo, 0);
    scale_image(&from->shade, &to->shade, 0);
    scale_image(&from->material, &to->material, 0);
    scale_image(&from->depth, &to->depth, 0);
    scale_image(&from->fx, &to->fx, colour); /* (the light in the colour: scaled as the colour is) */
}
/* If allocation fails, cap both axes one step lower and retry. Only a
 * complete set of attachments is published. The live target's picture is kept, scaled to the new resolution (the game's draws live
 * only there: texture memory holds an older picture), and its translucent layer let go (a region pass makes it again). */
int pc_vk_hw_resize(int* scale_x, int* scale_y)
{
    vk_target old = vk_hw.live;
    memset(&vk_hw.live, 0, sizeof vk_hw.live);
    destroy_layer(&old.layer);
    destroy_targets();
    pc_vk_hw_ms_fit(0);
    vk_end_rendering();
    int limit = *scale_x > *scale_y ? *scale_x : *scale_y;
    for (; limit >= 1; limit--) {
        if (*scale_x > limit)
            *scale_x = limit;
        if (*scale_y > limit)
            *scale_y = limit;
        /* The frames in flight finish and what was let go is freed before the new targets are made: the two sets together ask for
         * more than a card may have (a change to 8x). */
        vk_flush_wait();
        if (make_targets(*scale_x, *scale_y)) {
            scale_target(&old, &vk_hw.live, 1);
            vk_barrier();
            destroy_target(&old);
            return limit;
        }
        fprintf(stderr, "[vk] cannot make %dx%d targets\n", *scale_x, *scale_y);
        destroy_targets();
    }
    memset(&live_attachments, 0, sizeof live_attachments);
    memset(&replay_attachments, 0, sizeof replay_attachments);
    memset(&object_attachments, 0, sizeof object_attachments);
    memset(&object_replay_attachments, 0, sizeof object_replay_attachments);
    destroy_target(&old);
    return 0;
}

/* ---- the texture resources (T5-7b) ---- */

int pc_vk_hw_tex_ready(void) { return vk_hw.vram.image != VK_NULL_HANDLE; }
/* `w` x `h` halfwords at (x, y) of `image`, from the CPU. */
static void tex_upload(const vk_image* image, int x, int y, int w, int h, const uint16_t* texels)
{
    vk_end_rendering();
    VkCommandBuffer cmd = vk_cmd();
    vk_slice slice = vk_arena((VkDeviceSize)w * h * 2, 16);
    if (!slice.data)
        return;
    memcpy(slice.data, texels, (size_t)w * h * 2);
    VkBufferImageCopy region = { .bufferOffset = slice.offset,
        .bufferRowLength = (uint32_t)w,
        .bufferImageHeight = (uint32_t)h,
        .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .imageOffset = { x, y, 0 },
        .imageExtent = { (uint32_t)w, (uint32_t)h, 1 } };
    vkCmdCopyBufferToImage(cmd, slice.buffer, image->image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    vk_barrier();
}
void pc_vk_hw_tex_page(int layer, const uint16_t* texels)
{
    if (pc_vk_hw_tex_ready() && layer >= 0 && layer < VK_TEX_LAYERS)
        tex_upload(&vk_hw.vram, layer % 12 * 256, VK_TEX_PAGES_Y + layer / 12 * 256, 256, 256, texels);
}
void pc_vk_hw_tex_palette(int slot, const uint16_t* colours)
{
    if (pc_vk_hw_tex_ready() && slot >= 0 && slot < VK_TEX_SLOTS)
        tex_upload(&vk_hw.vram, 0, VK_TEX_PALETTES_Y + slot, 256, 1, colours);
}
void pc_vk_hw_tex_ray_table(const uint16_t* head, const uint16_t* pairs, int count)
{
    if (!pc_vk_hw_tex_ready())
        return;
    tex_upload(&vk_hw.vram, VK_TEX_RAYS_X, VK_TEX_TABLE_Y, VK_TEX_TABLE_HEAD, 1, head);
    for (int at = 0, words = count * 2; at < words; at += VK_TEX_RAYS_W)
        tex_upload(&vk_hw.vram, VK_TEX_RAYS_X, VK_TEX_TABLE_Y + 1 + at / VK_TEX_RAYS_W, words - at < VK_TEX_RAYS_W ? words - at : VK_TEX_RAYS_W, 1, pairs + at);
}
/* The rays' host image layers (+ 1, by id - 1: tex_pages.glsl ray_image_layer), after the pages' head. */
void pc_vk_hw_tex_ray_images(const uint16_t* images)
{
    if (pc_vk_hw_tex_ready())
        tex_upload(&vk_hw.vram, VK_TEX_RAYS_IMAGES, VK_TEX_TABLE_Y, VK_TEX_IMAGE_IDS, 1, images);
}
int pc_vk_hw_tex_read_ray_table(uint16_t* head, uint16_t* pairs, int count)
{
    if (!pc_vk_hw_tex_ready() || !vk_read_image(&vk_hw.vram, VK_IMAGE_ASPECT_COLOR_BIT, VK_TEX_RAYS_X, VK_TEX_TABLE_Y, VK_TEX_TABLE_HEAD, 1, head, 2))
        return 0;
    for (int at = 0, words = count * 2; at < words; at += VK_TEX_RAYS_W)
        if (!vk_read_image(&vk_hw.vram, VK_IMAGE_ASPECT_COLOR_BIT, VK_TEX_RAYS_X, VK_TEX_TABLE_Y + 1 + at / VK_TEX_RAYS_W,
                words - at < VK_TEX_RAYS_W ? words - at : VK_TEX_RAYS_W, 1, pairs + at, 2))
            return 0;
    return 1;
}
int pc_vk_hw_tex_read_page(int layer, int u0, int v0, int u1, int v1, uint16_t* out)
{
    if (!pc_vk_hw_tex_ready() || layer < 0 || layer >= VK_TEX_LAYERS)
        return 0;
    return vk_read_image(&vk_hw.vram, VK_IMAGE_ASPECT_COLOR_BIT, layer % 12 * 256 + u0, VK_TEX_PAGES_Y + layer / 12 * 256 + v0, u1 - u0 + 1, v1 - v0 + 1, out, 2);
}
int pc_vk_hw_tex_read_palette(int slot, uint16_t* out)
{
    if (!pc_vk_hw_tex_ready() || slot < 0 || slot >= VK_TEX_SLOTS)
        return 0;
    return vk_read_image(&vk_hw.vram, VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_TEX_PALETTES_Y + slot, 256, 1, out, 2);
}

/* Rows of the slot map image from a CPU copy (`rows` rows at image row `at`). */
static void upload_slot_rows(const uint8_t* data, int at, int rows)
{
    if (rows <= 0 || !vk_hw.emissive.image)
        return;
    vk_end_rendering();
    VkDeviceSize bytes = (VkDeviceSize)rows * PC_EMISSIVE_MAP_W;
    vk_slice slice = vk_arena(bytes, 16);
    if (!slice.data)
        return;
    memcpy(slice.data, data, (size_t)bytes);
    VkBufferImageCopy region = { .bufferOffset = slice.offset,
        .bufferRowLength = PC_EMISSIVE_MAP_W,
        .bufferImageHeight = (uint32_t)rows,
        .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .imageOffset = { 0, at, 0 },
        .imageExtent = { PC_EMISSIVE_MAP_W, (uint32_t)rows, 1 } };
    vkCmdCopyBufferToImage(vk_cmd(), slice.buffer, vk_hw.emissive.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    vk_barrier();
}
/* Emissive texels' slot map (emissive.h): rows [row0, row1) of the CPU copy. */
void pc_vk_hw_upload_emissive(const uint8_t* map, int row0, int row1)
{
    if (row1 > row0)
        upload_slot_rows(map + (size_t)row0 * PC_EMISSIVE_MAP_W, row0, row1 - row0);
}
/* Material planes (emissive.h): rows [row0, row1) of each plane. */
void pc_vk_hw_upload_material(const uint8_t* planes, int row0, int row1)
{
    if (row1 <= row0)
        return;
    if (row0 == 0 && row1 == 512) {
        upload_slot_rows(planes, PC_MATERIAL_ROW, PC_MATERIAL_MAP_H);
        return;
    }
    for (int i = 0; i < PC_MATERIAL_PLANES; i++)
        upload_slot_rows(planes + ((size_t)i * 512 + row0) * PC_EMISSIVE_MAP_W, PC_MATERIAL_ROW + i * 512 + row0,
            row1 - row0);
}

/* The studio's tint planes (emissive.h PC_TINT_*): rows [row0, row1) of each plane. */
void pc_vk_hw_upload_tint(const uint8_t* planes, int row0, int row1)
{
    if (row1 <= row0)
        return;
    for (int i = 0; i < 4; i++)
        upload_slot_rows(planes + ((size_t)i * 512 + row0) * PC_EMISSIVE_MAP_W, PC_TINT_ROW + i * 512 + row0, row1 - row0);
}

/* Materials by object (emissive.h pc_material_variants): the variants' records and cells, `rows` rows of the map. The image
 * is created when the first variant exists and grown (twice the rows, up to the device's limit) by making a new one: the
 * old one goes once the frames in flight that read it are done. */
void pc_vk_hw_upload_variants(const uint8_t* map, int rows)
{
    if (rows <= 0 || !map)
        return;
    if (!vk_hw.variants.image || rows > vk_hw.variant_rows) {
        int capacity = vk_hw.variant_rows < 256 ? 256 : vk_hw.variant_rows;
        while (capacity < rows)
            capacity *= 2;
        if (capacity > (int)vk.properties.limits.maxImageDimension2D)
            capacity = (int)vk.properties.limits.maxImageDimension2D;
        if (rows > capacity)
            return;
        vk_image fresh = { 0 };
        if (!vk_image_create(&fresh, PC_EMISSIVE_MAP_W, capacity, VK_FORMAT_R8_UINT,
                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
            return;
        if (vk_hw.variants.image)
            vk_image_destroy_later(&vk_hw.variants);
        vk_hw.variants = fresh;
        vk_hw.variant_rows = capacity;
    }
    vk_end_rendering();
    VkDeviceSize bytes = (VkDeviceSize)rows * PC_EMISSIVE_MAP_W;
    vk_slice slice = vk_arena(bytes, 16);
    if (!slice.data)
        return;
    memcpy(slice.data, map, (size_t)bytes);
    VkBufferImageCopy region = { .bufferOffset = slice.offset,
        .bufferRowLength = PC_EMISSIVE_MAP_W,
        .bufferImageHeight = (uint32_t)rows,
        .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .imageOffset = { 0, 0, 0 },
        .imageExtent = { PC_EMISSIVE_MAP_W, (uint32_t)rows, 1 } };
    vkCmdCopyBufferToImage(vk_cmd(), slice.buffer, vk_hw.variants.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    vk_barrier();
}

/* The actors' images' key cells (image_cells.h): an image of `rows` rows made now, in place of the one there (its rows are uploaded again
 * whole: image_cells.c touched); 0 when the card refuses it (the caller counts it). The old one goes once the frames in flight that read it are
 * done. */
int pc_vk_hw_image_cells_room(int rows)
{
    if (!pc_vk_on() || rows <= 0 || rows > (int)vk.properties.limits.maxImageDimension2D)
        return 0;
    if (vk_hw.image_cells.image && rows <= vk_hw.image_cell_rows)
        return 1;
    vk_image fresh = { 0 };
    if (!vk_image_create(&fresh, PC_IMAGE_CELL_W, rows, VK_FORMAT_R8_UINT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        return 0;
    if (vk_hw.image_cells.image)
        vk_image_destroy_later(&vk_hw.image_cells);
    vk_hw.image_cells = fresh;
    vk_hw.image_cell_rows = rows;
    return 1;
}
/* Rows [row, row + count) of the key cells' image read back (PC_IMAGE_CELL_W bytes a row): the check of the two rules (image_cells.c). */
int pc_vk_hw_read_image_cells(int row, int count, uint8_t* out)
{
    if (!vk_hw.image_cells.image || row < 0 || row + count > vk_hw.image_cell_rows)
        return 0;
    return vk_read_image(&vk_hw.image_cells, VK_IMAGE_ASPECT_COLOR_BIT, 0, row, PC_IMAGE_CELL_W, count, out, 1);
}
/* Rows [row0, row1) of the key cells' CPU copy (`rows` rows) into the image. */
void pc_vk_hw_upload_image_cells(const uint8_t* cells, int rows, int row0, int row1)
{
    if (!vk_hw.image_cells.image || rows > vk_hw.image_cell_rows || row1 <= row0)
        return;
    vk_end_rendering();
    VkDeviceSize bytes = (VkDeviceSize)(row1 - row0) * PC_IMAGE_CELL_W;
    vk_slice slice = vk_arena(bytes, 16);
    if (!slice.data)
        return;
    memcpy(slice.data, cells + (size_t)row0 * PC_IMAGE_CELL_W, (size_t)bytes);
    VkBufferImageCopy region = { .bufferOffset = slice.offset,
        .bufferRowLength = PC_IMAGE_CELL_W,
        .bufferImageHeight = (uint32_t)(row1 - row0),
        .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .imageOffset = { 0, row0, 0 },
        .imageExtent = { PC_IMAGE_CELL_W, (uint32_t)(row1 - row0), 1 } };
    vkCmdCopyBufferToImage(vk_cmd(), slice.buffer, vk_hw.image_cells.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    vk_barrier();
}

/* Material detail's tile atlas (material_detail.h pc_material_detail_tiles): the tiles of the sets the bindings use, stacked. */
void pc_vk_hw_upload_detail_tiles(const uint8_t* rgba, int rows)
{
    if (rows <= 0 || !rgba || rows > (int)vk.properties.limits.maxImageDimension2D)
        return;
    if (!vk_hw.detail_tiles.image || rows != vk_hw.detail_rows) {
        vk_image fresh = { 0 };
        if (!vk_image_create(&fresh, 256, rows, VK_FORMAT_R8G8B8A8_UINT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
            return;
        if (vk_hw.detail_tiles.image)
            vk_image_destroy_later(&vk_hw.detail_tiles);
        vk_hw.detail_tiles = fresh;
        vk_hw.detail_rows = rows;
    }
    vk_end_rendering();
    VkDeviceSize bytes = (VkDeviceSize)rows * 256 * 4;
    vk_slice slice = vk_arena(bytes, 16);
    if (!slice.data)
        return;
    memcpy(slice.data, rgba, (size_t)bytes);
    VkBufferImageCopy region = { .bufferOffset = slice.offset,
        .bufferRowLength = 256,
        .bufferImageHeight = (uint32_t)rows,
        .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .imageOffset = { 0, 0, 0 },
        .imageExtent = { 256, (uint32_t)rows, 1 } };
    vkCmdCopyBufferToImage(vk_cmd(), slice.buffer, vk_hw.detail_tiles.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    vk_barrier();
}

/* Copy from the current target between translucent primitives. Each
 * fragment may cover a pixel already changed by the preceding primitive. */
static void copy_image(const vk_image*, const vk_image*, int, int, int, int, int, int);

static const vk_image* blend_color(unsigned fbo)
{
    if (vk_hw_token_samples(fbo) > 1)
        return &vk_hw.ms.color;
    return fbo == VK_TOKEN_UI ? &vk_hw.ui.color : &target_of(fbo)->color;
}

/* ---- the linear session (vk_hw.h) ---- */

enum { LINEAR_TILE = 32 }; /* the region is kept in tiles of this many target pixels */
static VkDescriptorSetLayout linear_set;
static VkPipelineLayout linear_layout;
static struct {
    VkPipeline decode, encode;
} linear_pipelines[5]; /* single-sampled, then 2, 4, 8 samples */
static struct {
    int live, ms;
    /* Held: the session's light was written back for a read of the target (a capture, a picture of it, a present) and nothing has
     * drawn in the target since: the next draw in light goes on with the same session (its light, tiles and target as it was), so a
     * read in the middle of a frame changes nothing of what the frame draws. Anything else that draws in the target lets it go. */
    int held;
    unsigned fbo;
    VkImageView colour; /* the target's colour image the light is of: every scope of the session is over it */
    vk_attachments real, scratch; /* the latest target scope, and the same with the light image as colour 0 */
    int tiles_x, tiles_y;
    uint8_t *decoded, *work; /* by tile: the light image holds it (and linear_before the target as it was); scratch for the rectangles */
    size_t capacity;
} linear;

static int make_blend_background(int ms)
{
    vk_image* background = ms ? &ms_blend_background : &blend_background;
    vk_image* before = ms ? &ms_linear_before : &linear_before;
    const int width = ms ? vk_hw.ms_width : vk_hw.width, height = ms ? vk_hw.ms_height : vk_hw.height, samples = ms ? vk_hw.ms_samples : 1;
    return (background->view || vk_image_create_ms(background, width, height, vk_hw_color_format(),
               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, samples))
        && (before->view || vk_image_create_ms(before, width, height, vk_hw_color_format(),
               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT, samples));
}
static int ms_set_index(int samples);
static int linear_make_pipelines(int samples)
{
    int at = samples <= 1 ? 0 : ms_set_index(samples) + 1;
    if (linear_pipelines[at].decode)
        return 1;
    if (!linear_set) {
        VkDescriptorType types[3] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE };
        /* the source; the encode's target as it was (linear_before); the decode's copy of the target into it */
        linear_set = vk_push_layout(types, 3);
        VkPipelineLayoutCreateInfo info = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 1,
            .pSetLayouts = &linear_set };
        if (!vk_check(vkCreatePipelineLayout(vk.device, &info, NULL, &linear_layout), "vkCreatePipelineLayout"))
            return 0;
    }
    VkShaderModule vs = VK_SHADER(fullscreen_vert);
    VkShaderModule decode = samples > 1 ? VK_SHADER(linear_decode_ms_frag) : VK_SHADER(linear_decode_frag);
    VkShaderModule encode = samples > 1 ? VK_SHADER(linear_encode_ms_frag) : VK_SHADER(linear_encode_frag);
    VkPipeline d = target_pipeline_ms(vs, decode, linear_layout, NULL, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, -1,
        0x0000f, samples, 0, 0);
    VkPipeline e = target_pipeline_ms(vs, encode, linear_layout, NULL, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, -1,
        0x0000f, samples, 0, 0);
    vkDestroyShaderModule(vk.device, vs, NULL);
    vkDestroyShaderModule(vk.device, decode, NULL);
    vkDestroyShaderModule(vk.device, encode, NULL);
    if (!d || !e) {
        if (d)
            vkDestroyPipeline(vk.device, d, NULL);
        if (e)
            vkDestroyPipeline(vk.device, e, NULL);
        return 0;
    }
    linear_pipelines[at].decode = d;
    linear_pipelines[at].encode = e;
    return 1;
}
/* A pipeline is kept for good, as the packet pipelines are (frames in flight bind it). */
static int linear_usable(unsigned fbo)
{
    int samples = vk_hw_token_samples(fbo);
    if (!hdr_target || !vk_hw_attachments(fbo) || !vk.fragment_stores || (samples > 1 && (!vk.sample_rate_shading || !vk.storage_ms)))
        return 0;
    return make_blend_background(samples > 1) && linear_make_pipelines(samples);
}
/* Draw `want` (tiles within tx0..tx1, ty0..ty1; cleared as drawn) as few rectangles as greedily covers it; `before`: the encode's
 * second source (sampled), or the decode's copy of its source (stored). */
static void linear_rectangles(VkPipeline pipeline, VkImageView source, VkImageView before, int store, uint8_t* want, int tx0, int ty0,
    int tx1, int ty1)
{
    VkCommandBuffer cmd = vk_cmd();
    int bound = 0;
    for (int ty = ty0; ty < ty1; ty++)
        for (int tx = tx0; tx < tx1; tx++) {
            if (!want[ty * linear.tiles_x + tx])
                continue;
            int w = 1, h = 1;
            while (tx + w < tx1 && want[ty * linear.tiles_x + tx + w])
                w++;
            for (int more = 1; ty + h < ty1 && more; ) {
                for (int i = 0; i < w && more; i++)
                    more = want[(ty + h) * linear.tiles_x + tx + i];
                h += more;
            }
            for (int y = 0; y < h; y++)
                memset(&want[(ty + y) * linear.tiles_x + tx], 0, (size_t)w);
            if (!bound) {
                vkCmdSetViewport(cmd, 0, 1, &(VkViewport){ 0, 0, (float)linear.real.width, (float)linear.real.height, 0, 1 });
                vkCmdSetDepthTestEnable(cmd, VK_FALSE);
                vkCmdSetDepthWriteEnable(cmd, VK_FALSE);
                vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_ALWAYS);
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
                vk_descriptors d = { 0 };
                vk_descriptors_image(&d, 0, source, vk.nearest);
                if (store)
                    vk_descriptors_storage_image(&d, 2, before);
                else
                    vk_descriptors_image(&d, 1, before, vk.nearest);
                vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_GRAPHICS, linear_layout);
                bound = 1;
            }
            int x0 = tx * LINEAR_TILE, y0 = ty * LINEAR_TILE;
            int x1 = (tx + w) * LINEAR_TILE < linear.real.width ? (tx + w) * LINEAR_TILE : linear.real.width;
            int y1 = (ty + h) * LINEAR_TILE < linear.real.height ? (ty + h) * LINEAR_TILE : linear.real.height;
            VkRect2D scissor = { { x0, y0 }, { (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) } };
            vkCmdSetScissor(cmd, 0, 1, &scissor);
            vkCmdDraw(cmd, 3, 1, 0, 0);
        }
}
static int linear_pipeline_at(void) { return linear.ms ? ms_set_index(vk_hw.ms_samples) + 1 : 0; }
/* The scope is about to end, or another begin, with the session open: the light goes back to the target (the target's own
 * scope, left open: ended by vk_end_rendering, or the scope the caller wanted). */
static void linear_hook(const vk_attachments* next)
{
    if (!linear.live)
        return;
    if (next && next->colors[0] == linear.scratch.colors[0])
        return; /* (another scope over the light: the same session goes on) */
    linear.live = 0;
    linear.held = 0;
    vk_end_rendering(); /* the light image's scope (this hook is not entered again) */
    /* The target as it was over the decoded tiles (linear_before: the decode stored it): the round trip through 16-bit light is not
     * exact (a dark value's light has fewer steps than the value), so a channel the draws left alone is put back as it was, not
     * encoded from its light: else every pixel of a covered tile moved a little at each session, and a picture the game keeps from
     * frame to frame drifted by its history (a replayed frame differed from the same frame played). */
    const vk_image* light = linear.ms ? &ms_blend_background : &blend_background;
    const vk_image* before = linear.ms ? &ms_linear_before : &linear_before;
    vk_begin_rendering(&linear.real); /* (the light scope's end is a barrier: the decode's stores and the light are seen) */
    memcpy(linear.work, linear.decoded, (size_t)linear.tiles_x * (size_t)linear.tiles_y);
    linear_rectangles(linear_pipelines[linear_pipeline_at()].encode, light->view, before->view, 0, linear.work, 0, 0,
        linear.tiles_x, linear.tiles_y);
    /* Held unless the scope wanted next is the target's own (left open here: drawn in at once). */
    linear.held = !(next && !memcmp(next, &linear.real, sizeof *next));
}
static void linear_let_go(void) { linear.held = 0; }
void pc_vk_hw_linear_break(void)
{
    if (linear.live)
        vk_end_rendering();
    linear.held = 0;
}
/* A scope begins: one over the held session's target draws in it (the session's write-back is the target's now). */
static void linear_begin_hook(const vk_attachments* a)
{
    if (!linear.held)
        return;
    for (int i = 0; i < a->color_count; i++)
        if (a->colors[i] == linear.colour)
            linear.held = 0;
}
int vk_hw_linear_begin(unsigned fbo)
{
    if (!linear_usable(fbo))
        return 0;
    const vk_attachments* a = vk_hw_attachments(fbo);
    VkImageView colour = blend_color(fbo)->view;
    if (linear.live && linear.colour != colour)
        vk_end_rendering(); /* (a session over another target ends) */
    if (!linear.live) {
        vk_end_rendering(); /* (another scope: ended before the session is, so the hook finds nothing to do) */
        int ms = vk_hw_token_samples(fbo) > 1;
        int tiles_x = (a->width + LINEAR_TILE - 1) / LINEAR_TILE, tiles_y = (a->height + LINEAR_TILE - 1) / LINEAR_TILE;
        if (!(linear.held && linear.colour == colour && linear.ms == ms && linear.tiles_x == tiles_x && linear.tiles_y == tiles_y)) {
            linear.ms = ms, linear.fbo = fbo, linear.colour = colour;
            linear.tiles_x = tiles_x, linear.tiles_y = tiles_y;
            size_t tiles = (size_t)tiles_x * (size_t)tiles_y;
            if (tiles > linear.capacity) {
                uint8_t *grown = realloc(linear.decoded, tiles), *work = realloc(linear.work, tiles);
                if (grown)
                    linear.decoded = grown;
                if (work)
                    linear.work = work;
                if (!grown || !work)
                    return 0;
                linear.capacity = tiles;
            }
            memset(linear.decoded, 0, tiles);
        }
        linear.held = 0;
        linear.live = 1;
        vk_set_rendering_hook(linear_hook);
        vk_set_begin_hook(linear_begin_hook);
    }
    linear.real = linear.scratch = *a;
    linear.scratch.colors[0] = (linear.ms ? &ms_blend_background : &blend_background)->view;
    vk_begin_rendering(&linear.scratch);
    return 1;
}
void vk_hw_linear_cover(const int* rect)
{
    if (!linear.live)
        return;
    int x0 = rect[0] * vk_hw.scale_x, y0 = rect[1] * vk_hw.scale_y;
    int x1 = (rect[0] + (rect[2] > 0 ? rect[2] : 0)) * vk_hw.scale_x, y1 = (rect[1] + (rect[3] > 0 ? rect[3] : 0)) * vk_hw.scale_y;
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > linear.real.width ? linear.real.width : x1, y1 = y1 > linear.real.height ? linear.real.height : y1;
    if (x1 <= x0 || y1 <= y0)
        return;
    int tx0 = x0 / LINEAR_TILE, ty0 = y0 / LINEAR_TILE;
    int tx1 = (x1 + LINEAR_TILE - 1) / LINEAR_TILE, ty1 = (y1 + LINEAR_TILE - 1) / LINEAR_TILE;
    int any = 0;
    for (int ty = ty0; ty < ty1; ty++)
        for (int tx = tx0; tx < tx1; tx++) {
            uint8_t* done = &linear.decoded[ty * linear.tiles_x + tx];
            linear.work[ty * linear.tiles_x + tx] = !*done;
            any |= !*done;
            *done = 1;
        }
    if (any) {
        const vk_image* colour = blend_color(linear.fbo);
        linear_rectangles(linear_pipelines[linear_pipeline_at()].decode, colour->view,
            (linear.ms ? &ms_linear_before : &linear_before)->view, 1, linear.work, tx0, ty0, tx1, ty1);
    }
}

/* ---- packet batches ---- */

int pc_hw_emissive(unsigned* texture); /* gpu_hw.c: the slot map is current; shaders read it */

void pc_vk_hw_draw_batch(unsigned fbo, const void* vertices, int count, int blend, const int* clip, int occlusion,
    const int* occlusion_rect)
{
    if (count <= 0)
        return;
    const vk_attachments* a = vk_hw_attachments(fbo);
    if (!a)
        return;
    vk_slice slice = vk_arena((VkDeviceSize)count * sizeof(hw_vertex), 16);
    if (!slice.data)
        return;
    memcpy(slice.data, vertices, (size_t)count * sizeof(hw_vertex));
    int ms = fbo == VK_TOKEN_MS;
    const pc_blend_settings settings = pc_blend_get();
    int style = blend >= 0 && blend < 12 ? settings.style[blend >= 4 && blend < 8] : PC_BLEND_CLASSIC;
    int composite = style == PC_BLEND_LINEAR || style == PC_BLEND_MODERN;
    if (composite && vk_hw_linear_begin(fbo)) {
        /* Into the linear session: where the batch lands is made light first. */
        const hw_vertex* v = vertices;
        float lo[2] = { v[0].x, v[0].y }, hi[2] = { v[0].x, v[0].y };
        for (int i = 1; i < count; i++) {
            lo[0] = fminf(lo[0], v[i].x), lo[1] = fminf(lo[1], v[i].y);
            hi[0] = fmaxf(hi[0], v[i].x), hi[1] = fmaxf(hi[1], v[i].y);
        }
        int x0 = (int)floorf(lo[0]) - 1, y0 = (int)floorf(lo[1]) - 1, x1 = (int)ceilf(hi[0]) + 1, y1 = (int)ceilf(hi[1]) + 1;
        x0 = x0 < clip[0] ? clip[0] : x0, y0 = y0 < clip[1] ? clip[1] : y0;
        x1 = x1 > clip[0] + clip[2] ? clip[0] + clip[2] : x1, y1 = y1 > clip[1] + clip[3] ? clip[1] + clip[3] : y1;
        vk_hw_linear_cover((int[]){ x0, y0, x1 - x0, y1 - y0 });
    } else {
        if (composite)
            style = PC_BLEND_CLASSIC; /* (no linear-light target to blend in) */
        composite = 0;
        vk_begin_rendering(a);
    }
    if (!vk_hw_viewport_scissor(clip))
        return;
    VkCommandBuffer cmd = vk_cmd();
    vk_descriptors d = { 0 };
    vk_descriptors_image(&d, 0, vk_hw.vram.view, vk.nearest);
    vk_descriptors_image(&d, 1, fbo == VK_TOKEN_MS ? vk_hw.ms_room.view : vk_hw.room_depth.view, vk.nearest);
    VkImageView atlas = (VkImageView)pc_ui_upscale_vk_view();
    vk_descriptors_image(&d, 2, atlas ? atlas : vk_hw.vram.view, vk.nearest);
    vk_descriptors_image(&d, 3, vk_hw.emissive.view, vk.nearest);
    vk_descriptors_image(&d, 4, vk_hw.copy.view, vk.nearest); /* the capture (pc_vk_hw_capture): screen copies at the target's resolution */
    draw_push push = { .perspective = pc_hw_draw_perspective, .filtering = pc_hw_draw_filter, .occlusion = occlusion,
        .ui_scale = atlas ? pc_ui_upscale_draw_factor() : 0, .emissive = pc_hw_emissive(NULL),
        .materials = pc_material_active(), .scale = { vk_hw.scale_x, vk_hw.scale_y } };
    pc_ui_text_darkening(push.darkening);
    push.darkening[3] = (float)vk_hw.scale_y * pc_hw_native_per_output_now();
    vk_descriptors_image(&d, 6, host_pictures.image ? host_pictures.view : dummy_pictures.view, vk.mipmapped);
    if (occlusion) {
        push.occlusion_rect[0] = (float)(occlusion_rect[0] * vk_hw.scale_x);
        push.occlusion_rect[1] = (float)(occlusion_rect[1] * vk_hw.scale_y);
        push.occlusion_rect[2] = (float)((occlusion_rect[0] + occlusion_rect[2]) * vk_hw.scale_x);
        push.occlusion_rect[3] = (float)((occlusion_rect[1] + occlusion_rect[3]) * vk_hw.scale_y);
    }
    vkCmdBindVertexBuffers(cmd, 0, 1, &slice.buffer, &slice.offset);
    vkCmdSetDepthTestEnable(cmd, VK_TRUE); /* ALWAYS: depth in draw order, never rejected */
    vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_ALWAYS);
    vkCmdSetDepthWriteEnable(cmd, VK_TRUE);
    /* Multisampled: 2D (any vertex without depth) takes every sample at the
     * pixel centre, exactly as single-sampled; 3D packets get coverage AA. */
    int centre = 0;
    if (ms)
        for (int i = 0; i < count && !centre; i++)
            centre = ((const hw_vertex*)vertices)[i].z <= 0.0f;
    if (blend >= 16) { /* BLEND_TEXT (+ the PS1 mode, 4: opaque): text from distance texels; + 8: 2D at an opacity */
        int mode = (blend - 16) & 7;
        if (!text_colour_only) { /* (the solid pass writes the G-buffer and depth; the passes after it only colour) */
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ms ? ms_text_solid : packet->text_solid);
            vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_GRAPHICS, draw_layout);
            push.pass = 3;
            vkCmdPushConstants(cmd, draw_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push,
                &push);
            vkCmdDraw(cmd, (uint32_t)count, 1, 0, 0);
        }
        vkCmdSetDepthWriteEnable(cmd, VK_FALSE);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ms ? ms_cover : packet->cover);
        push.pass = 4;
        vkCmdPushConstants(cmd, draw_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push,
            &push);
        vkCmdDraw(cmd, (uint32_t)count, 1, 0, 0);
        if (mode < 4) {
            VkPipeline p = mode == 0 ? (ms ? ms_cover : packet->cover)
                         : mode == 2 ? (ms ? ms_text_sub : packet->text_sub)
                                     : (ms ? ms_text_add : packet->text_add);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
            push.pass = 5;
            push.text_factor = mode == 0 ? 0.5f : mode == 3 ? 0.25f : 1.0f;
            vkCmdPushConstants(cmd, draw_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                sizeof push, &push);
            vkCmdDraw(cmd, (uint32_t)count, 1, 0, 0);
        }
        return;
    }
    if (blend == 13 || blend == 14) {
        /* BLEND_FADE and BLEND_FADE_ADD (a screen fade): subtracted (or added) from what is not 3D under it
         * only (depth 0, and far: drawn twice, gpu_hw.c pc_hw_triangle) */
        vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_EQUAL);
        vkCmdSetDepthWriteEnable(cmd, VK_FALSE);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ms ? ms_blend[centre][blend == 14 ? 1 : 2] : packet->blend[blend == 14 ? 1 : 2]);
        vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_GRAPHICS, draw_layout);
        push.pass = 2;
        vkCmdPushConstants(cmd, draw_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push,
            &push);
        vkCmdDraw(cmd, (uint32_t)count, 1, 0, 0);
        if (blend == 13 && hdr_target) {
            /* A float target does not stop at black as the PS1's (and an 8-bit target) does: what the fade took below 0 is put
             * back to 0 (the same quad, black, blended as max(B, F)). Else the black under it went on darkening below black, and
             * what was drawn over it later came out darker by what the fade had taken (the logo after the title's fade). */
            vk_slice black = vk_arena((VkDeviceSize)count * sizeof(hw_vertex), 16);
            if (!black.data)
                return;
            memcpy(black.data, vertices, (size_t)count * sizeof(hw_vertex));
            for (int i = 0; i < count; i++) {
                hw_vertex* v = &((hw_vertex*)black.data)[i];
                v->r = v->g = v->b = 0;
            }
            vkCmdBindVertexBuffers(cmd, 0, 1, &black.buffer, &black.offset);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ms ? ms_floor : packet->floor);
            vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_GRAPHICS, draw_layout);
            vkCmdDraw(cmd, (uint32_t)count, 1, 0, 0);
        }
        return;
    }
    if (blend == 12) { /* BLEND_COVER (2D shapes): one blended pass, depth "UI" */
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ms ? ms_cover : packet->cover);
        vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_GRAPHICS, draw_layout);
        push.pass = 2;
        vkCmdPushConstants(cmd, draw_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push,
            &push);
        vkCmdDraw(cmd, (uint32_t)count, 1, 0, 0);
        return;
    }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ms ? ms_opaque[centre] : packet->opaque);
    vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_GRAPHICS, draw_layout);
    push.pass = blend < 0 || style == PC_BLEND_OPAQUE ? 0 : 1;
    push.composite_mode = composite ? 5 : 0; /* (the texels drawn as they are, into light) */
    vkCmdPushConstants(cmd, draw_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, &push);
    vkCmdDraw(cmd, (uint32_t)count, 1, 0, 0);
    if (blend >= 0 && style != PC_BLEND_OPAQUE) {
        /* Translucent texels keep the depth and the surface behind them;
         * 2D ones (blend + 4) replace the depth with "UI", except additive
         * ones (they only add light). */
        int additive = (blend & 3) == 1 || (blend & 3) == 3;
        vkCmdSetDepthWriteEnable(cmd, blend >= 4 && !additive ? VK_TRUE : VK_FALSE);
        int mode = style == PC_BLEND_ALPHA ? 0 : blend & 3;
        float sub_strength = style == PC_BLEND_MODERN ? settings.sub_strength : -1.0f;
        int pipeline = composite ? vk_linear_pipeline(blend & 3, sub_strength) : mode;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ms ? ms_blend[centre][pipeline] : packet->blend[pipeline]);
        push.pass = 2;
        push.composite_mode = composite ? mode + 1 : 0;
        push.add_gain = style == PC_BLEND_MODERN ? settings.add_gain : 1.0f;
        push.half_alpha = style == PC_BLEND_MODERN ? settings.half_alpha : 0.5f;
        push.sub_strength = sub_strength;
        push.fx_mode = (float)mode;
        vkCmdPushConstants(cmd, draw_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push,
            &push);
        vkCmdDraw(cmd, (uint32_t)count, 1, 0, 0);
    }
}

/* ---- host pictures ---- */

/* The source `src` (sw x sh RGBA) at dw x dh, bilinear (a picture meets an array made for another size). */
static void picture_resize(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh)
{
    for (int y = 0; y < dh; y++) {
        float fy = ((float)y + 0.5f) * (float)sh / (float)dh - 0.5f;
        int y0 = (int)floorf(fy), y1 = y0 + 1;
        float ty = fy - (float)y0;
        y0 = y0 < 0 ? 0 : y0 >= sh ? sh - 1 : y0, y1 = y1 < 0 ? 0 : y1 >= sh ? sh - 1 : y1;
        for (int x = 0; x < dw; x++) {
            float fx = ((float)x + 0.5f) * (float)sw / (float)dw - 0.5f;
            int x0 = (int)floorf(fx), x1 = x0 + 1;
            float tx = fx - (float)x0;
            x0 = x0 < 0 ? 0 : x0 >= sw ? sw - 1 : x0, x1 = x1 < 0 ? 0 : x1 >= sw ? sw - 1 : x1;
            for (int c = 0; c < 4; c++) {
                float a = src[((size_t)y0 * sw + x0) * 4 + c] * (1 - tx) + src[((size_t)y0 * sw + x1) * 4 + c] * tx;
                float b = src[((size_t)y1 * sw + x0) * 4 + c] * (1 - tx) + src[((size_t)y1 * sw + x1) * 4 + c] * tx;
                dst[((size_t)y * dw + x) * 4 + c] = (uint8_t)(a * (1 - ty) + b * ty + 0.5f);
            }
        }
    }
}
/* One layer of the array: the picture at the array's size, then its mip levels (linear blits down the chain). */
static void picture_upload_layer(int layer)
{
    const int aw = host_pictures.width, ah = host_pictures.height;
    if (!host_picture_source[layer].rgba)
        return;
    vk_slice slice = vk_arena((VkDeviceSize)aw * ah * 4, 16);
    if (!slice.data)
        return;
    if (host_picture_source[layer].w == aw && host_picture_source[layer].h == ah)
        memcpy(slice.data, host_picture_source[layer].rgba, (size_t)aw * ah * 4);
    else
        picture_resize(host_picture_source[layer].rgba, host_picture_source[layer].w, host_picture_source[layer].h,
            slice.data, aw, ah);
    vk_end_rendering();
    VkBufferImageCopy region = { .bufferOffset = slice.offset,
        .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, (uint32_t)layer, 1 },
        .imageExtent = { (uint32_t)aw, (uint32_t)ah, 1 } };
    vkCmdCopyBufferToImage(vk_cmd(), slice.buffer, host_pictures.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    for (int m = 1; m < host_picture_mips; m++) {
        vk_barrier();
        VkImageBlit blit = { .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)(m - 1), (uint32_t)layer, 1 },
            .srcOffsets = { { 0, 0, 0 }, { aw >> (m - 1) ? aw >> (m - 1) : 1, ah >> (m - 1) ? ah >> (m - 1) : 1, 1 } },
            .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)m, (uint32_t)layer, 1 },
            .dstOffsets = { { 0, 0, 0 }, { aw >> m ? aw >> m : 1, ah >> m ? ah >> m : 1, 1 } } };
        vkCmdBlitImage(vk_cmd(), host_pictures.image, VK_IMAGE_LAYOUT_GENERAL, host_pictures.image,
            VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
    }
    vk_barrier();
}
/* The picture of `layer` (width x height RGBA, top row first), or none (rgba NULL). The array takes the size of the first
 * picture (at most PICTURE_SIDE_MAX a side); another size is resampled to it. */
void pc_vk_hw_picture_set(int layer, const uint8_t* rgba, int width, int height)
{
    if (layer < 0 || layer >= PICTURE_LAYERS)
        return;
    free(host_picture_source[layer].rgba);
    host_picture_source[layer].rgba = NULL;
    if (!rgba || width < 1 || height < 1)
        return;
    host_picture_source[layer].rgba = malloc((size_t)width * height * 4);
    if (!host_picture_source[layer].rgba)
        return;
    memcpy(host_picture_source[layer].rgba, rgba, (size_t)width * height * 4);
    host_picture_source[layer].w = width, host_picture_source[layer].h = height;
    if (!dummy_pictures.image && !vk_image_create_array(&dummy_pictures, 1, 1, 1, 1, VK_FORMAT_R8G8B8A8_UNORM))
        return;
    if (!host_pictures.image) {
        int aw = width > PICTURE_SIDE_MAX ? PICTURE_SIDE_MAX : width, ah = height > PICTURE_SIDE_MAX ? PICTURE_SIDE_MAX : height;
        int mips = 1;
        while ((aw > ah ? aw : ah) >> mips)
            mips++;
        if (!vk_image_create_array(&host_pictures, aw, ah, PICTURE_LAYERS, mips, VK_FORMAT_R8G8B8A8_UNORM))
            return;
        host_picture_mips = mips;
    }
    picture_upload_layer(layer);
}
/* ---- the text overlay (gpu_hw.c pc_hw_text_overlay) ---- */

static int overlay_ready(void)
{
    static int state; /* 0 not yet, 1 ready, -1 failed */
    if (state)
        return state > 0;
    state = -1;
    VkDescriptorType types[2] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER };
    overlay_set = vk_push_layout(types, 2);
    VkPushConstantRange range = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(overlay_push) };
    VkPipelineLayoutCreateInfo info = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &overlay_set,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &range };
    if (!vk_check(vkCreatePipelineLayout(vk.device, &info, NULL, &overlay_layout), "vkCreatePipelineLayout"))
        return 0;
    VkShaderModule vs = VK_SHADER(text_overlay_vert),
                   fs = VK_SHADER(text_overlay_frag);
    /* The presenters' formats (vk_present.c): the window image, the 16-bit brightness input. */
    static const VkFormat formats[2] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R16G16B16A16_SFLOAT };
    static const int blends[3] = { 4, 5, 6 };
    int ok = vs && fs;
    for (int f = 0; f < 2 && ok; f++)
        for (int b = 0; b < 3 && ok; b++) {
            vk_pipeline_desc d = { .vertex = vs,
                .fragment = fs,
                .layout = overlay_layout,
                .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                .binding = &binding,
                .attributes = attributes,
                .attribute_count = 9,
                .color_count = 1,
                .color_formats = &formats[f],
                .depth_format = VK_FORMAT_UNDEFINED,
                .write_masks = { 7 },
                .blend = blends[b] };
            overlay_pipelines[f][b] = vk_pipeline(&d);
            ok = overlay_pipelines[f][b] != VK_NULL_HANDLE;
        }
    if (vs)
        vkDestroyShaderModule(vk.device, vs, NULL);
    if (fs)
        vkDestroyShaderModule(vk.device, fs, NULL);
    if (!ok)
        fprintf(stderr, "[vk] text overlay unavailable (its pipelines did not build)\n");
    state = ok ? 1 : -1;
    return ok;
}

void pc_vk_hw_text_overlay(const void* vertices, int count, int mode, const float* rect, const float* clip, int view_x,
    int view_y, int to_view)
{
    VkImageView atlas = (VkImageView)pc_ui_upscale_vk_view();
    if (count <= 0 || !atlas || !overlay_ready())
        return;
    vk_slice slice = vk_arena((VkDeviceSize)count * sizeof(hw_vertex), 16);
    if (!slice.data)
        return;
    memcpy(slice.data, vertices, (size_t)count * sizeof(hw_vertex));
    VkCommandBuffer cmd = vk_cmd();
    int ox = to_view ? 0 : view_x, oy = to_view ? 0 : view_y;
    int x0 = (int)floorf(clip[0]), y0 = (int)floorf(clip[1]), x1 = (int)ceilf(clip[2]), y1 = (int)ceilf(clip[3]);
    VkRect2D scissor = { { ox + x0, oy + y0 }, { (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) } };
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindVertexBuffers(cmd, 0, 1, &slice.buffer, &slice.offset);
    vk_descriptors d = { 0 };
    vk_descriptors_image(&d, 0, vk_hw.vram.view, vk.nearest);
    vk_descriptors_image(&d, 1, atlas, vk.nearest);
    /* mode -1: the depth view (pass 6: pixels the text covers whole and opaque, in its 2D colour). */
    overlay_push push = { { rect[0], rect[1], rect[2], rect[3] }, mode < 0 ? 6 : 4, pc_ui_upscale_draw_factor(), 1.0f, { 0 } };
    pc_ui_text_darkening(push.darkening);
    int f = to_view ? 1 : 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, overlay_pipelines[f][0]);
    vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_GRAPHICS, overlay_layout);
    vkCmdPushConstants(cmd, overlay_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push,
        &push);
    vkCmdDraw(cmd, (uint32_t)count, 1, 0, 0);
    if (mode >= 0 && mode < 4) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
            overlay_pipelines[f][mode == 0 ? 0 : mode == 2 ? 2 : 1]);
        push.pass = 5;
        push.text_factor = mode == 0 ? 0.5f : mode == 3 ? 0.25f : 1.0f;
        vkCmdPushConstants(cmd, overlay_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
            sizeof push, &push);
        vkCmdDraw(cmd, (uint32_t)count, 1, 0, 0);
    }
}

/* ---- fills, uploads, copies ---- */

static int clear_rect(int x, int y, int w, int h, VkClearRect* rect)
{
    int x0 = x * vk_hw.scale_x, y0 = y * vk_hw.scale_y, x1 = (x + w) * vk_hw.scale_x, y1 = (y + h) * vk_hw.scale_y;
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > vk_hw.width ? vk_hw.width : x1, y1 = y1 > vk_hw.height ? vk_hw.height : y1;
    if (x1 <= x0 || y1 <= y0)
        return 0;
    *rect = (VkClearRect){ { { x0, y0 }, { (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) } }, 0, 1 };
    return 1;
}
void pc_vk_hw_fill(unsigned fbo, int x, int y, int w, int h, int r, int g, int b)
{
    const vk_attachments* a = vk_hw_attachments(fbo);
    VkClearRect rect;
    if (!a || !clear_rect(x, y, w, h, &rect))
        return;
    vk_begin_rendering(a);
    /* Fills store 5-bit colours, clear the G-buffer (unlit) and the effects record, and reset depth. */
    VkClearAttachment clears[7];
    for (int i = 0; i < 6; i++)
        clears[i] = (VkClearAttachment){ VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)i, { .color = { { 0, 0, 0, 0 } } } };
    clears[0].clearValue.color.float32[0] = (r >> 3) / 31.0f;
    clears[0].clearValue.color.float32[1] = (g >> 3) / 31.0f;
    clears[0].clearValue.color.float32[2] = (b >> 3) / 31.0f;
    clears[6] = (VkClearAttachment){ VK_IMAGE_ASPECT_DEPTH_BIT, 0, { .depthStencil = { 1.0f, 0 } } };
    vkCmdClearAttachments(vk_cmd(), 7, clears, 1, &rect);
    vk_target* t = layer_target(fbo);
    if (t) /* (and the translucent layer there: none) */
        layer_clear(&t->layer, (const int[4]) { (int)rect.rect.offset.x, (int)rect.rect.offset.y,
            (int)(rect.rect.offset.x + rect.rect.extent.width), (int)(rect.rect.offset.y + rect.rect.extent.height) });
}
/* The picture `words` (w x h halfwords) of an upload into (x, y, w, h) of the target: staged beside the resources' table, then drawn scaled. */
static void upload_rect_to(const vk_attachments* attachments, int x, int y, int w, int h, const uint16_t* words)
{
    VkClearRect rect;
    if (w <= 0 || h <= 0 || w > 1024 || h > 512 || !clear_rect(x, y, w, h, &rect))
        return;
    vk_end_rendering();
    vk_barrier(); /* (the stage's last draw has read it before it is written again) */
    tex_upload(&vk_hw.vram, VK_TEX_STAGE_X, VK_TEX_TABLE_Y, w, h, words);
    vk_begin_rendering(attachments);
    VkCommandBuffer cmd = vk_cmd();
    VkViewport viewport = { 0, 0, (float)vk_hw.full_w, (float)vk_hw.full_h, 0, 1 };
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &rect.rect);
    vkCmdSetDepthTestEnable(cmd, VK_FALSE);
    vkCmdSetDepthWriteEnable(cmd, VK_FALSE);
    vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_ALWAYS);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, packet->upload);
    vk_descriptors d = { 0 };
    vk_descriptors_image(&d, 0, vk_hw.vram.view, vk.nearest);
    vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_GRAPHICS, upload_layout);
    upload_push push = { { x, y, w, h }, { (float)vk_hw.scale_x, (float)vk_hw.scale_y } };
    vkCmdPushConstants(cmd, upload_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, &push);
    vkCmdDraw(cmd, 4, 1, 0, 0);
    /* The image itself; then mark it unlit (G-buffer and effects record cleared, depth kept). */
    VkClearAttachment clears[5];
    for (int i = 0; i < 5; i++)
        clears[i] = (VkClearAttachment){ VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)(i + 1), { .color = { { 0, 0, 0, 0 } } } };
    vkCmdClearAttachments(cmd, 5, clears, 1, &rect);
}
void pc_vk_hw_upload_rect(int x, int y, int w, int h, const uint16_t* words)
{
    upload_rect_to(&live_attachments, x, y, w, h, words);
}
void pc_vk_hw_observed_upload(int x, int y, int w, int h, const uint16_t* words)
{
    upload_rect_to(&replay_attachments, x, y, w, h, words);
}

/* Cut to where both rectangles lie in their images (the target holds no texture space: what lies past its far corner is
 * not copied). */
static void copy_image(const vk_image* from, const vk_image* to, int sx, int sy, int dx, int dy, int w, int h)
{
    const int cut_x = sx < dx ? sx : dx, cut_y = sy < dy ? sy : dy;
    if (cut_x < 0)
        sx -= cut_x, dx -= cut_x, w += cut_x;
    if (cut_y < 0)
        sy -= cut_y, dy -= cut_y, h += cut_y;
    w = sx + w > from->width ? from->width - sx : w, w = dx + w > to->width ? to->width - dx : w;
    h = sy + h > from->height ? from->height - sy : h, h = dy + h > to->height ? to->height - dy : h;
    if (w <= 0 || h <= 0)
        return;
    if (to->view == linear.colour)
        linear.held = 0; /* (the held session's target drawn in) */
    if (from->format != to->format) {
        VkImageBlit blit = {
            .srcSubresource = { from->aspect, 0, 0, 1 },
            .srcOffsets = { { sx, sy, 0 }, { sx + w, sy + h, 1 } },
            .dstSubresource = { to->aspect, 0, 0, 1 },
            .dstOffsets = { { dx, dy, 0 }, { dx + w, dy + h, 1 } }
        };
        vkCmdBlitImage(vk_cmd(), from->image, VK_IMAGE_LAYOUT_GENERAL, to->image, VK_IMAGE_LAYOUT_GENERAL,
            1, &blit, VK_FILTER_NEAREST);
        return;
    }
    VkImageCopy region = { .srcSubresource = { from->aspect, 0, 0, 1 },
        .srcOffset = { sx, sy, 0 },
        .dstSubresource = { to->aspect, 0, 0, 1 },
        .dstOffset = { dx, dy, 0 },
        .extent = { (uint32_t)w, (uint32_t)h, 1 } };
    vkCmdCopyImage(vk_cmd(), from->image, VK_IMAGE_LAYOUT_GENERAL, to->image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
}
static int blend_wants_hdr(void)
{
    const pc_blend_settings settings = pc_blend_get();
    int world = settings.style[0], screen = settings.style[1];
    return world == PC_BLEND_LINEAR || world == PC_BLEND_MODERN || screen == PC_BLEND_LINEAR || screen == PC_BLEND_MODERN;
}
int pc_vk_hw_blend_format_pending(void)
{
    return blend_wants_hdr() != hdr_target;
}
static int hdr_pipelines; /* packet_sets[1] made */

/* Only the colour attachments (and the effects records, in the colour's format) change format. Keep the target's existing
 * contents for copies and redraws of a held frame. */
void pc_vk_hw_update_blend_format(void)
{
    if (!pc_vk_hw_blend_format_pending())
        return;
    vk_end_rendering(); /* (a linear session writes its light back first) */
    hdr_target = !hdr_target;
    packet_pipelines* next = &packet_sets[hdr_target];
    if (hdr_target && !hdr_pipelines) {
        hdr_pipelines = make_packet_pipelines(next);
        if (!hdr_pipelines) {
            hdr_target = 0;
            return;
        }
    }
    vk_image* images[] = { &vk_hw.live.color, &vk_hw.replay.color, &vk_hw.ui.color, &vk_hw.live.fx, &vk_hw.replay.fx, &vk_hw.ui.fx,
        &vk_hw.copy, &vk_hw.scratch };
    vk_image fresh[sizeof images / sizeof *images] = { 0 };
    for (unsigned i = 0; i < sizeof images / sizeof *images; i++) {
        if (!images[i]->image)
            continue;
        VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (i < 6)
            usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        else if (i == 6)
            usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
        if (!vk_image_create(&fresh[i], vk_hw.width, vk_hw.height, vk_hw_color_format(), usage)) {
            for (unsigned j = 0; j <= i; j++)
                vk_image_destroy_later(&fresh[j]);
            hdr_target = !hdr_target;
            return;
        }
    }
    for (unsigned i = 0; i < sizeof images / sizeof *images; i++) {
        if (fresh[i].image) {
            copy_image(images[i], &fresh[i], 0, 0, 0, 0, vk_hw.width, vk_hw.height);
            vk_image_destroy_later(images[i]);
            *images[i] = fresh[i];
        }
    }
    vk_barrier();
    packet = next;
    vk_image_destroy_later(&blend_background);
    vk_image_destroy_later(&ms_blend_background);
    vk_image_destroy_later(&linear_before);
    linear.held = 0;
    vk_image_destroy_later(&ms_linear_before);
    if (hdr_target) { /* made again now, not under the first translucent draw */
        make_blend_background(0);
        if (vk_hw.ms_samples)
            make_blend_background(1);
    }
    live_attachments.colors[0] = object_attachments.colors[0] = vk_hw.live.color.view;
    replay_attachments.colors[0] = object_replay_attachments.colors[0] = vk_hw.replay.color.view;
    ui_attachments.colors[0] = vk_hw.ui.color.view;
    live_attachments.colors[5] = object_attachments.colors[5] = vk_hw.live.fx.view;
    replay_attachments.colors[5] = object_replay_attachments.colors[5] = vk_hw.replay.fx.view;
    ui_attachments.colors[5] = vk_hw.ui.fx.view;
    destroy_layer(&vk_hw.live.layer); /* (made again in the new format by the next region pass) */
    destroy_layer(&vk_hw.replay.layer);
    destroy_layer(&vk_hw.ui.layer);
}

struct pc_vk_recorded_colour {
    vk_image image, fx; /* the colour, and its effects record (vk_hw.h vk_target fx: copied with it, so a copy keeps its light) */
    vk_target opening;
};

struct pc_vk_recorded_colour* pc_vk_hw_make_recorded_colour(int w, int h)
{
    struct pc_vk_recorded_colour* page = calloc(1, sizeof *page);
    if (page && (!vk_image_create(&page->image, w, h, vk_hw_color_format(),
                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)
                    || !vk_image_create(&page->fx, w, h, vk_hw_color_format(),
                        VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))) {
        vk_image_destroy_later(&page->image);
        free(page);
        return NULL;
    }
    return page;
}

/* The page was made in the target's colour format and at its resolution (the whole VRAM's at the target's scale). */
int pc_vk_hw_recorded_colour_matches(const struct pc_vk_recorded_colour* page)
{
    return page && page->image.format == vk_hw.live.color.format && page->image.width == vk_hw.full_w
        && page->image.height == vk_hw.full_h; /* (gpu_hw.c next_recorded_colour_page: a page is the whole VRAM high) */
}

/* The page, made at another resolution, scaled to the target's now: its colour image (the
 * frame's opening, its captures and copies, at their VRAM places) and the opening's G-buffer and depth (scale_image). 0: not made
 * (the page as it was, at the old resolution: it no longer matches). */
int pc_vk_hw_rescale_recorded_colour(struct pc_vk_recorded_colour* page)
{
    if (!page || !page->image.image)
        return 1;
    vk_image colour = { 0 }, fx = { 0 };
    if (!vk_image_create(&colour, vk_hw.full_w, vk_hw.full_h, page->image.format,
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)
        || !vk_image_create(&fx, vk_hw.full_w, vk_hw.full_h, page->image.format,
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
        vk_image_destroy_later(&colour);
        return 0;
    }
    vk_target opening = { 0 };
    if (page->opening.depth.image && !make_target_attachments(&opening)) {
        destroy_target(&opening);
        vk_image_destroy_later(&colour);
        vk_image_destroy_later(&fx);
        return 0;
    }
    vk_end_rendering();
    vk_barrier();
    scale_image(&page->image, &colour, 1);
    scale_image(&page->fx, &fx, 1);
    if (page->opening.depth.image)
        scale_target(&page->opening, &opening, 0);
    vk_barrier();
    vk_image_destroy_later(&page->image);
    vk_image_destroy_later(&page->fx);
    destroy_target(&page->opening);
    page->image = colour;
    page->fx = fx;
    page->opening = opening;
    return 1;
}

void pc_vk_hw_drop_recorded_colour(struct pc_vk_recorded_colour* page)
{
    if (page) {
        vk_image_destroy_later(&page->image);
        vk_image_destroy_later(&page->fx);
        destroy_target(&page->opening);
        free(page);
    }
}

void pc_vk_hw_keep_recorded_colour(struct pc_vk_recorded_colour* page, int sx, int sy, int dx, int dy, int w, int h)
{
    vk_end_rendering();
    vk_barrier();
    copy_image(&vk_hw.live.color, &page->image, sx, sy, dx, dy, w, h);
    copy_image(&vk_hw.live.fx, &page->fx, sx, sy, dx, dy, w, h);
    vk_barrier();
}

void pc_vk_hw_observed_colour(const struct pc_vk_recorded_colour* page, int capture,
    int sx, int sy, int dx, int dy, int w, int h)
{
    const int scale_x = vk_hw.scale_x, scale_y = vk_hw.scale_y;
    vk_end_rendering();
    vk_barrier();
    copy_image(&page->image, capture ? &vk_hw.copy : &vk_hw.replay.color,
        sx * scale_x, sy * scale_y, dx * scale_x, dy * scale_y, w * scale_x, h * scale_y);
    if (!capture) /* (a copy's light with it: the live copy's record, pc_vk_hw_copy) */
        copy_image(&page->fx, &vk_hw.replay.fx, sx * scale_x, sy * scale_y, dx * scale_x, dy * scale_y, w * scale_x, h * scale_y);
    vk_barrier();
}

void pc_vk_hw_copy(int sx, int sy, int dx, int dy, int w, int h)
{
    vk_end_rendering();
    /* The effects record moves with the colour (through the same staging image, first: the colour's copy is what it holds after). */
    copy_image(&vk_hw.live.fx, &vk_hw.copy, sx * vk_hw.scale_x, sy * vk_hw.scale_y, 0, 0, w * vk_hw.scale_x, h * vk_hw.scale_y);
    vk_barrier();
    copy_image(&vk_hw.copy, &vk_hw.live.fx, 0, 0, dx * vk_hw.scale_x, dy * vk_hw.scale_y, w * vk_hw.scale_x, h * vk_hw.scale_y);
    vk_barrier();
    copy_image(&vk_hw.live.color, &vk_hw.copy, sx * vk_hw.scale_x, sy * vk_hw.scale_y, 0, 0, w * vk_hw.scale_x, h * vk_hw.scale_y);
    vk_barrier();
    copy_image(&vk_hw.copy, &vk_hw.live.color, 0, 0, dx * vk_hw.scale_x, dy * vk_hw.scale_y, w * vk_hw.scale_x, h * vk_hw.scale_y);
    vk_barrier();
}
static int clamp_rect(int* x0, int* y0, int* x1, int* y1)
{
    *x0 = *x0 < 0 ? 0 : *x0, *y0 = *y0 < 0 ? 0 : *y0;
    *x1 = *x1 > vk_hw.width ? vk_hw.width : *x1, *y1 = *y1 > vk_hw.height ? vk_hw.height : *y1;
    return *x1 > *x0 && *y1 > *y0;
}
void pc_vk_hw_copy_depth(unsigned from, unsigned to, int x0, int y0, int x1, int y1)
{
    const vk_image *a = vk_hw_depth(from), *b = vk_hw_depth(to);
    if (!a || !b || !clamp_rect(&x0, &y0, &x1, &y1))
        return;
    int ms = vk_hw_token_samples(from) > 1;
    if (ms)
        vk_section("msaa copy");
    vk_end_rendering();
    copy_image(a, b, x0, y0, x0, y0, x1 - x0, y1 - y0);
    vk_barrier();
    if (ms)
        vk_section("draw");
}
void pc_vk_hw_clear_depth(unsigned token, int x0, int y0, int x1, int y1)
{
    const vk_image* depth = vk_hw_depth(token);
    if (!depth || !clamp_rect(&x0, &y0, &x1, &y1))
        return;
    vk_attachments a = { .depth = depth->view, .width = depth->width, .height = depth->height }; /* its own size: a twin may be smaller than the target */
    vk_begin_rendering(&a);
    VkClearAttachment clear = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, { .depthStencil = { 1.0f, 0 } } };
    VkClearRect rect = { { { x0, y0 }, { (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) } }, 0, 1 };
    vkCmdClearAttachments(vk_cmd(), 1, &clear, 1, &rect);
    vk_end_rendering();
}
static void copy_target(const vk_target* src, vk_target* dst, int x0, int y0, int x1, int y1)
{
    if (!clamp_rect(&x0, &y0, &x1, &y1))
        return;
    vk_end_rendering();
    const vk_image* from[7] = { &src->color, &src->normal, &src->albedo, &src->shade, &src->material, &src->fx, &src->depth };
    const vk_image* to[7] = { &dst->color, &dst->normal, &dst->albedo, &dst->shade, &dst->material, &dst->fx, &dst->depth };
    for (int i = 0; i < 7; i++)
        copy_image(from[i], to[i], x0, y0, x0, y0, x1 - x0, y1 - y0);
    copy_layer(src, dst, x0, y0, x1, y1);
    vk_barrier();
}

/* The opening is the target as it was (its size then: the page's colour image is the whole VRAM's, the G-buffer and depth the
 * target's); one kept at another size is made again. `from_replay`: the replay target's instead (a frame drawn again whole: the opening
 * of the frame after it, gpu_hw.c adopt_derived_opening). */
int pc_vk_hw_keep_recorded_opening(struct pc_vk_recorded_colour* page, int from_replay)
{
    if (page->opening.depth.image && (page->opening.depth.width != vk_hw.width || page->opening.depth.height != vk_hw.height))
        destroy_target(&page->opening);
    if (!page->opening.depth.image && !make_target_attachments(&page->opening)) {
        destroy_target(&page->opening);
        return 0;
    }
    vk_target opening = page->opening;
    opening.color = page->image;
    vk_end_rendering();
    vk_barrier();
    copy_target(from_replay ? &vk_hw.replay : &vk_hw.live, &opening, 0, 0, vk_hw.width, vk_hw.height);
    page->opening.layer = opening.layer; /* (made with the copy) */
    return 1;
}

void pc_vk_hw_use_recorded_opening(const struct pc_vk_recorded_colour* page)
{
    vk_target opening = page->opening;
    opening.color = page->image;
    copy_target(&opening, &vk_hw.replay, 0, 0, opening.depth.width, opening.depth.height); /* (as far as both reach) */
}

int pc_vk_hw_ui_copy(unsigned source, int x0, int y0, int x1, int y1)
{
    if (!vk_hw.ui.color.image) {
        if (!make_target(&vk_hw.ui)) {
            destroy_target(&vk_hw.ui);
            return 0;
        }
        make_attachments(&ui_attachments, &vk_hw.ui, &vk_hw.ui.depth);
    }
    copy_target(target_of(source), &vk_hw.ui, x0, y0, x1, y1);
    return 1;
}

/* The target made again at w x h VRAM pixels from (0, 0) (gpu_hw.c frames_changed: the far corner of the frames in use), each image
 * keeping what it held where the old and the new both lie; past the old corner the new holds nothing yet (the frames coming into use
 * there are filled after). The MSAA twins go if they reach past it (made again at the next scope that wants them). 0: not made,
 * the old target kept. */
int pc_vk_hw_set_extent(int w, int h)
{
    w = w < 1 ? 1 : w > 1024 ? 1024 : w, h = h < 1 ? 1 : h > 512 ? 512 : h;
    if (w == vk_hw.extent_w && h == vk_hw.extent_h)
        return 1;
    const int old_w = vk_hw.extent_w, old_h = vk_hw.extent_h;
    vk_hw.extent_w = w, vk_hw.extent_h = h;
    if (!vk_hw.live.color.image) /* (before the targets are made: they are made at it) */
        return 1;
    vk_end_rendering(); /* (a linear session writes its light back first) */
    linear_let_go();
    const vk_target live = vk_hw.live, replay = vk_hw.replay, ui = vk_hw.ui;
    vk_image* kept[] = { &vk_hw.copy, &vk_hw.scratch, &vk_hw.room_depth, &vk_hw.before, &vk_hw.room_key, &vk_hw.room_only,
        &vk_hw.soft_depth };
    enum { KEPT = sizeof kept / sizeof *kept };
    vk_image old[KEPT];
    for (int i = 0; i < KEPT; i++) /* (the new set made in their place: none of the old ones is reachable from vk_hw until restored) */
        old[i] = *kept[i], memset(kept[i], 0, sizeof *kept[i]);
    memset(&vk_hw.live, 0, sizeof vk_hw.live);
    memset(&vk_hw.replay, 0, sizeof vk_hw.replay);
    memset(&vk_hw.ui, 0, sizeof vk_hw.ui);
    const int ui_made = ui.color.image != VK_NULL_HANDLE;
    if (!make_targets(vk_hw.scale_x, vk_hw.scale_y) || (ui_made && !make_target(&vk_hw.ui))) {
        fprintf(stderr, "[vk] cannot make the %d x %d target\n", w * vk_hw.scale_x, h * vk_hw.scale_y);
        destroy_target(&vk_hw.live);
        destroy_target(&vk_hw.replay);
        destroy_target(&vk_hw.ui);
        for (int i = 0; i < KEPT; i++)
            vk_image_destroy_later(kept[i]), *kept[i] = old[i];
        vk_hw.live = live, vk_hw.replay = replay, vk_hw.ui = ui;
        vk_hw.extent_w = old_w, vk_hw.extent_h = old_h;
        vk_hw.width = old_w * vk_hw.scale_x, vk_hw.height = old_h * vk_hw.scale_y;
        attach_targets();
        if (ui_made)
            make_attachments(&ui_attachments, &vk_hw.ui, &vk_hw.ui.depth);
        return 0;
    }
    if (ui_made)
        make_attachments(&ui_attachments, &vk_hw.ui, &vk_hw.ui.depth);
    const int cw = (old_w < w ? old_w : w) * vk_hw.scale_x, ch = (old_h < h ? old_h : h) * vk_hw.scale_y;
    vk_barrier();
    copy_target(&live, &vk_hw.live, 0, 0, cw, ch);
    copy_target(&replay, &vk_hw.replay, 0, 0, cw, ch);
    if (ui_made)
        copy_target(&ui, &vk_hw.ui, 0, 0, cw, ch);
    for (int i = 0; i < KEPT; i++)
        copy_image(&old[i], kept[i], 0, 0, 0, 0, cw, ch);
    vk_barrier();
    vk_target gone[3] = { live, replay, ui };
    for (int i = 0; i < 3; i++)
        destroy_target(&gone[i]);
    for (int i = 0; i < KEPT; i++)
        vk_image_destroy_later(&old[i]);
    vk_image_destroy_later(&blend_background); /* (made again at the size when next wanted) */
    vk_image_destroy_later(&linear_before);
    pc_vk_hw_ms_fit(vk_hw.ms_samples);
    return 1;
}

#include "vk_hw_photo.inc"

/* ---- readbacks ---- */

/* The whole VRAM scaled (PPM): the target where it reaches, and past its far corner `vram`'s halfwords (1024 x 512; the texture
 * memory, as an upload would draw them; NULL: black). */
int pc_vk_hw_dump(const char* path, unsigned target, const uint16_t* vram)
{
    int w = vk_hw.width, h = vk_hw.height, fw = vk_hw.full_w, fh = vk_hw.full_h;
    unsigned char* pixels = malloc((size_t)fw * fh * 4);
    const vk_target* image = target == VK_TOKEN_UI ? &vk_hw.ui : target_of(target);
    vk_image converted = { 0 };
    const vk_image* source = &image->color;
    if (pixels && source->format != VK_TARGET_FORMAT) {
        if (!vk_image_create(&converted, w, h, VK_TARGET_FORMAT,
                VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
            free(pixels);
            return -1;
        }
        copy_image(source, &converted, 0, 0, 0, 0, w, h);
        vk_barrier();
        source = &converted;
    }
    int read = pixels && vk_read_image(source, VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, w, h, pixels, 4);
    vk_image_destroy_later(&converted);
    if (!read) {
        free(pixels);
        return -1;
    }
    FILE* f = fopen(path, "wb");
    if (!f) {
        free(pixels);
        return -1;
    }
    for (int y = fh - 1; y >= 0; y--) /* (the target's rows spread to the whole width: from the last, in place) */
        for (int x = fw - 1; x >= 0; x--) {
            unsigned char* to = pixels + ((size_t)y * fw + x) * 4;
            if (x < w && y < h) {
                memmove(to, pixels + ((size_t)y * w + x) * 4, 4);
                continue;
            }
            const unsigned t = vram ? vram[(y / vk_hw.scale_y) * 1024 + x / vk_hw.scale_x] : 0;
            for (int c = 0; c < 3; c++) /* (5 bits to 8, rounded as the target's unorm store of c / 31) */
                to[c] = (unsigned char)(((t >> (5 * c) & 31u) * 510u + 31u) / 62u);
        }
    fprintf(f, "P6\n%d %d\n255\n", fw, fh);
    for (size_t i = 0; i < (size_t)fw * fh; i++) /* RGBA to RGB in place, written at once */
        memmove(pixels + i * 3, pixels + i * 4, 3);
    fwrite(pixels, 3, (size_t)fw * fh, f);
    free(pixels);
    return fclose(f) ? -1 : 0;
}
int pc_vk_hw_pick(int x, int y, float* depth, unsigned char normal[4])
{
    if (x < 0 || y < 0 || x >= vk_hw.width || y >= vk_hw.height)
        return 0;
    uint32_t raw = 0;
    if (!vk_read_image(&vk_hw.live.normal, VK_IMAGE_ASPECT_COLOR_BIT, x, y, 1, 1, normal, 4)
        || !vk_read_image(&vk_hw.live.depth, VK_IMAGE_ASPECT_DEPTH_BIT, x, y, 1, 1, &raw, 4))
        return 0;
    if (vk.depth_format == VK_FORMAT_D32_SFLOAT)
        memcpy(depth, &raw, sizeof *depth);
    else
        *depth = (float)(raw & 0xffffff) / 16777215.0f;
    return 1;
}
/* VRAM readers of a stale rectangle (gpu_hw.c pc_hw_sync): the live target
 * (replay: the replay target, for a replayed batch that samples the frame's
 * own picture) scaled down to native pixels (nearest, as GL's blit) and read
 * back. */
static vk_image sync_image;
/* A rectangle reaching past the target's corner (a copy's source or a capture over a frame's edge into texture space): the target's part of it
 * first copied into this image, laid out as the rectangle, so the blit below scales the rectangle's whole extent as it did when the target was the
 * whole VRAM (the driver's nearest blit places its samples by the extent). What lies past the corner is not the target's: the callers take the
 * texture memory's picture there. Grown to the largest such rectangle. */
static vk_image sync_wide;
/* The read images go with the device (pc_vk_shutdown: a quit, an engine reload). */
void pc_vk_hw_release_reads(void)
{
    vk_image_destroy_later(&sync_image);
    vk_image_destroy_later(&sync_wide);
}
int pc_vk_hw_sync_read(int replay, int x0, int y0, int x1, int y1, unsigned char* pixels)
{
    if (x1 <= x0 || y1 <= y0 || x0 < 0 || y0 < 0 || x1 > 1024 || y1 > 512)
        return 0;
    if (!sync_image.image
        && !vk_image_create(&sync_image, 1024, 512, VK_TARGET_FORMAT,
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        return 0;
    vk_end_rendering();
    const vk_image* from = &(replay ? &vk_hw.replay : &vk_hw.live)->color;
    int sx = x0 * vk_hw.scale_x, sy = y0 * vk_hw.scale_y;
    const int sw = (x1 - x0) * vk_hw.scale_x, sh = (y1 - y0) * vk_hw.scale_y;
    if (x1 > vk_hw.extent_w || y1 > vk_hw.extent_h) {
        if (sync_wide.image && (sync_wide.width < sw || sync_wide.height < sh || sync_wide.format != from->format))
            vk_image_destroy_later(&sync_wide);
        if (!sync_wide.image && !vk_image_create(&sync_wide, sw, sh, from->format,
                VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
            return 0;
        vk_barrier();
        copy_image(from, &sync_wide, sx, sy, 0, 0, sw, sh); /* (cut at the corner) */
        vk_barrier();
        from = &sync_wide, sx = sy = 0;
    }
    VkImageBlit blit = { .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .srcOffsets = { { sx, sy, 0 }, { sx + sw, sy + sh, 1 } },
        .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .dstOffsets = { { x0, y0, 0 }, { x1, y1, 1 } } };
    vkCmdBlitImage(vk_cmd(), from->image, VK_IMAGE_LAYOUT_GENERAL, sync_image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_NEAREST);
    return vk_read_image(&sync_image, VK_IMAGE_ASPECT_COLOR_BIT, x0, y0, x1 - x0, y1 - y0, pixels, 4);
}
/* The live target's colour over native rectangle x0..x1, y0..y1 kept aside (restore 0) or put back (restore 1): the held text is drawn into the
 * target for a read of it (a screen copy sampling the picture) and then taken out again, so the picture shown keeps its text live. */
void pc_vk_hw_scratch(int restore, int x0, int y0, int x1, int y1)
{
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0, x1 = x1 > vk_hw.extent_w ? vk_hw.extent_w : x1, y1 = y1 > vk_hw.extent_h ? vk_hw.extent_h : y1;
    if (x1 <= x0 || y1 <= y0)
        return;
    vk_end_rendering();
    vk_barrier(); /* the target's drawing so far */
    if (restore)
        copy_image(&vk_hw.scratch, &vk_hw.live.color, x0 * vk_hw.scale_x, y0 * vk_hw.scale_y, x0 * vk_hw.scale_x, y0 * vk_hw.scale_y, (x1 - x0) * vk_hw.scale_x, (y1 - y0) * vk_hw.scale_y);
    else
        copy_image(&vk_hw.live.color, &vk_hw.scratch, x0 * vk_hw.scale_x, y0 * vk_hw.scale_y, x0 * vk_hw.scale_x, y0 * vk_hw.scale_y, (x1 - x0) * vk_hw.scale_x, (y1 - y0) * vk_hw.scale_y);
    vk_barrier();
}
/* The render-target capture: the live (replay: the replay) target's colour over native rectangle x0..x1, y0..y1 kept
 * as it is, at the target's own resolution, for the draws after it that sample a frame buffer as a texture (a screen copy:
 * the menus' cross-fade of the previous screen; gpu_hw.c WINDOW_CAPTURE, hw_frag.glsl binding 4). One capture holds at a
 * time (the next replaces it: gpu_hw.c draws what sampled the last before it takes another). */
int pc_vk_hw_capture(int from, int x0, int y0, int x1, int y1)
{
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0, x1 = x1 > vk_hw.extent_w ? vk_hw.extent_w : x1, y1 = y1 > vk_hw.extent_h ? vk_hw.extent_h : y1;
    if (x1 <= x0 || y1 <= y0)
        return 1;
    vk_end_rendering();
    vk_barrier(); /* the target's drawing so far */
    copy_image(&target_of(from ? VK_TOKEN_REPLAY : VK_TOKEN_LIVE)->color, &vk_hw.copy, x0 * vk_hw.scale_x, y0 * vk_hw.scale_y,
        x0 * vk_hw.scale_x, y0 * vk_hw.scale_y, (x1 - x0) * vk_hw.scale_x, (y1 - y0) * vk_hw.scale_y);
    vk_barrier(); /* before the draws that sample it */
    return 1;
}
/* The replay target's picture over native rectangle x, y, w, h kept in slot `slot` (a game frame composed at its own moment, gpu_hw.c
 * keep_frame), for pc_vk_hw_capture_kept to read while the frames after it are drawn. 1 kept. */
int pc_vk_hw_keep_frame(int slot, int x, int y, int w, int h)
{
    if (slot < 0 || slot >= PC_VK_KEPT_FRAMES || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > 1024 || y + h > 512)
        return 0;
    vk_image* k = &kept_frames[slot];
    const int sw = w * vk_hw.scale_x, sh = h * vk_hw.scale_y;
    if (k->image && (k->width != sw || k->height != sh))
        vk_image_destroy_later(k);
    if (!k->image && !vk_image_create(k, sw, sh, vk_hw_color_format(), VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        return 0;
    vk_end_rendering();
    vk_barrier();
    copy_image(&vk_hw.replay.color, k, x * vk_hw.scale_x, y * vk_hw.scale_y, 0, 0, sw, sh);
    vk_barrier();
    kept_scale[slot][0] = vk_hw.scale_x, kept_scale[slot][1] = vk_hw.scale_y;
    return 1;
}
/* The capture (as pc_vk_hw_capture) over native rectangle x0..x1, y0..y1 taken from slot `slot`'s kept picture, which lies at x, y: 0 when
 * the slot holds none. A picture kept at another scale (the internal resolution changed since: the slots outlive the targets) is read
 * resampled, nearest, to this one. */
int pc_vk_hw_capture_kept(int slot, int x, int y, int x0, int y0, int x1, int y1)
{
    if (slot < 0 || slot >= PC_VK_KEPT_FRAMES || !kept_frames[slot].image || x0 < x || y0 < y || x1 <= x0 || y1 <= y0)
        return 0;
    const int kx = kept_scale[slot][0], ky = kept_scale[slot][1];
    if (kx <= 0 || ky <= 0 || (x1 - x) * kx > kept_frames[slot].width || (y1 - y) * ky > kept_frames[slot].height)
        return 0;
    vk_end_rendering();
    vk_barrier();
    if (kx == vk_hw.scale_x && ky == vk_hw.scale_y)
        copy_image(&kept_frames[slot], &vk_hw.copy, (x0 - x) * kx, (y0 - y) * ky, x0 * kx, y0 * ky, (x1 - x0) * kx, (y1 - y0) * ky);
    else {
        VkImageBlit blit = {
            .srcSubresource = { kept_frames[slot].aspect, 0, 0, 1 },
            .srcOffsets = { { (x0 - x) * kx, (y0 - y) * ky, 0 }, { (x1 - x) * kx, (y1 - y) * ky, 1 } },
            .dstSubresource = { vk_hw.copy.aspect, 0, 0, 1 },
            .dstOffsets = { { x0 * vk_hw.scale_x, y0 * vk_hw.scale_y, 0 }, { x1 * vk_hw.scale_x, y1 * vk_hw.scale_y, 1 } }
        };
        vkCmdBlitImage(vk_cmd(), kept_frames[slot].image, VK_IMAGE_LAYOUT_GENERAL, vk_hw.copy.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit,
            VK_FILTER_NEAREST);
    }
    vk_barrier();
    return 1;
}
/* ---- MSAA (antialias.h): the multisampled twins ---- */

int pc_vk_hw_ms_max(void)
{
    for (int samples = 8; samples >= 2; samples /= 2)
        if (vk.msaa_counts & (VkSampleCountFlags)samples)
            return samples;
    return 0;
}
double pc_vk_hw_ms_bytes(void) { return 24.0 + (hdr_target ? 8.0 : 4.0); }
double pc_vk_hw_ms_budget(void)
{
    double heap = 0;
    for (uint32_t i = 0; i < vk.memory.memoryHeapCount; i++)
        if ((vk.memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && (double)vk.memory.memoryHeaps[i].size > heap)
            heap = (double)vk.memory.memoryHeaps[i].size;
    double budget = heap / 8;
    return budget < 1073741824.0 ? 1073741824.0 : budget > 6442450944.0 ? 6442450944.0 : budget;
}
static void ms_destroy(void)
{
    vk_image_destroy_later(&vk_hw.ms.color);
    vk_image_destroy_later(&ms_blend_background);
    vk_image_destroy_later(&ms_linear_before);
    linear.held = 0;
    vk_image_destroy_later(&vk_hw.ms.normal);
    vk_image_destroy_later(&vk_hw.ms.albedo);
    vk_image_destroy_later(&vk_hw.ms.shade);
    vk_image_destroy_later(&vk_hw.ms.material);
    vk_image_destroy_later(&vk_hw.ms.fx);
    vk_image_destroy_later(&vk_hw.ms.depth);
    vk_image_destroy_later(&vk_hw.ms_room);
    vk_image_destroy_later(&vk_hw.ms_before);
    vk_image_destroy_later(&vk_hw.ms_room_key);
    vk_image_destroy_later(&vk_hw.ms_room_only);
    vk_image_destroy_later(&vk_hw.ms_soft);
    vk_hw.ms_samples = vk_hw.ms_width = vk_hw.ms_height = 0;
}
/* The packet pipelines at `samples`, and load/resolve: made once per count and kept. A pipeline is never
 * destroyed while the program runs: a frame being recorded (and frames in flight) bind the pipelines of the
 * count they drew with, and a change of the count mid-frame (the Options row's live preview, a scope that
 * falls back to fewer samples under the memory cap) used to destroy those under the recording: a command
 * buffer that binds a destroyed pipeline is invalid when it is submitted. */
typedef struct {
    VkPipeline opaque[2], blend[2][VK_BLEND_PIPELINES], cover, text_solid, text_add, text_sub, floor, load, depth, resolve, sync;
    int made;
} ms_pipeline_set;
static ms_pipeline_set ms_pipeline_cache[2][4]; /* by log2(samples) - 1: 2, 4, 8 */
static int ms_set_index(int samples) { return samples == 2 ? 0 : samples == 4 ? 1 : samples == 8 ? 2 : 3; }
static int ms_make_pipelines(int samples)
{
    if (ms_pipeline_samples == samples && ms_pipeline_hdr == hdr_target)
        return 1;
    ms_pipeline_set* cached = &ms_pipeline_cache[hdr_target][ms_set_index(samples)];
    if (cached->made) {
        memcpy(ms_opaque, cached->opaque, sizeof ms_opaque);
        memcpy(ms_blend, cached->blend, sizeof ms_blend);
        ms_cover = cached->cover, ms_text_solid = cached->text_solid, ms_text_add = cached->text_add;
        ms_text_sub = cached->text_sub, ms_floor = cached->floor, ms_load_pipeline = cached->load, ms_depth_pipeline = cached->depth;
        ms_resolve_pipeline = cached->resolve, ms_sync_pipeline = cached->sync;
        ms_pipeline_samples = samples;
        ms_pipeline_hdr = hdr_target;
        return 1;
    }
    ms_cover = VK_NULL_HANDLE;
    ms_text_solid = ms_text_add = ms_text_sub = ms_floor = VK_NULL_HANDLE;
    memset(ms_opaque, 0, sizeof ms_opaque);
    memset(ms_blend, 0, sizeof ms_blend);
    ms_load_pipeline = ms_depth_pipeline = ms_resolve_pipeline = ms_sync_pipeline = VK_NULL_HANDLE;
    ms_pipeline_samples = 0;
    if (!ms_set) {
        VkDescriptorType types[7];
        for (int i = 0; i < 7; i++)
            types[i] = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        ms_set = vk_push_layout(types, 7); /* 6: the effects record */
        VkPushConstantRange range = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16 };
        VkPipelineLayoutCreateInfo info = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 1,
            .pSetLayouts = &ms_set,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &range };
        if (!vk_check(vkCreatePipelineLayout(vk.device, &info, NULL, &ms_layout), "vkCreatePipelineLayout"))
            return 0;
    }
    /* hw_ms.frag: the native surfaces' depth (occlusion) read from its twin. */
    VkShaderModule vs = VK_SHADER(hw_vert),
                   fs = VK_SHADER(hw_ms_frag),
                   fullscreen = VK_SHADER(fullscreen_vert),
                   load = VK_SHADER(ms_load_frag),
                   depth = VK_SHADER(ms_depth_frag),
                   resolve = VK_SHADER(ms_resolve_frag),
                   sync = VK_SHADER(ms_sync_frag);
    int ok = 1;
    for (int c = 0; c < 2; c++) {
        ms_opaque[c] = target_pipeline_ms(vs, fs, draw_layout, &binding, attributes, 9,
            VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, -1, 0xffffff, samples, c, 0);
        ok = ok && ms_opaque[c];
        for (int m = 0; m < VK_BLEND_PIPELINES; m++) {
            ms_blend[c][m] = target_pipeline_ms(vs, fs, draw_layout, &binding, attributes, 9,
                VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, vk_blend_code(m), 0xf0000f, samples, c, m >= VK_BLEND_LINEAR);
            ok = ok && ms_blend[c][m];
        }
    }
    ms_cover = target_pipeline_ms(vs, fs, draw_layout, &binding, attributes, 9, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 4,
        0xf00007, samples, 1, 0);
    ms_text_solid = target_pipeline_ms(vs, fs, draw_layout, &binding, attributes, 9,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, -1, 0xffff0, samples, 1, 0);
    ms_text_add = target_pipeline_ms(vs, fs, draw_layout, &binding, attributes, 9, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        5, 0x0007, samples, 1, 0);
    ms_text_sub = target_pipeline_ms(vs, fs, draw_layout, &binding, attributes, 9, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        6, 0x0007, samples, 1, 0);
    ms_floor = target_pipeline_ms(vs, fs, draw_layout, &binding, attributes, 9, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 11, 0x0007,
        samples, 1, 0);
    ok = ok && ms_cover && ms_text_solid && ms_text_add && ms_text_sub && ms_floor;
    /* Load: every sample of the twins (the shader runs once per pixel). */
    ms_load_pipeline = target_pipeline_ms(fullscreen, load, ms_layout, NULL, NULL, 0,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, -1, 0xffffff, samples, 0, 0);
    vk_pipeline_desc d = { .vertex = fullscreen,
        .fragment = depth,
        .layout = ms_layout,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        .color_count = 0,
        .depth_format = vk.depth_format,
        .blend = -1,
        .samples = samples };
    ms_depth_pipeline = vk_pipeline(&d);
    /* Sync: sample 0 of the surfaces' twin into the single-sampled surfaces. */
    d.fragment = sync;
    d.samples = 1;
    ms_sync_pipeline = vk_pipeline(&d);
    /* Resolve: into the single-sampled target. */
    ms_resolve_pipeline = target_pipeline_ms(fullscreen, resolve, ms_layout, NULL, NULL, 0,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, -1, 0xffffff, 1, 0, 0);
    VkShaderModule modules[] = { vs, fs, fullscreen, load, depth, resolve, sync };
    for (unsigned i = 0; i < sizeof modules / sizeof *modules; i++)
        if (modules[i])
            vkDestroyShaderModule(vk.device, modules[i], NULL);
    ok = ok && ms_load_pipeline && ms_depth_pipeline && ms_resolve_pipeline && ms_sync_pipeline;
    if (ok) {
        memcpy(cached->opaque, ms_opaque, sizeof ms_opaque);
        memcpy(cached->blend, ms_blend, sizeof ms_blend);
        cached->cover = ms_cover, cached->text_solid = ms_text_solid, cached->text_add = ms_text_add;
        cached->text_sub = ms_text_sub, cached->floor = ms_floor, cached->load = ms_load_pipeline, cached->depth = ms_depth_pipeline;
        cached->resolve = ms_resolve_pipeline, cached->sync = ms_sync_pipeline;
        cached->made = 1;
        ms_pipeline_samples = samples;
        ms_pipeline_hdr = hdr_target;
    } else { /* never bound: safe to destroy */
        VkPipeline all[] = { ms_cover, ms_text_solid, ms_text_add, ms_text_sub, ms_floor, ms_load_pipeline, ms_depth_pipeline,
            ms_resolve_pipeline, ms_sync_pipeline };
        for (size_t i = 0; i < sizeof all / sizeof *all; i++)
            if (all[i])
                vkDestroyPipeline(vk.device, all[i], NULL);
        for (int c = 0; c < 2; c++) {
            if (ms_opaque[c])
                vkDestroyPipeline(vk.device, ms_opaque[c], NULL);
            for (int m = 0; m < VK_BLEND_PIPELINES; m++)
                if (ms_blend[c][m])
                    vkDestroyPipeline(vk.device, ms_blend[c][m], NULL);
        }
        memset(ms_opaque, 0, sizeof ms_opaque);
        memset(ms_blend, 0, sizeof ms_blend);
        ms_cover = ms_text_solid = ms_text_add = ms_text_sub = ms_floor = VK_NULL_HANDLE;
        ms_load_pipeline = ms_depth_pipeline = ms_resolve_pipeline = ms_sync_pipeline = VK_NULL_HANDLE;
    }
    return ok;
}
/* The pipelines a room's first frames would make on the frame path (a cold pipeline cache: 10 to 100 ms of driver
 * compile each time, a visible hitch): the packet set of the colour format the blend settings want, and the
 * multisampled and native list sets at `samples` (0: no MSAA), made now, while the game is still starting. */
void pc_vk_hw_prewarm(int samples)
{
    int keep = hdr_target, want = blend_wants_hdr();
    uint64_t start = SDL_GetTicksNS();
    hdr_target = want; /* (the formats the pipelines are made for) */
    if (want && !hdr_pipelines)
        hdr_pipelines = make_packet_pipelines(&packet_sets[1]);
    if (samples >= 2 && (vk.msaa_counts & (VkSampleCountFlags)samples))
        ms_make_pipelines(samples);
    pc_vk_native_prewarm(samples);
    if (want) {
        make_blend_background(0);
        linear_make_pipelines(1);
        if (samples >= 2 && (vk.msaa_counts & (VkSampleCountFlags)samples))
            linear_make_pipelines(samples);
    }
    hdr_target = keep;
    fprintf(stderr, "[vk] pipelines made ahead (%s, %d samples) in %.1f ms\n", want ? "HDR" : "SDR", samples,
        (double)(SDL_GetTicksNS() - start) * 1e-6);
}
int pc_vk_hw_ms_make(int samples)
{
    const int width = vk_hw.width, height = vk_hw.height;
    if (samples < 2 || !(vk.msaa_counts & (VkSampleCountFlags)samples))
        return 0;
    if (vk_hw.ms_samples == samples && vk_hw.ms_width == width && vk_hw.ms_height == height
        && vk_hw.ms.color.format == vk_hw_color_format())
        return 1;
    fprintf(stderr, "[vk] MSAA twins %dx at %d x %d (were %d x %d at %dx)\n", samples, width, height, vk_hw.ms_width, vk_hw.ms_height,
        vk_hw.ms_samples);
    if (vk_hw.ms_samples) { /* another count: the old are freed before the new are made */
        pc_vk_hw_ms_fit(0);
        vk_flush_wait();
    }
    vk_end_rendering();
    if (!ms_make_pipelines(samples))
        return 0;
    VkImageUsageFlags color = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                            | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImageUsageFlags depth = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                            | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    vk_target* t = &vk_hw.ms;
    if (!vk_image_create_ms(&t->color, width, height, vk_hw_color_format(), color | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, samples)
        || !vk_image_create_ms(&t->normal, width, height, VK_TARGET_FORMAT, color, samples)
        || !vk_image_create_ms(&t->albedo, width, height, VK_TARGET_FORMAT, color, samples)
        || !vk_image_create_ms(&t->shade, width, height, VK_SHADE_FORMAT, color, samples)
        || !vk_image_create_ms(&t->material, width, height, VK_MATERIAL_FORMAT, color, samples)
        || !vk_image_create_ms(&t->fx, width, height, vk_hw_color_format(), color, samples)
        || !vk_image_create_ms(&t->depth, width, height, vk.depth_format, depth, samples)
        || !vk_image_create_ms(&vk_hw.ms_room, width, height, vk.depth_format, depth, samples)
        || !vk_image_create_ms(&vk_hw.ms_before, width, height, vk.depth_format, depth, samples)
        || !vk_image_create_ms(&vk_hw.ms_room_key, width, height, vk.depth_format, depth, samples)
        || !vk_image_create_ms(&vk_hw.ms_room_only, width, height, vk.depth_format, depth, samples)
        || !vk_image_create_ms(&vk_hw.ms_soft, width, height, vk.depth_format, depth, samples)) {
        fprintf(stderr, "[vk] no %dx MSAA images (%d x %d)\n", samples, width, height);
        ms_destroy();
        return 0;
    }
    vk_hw.ms_samples = samples;
    vk_hw.ms_width = width;
    vk_hw.ms_height = height;
    /* The linear session's light image, made with the twins: the first spell's first translucent draw made it
     * (hundreds of megabytes: a frame of 20 to 40 ms in the cast). */
    if (hdr_target)
        make_blend_background(1);
    make_attachments(&ms_attachments, &vk_hw.ms, &vk_hw.ms.depth);
    make_attachments(&ms_object_attachments, &vk_hw.ms, &vk_hw.ms_room);
    ms_attachments.width = ms_object_attachments.width = width;
    ms_attachments.height = ms_object_attachments.height = height;
    return 1;
}
/* A fullscreen pass over a rectangle (scaled pixels) of the open scope. */
static void ms_pass(VkPipeline pipeline, vk_descriptors* d, int x0, int y0, int x1, int y1, int samples)
{
    VkCommandBuffer cmd = vk_cmd();
    VkViewport viewport = { (float)x0, (float)y0, (float)(x1 - x0), (float)(y1 - y0), 0, 1 };
    VkRect2D scissor = { { x0, y0 }, { (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) } };
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdSetDepthTestEnable(cmd, VK_TRUE);
    vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_ALWAYS);
    vkCmdSetDepthWriteEnable(cmd, VK_TRUE);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vk_descriptors_push(d, VK_PIPELINE_BIND_POINT_GRAPHICS, ms_layout);
    int push[4] = { samples, 0, 0, 0 };
    vkCmdPushConstants(cmd, ms_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}
static int ms_clamp(int* x0, int* y0, int* x1, int* y1)
{
    *x1 = *x1 > vk_hw.ms_width ? vk_hw.ms_width : *x1;
    *y1 = *y1 > vk_hw.ms_height ? vk_hw.ms_height : *y1;
    return vk_hw.ms_samples && clamp_rect(x0, y0, x1, y1);
}
void pc_vk_hw_ms_load(unsigned fbo, int x0, int y0, int x1, int y1, int room)
{
    if (!ms_clamp(&x0, &y0, &x1, &y1))
        return;
    vk_section("msaa load"); /* ROOD_PERF: a section of its own, then the drawing again */
    const vk_target* t = target_of(fbo);
    ms_owner = fbo == VK_TOKEN_REPLAY || fbo == VK_TOKEN_OBJECT_REPLAY ? VK_TOKEN_REPLAY : VK_TOKEN_LIVE;
    vk_begin_rendering(&ms_attachments);
    vk_descriptors d = { 0 };
    const vk_image* from[7] = { &t->color, &t->normal, &t->albedo, &t->shade, &t->depth, &t->material, &t->fx };
    for (int i = 0; i < 7; i++)
        vk_descriptors_image(&d, i, from[i]->view, vk.nearest);
    ms_pass(ms_load_pipeline, &d, x0, y0, x1, y1, vk_hw.ms_samples);
    if (room) {
        vk_attachments a = { .depth = vk_hw.ms_room.view, .width = vk_hw.ms_width, .height = vk_hw.ms_height };
        vk_begin_rendering(&a);
        for (int i = 0; i < 7; i++)
            vk_descriptors_image(&d, i, vk_hw.room_depth.view, vk.nearest);
        ms_pass(ms_depth_pipeline, &d, x0, y0, x1, y1, vk_hw.ms_samples);
    }
    vk_section("draw");
}
void pc_vk_hw_ms_resolve(unsigned fbo, int x0, int y0, int x1, int y1)
{
    if (!ms_clamp(&x0, &y0, &x1, &y1))
        return;
    vk_section("msaa resolve");
    vk_begin_rendering(vk_hw_attachments(fbo == VK_TOKEN_REPLAY ? VK_TOKEN_REPLAY : VK_TOKEN_LIVE));
    vk_descriptors d = { 0 };
    const vk_image* from[7] = { &vk_hw.ms.color, &vk_hw.ms.normal, &vk_hw.ms.albedo, &vk_hw.ms.shade, &vk_hw.ms.depth,
        &vk_hw.ms.material, &vk_hw.ms.fx };
    for (int i = 0; i < 7; i++)
        vk_descriptors_image(&d, i, from[i]->view, vk.nearest);
    ms_pass(ms_resolve_pipeline, &d, x0, y0, x1, y1, vk_hw.ms_samples);
    vk_end_rendering();
    vk_section("draw");
}
void pc_vk_hw_ms_sync_room(int x0, int y0, int x1, int y1)
{
    if (!ms_clamp(&x0, &y0, &x1, &y1))
        return;
    vk_section("msaa sync");
    vk_attachments a = { .depth = vk_hw.room_depth.view, .width = vk_hw.width, .height = vk_hw.height };
    vk_begin_rendering(&a);
    vk_descriptors d = { 0 };
    for (int i = 0; i < 6; i++)
        vk_descriptors_image(&d, i, vk_hw.ms_room.view, vk.nearest);
    ms_pass(ms_sync_pipeline, &d, x0, y0, x1, y1, 1);
    vk_section("draw");
}
