/* Native lists drawn with Vulkan (included at the end of render.c when built
 * with ROOD_VULKAN, so it shares the lists' internals; the GL drawing above
 * stays the reference). The control flow follows render_draw_list and
 * render_draw_translucent step by step; the GL state becomes pipelines,
 * dynamic depth state and a uniform block per draw. */
#include <limits.h>
#include "blend_style.h"
#include "vk_hooks.h"
#include <pthread.h>
#include "vk_hw.h"
#include "vk_shaders.h"
#include "actor_rim.h"

/* ---- mesh memory: vertex buffers suballocated from large blocks ---- */

#define VK_MESH_BLOCK (16u << 20)
typedef struct {
    vk_buffer buffer;
    struct {
        VkDeviceSize offset, size;
    } * free_list;
    int free_count, free_capacity;
} vk_mesh_block;
typedef struct {
    int block; /* -1: free slot */
    VkDeviceSize offset, size;
} vk_mesh_entry;
static vk_mesh_block* vk_blocks;
static int vk_block_count;
static vk_mesh_entry* vk_meshes;
static int vk_mesh_count;
/* The game thread creates vertex ranges (and so grows these tables) while the renderer thread binds, walks and frees them: one lock over
 * the tables, held for the table's own work only (a reader copies the entry and the buffer handle out under it). */
static pthread_mutex_t vk_mesh_lock = PTHREAD_MUTEX_INITIALIZER;

static void vk_block_free(vk_mesh_block* b, VkDeviceSize offset, VkDeviceSize size)
{
    /* Insert sorted, merging with neighbours. */
    int i = 0;
    while (i < b->free_count && b->free_list[i].offset < offset)
        ++i;
    if (i > 0 && b->free_list[i - 1].offset + b->free_list[i - 1].size == offset) {
        b->free_list[i - 1].size += size;
        if (i < b->free_count && offset + size == b->free_list[i].offset) {
            b->free_list[i - 1].size += b->free_list[i].size;
            memmove(&b->free_list[i], &b->free_list[i + 1], (size_t)(b->free_count - i - 1) * sizeof *b->free_list);
            --b->free_count;
        }
        return;
    }
    if (i < b->free_count && offset + size == b->free_list[i].offset) {
        b->free_list[i].offset = offset;
        b->free_list[i].size += size;
        return;
    }
    if (b->free_count == b->free_capacity) {
        int capacity = b->free_capacity ? b->free_capacity * 2 : 16;
        void* grown = realloc(b->free_list, (size_t)capacity * sizeof *b->free_list);
        if (!grown)
            return; /* leaks the range */
        b->free_list = grown;
        b->free_capacity = capacity;
    }
    memmove(&b->free_list[i + 1], &b->free_list[i], (size_t)(b->free_count - i) * sizeof *b->free_list);
    b->free_list[i].offset = offset;
    b->free_list[i].size = size;
    ++b->free_count;
}
static int vk_block_alloc(VkDeviceSize size, int* block, VkDeviceSize* offset)
{
    size = (size + 255) & ~(VkDeviceSize)255;
    for (int pass = 0; pass < 2; pass++) {
        for (int k = 0; k < vk_block_count; k++) {
            vk_mesh_block* b = &vk_blocks[k];
            for (int i = 0; i < b->free_count; i++)
                if (b->free_list[i].size >= size) {
                    *block = k;
                    *offset = b->free_list[i].offset;
                    b->free_list[i].offset += size;
                    b->free_list[i].size -= size;
                    if (!b->free_list[i].size) {
                        memmove(&b->free_list[i], &b->free_list[i + 1],
                            (size_t)(b->free_count - i - 1) * sizeof *b->free_list);
                        --b->free_count;
                    }
                    return 1;
                }
        }
        if (pass)
            break;
        vk_mesh_block* grown = realloc(vk_blocks, (size_t)(vk_block_count + 1) * sizeof *grown);
        if (!grown)
            return 0;
        vk_blocks = grown;
        vk_mesh_block* b = &vk_blocks[vk_block_count];
        memset(b, 0, sizeof *b);
        VkDeviceSize bytes = size > VK_MESH_BLOCK ? size : VK_MESH_BLOCK;
        if (!vk_buffer_create(&b->buffer, bytes,
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
                    | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT
                    | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
                1))
            return 0;
        vk_block_free(b, 0, bytes);
        ++vk_block_count;
    }
    return 0;
}
uint32_t pc_vk_mesh_create(const void* vertices, size_t bytes)
{
    pthread_mutex_lock(&vk_mesh_lock);
    int slot = 0;
    while (slot < vk_mesh_count && vk_meshes[slot].block >= 0)
        ++slot;
    if (slot == vk_mesh_count) {
        vk_mesh_entry* grown = realloc(vk_meshes, (size_t)(vk_mesh_count + 64) * sizeof *grown);
        if (!grown) {
            pthread_mutex_unlock(&vk_mesh_lock);
            return 0;
        }
        vk_meshes = grown;
        for (int i = vk_mesh_count; i < vk_mesh_count + 64; i++)
            vk_meshes[i].block = -1;
        vk_mesh_count += 64;
    }
    vk_mesh_entry* e = &vk_meshes[slot];
    if (!vk_block_alloc(bytes, &e->block, &e->offset)) {
        e->block = -1;
        pthread_mutex_unlock(&vk_mesh_lock);
        return 0;
    }
    e->size = bytes;
    memcpy((char*)vk_blocks[e->block].buffer.mapped + e->offset, vertices, bytes);
    pthread_mutex_unlock(&vk_mesh_lock);
    return (uint32_t)slot + 1;
}
typedef struct {
    int block;
    VkDeviceSize offset, size;
} vk_pending_free;
static void vk_free_range(void* context)
{
    vk_pending_free* p = context;
    pthread_mutex_lock(&vk_mesh_lock);
    vk_block_free(&vk_blocks[p->block], p->offset, (p->size + 255) & ~(VkDeviceSize)255);
    pthread_mutex_unlock(&vk_mesh_lock);
    free(p);
}
/* Called by the renderer thread (render.c's retire message, after every frame that could name the range), or inline with the thread off. */
void pc_vk_mesh_destroy(uint32_t mesh)
{
    pthread_mutex_lock(&vk_mesh_lock);
    if (!mesh || (int)mesh > vk_mesh_count || vk_meshes[mesh - 1].block < 0) {
        pthread_mutex_unlock(&vk_mesh_lock);
        return;
    }
    vk_mesh_entry* e = &vk_meshes[mesh - 1];
    /* The range is reused once the frames that may draw it have finished. */
    vk_pending_free* p = malloc(sizeof *p);
    if (p) {
        p->block = e->block, p->offset = e->offset, p->size = e->size;
        vk_on_frame_done(vk_free_range, p);
    }
    e->block = -1;
    pthread_mutex_unlock(&vk_mesh_lock);
}
/* A vertex range's buffer and offset (0: none). */
static int vk_mesh_range(uint32_t mesh, VkBuffer* buffer, VkDeviceSize* offset)
{
    int found = 0;
    pthread_mutex_lock(&vk_mesh_lock);
    if (mesh && (int)mesh <= vk_mesh_count && vk_meshes[mesh - 1].block >= 0) {
        *buffer = vk_blocks[vk_meshes[mesh - 1].block].buffer.buffer;
        *offset = vk_meshes[mesh - 1].offset;
        found = 1;
    }
    pthread_mutex_unlock(&vk_mesh_lock);
    return found;
}
static int vk_mesh_bind(uint32_t mesh)
{
    VkBuffer buffer;
    VkDeviceSize offset;
    if (!vk_mesh_range(mesh, &buffer, &offset))
        return 0;
    vkCmdBindVertexBuffers(vk_cmd(), 0, 1, &buffer, &offset);
    return 1;
}

/* ---- pipelines ---- */

typedef struct {
    float normal_matrix[3][4];
    float projection[4], tint[4], offset[2], clip_z[2];
    int rules[4], override_color[4], override_texture[4];
    int split[2], instance_blend[2], forced[2];
    int objects, zsf3, translucent, perspective, filtering;
    uint32_t window;
    int mask_set;
    float surface;
    int depth_pass, painter, semi_pass, surface_test;
    int uv_count; /* animated materials' table entries (binding 5) */
    int order; /* room lists: the instance's first polygon | sequence shift << 24 */
    float cut_focus[4], cut_scale[4]; /* the editor's cutaway (cutaway_params) */
    float instance_cut[4]; /* render_instance.cut at this draw's t (see-through walls: the region's strength) */
    float room_slack[2]; /* surface_test 4 (pc_native_room_slack) */
    int room_order, layer_slack;
    int emissive; /* emissive texels: the slot map (binding 6) is read */
    int materials; /* material response: the slot map's material planes (material.glsl) */
    float relief_fade[2]; /* the relief fades where the texture is stretched (material.glsl relief_keep) */
    float occl_subject[PC_OCCLUSION_SUBJECTS][4], occl_shape[PC_OCCLUSION_SUBJECTS][4]; /* occlusion_params */
    float occl_params[4], occl_instance[4], occl_tint[4]; /* occlusion_params, occlusion_instance */
    float occl_up[4], occl_feet[4]; /* occlusion_params */
    /* Objects in PS1 order: x, how far behind a room surface (GTE units) a
     * polygon the PS1 painted after it still wins (pc_native_actor_window;
     * 0: off, depth decides). */
    float actor_window[4];
    float cam_rows[3][4]; /* the camera: each row's rotation and translation (the vertex stage views world positions through it) */
    int vertex_snap; /* pc_vertex_snap */
    int detail_pad_[3];
    float detail[4]; /* material detail (material_detail.h pc_material_detail_uniforms): x 1 the detail planes are read, y z the fade, 0 */
    float detail_distance[4]; /* near, far */
    float gain[4]; /* render_gain: the vertex colours' gain */
    int composite_mode;
    float add_gain;
    float half_alpha, sub_strength;
    float occl_style[4]; /* occlusion_draw.style */
    int occl_soft[4]; /* the soft look's pass, the subjects drawn so far (bits), the room's own depth bound */
    /* See-through cut walls (walls_params, vk_draw_region): the pass (0 not such a list; 1 its solid part, 2 the
     * region's nearest depth, 3 the region's blend or dither), the look, the subject count, the instance's faces */
    int see[4];
    float see_params[4], see_a[4][4], see_b[4][4]; /* walls_draw's params, a, b */
    /* Seeing Ashley through walls (hole_params, vk_draw_region): the pass (0 none; 1 the room list, its cut left out;
     * 2 the region list's nearest depth, 3 its blend), the look (PC_SEE_PLAYER_SOFT or _DITHER) */
    int hole[4];
    float hole_axis[4], hole_up[4], hole_params[4], hole_look[4]; /* hole_draw's */
    /* A character's rim light (actor_rim.h): [0] its slot's tag / 255 (pc_actor_rim_slot), 0 none */
    float rim[4];
    float fx[4]; /* [0] a classic blend's pipeline (0 B/2 + F/2, 1 B + F, 2 B - F, 3 B + F/4: native_frag.glsl fx_out) */
    int twin[4]; /* an actor's twin image (render_instance.twin, S2): [0] its id (0 none), [1] [2] its first texel's u, v in the page, [3] its width | height << 16 */
} native_ubo;
_Static_assert(offsetof(native_ubo, projection) == 48 && offsetof(native_ubo, rules) == 96
        && offsetof(native_ubo, split) == 144 && offsetof(native_ubo, objects) == 168
        && offsetof(native_ubo, window) == 188 && offsetof(native_ubo, surface_test) == 212
        && offsetof(native_ubo, uv_count) == 216 && offsetof(native_ubo, cut_focus) == 224 && offsetof(native_ubo, cut_scale) == 240
        && offsetof(native_ubo, instance_cut) == 256 && offsetof(native_ubo, room_slack) == 272
        && offsetof(native_ubo, room_order) == 280 && offsetof(native_ubo, layer_slack) == 284
        && offsetof(native_ubo, emissive) == 288 && offsetof(native_ubo, relief_fade) == 296 && offsetof(native_ubo, occl_subject) == 304
        && offsetof(native_ubo, occl_shape) == 368 && offsetof(native_ubo, occl_params) == 432
        && offsetof(native_ubo, occl_instance) == 448 && offsetof(native_ubo, occl_tint) == 464
        && offsetof(native_ubo, occl_up) == 480 && offsetof(native_ubo, occl_feet) == 496
        && offsetof(native_ubo, actor_window) == 512 && offsetof(native_ubo, cam_rows) == 528 && offsetof(native_ubo, vertex_snap) == 576
        && offsetof(native_ubo, detail) == 592 && offsetof(native_ubo, detail_distance) == 608 && offsetof(native_ubo, gain) == 624 && offsetof(native_ubo, composite_mode) == 640
        && offsetof(native_ubo, occl_style) == 656 && offsetof(native_ubo, occl_soft) == 672 && offsetof(native_ubo, see) == 688
        && offsetof(native_ubo, see_params) == 704 && offsetof(native_ubo, see_a) == 720 && offsetof(native_ubo, see_b) == 784
        && offsetof(native_ubo, hole) == 848 && offsetof(native_ubo, hole_axis) == 864 && offsetof(native_ubo, hole_up) == 880
        && offsetof(native_ubo, hole_params) == 896 && offsetof(native_ubo, hole_look) == 912
        && offsetof(native_ubo, rim) == 928 && offsetof(native_ubo, fx) == 944 && offsetof(native_ubo, twin) == 960 && sizeof(native_ubo) == 976,
    "native_ubo must match native_common.glsl's std140 layout");
/* material_graph.cpp: the node material graphs' values table (absent: none). */
extern const float* pc_material_graph_values(int* count) __attribute__((weak));
/* material_detail.cpp: the detail bindings' table, the draw's switch and uniforms (absent: no detail). */
extern int pc_material_detail_active(void) __attribute__((weak));
extern void pc_material_detail_uniforms(float out[8]) __attribute__((weak));
extern const float* pc_material_detail_table(int* count) __attribute__((weak));
static VkDescriptorSetLayout vk_native_set;
static VkPipelineLayout vk_native_layout;
/* The list pipelines: [0] single-sampled, [1] multisampled at
 * vk_native_ms_samples (MSAA, antialias.h; made when first needed). */
static VkPipeline vk_native_opaque[10], vk_native_depth_only[10], vk_native_blend[10][VK_BLEND_PIPELINES];
/* Occlusion's soft look (vk_draw_soft): colour and albedo over what is there by the source alpha, the target's alpha (the
 * mask bit), normal, shade and material kept. */
static VkPipeline vk_native_soft[10];
/* The translucent layer (vk_hw.h vk_layer; vk_draw_region): single-sampled whatever the set's samples (its surfaces
 * are read as the set's), the nearest fragment's depth, then its G-buffer whole (colour .a its opacity). */
static VkPipeline vk_native_layer[10], vk_native_layer_depth[10];
static int vk_native_ready = -1;
static int vk_native_pipelines(int set, int samples)
{
    VkShaderModule vs = VK_SHADER(native_vert),
                   gs = VK_SHADER(native_geom),
                   fs = samples > 1 ? VK_SHADER(native_ms_frag) /* surfaces multisampled */
                            : VK_SHADER(native_frag);
    static const VkVertexInputBindingDescription binding = { 0, sizeof(mesh_vertex), VK_VERTEX_INPUT_RATE_VERTEX };
    static const VkVertexInputAttributeDescription attributes[10] = {
        { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(mesh_vertex, position) },
        { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(mesh_vertex, normal) },
        { 2, 0, VK_FORMAT_R8G8B8A8_UINT, offsetof(mesh_vertex, r) },
        { 3, 0, VK_FORMAT_R8G8B8A8_UINT, offsetof(mesh_vertex, u) },
        { 4, 0, VK_FORMAT_R16G16_UINT, offsetof(mesh_vertex, tpage) },
        { 5, 0, VK_FORMAT_R8_UINT, offsetof(mesh_vertex, bias) },
        { 6, 0, VK_FORMAT_R8_UINT, offsetof(mesh_vertex, uv_effect) },
        { 7, 0, VK_FORMAT_R16_UINT, offsetof(mesh_vertex, emissive_scope) },
        { 8, 0, VK_FORMAT_R16_UINT, offsetof(mesh_vertex, variant) },
        { 9, 0, VK_FORMAT_R16_UINT, offsetof(mesh_vertex, image) },
    };
    const VkFormat formats[6] = { vk_hw_color_format(), VK_TARGET_FORMAT, VK_TARGET_FORMAT, VK_SHADE_FORMAT,
        VK_MATERIAL_FORMAT, vk_hw_color_format() };
    vk_pipeline_desc d = { .vertex = vs,
        .geometry = gs,
        .fragment = fs,
        .layout = vk_native_layout,
        .topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY,
        .binding = &binding,
        .attributes = attributes,
        .attribute_count = 10,
        .color_count = 6,
        .color_formats = formats,
        .depth_format = vk.depth_format,
        .write_masks = { 15, 15, 15, 15, 15, 15 }, /* (5: the effects record, vk_hw.h vk_target fx: a surface, none over it) */
        .blend = -1,
        .samples = samples };
    vk_native_opaque[set] = vk_pipeline(&d);
    d.samples = 1;
    vk_native_layer[set] = vk_pipeline(&d);
    d.samples = samples;
    memset(d.write_masks, 0, sizeof d.write_masks);
    vk_native_depth_only[set] = vk_pipeline(&d);
    d.samples = 1;
    vk_native_layer_depth[set] = vk_pipeline(&d);
    d.samples = samples;
    d.write_masks[0] = 15;
    d.write_masks[2] = 7;
    d.write_masks[5] = 15; /* the light the blends leave in the colour (native_frag.glsl fx_out), blended as the colour is */
    d.blend = 7;
    vk_native_soft[set] = vk_pipeline(&d);
    d.write_masks[2] = 0;
    for (int m = 0; m < VK_BLEND_PIPELINES; m++) {
        d.blend = vk_blend_code(m);
        d.sample_shading = m >= VK_BLEND_LINEAR; /* (the blend's texels as the shader wrote them per sample: the look this blend always had) */
        vk_native_blend[set][m] = vk_pipeline(&d);
    }
    vkDestroyShaderModule(vk.device, vs, NULL);
    vkDestroyShaderModule(vk.device, gs, NULL);
    vkDestroyShaderModule(vk.device, fs, NULL);
    for (int m = 0; m < VK_BLEND_PIPELINES; m++)
        if (!vk_native_blend[set][m])
            return 0;
    return vk_native_opaque[set] && vk_native_depth_only[set] && vk_native_soft[set] && vk_native_layer[set]
        && vk_native_layer_depth[set];
}
static int vk_native_init(void)
{
    if (vk_native_ready >= 0)
        return vk_native_ready;
    vk_native_ready = 0;
    /* 7: the node material graphs' values table (material_graph.cpp; read only by a generated include).
     * 8, 9: the room list's order key and its own depth (pc_native_actor_window).
     * 10: the material variants' atlas (materials by object: emissive.cpp variants, vk_hw.c).
     * 11, 12: material detail's bindings table and its tile atlas (material_detail.glsl).
     * 13: the list's resolved pages and palettes (gpu_hw.c tex_list_pure; native_frag.glsl tex_table).
     * 14: the images' key cells, the actors' twins' and the rooms' pages' (image_cells.h; emissive.glsl plane_cell). */
    VkDescriptorType types[15] = { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER };
    vk_native_set = vk_push_layout(types, 15);
    VkPipelineLayoutCreateInfo layout = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &vk_native_set };
    if (!vk_check(vkCreatePipelineLayout(vk.device, &layout, NULL, &vk_native_layout), "vkCreatePipelineLayout"))
        return 0;
    return vk_native_ready = 1;
}
/* Hold each format and sample count's pipelines across live switches: the
 * command buffers in flight can still reference them. */
static int vk_native_set_for(int samples)
{
    int format = vk_hw_color_format() == VK_TARGET_FORMAT ? 0 : 5;
    int set = format + (samples <= 1 ? 0 : samples == 2 ? 1 : samples == 4 ? 2 : samples == 8 ? 3 : 4);
    static int ready[10];
    if (!ready[set]) {
        ready[set] = vk_native_pipelines(set, samples) ? 1 : -1;
        if (ready[set] < 0)
            fprintf(stderr, "[vk] native list pipelines unavailable\n");
    }
    return ready[set] > 0 ? set : -1;
}

void pc_vk_native_prewarm(int samples)
{
    if (!vk_native_init())
        return;
    vk_native_set_for(1);
    if (samples >= 2)
        vk_native_set_for(samples);
}

/* ---- drawing ---- */

typedef struct {
    native_ubo ubo; /* the list's and the pass's state; instances fill the rest */
    VkImageView surface_depth, surface_before;
    VkImageView room_key, room_only; /* the room list's order key and depth (bindings 8, 9) */
    VkDeviceSize ubo_alignment, ssbo_alignment;
    vk_slice uv_effects; /* the list's animated materials (uv_effect_table) */
    vk_slice graph_values; /* the node material graphs' values (pc_material_graph_values) */
    int graph_count;
    vk_slice detail_table; /* material detail's bindings (pc_material_detail_table; binding 11) */
    int detail_count;
    vk_slice tex_table; /* the list's resolved pages and palettes (render_target tex_table; binding 13) */
    int tex_table_words;
} vk_draw_state;

/* Model -> world for each palette entry into a storage slice (the vertex stage views it through the camera, so coincident
 * vertices of different groups transform alike); the room's normal matrix from entry 0 (camera x world, as upload_palette). */
static int vk_palette(vk_draw_state* s, const render_camera* cam, const render_transform* palette, int bones, int room,
    vk_slice* out)
{
    *out = vk_arena((VkDeviceSize)bones * 4 * 16, s->ssbo_alignment);
    if (!out->data)
        return 0;
    float* dst = out->data;
    for (int b = 0; b < bones; b++) {
        const render_transform* w = &palette[b];
        for (int c = 0; c < 3; c++) {
            for (int a = 0; a < 3; a++) {
                double r = w->rotation[a][c];
                if (pc_hwc_native_draw_settings()->vertex_snap) { /* the PS1's: one camera-composed matrix per bone (the camera stage is then the identity) */
                    r = 0;
                    for (int k = 0; k < 3; k++)
                        r += (double)cam->rotation[a][k] * w->rotation[k][c];
                }
                dst[b * 16 + c * 4 + a] = (float)r; /* column c */
            }
            dst[b * 16 + c * 4 + 3] = 0;
        }
        for (int a = 0; a < 3; a++) {
            double t = w->translation[a];
            if (pc_hwc_native_draw_settings()->vertex_snap) {
                t = cam->translation[a];
                for (int k = 0; k < 3; k++)
                    t += (double)cam->rotation[a][k] * w->translation[k];
            }
            dst[b * 16 + 12 + a] = (float)t;
        }
        dst[b * 16 + 15] = 0;
    }
    if (room && bones > 0) {
        double r0[3][3];
        for (int a = 0; a < 3; a++)
            for (int c = 0; c < 3; c++) {
                r0[a][c] = 0;
                for (int k = 0; k < 3; k++)
                    r0[a][c] += (double)cam->rotation[a][k] * palette[0].rotation[k][c];
            }
        /* Normals: the inverse transpose (the cofactor matrix). */
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 3; b++) {
                int a1 = (a + 1) % 3, a2 = (a + 2) % 3, b1 = (b + 1) % 3, b2 = (b + 2) % 3;
                s->ubo.normal_matrix[b][a] = (float)(r0[a1][b1] * r0[a2][b2] - r0[a1][b2] * r0[a2][b1]);
            }
    }
    return 1;
}
/* Uniforms, palette and vertex buffer for one instance, pushed (as
 * use_instance); returns its mesh. */
static mesh_slot* vk_use_instance(vk_draw_state* s, const draw_list* list, const list_instance* in,
    const render_target* target, const render_camera* cam, int pass, int* interpolated)
{
    mesh_slot* mesh = lookup(in->mesh);
    if (!mesh)
        return NULL;
    render_transform palette[RENDER_MAX_BONES];
    if (instance_palette(list, in, target->t, palette) && pass == 0)
        ++*interpolated;
    vk_slice bones;
    /* Material detail on a skinned model with a bind pose: each bone's rest origin follows the palette in the same slice (one vec4 a
     * bone; u->detail[3] is where it starts), so the vertex stage can give the fragment stage one object frame across bone seams. */
    const float(*rest_pose)[3] = mesh->rest; /* (one load: render_mesh_rest swaps it; the old array stays until this frame is done) */
    int rest_bones = s->ubo.detail[0] != 0.0f && rest_pose && in->bones > 0 ? (mesh->rest_bones < in->bones ? mesh->rest_bones : in->bones) : 0;
    if (!vk_palette(s, cam, palette, in->bones, !list->rules.objects, &bones))
        return NULL;
    native_ubo* u = &s->ubo;
    u->detail[3] = 0;
    /* A room group the room's data moves, while it moves or stands away from where the room was captured
     * (render_instance.rigid_moving): its pixels are marked moving, so the surface pass takes their previous place from
     * the mover's motion, as for characters (vk_rt.inc vrt_movers), and nothing baked from the captured room is applied. */
    u->surface = surface_material(list->rules.objects || in->rigid_moving);
    if (rest_bones) {
        vk_slice grown = vk_arena((VkDeviceSize)in->bones * 80, s->ssbo_alignment);
        if (!grown.data)
            return NULL;
        memcpy(grown.data, bones.data, (size_t)in->bones * 64);
        float* rest = (float*)((char*)grown.data + (size_t)in->bones * 64);
        memset(rest, 0, (size_t)in->bones * 16);
        for (int b = 0; b < rest_bones; b++)
            rest[b * 4] = rest_pose[b][0], rest[b * 4 + 1] = rest_pose[b][1], rest[b * 4 + 2] = rest_pose[b][2];
        bones = grown;
        u->detail[3] = (float)(in->bones * 4);
    }
    u->rules[0] = list->rules.near_bucket, u->rules[1] = list->rules.far_bucket;
    u->rules[2] = list->rules.lod_bucket, u->rules[3] = in->bias;
    u->split[0] = list->rules.subdivision, u->split[1] = in->subdivision_level;
    u->override_color[0] = in->color[0], u->override_color[1] = in->color[1], u->override_color[2] = in->color[2];
    u->override_color[3] = in->override & RENDER_OVERRIDE_COLOR ? 1 : 0;
    u->override_texture[0] = in->tpage, u->override_texture[1] = in->clut;
    u->override_texture[2] = in->override & RENDER_OVERRIDE_TEXTURE ? 1 : 0, u->override_texture[3] = 0;
    u->twin[0] = in->twin, u->twin[1] = in->twin_place[0], u->twin[2] = in->twin_place[1];
    u->twin[3] = (in->twin_place[2] & 0xffff) | in->twin_place[3] << 16;
    u->instance_blend[0] = in->blend != 0;
    u->instance_blend[1] = in->blend ? ((in->blend - 1) & 3) << 5 : 0;
    u->instance_cut[0] = instance_cut(in, target->t);
    /* See-through walls: the opacity the whole piece fades to (gameplay_walls_see_whole; 1 the window alone). */
    u->instance_cut[1] = !list->rules.see_through ? 1.0f
        : pc_gameplay_walls_see_whole < 0                     ? 0.0f
        : pc_gameplay_walls_see_whole > 1                     ? 1.0f
                                                              : pc_gameplay_walls_see_whole;
    u->see[3] = in->see_faces;
    memset(u->rim, 0, sizeof u->rim);
    if (in->rim[3] > 0) { /* the rim's slot, its offset through this camera (view = rotation x world) */
        float view[3];
        for (int a = 0; a < 3; a++)
            view[a] = cam->rotation[a][0] * in->rim_offset[0] + cam->rotation[a][1] * in->rim_offset[1]
                + cam->rotation[a][2] * in->rim_offset[2];
        u->rim[0] = (float)pc_actor_rim_slot(in->rim, in->rim_offset, view) / 255.0f;
    }
    occlusion_instance(list, in, u->painter || u->occl_soft[0], u->occl_instance, u->occl_tint);
    mesh_vertex* morphed = morph_vertices(in, mesh, target);
    vk_slice morph = { 0 };
    if (morphed) {
        size_t bytes = (size_t)mesh->polygons * 4 * sizeof *morphed;
        morph = vk_arena(bytes, 16);
        if (morph.data)
            memcpy(morph.data, morphed, bytes);
        free(morphed);
    }
    if (morph.data)
        vkCmdBindVertexBuffers(vk_cmd(), 0, 1, &morph.buffer, &morph.offset);
    else if (!vk_mesh_bind(mesh->vbo))
        return NULL;
    vk_slice ubo = vk_arena(sizeof *u, s->ubo_alignment);
    if (!ubo.data)
        return NULL;
    memcpy(ubo.data, u, sizeof *u);
    vk_descriptors d = { 0 };
    vk_descriptors_buffer(&d, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, ubo.buffer, ubo.offset, sizeof *u);
    vk_descriptors_buffer(&d, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, bones.buffer, bones.offset,
        (VkDeviceSize)in->bones * (rest_bones ? 80 : 64));
    vk_descriptors_image(&d, 2, vk_hw.vram.view, vk.nearest);
    vk_descriptors_image(&d, 3, s->surface_depth, vk.nearest);
    vk_descriptors_image(&d, 4, s->surface_before, vk.nearest);
    vk_descriptors_buffer(&d, 5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, s->uv_effects.buffer, s->uv_effects.offset,
        (VkDeviceSize)(s->ubo.uv_count > 0 ? s->ubo.uv_count : 1) * sizeof(uv_effect_gpu));
    vk_descriptors_image(&d, 6, vk_hw.emissive.view, vk.nearest);
    vk_descriptors_buffer(&d, 7, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, s->graph_values.buffer, s->graph_values.offset,
        (VkDeviceSize)s->graph_count * 16);
    vk_descriptors_image(&d, 8, s->room_key, vk.nearest);
    vk_descriptors_image(&d, 9, s->room_only, vk.nearest);
    vk_descriptors_image(&d, 10, vk_hw.variants.image ? vk_hw.variants.view : vk_hw.emissive.view, vk.nearest);
    vk_descriptors_buffer(&d, 11, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, s->detail_table.buffer, s->detail_table.offset,
        (VkDeviceSize)s->detail_count * 32);
    vk_descriptors_image(&d, 12, vk_hw.detail_tiles.image ? vk_hw.detail_tiles.view : vk_hw.emissive.view, vk.nearest);
    vk_descriptors_buffer(&d, 13, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, s->tex_table.buffer, s->tex_table.offset, (VkDeviceSize)s->tex_table_words * 4);
    vk_descriptors_image(&d, 14, vk_hw.image_cells.image ? vk_hw.image_cells.view : vk_hw.emissive.view, vk.nearest);
    vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_native_layout);
    return mesh;
}
/* Where each polygon of an instance lands in the drawing area (game pixels x, y, w, h, with a margin, inside the target's clip), as the
 * geometry shader places it: the composite blend keeps the surface behind a polygon, and has to keep only that much. w or h 0: nothing of it
 * is seen. A polygon with a vertex at or behind the eye (the shader clips it): the whole clip. NULL when there is no room for the list. */
static int (*vk_polygon_bounds(const vk_draw_state* s, const draw_list* list, const list_instance* in, const mesh_slot* mesh,
    const render_target* target, const render_camera* cam))[4]
{
    static int (*bounds)[4];
    static int capacity;
    if (!mesh->cpu || mesh->polygons <= 0)
        return NULL;
    if (mesh->polygons > capacity) {
        int (*grown)[4] = realloc(bounds, (size_t)mesh->polygons * sizeof *grown);
        if (!grown)
            return NULL;
        bounds = grown, capacity = mesh->polygons;
    }
    render_transform palette[RENDER_MAX_BONES];
    instance_palette(list, in, target->t, palette);
    mesh_vertex* morphed = morph_vertices(in, mesh, target);
    mesh_vertex* own = morphed ? NULL : mesh_vertices(mesh->cpu, mesh->polygons, NULL, NULL);
    const mesh_vertex* v = morphed ? morphed : own;
    if (!v) {
        free(morphed);
        return NULL;
    }
    const int snap = pc_hwc_native_draw_settings()->vertex_snap;
    const float hx = s->ubo.projection[0], h = s->ubo.projection[1], aspect = hx / h;
    const int* clip = target->clip;
    for (int i = 0; i < mesh->polygons; i++) {
        const mesh_vertex* q = &v[i * 4];
        const int sprite = (q[0].flags & RENDER_POLY_SPRITE) != 0, ribbon = (q[0].flags & RENDER_POLY_RIBBON) != 0;
        float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f };
        int known = 1;
        /* (a ribbon's corners are about its first two vertices, its segment's samples: within their widths of them) */
        const float reach = ribbon ? fmaxf(fabsf(q[0].normal[2]), fabsf(q[1].normal[2])) + 1.0f : 0.0f;
        for (int k = 0; k < (ribbon ? 2 : 4) && known; k++) {
            /* the view position of the corner the shader reads (a sprite reads its first vertex's for all four) */
            const mesh_vertex* at = sprite ? &q[0] : &q[k];
            const render_transform* x = &palette[at->bone < in->bones ? at->bone : 0];
            float view[3];
            for (int a = 0; a < 3; a++) {
                float w[3];
                for (int b = 0; b < 3; b++)
                    w[b] = x->rotation[b][0] * at->position[0] + x->rotation[b][1] * at->position[1]
                         + x->rotation[b][2] * at->position[2] + x->translation[b];
                view[a] = cam->rotation[a][0] * w[0] + cam->rotation[a][1] * w[1] + cam->rotation[a][2] * w[2] + cam->translation[a];
                if (snap)
                    view[a] = floorf(view[a]);
            }
            if (!(view[2] >= 1.0f)) {
                known = 0;
                break;
            }
            float sx = s->ubo.offset[0] + hx * view[0] / view[2], sy = s->ubo.offset[1] + h * view[1] / view[2];
            if (snap)
                sx = floorf(sx), sy = floorf(sy);
            float dx = 0, dy = 0;
            if (sprite) {
                float scale = q[k].normal[2] > 0.0f ? q[k].normal[2] / view[2] : 1.0f;
                dx = q[k].normal[0] * scale * aspect, dy = q[k].normal[1] * scale;
            } else if (ribbon) {
                dx = q[k].normal[0] * aspect, dy = q[k].normal[1];
            }
            lo[0] = fminf(lo[0], sx + dx - reach * aspect), lo[1] = fminf(lo[1], sy + dy - reach);
            hi[0] = fmaxf(hi[0], sx + dx + reach * aspect), hi[1] = fmaxf(hi[1], sy + dy + reach);
        }
        int* r = bounds[i];
        if (!known || !(lo[0] > -1e6f && hi[0] < 1e6f && lo[1] > -1e6f && hi[1] < 1e6f)) {
            memcpy(r, clip, 4 * sizeof *r);
            continue;
        }
        int x0 = (int)floorf(lo[0]) + target->ox - 2, y0 = (int)floorf(lo[1]) + target->oy - 2;
        int x1 = (int)ceilf(hi[0]) + target->ox + 2, y1 = (int)ceilf(hi[1]) + target->oy + 2;
        x0 = x0 < clip[0] ? clip[0] : x0, y0 = y0 < clip[1] ? clip[1] : y0;
        x1 = x1 > clip[0] + clip[2] ? clip[0] + clip[2] : x1, y1 = y1 > clip[1] + clip[3] ? clip[1] + clip[3] : y1;
        r[0] = x0, r[1] = y0, r[2] = x1 > x0 ? x1 - x0 : 0, r[3] = y1 > y0 ? y1 - y0 : 0;
    }
    free(morphed);
    free(own);
    return bounds;
}
/* The key cells' areas of every image a list's instances read (image_cells.h), made or moved for a new place before the list draws: an area is
 * filled by a copy, which ends the rendering scope, so it may not happen between two draws of one. (A mesh the game gives a further room image
 * while the list draws has that image's from the next picture on.) */
static void vk_list_cells(const draw_list* list)
{
    unsigned images = 0;
    for (int i = 0; i < list->count; i++) {
        const list_instance* in = &list->instances[i];
        const mesh_slot* mesh = lookup(in->mesh);
        if (!mesh)
            continue;
        if (in->twin)
            pc_image_cells_draw(in->twin, in->twin_page, in->twin_place);
        images |= __atomic_load_n(&mesh->room_images, __ATOMIC_ACQUIRE);
    }
    for (unsigned k = 0; k < ROOM_IMAGES; k++)
        if (images >> k & 1) { /* (the room images its polygons read their keys by: each the whole 4-bit page, place zero) */
            static const int16_t page[4] = { 0, 0, 256, 256 };
            pc_image_cells_draw(ROOM_IMAGE_FIRST + k, room_image_page(k), page);
        }
}
/* The uniforms shared by list and translucent draws (as begin_draw). */
static const render_camera* vk_begin_draw(vk_draw_state* s, const draw_list* list, const render_target* target)
{
    vk_list_cells(list);
    memset(s, 0, sizeof *s);
    s->ubo_alignment = vk.properties.limits.minUniformBufferOffsetAlignment;
    s->ssbo_alignment = vk.properties.limits.minStorageBufferOffsetAlignment;
    native_ubo* u = &s->ubo;
    const pc_native_draw_settings* settings = pc_hwc_native_draw_settings();
    u->normal_matrix[0][0] = u->normal_matrix[1][1] = u->normal_matrix[2][2] = 1;
    u->perspective = target->perspective;
    u->filtering = target->filtering;
    u->emissive = pc_hw_emissive(NULL);
    u->materials = pc_material_active();
    u->relief_fade[0] = fmaxf(0, settings->relief_aniso), u->relief_fade[1] = fmaxf(0, settings->relief_footprint);
    u->window = target->window;
    u->mask_set = target->mask_set;
    const render_camera* cam = list_projection(list, target, u->projection);
    for (int a = 0; a < 3; a++) {
        for (int b = 0; b < 3; b++)
            u->cam_rows[a][b] = settings->vertex_snap ? (float)(a == b) : cam->rotation[a][b];
        u->cam_rows[a][3] = settings->vertex_snap ? 0.0f : cam->translation[a];
    }
    u->vertex_snap = settings->vertex_snap;
    u->offset[0] = cam->ofx, u->offset[1] = cam->ofy;
    for (int i = 0; i < 4; i++)
        u->tint[i] = (float)list->tint[i], u->gain[i] = list_gain[i];
    u->clip_z[0] = 1.0f, u->clip_z[1] = 65536.0f;
    u->objects = list->rules.objects != 0;
    u->zsf3 = list->rules.zsf3;
    u->surface = surface_material(list->rules.objects);
    cutaway_params(list, cam, u->cut_focus, u->cut_scale);
    occlusion_draw occl;
    occlusion_params(list, cam, target->t, &occl);
    memcpy(u->occl_subject, occl.subject, sizeof u->occl_subject);
    memcpy(u->occl_shape, occl.shape, sizeof u->occl_shape);
    memcpy(u->occl_params, occl.params, sizeof u->occl_params);
    memcpy(u->occl_up, occl.up, sizeof u->occl_up);
    memcpy(u->occl_feet, occl.feet, sizeof u->occl_feet);
    memcpy(u->occl_style, occl.style, sizeof u->occl_style);
    u->occl_soft[1] = (int)occlusion_drawn;
    /* Seeing Ashley through walls: the room list cuts (pass 1); its region list's passes set theirs (vk_draw_region). */
    hole_draw hole;
    if (hole_params(list, cam, target->t, &hole)) {
        u->hole[0] = list->rules.hole == 1;
        u->hole[1] = pc_see_player_style == PC_SEE_PLAYER_DITHER ? PC_SEE_PLAYER_DITHER : PC_SEE_PLAYER_SOFT;
        u->hole[2] = (int)lrintf(pc_see_player_behind);
        memcpy(u->hole_axis, hole.axis, sizeof u->hole_axis), memcpy(u->hole_up, hole.up, sizeof u->hole_up);
        memcpy(u->hole_params, hole.params, sizeof u->hole_params), memcpy(u->hole_look, hole.look, sizeof u->hole_look);
    }
    /* Animated materials: the table for this draw's blend t. */
    uv_effect_gpu table[RENDER_MAX_UV_EFFECTS + 1];
    int entries = uv_effect_table(list, target->t, target->interp_effects, table);
    if (table[0].offset[0] && !(target->window & (1u << 27))) /* (actor atlas motion of a list not on the resources, gpu_hw.c WINDOW_RESOURCE: it reads the VRAM image) */
        ++render_atlas_motion_lists;
    s->uv_effects = vk_arena((VkDeviceSize)entries * sizeof *table, s->ssbo_alignment);
    if (s->uv_effects.data)
        memcpy(s->uv_effects.data, table, (size_t)entries * sizeof *table);
    u->uv_count = s->uv_effects.data ? entries : 0;
    /* The list's resolved pages and palettes (binding 13): a draw given none reads a table of nothing (layer 0, no palette). */
    static const uint32_t no_table[VK_TEX_TABLE_HEAD + 1]; /* (no palettes, no images) */
    const uint32_t* tex_words = target->tex_table ? target->tex_table : no_table;
    s->tex_table_words = target->tex_table ? target->tex_table_words : VK_TEX_TABLE_HEAD + 1;
    s->tex_table = vk_arena((VkDeviceSize)s->tex_table_words * 4, s->ssbo_alignment);
    if (s->tex_table.data)
        memcpy(s->tex_table.data, tex_words, (size_t)s->tex_table_words * 4);
    else
        s->tex_table = s->uv_effects, s->tex_table_words = 1; /* (the arena out of room) */
    /* The node material graphs' values: knobs and parameters edited live, the game time (binding 7). */
    int graph_count = 1;
    const float* graph_values = pc_material_graph_values ? pc_material_graph_values(&graph_count) : NULL;
    static const float graph_none[4];
    if (!graph_values || graph_count < 1)
        graph_values = graph_none, graph_count = 1;
    s->graph_values = vk_arena((VkDeviceSize)graph_count * 16, s->ssbo_alignment);
    if (s->graph_values.data)
        memcpy(s->graph_values.data, graph_values, (size_t)graph_count * 16), s->graph_count = graph_count;
    else
        s->graph_values = s->uv_effects, s->graph_count = 1; /* (the arena out of room: as binding 5) */
    /* Material detail: the table and the switch, only where there is detail to show (else the draw reads nothing new). */
    s->detail_table = s->graph_values, s->detail_count = 1; /* (a dummy: the shader reads it only when u.detail.x is set) */
    if (pc_material_detail_active && pc_material_detail_active() && pc_material_detail_table && vk_hw.detail_tiles.image) {
        int count = 0;
        const float* table = pc_material_detail_table(&count);
        vk_slice slice = count > 0 ? vk_arena((VkDeviceSize)count * 32, s->ssbo_alignment) : (vk_slice){ 0 };
        if (slice.data) {
            memcpy(slice.data, table, (size_t)count * 32);
            s->detail_table = slice, s->detail_count = count;
            float uniforms[8];
            pc_material_detail_uniforms(uniforms);
            memcpy(u->detail, uniforms, sizeof u->detail), memcpy(u->detail_distance, uniforms + 4, sizeof u->detail_distance);
        }
    }
    u->room_slack[0] = settings->room_slack[0], u->room_slack[1] = settings->room_slack[1];
    u->layer_slack = layer_slack(list);
    s->surface_depth = vk_hw.dummy_depth.view;
    s->surface_before = vk_hw.dummy_depth.view;
    s->room_key = s->room_only = vk_hw.dummy_depth.view;
    return cam;
}
static void vk_depth_state(int test, VkCompareOp op, int write)
{
    VkCommandBuffer cmd = vk_cmd();
    vkCmdSetDepthTestEnable(cmd, test ? VK_TRUE : VK_FALSE);
    vkCmdSetDepthCompareOp(cmd, op);
    vkCmdSetDepthWriteEnable(cmd, write ? VK_TRUE : VK_FALSE);
}
static void vk_draw_instances(vk_draw_state* s, const draw_list* list, const render_target* target,
    const render_camera* cam, int pass, int* interpolated)
{
    VkCommandBuffer cmd = vk_cmd();
    int painter = list->order_used > 0 && list->rules.objects && target->surface_before;
    s->ubo.painter = painter;
    if (!painter) {
        int base = 0, shift = order_shift(list);
        for (int i = 0; i < list->count; i++) {
            if (list->instances[i].blend)
                continue; /* wholly semi-transparent: drawn at translucent markers */
            s->ubo.order = base | shift << 24;
            mesh_slot* mesh = vk_use_instance(s, list, &list->instances[i], target, cam, pass, interpolated);
            if (mesh) {
                vkCmdDraw(cmd, (uint32_t)mesh->polygons * 4, 1, 0, 0);
                base += mesh->polygons;
            }
        }
    } else {
        /* PS1 order: each polygon paints over the ones before it; only the
         * surfaces from before the list hide it. */
        vk_slice indices = vk_arena((VkDeviceSize)list->order_used * 4 * sizeof(uint32_t), 16);
        if (!indices.data)
            return;
        uint32_t* index = indices.data;
        for (int k = 0; k < list->order_used; k++)
            for (int c = 0; c < 4; c++)
                index[k * 4 + c] = (list->order[k] & 0xffff) * 4 + (unsigned)c;
        vkCmdBindIndexBuffer(cmd, indices.buffer, indices.offset, VK_INDEX_TYPE_UINT32);
        vk_depth_state(1, VK_COMPARE_OP_ALWAYS, 1);
        int current = -1;
        mesh_slot* mesh = NULL;
        for (int k = 0; k < list->order_used;) {
            int instance = (int)(list->order[k] >> 16), run = k;
            while (run < list->order_used && (int)(list->order[run] >> 16) == instance)
                ++run;
            if (instance < list->count && !list->instances[instance].blend) {
                if (instance != current) {
                    mesh = vk_use_instance(s, list, &list->instances[instance], target, cam, pass, interpolated);
                    current = instance;
                }
                int valid = mesh != NULL;
                for (int q = k; valid && q < run; q++)
                    valid = (int)(list->order[q] & 0xffff) < mesh->polygons;
                if (valid)
                    vkCmdDrawIndexed(cmd, (uint32_t)(run - k) * 4, 1, (uint32_t)k * 4, 0, 0);
            }
            k = run;
        }
        vk_depth_state(1, pass == 0 ? VK_COMPARE_OP_LESS : VK_COMPARE_OP_ALWAYS, 1);
    }
    if (target->count_stats && pass == 0)
        for (int i = 0; i < list->count; i++) {
            mesh_slot* mesh = lookup(list->instances[i].mesh);
            if (!mesh)
                continue;
            if (list->rules.objects) {
                counting.object_instances++;
                counting.object_triangles += mesh->triangles;
            } else if (list->rules.layered) {
                counting.layered_instances++;
            } else {
                counting.instances++;
                counting.native_triangles += mesh->triangles;
            }
        }
}
/* The pipeline set whose room key and
 * room depth (VK_TOKEN_ROOM_KEY / ROOM_ONLY or their twins) the last room
 * list wrote; -1: none (a room list drawn by depth alone since). */
static int vk_room_keyed = -1;
/* A room list drawn in PS1 order just now kept its own depth (VK_TOKEN_ROOM_ONLY or its twin); told once. */
static int vk_room_kept;
int pc_vk_room_depth_kept(void)
{
    int kept = vk_room_kept;
    vk_room_kept = 0;
    return kept;
}
/* A room list in PS1 order (render.c draw_room_ordered): A, the nearest
 * surface into the native surfaces' depth; B, colour and G-buffer with the
 * order key as depth among the fragments on it (kept: VK_TOKEN_ROOM_KEY);
 * C, the real depth (kept: VK_TOKEN_ROOM_ONLY). Object lists read both
 * (pc_native_actor_window). */
static int vk_draw_room_ordered(draw_list* list, const render_target* target)
{
    vk_room_keyed = -1;
    vk_draw_state s;
    const render_camera* cam = vk_begin_draw(&s, list, target);
    uv_trace_record(list, target->t);
    int samples = vk_hw_token_samples(target->fbo);
    int set = vk_native_set_for(samples);
    const vk_attachments* surfaces = vk_hw_attachments(target->object_fbo);
    const vk_attachments* frame = vk_hw_attachments(target->fbo);
    const vk_image* surface = vk_hw_depth(target->surface_depth);
    if (set < 0 || !surfaces || !frame || !surface)
        return -1;
    if (samples > 1) /* multisampled surfaces: unused bindings take a multisampled image too */
        s.surface_depth = s.surface_before = s.room_key = s.room_only = vk_hw.ms_room.view;
    int sx = target->scale_x, sy = target->scale_y;
    int x0 = target->clip[0] * sx, y0 = target->clip[1] * sy;
    int x1 = (target->clip[0] + target->clip[2]) * sx, y1 = (target->clip[1] + target->clip[3]) * sy;
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > vk_hw.width ? vk_hw.width : x1, y1 = y1 > vk_hw.height ? vk_hw.height : y1;
    VkClearAttachment clear = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, { .depthStencil = { 1.0f, 0 } } };
    VkClearRect rect = { { { x0, y0 }, { (uint32_t)(x1 > x0 ? x1 - x0 : 0), (uint32_t)(y1 > y0 ? y1 - y0 : 0) } }, 0, 1 };
    int interpolated = 0;
    /* A */
    vk_begin_rendering(surfaces);
    if (!vk_hw_viewport_scissor(target->clip))
        return list->count;
    VkCommandBuffer cmd = vk_cmd();
    if (x1 > x0 && y1 > y0)
        vkCmdClearAttachments(cmd, 1, &clear, 1, &rect);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_native_depth_only[set]);
    vk_depth_state(1, VK_COMPARE_OP_LESS, 1);
    vk_draw_instances(&s, list, target, cam, 0, &interpolated);
    /* B */
    vk_begin_rendering(frame);
    vk_hw_viewport_scissor(target->clip);
    cmd = vk_cmd();
    if (x1 > x0 && y1 > y0)
        vkCmdClearAttachments(cmd, 1, &clear, 1, &rect);
    s.surface_depth = surface->view;
    s.ubo.surface_test = 4;
    s.ubo.room_order = 1;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_native_opaque[set]);
    vk_depth_state(1, VK_COMPARE_OP_LESS, 1);
    vk_draw_instances(&s, list, target, cam, 1, &interpolated);
    /* The winning polygons' order keys, for the object lists after it. */
    pc_vk_hw_copy_depth(target->fbo, samples > 1 ? VK_TOKEN_MS_ROOM_KEY : VK_TOKEN_ROOM_KEY, x0, y0, x1, y1);
    /* C */
    vk_begin_rendering(frame);
    vk_hw_viewport_scissor(target->clip);
    cmd = vk_cmd();
    s.ubo.surface_test = 0;
    s.ubo.room_order = 0;
    s.ubo.depth_pass = 1;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_native_depth_only[set]);
    vk_depth_state(1, VK_COMPARE_OP_ALWAYS, 1);
    vk_draw_instances(&s, list, target, cam, 1, &interpolated);
    /* The room's own depth: where an object list's surfaces before it are
     * still the room's. */
    pc_vk_hw_copy_depth(target->fbo, samples > 1 ? VK_TOKEN_MS_ROOM_ONLY : VK_TOKEN_ROOM_ONLY, x0, y0, x1, y1);
    vk_room_keyed = set;
    vk_room_kept = 1;
    if (target->count_stats)
        counting.lists++;
    else
        counting.interpolated_instances += interpolated;
    return list->count;
}
/* Occlusion's soft look in an object list (after its own passes): the fragments that blend (a subject's hidden ones, a
 * prop's faded ones: native_frag.glsl occl_soft) into the colour and albedo, the nearest per pixel once. A: their depth
 * alone into vk_hw.soft_depth (cleared over the drawing area); B: the same fragments where that depth is theirs,
 * blended (vk_native_soft). Hidden is tested against the surfaces before the list (surface_before) and those after it
 * (surface_depth), so what the list itself drew is never seen through. The PS1's order holds: what is drawn later
 * (translucent polygons, effects, nearer lists) blends over or covers it as it would the surface beneath. */
static void vk_draw_soft(vk_draw_state* s, const draw_list* list, const render_target* target, const render_camera* cam,
    int set, int* interpolated)
{
    const vk_attachments* a = vk_hw_soft_attachments(target->object_fbo);
    const vk_image* after = vk_hw_depth(target->surface_depth);
    const vk_image* before = vk_hw_depth(target->surface_before);
    if (!a || !after || !before)
        return;
    vk_begin_rendering(a);
    if (!vk_hw_viewport_scissor(target->clip))
        return;
    VkCommandBuffer cmd = vk_cmd();
    int sx = target->scale_x, sy = target->scale_y;
    int x0 = target->clip[0] * sx, y0 = target->clip[1] * sy;
    int x1 = (target->clip[0] + target->clip[2]) * sx, y1 = (target->clip[1] + target->clip[3]) * sy;
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > a->width ? a->width : x1, y1 = y1 > a->height ? a->height : y1;
    if (x1 <= x0 || y1 <= y0)
        return;
    VkClearAttachment clear = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, { .depthStencil = { 1.0f, 0 } } };
    VkClearRect rect = { { { x0, y0 }, { (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) } }, 0, 1 };
    vkCmdClearAttachments(cmd, 1, &clear, 1, &rect);
    native_ubo saved = s->ubo;
    s->surface_depth = after->view;
    s->surface_before = before->view;
    s->ubo.painter = s->ubo.depth_pass = s->ubo.surface_test = s->ubo.layer_slack = 0;
    for (int pass = 1; pass <= 2; pass++) {
        s->ubo.occl_soft[0] = pass;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pass == 1 ? vk_native_depth_only[set] : vk_native_soft[set]);
        vk_depth_state(1, pass == 1 ? VK_COMPARE_OP_LESS : VK_COMPARE_OP_EQUAL, pass == 1);
        for (int i = 0; i < list->count; i++) {
            if (list->instances[i].blend)
                continue; /* wholly semi-transparent: its own markers */
            mesh_slot* mesh = vk_use_instance(s, list, &list->instances[i], target, cam, 1, interpolated);
            if (mesh)
                vkCmdDraw(cmd, (uint32_t)mesh->polygons * 4, 1, 0, 0);
        }
    }
    s->ubo = saved;
}
/* See-through cut walls (render_rules.see_through), after the list's own passes (its solid part, outside the regions,
 * drawn as any layered list): the region's fragments into the target's translucent layer (vk_hw.h vk_layer), the
 * nearest per pixel: A, their depth alone into the layer's where they stand in front of the surfaces (the room, the
 * characters, the walls' solid part) and in front of what the layer holds; B, the same fragments where that depth is
 * theirs, their G-buffer whole with the wall's opacity there (or, in the dither look, a share of them opaque). The
 * present pass lights them where they stand and blends them over the lit surface behind (scaled.frag); the target's
 * own G-buffer and depth keep that surface. hole: seeing Ashley through walls' region list (render_rules.hole 2)
 * instead: the room's surfaces the room list cut, the same two passes (its own list's passes draw nothing else); then
 * where the room drew nothing behind a cut fragment, that fragment whole into the object targets (pass 4). */
static void vk_draw_region(vk_draw_state* s, const draw_list* list, const render_target* target, const render_camera* cam,
    int set, int* interpolated, int hole)
{
    vk_attachments layer;
    const vk_image* after = vk_hw_depth(target->surface_depth);
    int sx = target->scale_x, sy = target->scale_y;
    const int drawn[4] = { target->clip[0] * sx, target->clip[1] * sy, (target->clip[0] + target->clip[2]) * sx,
        (target->clip[1] + target->clip[3]) * sy };
    if (!after || !vk_hw_layer(target->object_fbo, drawn, &layer))
        return;
    vk_begin_rendering(&layer);
    if (!vk_hw_viewport_scissor(target->clip))
        return;
    VkCommandBuffer cmd = vk_cmd();
    native_ubo saved = s->ubo;
    s->surface_depth = after->view;
    s->ubo.painter = s->ubo.depth_pass = s->ubo.surface_test = s->ubo.layer_slack = 0;
    for (int pass = 2; pass <= 3; pass++) {
        if (hole)
            s->ubo.hole[0] = pass;
        else
            s->ubo.see[0] = pass;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pass == 2 ? vk_native_layer_depth[set] : vk_native_layer[set]);
        vk_depth_state(1, pass == 2 ? VK_COMPARE_OP_LESS : VK_COMPARE_OP_EQUAL, pass == 2);
        for (int i = 0; i < list->count; i++) {
            mesh_slot* mesh = vk_use_instance(s, list, &list->instances[i], target, cam, 1, interpolated);
            if (mesh)
                vkCmdDraw(cmd, (uint32_t)mesh->polygons * 4, 1, 0, 0);
        }
    }
    /* Seeing Ashley through walls: the cut fragments with nothing of the room behind them (the void) drawn whole, as
     * the room list would have drawn them: first into the room's own targets (its colours and the room depth the
     * lighting, ray tracing, probes and fog read: lit as the room), then their depth into the surfaces the objects
     * test against. */
    const vk_attachments* room = hole ? vk_hw_attachments(target->fbo) : NULL;
    const vk_attachments* o = hole ? vk_hw_attachments(target->object_fbo) : NULL;
    for (int step = 0; room && o && step < 2; step++) {
        vk_begin_rendering(step == 0 ? room : o);
        if (!vk_hw_viewport_scissor(target->clip))
            break;
        s->ubo.hole[0] = 4;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, step == 0 ? vk_native_opaque[set] : vk_native_depth_only[set]);
        vk_depth_state(1, VK_COMPARE_OP_LESS, 1);
        for (int i = 0; i < list->count; i++) {
            mesh_slot* mesh = vk_use_instance(s, list, &list->instances[i], target, cam, 1, interpolated);
            if (mesh)
                vkCmdDraw(cmd, (uint32_t)mesh->polygons * 4, 1, 0, 0);
        }
    }
    s->ubo = saved;
}
static int vk_draw_list(uint32_t id, const render_target* target)
{
    draw_list* list = find_list(id);
    if (!list || !vk_native_init())
        return -1;
    int layered = list->rules.objects || list->rules.layered;
    if (layered && (!target->object_fbo || !target->surface_depth))
        return -1;
    occlusion_list_drawn(list);
    if (!layered) { /* a room list begins the surfaces over its area: no translucent layer there yet (vk_draw_region) */
        int sx = target->scale_x, sy = target->scale_y;
        vk_hw_layer_clear(target->fbo, target->clip[0] * sx, target->clip[1] * sy, (target->clip[0] + target->clip[2]) * sx,
            (target->clip[1] + target->clip[3]) * sy);
    }
    if (!layered && pc_hwc_native_draw_settings()->room_order && target->object_fbo && target->surface_depth)
        return vk_draw_room_ordered(list, target);
    vk_draw_state s;
    const render_camera* cam = vk_begin_draw(&s, list, target);
    uv_trace_record(list, target->t);
    const vk_attachments* a = vk_hw_attachments(layered ? target->object_fbo : target->fbo);
    if (!a)
        return -1;
    vk_begin_rendering(a);
    if (!vk_hw_viewport_scissor(target->clip))
        return list->count;
    VkCommandBuffer cmd = vk_cmd();
    if (!layered) {
        vk_room_keyed = -1; /* drawn by depth alone: no order keys */
        /* A room list resets depth over its drawing area first. */
        int sx = target->scale_x, sy = target->scale_y;
        int x0 = target->clip[0] * sx, y0 = target->clip[1] * sy;
        int x1 = (target->clip[0] + target->clip[2]) * sx, y1 = (target->clip[1] + target->clip[3]) * sy;
        x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
        x1 = x1 > vk_hw.width ? vk_hw.width : x1, y1 = y1 > vk_hw.height ? vk_hw.height : y1;
        if (x1 > x0 && y1 > y0) {
            VkClearAttachment clear = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, { .depthStencil = { 1.0f, 0 } } };
            VkClearRect rect = { { { x0, y0 }, { (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) } }, 0, 1 };
            vkCmdClearAttachments(cmd, 1, &clear, 1, &rect);
        }
    }
    if (list->rules.objects && target->surface_before) {
        const vk_image* before = vk_hw_depth(target->surface_before);
        if (before)
            s.surface_before = before->view;
    }
    int samples = vk_hw_token_samples(layered ? target->object_fbo : target->fbo);
    int set = vk_native_set_for(samples);
    if (set < 0)
        return -1;
    if (samples > 1) /* multisampled surfaces: unused bindings take a multisampled image too */
        s.surface_depth = s.surface_before = s.room_key = s.room_only = vk_hw.ms_room.view;
    if (samples > 1 && list->rules.objects && target->surface_before) {
        const vk_image* before = vk_hw_depth(target->surface_before);
        if (before)
            s.surface_before = before->view;
    }
    /* PS1-ordered objects near the room's surfaces: its order keys. */
    if (list->rules.objects && target->surface_before && vk_room_keyed == set && pc_hwc_native_draw_settings()->actor_window > 0) {
        const vk_image* key = vk_hw_depth(samples > 1 ? VK_TOKEN_MS_ROOM_KEY : VK_TOKEN_ROOM_KEY);
        const vk_image* room = vk_hw_depth(samples > 1 ? VK_TOKEN_MS_ROOM_ONLY : VK_TOKEN_ROOM_ONLY);
        if (key && room) {
            s.room_key = key->view, s.room_only = room->view;
            s.ubo.actor_window[0] = pc_hwc_native_draw_settings()->actor_window;
            s.ubo.occl_soft[2] = 1; /* the soft look shows a subject through the room's own surfaces only */
        }
    }
    if (list->rules.hole == 2) {
        /* Seeing Ashley through walls' region list: only what the room list cut, drawn back (blended, or the dither's
         * share; solid where nothing is behind it; occlusion's fades leave it alone). */
        int interpolated = 0;
        s.ubo.occl_params[2] = 0;
        if (s.ubo.hole_params[3] > 0 && target->surface_depth)
            vk_draw_region(&s, list, target, cam, set, &interpolated, 1);
        if (target->count_stats)
            counting.layered_lists++;
        else
            counting.interpolated_instances += interpolated;
        return list->count;
    }
    walls_draw walls = { 0 };
    if (list->rules.see_through) {
        /* see-through cut walls: the regions; occlusion's fades leave them alone */
        walls_params(cam, target->t, &walls);
        s.ubo.see[0] = 1, s.ubo.see[1] = walls.style, s.ubo.see[2] = walls.count;
        memcpy(s.ubo.see_params, walls.params, sizeof s.ubo.see_params);
        memcpy(s.ubo.see_a, walls.a, sizeof s.ubo.see_a), memcpy(s.ubo.see_b, walls.b, sizeof s.ubo.see_b);
        s.ubo.occl_params[2] = 0;
    }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_native_opaque[set]);
    vk_depth_state(1, VK_COMPARE_OP_LESS, 1);
    int interpolated = 0;
    if (layered && s.ubo.layer_slack)
        s.ubo.layer_slack = 2; /* pass 1 writes the surfaces' depth */
    vk_draw_instances(&s, list, target, cam, 0, &interpolated);
    s.ubo.layer_slack = layer_slack(list);
    if (layered) {
        /* Pass 2: the visible fragments' depth into the frame's depth. */
        if (target->surface_sync) /* MSAA: pass 1's depth into the surfaces pass 2 reads */
            target->surface_sync();
        const vk_attachments* frame = vk_hw_attachments(target->fbo);
        const vk_image* surface = vk_hw_depth(target->surface_depth);
        if (frame && surface) {
            vk_begin_rendering(frame);
            vk_hw_viewport_scissor(target->clip);
            cmd = vk_cmd();
            s.surface_depth = surface->view;
            s.ubo.depth_pass = 1;
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_native_depth_only[set]);
            vk_depth_state(1, VK_COMPARE_OP_ALWAYS, 1);
            vk_draw_instances(&s, list, target, cam, 1, &interpolated);
            s.ubo.depth_pass = 0;
        }
        if (list->rules.objects && target->surface_before && s.ubo.occl_style[0] > 0.5f && s.ubo.occl_params[2] > 0)
            vk_draw_soft(&s, list, target, cam, set, &interpolated);
        if (list->rules.see_through && (walls.count || pc_gameplay_walls_see_whole < 1))
            vk_draw_region(&s, list, target, cam, set, &interpolated, 0);
    }
    if (target->count_stats) {
        if (list->rules.objects)
            counting.object_lists++;
        else if (list->rules.layered)
            counting.layered_lists++;
        else
            counting.lists++;
    } else
        counting.interpolated_instances += interpolated;
    return list->count;
}
static int vk_draw_translucent(uint32_t id, int first, int count, const render_target* target)
{
    draw_list* list = find_list(id);
    if (!list || !target->surface_depth || !vk_native_init())
        return -1;
    if (first < 0)
        first = 0;
    if (first + count > list->translucent_used)
        count = list->translucent_used - first;
    if (count <= 0)
        return 0;
    const vk_attachments* a = vk_hw_attachments(target->fbo);
    const vk_image* surface = vk_hw_depth(target->surface_depth);
    if (!a || !surface)
        return -1;
    vk_slice indices = vk_arena((VkDeviceSize)count * 4 * sizeof(uint32_t), 16);
    if (!indices.data)
        return -1;
    const uint32_t* entries = list->translucent + first;
    const uint8_t* flags = list->translucent_flags + first;
    uint32_t* index = indices.data;
    for (int k = 0; k < count; k++)
        for (int c = 0; c < 4; c++)
            index[k * 4 + c] = (entries[k] & 0xffff) * 4 + (unsigned)c;
    vk_draw_state s;
    const render_camera* cam = vk_begin_draw(&s, list, target);
    s.ubo.hole[0] = 0; /* (seeing Ashley through walls: semi-transparent polygons hide little and are never cut) */
    int set = vk_native_set_for(vk_hw_token_samples(target->fbo));
    if (set < 0)
        return -1;
    if (vk_hw_token_samples(target->fbo) > 1)
        s.surface_before = s.room_key = s.room_only = vk_hw.ms_room.view; /* unused, but of the multisampled kind */
    const pc_blend_settings settings = pc_blend_get();
    int world_style = settings.style[0];
    if (!vk_hw_viewport_scissor(target->clip))
        return 0;
    VkCommandBuffer cmd = vk_cmd();
    s.surface_depth = surface->view;
    int effects = list->rules.effects;
    s.ubo.translucent = effects ? 2 : 1;
    s.ubo.surface_test = list->rules.objects ? 1 : effects == RENDER_EFFECTS_OVERLAY ? 0 : effects ? 3 : 2;
    if (effects)
        s.ubo.surface = 0.0f; /* unlit: effects light nothing up themselves */
    int interpolated = 0, drawn = 0, current = -1, bounds_instance = -1;
    int (*bounds)[4] = NULL;
    mesh_slot* mesh = NULL;
    for (int k = 0; k < count;) {
        int instance = (int)(entries[k] >> 16);
        if (instance >= list->count) {
            ++k;
            continue;
        }
        const list_instance* in = &list->instances[instance];
        if (instance != current) {
            mesh = lookup(in->mesh);
            current = instance;
        }
        int mode = -1, run = k;
        for (; run < count && (int)(entries[run] >> 16) == instance && flags[run] == flags[k]; run++) {
            int polygon = (int)(entries[run] & 0xffff);
            if (!mesh || polygon >= mesh->polygons)
                break;
            int m = (int)(effective_tpage(in, &mesh->cpu[polygon]) >> 5) & 3;
            if (mode >= 0 && m != mode)
                break;
            mode = m;
        }
        if (run == k) { /* a stale entry */
            ++k;
            continue;
        }
        int style = world_style;
        pc_blend_settings material = settings;
        pc_blend_apply_effect(in->blend_effect, &style, &material);
        int composite = style == PC_BLEND_LINEAR || style == PC_BLEND_MODERN;
        /* The linear and modern styles blend in a linear-light copy of what the run covers (vk_hw.h: the linear session,
         * kept open across runs and lists); a target that has none draws with the classic blend. */
        if (composite && !vk_hw_linear_begin(target->fbo))
            composite = 0, style = PC_BLEND_CLASSIC;
        if (!composite)
            vk_begin_rendering(a);
        int cover[4] = { 0 };
        if (composite) {
            if (bounds_instance != instance) /* (once for each instance: its other runs reuse it) */
                bounds = vk_polygon_bounds(&s, list, in, mesh, target, cam), bounds_instance = instance;
            int x0 = INT_MAX, y0 = INT_MAX, x1 = INT_MIN, y1 = INT_MIN;
            for (int poly = k; poly < run; poly++) {
                int polygon = (int)(entries[poly] & 0xffff);
                const int* r = bounds && polygon < mesh->polygons ? bounds[polygon] : target->clip;
                if (r[2] <= 0 || r[3] <= 0)
                    continue;
                x0 = r[0] < x0 ? r[0] : x0, y0 = r[1] < y0 ? r[1] : y0;
                x1 = r[0] + r[2] > x1 ? r[0] + r[2] : x1, y1 = r[1] + r[3] > y1 ? r[1] + r[3] : y1;
            }
            if (x1 > x0 && y1 > y0)
                cover[0] = x0, cover[1] = y0, cover[2] = x1 - x0, cover[3] = y1 - y0;
            vk_hw_linear_cover(cover); /* (the opaque texels of the run are drawn there too: as light) */
        }
        if (!vk_hw_viewport_scissor(target->clip))
            return drawn;
        vkCmdBindIndexBuffer(cmd, indices.buffer, indices.offset, VK_INDEX_TYPE_UINT32);
        s.ubo.add_gain = style == PC_BLEND_MODERN ? material.add_gain : 1.0f;
        s.ubo.half_alpha = style == PC_BLEND_MODERN ? material.half_alpha : 0.5f;
        s.ubo.sub_strength = style == PC_BLEND_MODERN ? material.sub_strength : -1.0f;
        s.ubo.forced[0] = (flags[k] & RENDER_TRANSLUCENT_DECIDED) != 0;
        s.ubo.forced[1] = (flags[k] & RENDER_TRANSLUCENT_HALVE) != 0;
        /* Opaque texels (no STP bit) as opaque surfaces... */
        s.ubo.semi_pass = style == PC_BLEND_OPAQUE ? 0 : 1;
        s.ubo.composite_mode = composite ? 5 : 0;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_native_opaque[set]);
        vk_depth_state(1, VK_COMPARE_OP_ALWAYS, 1);
        if (vk_use_instance(&s, list, in, target, cam, 0, &interpolated))
            vkCmdDrawIndexed(cmd, (uint32_t)(run - k) * 4, 1, (uint32_t)k * 4, 0, 0);
        /* ...then the semi-transparent ones blended, keeping the depth and
         * the surface behind them. */
        if (style != PC_BLEND_OPAQUE && (!composite || cover[2] > 0)) {
            s.ubo.semi_pass = 2;
            s.ubo.composite_mode = composite ? mode + 1 : 0;
            int pipeline = composite ? vk_linear_pipeline(mode, s.ubo.sub_strength) : style == PC_BLEND_ALPHA ? 0 : mode;
            s.ubo.fx[0] = (float)pipeline; /* (classic: its blend; native_frag.glsl fx_out) */
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_native_blend[set][pipeline]);
            vk_depth_state(1, VK_COMPARE_OP_ALWAYS, 0);
            if (vk_use_instance(&s, list, in, target, cam, 1, &interpolated))
                vkCmdDrawIndexed(cmd, (uint32_t)(run - k) * 4, 1, (uint32_t)k * 4, 0, 0);
        }
        drawn += run - k;
        k = run;
    }
    if (target->count_stats) {
        if (effects == RENDER_EFFECTS_SHADOWS) {
            counting.shadow_markers++;
            counting.shadow_polygons += drawn;
        } else if (effects) {
            counting.effect_markers++;
            counting.effect_polygons += drawn;
        } else {
            counting.translucent_markers++;
            counting.translucent_polygons += drawn;
        }
    }
    return drawn;
}

/* ---- moving geometry for the path tracer (vk_rt.inc) ---- */

_Static_assert(sizeof(mesh_vertex) == VK_MESH_VERTEX_BYTES, "vk_hw.h VK_MESH_VERTEX_BYTES");
int pc_vk_movers(uint32_t id, float t, vk_mover* out, int max)
{
    draw_list* list = find_list(id);
    if (!list)
        return 0;
    int n = 0;
    render_transform palette[RENDER_MAX_BONES];
    for (int i = 0; i < list->count && n < max; i++) {
        const list_instance* in = &list->instances[i];
        if (!list->rules.objects && !in->rigid_mover)
            continue; /* (a room list: its moving groups only) */
        mesh_slot* mesh = lookup(in->mesh);
        render_polygon* cpu = mesh ? mesh->cpu : NULL; /* (one load: the game thread may swap it for a new array, the old one stays until this frame is done) */
        VkBuffer buffer;
        VkDeviceSize offset;
        if (!mesh || !cpu || mesh->polygons <= 0 || in->blend || !mesh->vbo || !vk_mesh_range(mesh->vbo, &buffer, &offset))
            continue;
        vk_mover* m = &out[n++];
        m->mesh = in->mesh;
        m->buffer = buffer;
        m->offset = offset;
        m->polygons = mesh->polygons;
        m->bones = in->bones;
        instance_palette(list, in, t, palette);
        for (int b = 0; b < in->bones; b++)
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 3; c++)
                    m->palette[b][r * 4 + c] = palette[b].rotation[r][c];
                m->palette[b][r * 4 + 3] = palette[b].translation[r];
            }
        m->override_color = (in->override & RENDER_OVERRIDE_COLOR) != 0;
        m->override_texture = (in->override & RENDER_OVERRIDE_TEXTURE) != 0;
        m->color = in->color[0] | (uint32_t)in->color[1] << 8 | (uint32_t)in->color[2] << 16;
        m->tpage = in->tpage;
        m->clut = in->clut;
        m->rigid = in->rigid_mover;
        m->contents = __atomic_load_n(&mesh->contents, __ATOMIC_ACQUIRE);
        m->twin = in->twin, m->twin_place = (uint32_t)(uint16_t)in->twin_place[0] | (uint32_t)(uint16_t)in->twin_place[1] << 16;
        if (m->twin)
            pc_tex_resource_image(m->twin); /* (its layer made current for the rays, as its page and palette below) */
        unsigned last_tpage = ~0u, last_clut = ~0u; /* (each polygon's page and palette as the skin shader forms them, made resources) */
        for (int p = 0; p < mesh->polygons; p++) {
            unsigned tpage = effective_tpage(in, &cpu[p]), clut = effective_clut(in, &cpu[p]);
            if (tpage == last_tpage && clut == last_clut)
                continue;
            last_tpage = tpage, last_clut = clut;
            pc_tex_resource_for(tpage, clut);
        }
    }
    return n;
}
