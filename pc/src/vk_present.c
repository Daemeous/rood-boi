/* Vulkan presentation (ROOD_RENDERER=vulkan): the window, its swapchain (or
 * none: headless runs render offscreen and only read frames back), and the
 * present passes of gl_present.c (lighting, haze, depth of field, FXAA, the
 * developer overlay) drawn into a window-sized image, then copied to the
 * swapchain. Settings are gl_present.c's (pc_ph()->gl_filter, pc_post_*, ...). */
#define _POSIX_C_SOURCE 200809L
#include "hw_calls.h"
#include "vk_hw.h"
#include "frame_cost.h" /* ROOD_PERF: acquire, present and swapchain timings */
#include "game_clock.h"
#include "present_pace.h"
#include <pthread.h>
#include "present_header.h" /* the game-owned values the presenter reads (T1 R4a) */
#include "light_list.h"
#include "environment.h"
#include "atmosphere.h"
int pc_vk_shadows_sun(const float dir[3], float matrix[16], float light[4], float tile[4]); /* vk_shadows.c */
#include "vk_hooks.h"
#include "vk_shaders.h"
#include "dev_state.h"
#include "lighting_quality.h"
#include "antialias.h"
#include "post.h"
#include "emissive.h"
#include "ui/menu_light.h" /* the model view's studio light */
#include "actor_rim.h" /* a character's rim light: its slots */
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <math.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int pc_hw_active, pc_hw_scale_x, pc_hw_scale, pc_hw_perspective;
extern int pc_gl_view[4], pc_gl_display[4], pc_present_view_n;
static pc_post_frame post_frame; /* this present's resolved post profile (post.h) */
static int post_hdr; /* the present shader's post bit 8: HDR out, the grade pass tone maps */
static int post_grade_on; /* the grade pass runs this present (emissive texels may exceed 1: post bit 32) */
void pc_baked_shadow_params(float out[5]); /* lights.cpp */
extern void pc_scene_bounds(float lo[3], float hi[3]);
extern char pc_present_capture[400];
extern unsigned pc_present_capture_scene[3]; /* gl_present.c */
extern void pc_hw_presented_scene(unsigned*);
extern int pc_present_burst;
extern void pc_hw_init(void);
extern unsigned pc_hw_target(void);
extern int pc_hw_present_replayed(void);
extern int pc_hw_restore_held(void); /* gpu_hw.c: after a restore, until the display shows what the game drew since */
extern int pc_hw_restore_holding(void); /* gpu_hw.c: the same, read only */
extern float pc_hw_present_blend(void); /* gpu_hw.c */
extern int pc_hw_present_fade_now(float* fade, float rect[4]); /* gpu_hw.c */
static void apply_present_fade(pc_post_frame* f)
{
    float fade, rect[4];
    if (!pc_hw_present_fade_now(&fade, rect))
        return;
    f->fade = fade;
    memcpy(f->fade_rect, rect, sizeof f->fade_rect);
    /* (the grade pass by the image's own fade: the header's was the fade before this vsync's present, so the image after a fade's
     * last frame ran the pass the frame before it needed; the pass's rounding is not the plain picture's) */
    f->grade = f->grade_own || fade != 0;
    f->meter = f->meter_own && f->grade;
}
extern void pc_hw_present_done(void);
extern void pc_hw_set_display(const pc_present_display* display);
extern void pc_hw_present_origin(int* x, int* y);
extern void pc_overlay_init(SDL_Window*, void*);
extern void pc_settings_env_override(const char* key) __attribute__((weak)); /* project_settings.cpp */
extern void pc_overlay_frame(int, int);
extern int pc_overlay_active(void) __attribute__((weak));
extern void pc_vk_overlay_render(VkCommandBuffer cmd);
extern void pc_hw_text_overlay(int view_x, int view_y, int view_w, int view_h, int to_view, int depth_view);
extern void pc_hw_text_overlay_prepare(void);
extern int pc_lights_view(float (*)[4], float (*)[4], float (*)[4], float (*)[4], int*, float (*)[4], float (*)[4],
    int);
extern int pc_scene_camera_get(float (*)[3], float*, float*, float*, float*);
extern int pc_scene_camera_inverse(float inverse[3][3]);
extern int pc_scene_projection(float*, float*, float*);
/* Path-traced GI and shadows on Vulkan (vk_rt.c); 0 when unavailable. */
extern int pc_vk_gi_update(int x, int y, int w, int h, int replay) __attribute__((weak));
extern void pc_vk_gi_bind(VkImageView views[4], int* w, int* h, float lo[3], float hi[3]) __attribute__((weak));
extern int pc_vk_reflect_bind(VkImageView* view) __attribute__((weak)); /* vk_rt.inc: traced reflections */
extern int pc_vk_haze_bind(VkImageView* view, int grid[4], float range[2]) __attribute__((weak));
/* The fog volumes' own renderer (vk_fogvol.inc): its passes for this frame, then its result. */
extern int pc_vk_fogvol_update(int x, int y, int w, int h, int replay, int traced) __attribute__((weak));
extern int pc_vk_fogvol_bind(VkImageView* light, VkImageView* aux, int size[2], float scale[2]) __attribute__((weak));
/* The port's particles (vk_particles.inc): their pass this frame, then their key and colour images. */
extern int pc_vk_particles_update(int x, int y, int w, int h, int traced) __attribute__((weak));
extern int pc_vk_particles_bind(VkImageView* keys, VkImageView* colours) __attribute__((weak));
/* Probe GI (vk_probes.inc): update the field before the present pass (1: sample it per pixel, 2: it
 * went into the traced GI result); bind it (bindings 12-15). */
extern int pc_vk_probes_update(int x, int y, int w, int h, int replay) __attribute__((weak));
extern void pc_vk_probes_gi_bind(VkImageView views[4], int* w, int* h) __attribute__((weak));
extern int pc_vk_probes_bind(vk_descriptors* d, int first) __attribute__((weak));
extern int pc_vk_shadows_update(int count, const float world[][4], const int* wants, int* slot_out);
extern int pc_vk_shadows_slots(void);
extern VkImageView pc_vk_shadows_view(void);

static SDL_Window* window;
static VkSurfaceKHR surface;
static uint64_t present_id, present_id_before; /* the last present's (VK_KHR_present_id), and the last one's on the swapchain before this */
static unsigned swapchains_made;
static VkSwapchainKHR swapchain;
static VkFormat swapchain_format;
static VkImage swapchain_images[8];
static VkSemaphore acquired[VK_FRAMES], rendered[8];
static uint32_t swapchain_count;
static VkExtent2D swapchain_extent; /* its images' size: the window image's while there is a swapchain */
/* stale: recreate the swapchain at the next frame's start (a size change,
 * OUT_OF_DATE or SUBOPTIMAL). window_w/h: the window image's size. */
static pthread_mutex_t swap_lock = PTHREAD_MUTEX_INITIALIZER; /* the swapchain is one thread's at a time: the renderer's, or the one that shows finished pictures */
static _Atomic int swapchain_stale; /* (either thread may find it so) */
static int window_w, window_h;
static const char* swapchain_why = "initial"; /* ROOD_PERF: why the swapchain is (re)made, the first reason named since the last */
static void mark_stale(const char* why)
{
    if (!swapchain_stale)
        swapchain_why = why;
    swapchain_stale = 1;
}
void pc_vk_window_size(int* w, int* h) { *w = window_w, *h = window_h; } /* what the overlay is built for (T1 R4c) */
static VkPresentModeKHR swapchain_mode; /* the swapchain's present mode */
static int swapchain_vsync; /* the swapchain waits for the refresh (FIFO): settings vsync when it was made */
extern int pc_vsync_get(void); /* boot_window.c */
#define VSYNC_NOW() (pc_present_inside ? pc_ph()->vsync : pc_vsync_get()) /* (the header's inside a present: the loop's own variables are the game thread's) */
extern unsigned pc_window_presents; /* gl_present.c: images that reached the window (RPC status) */
static vk_image window_image, present_movie;
typedef struct {
    vk_image image;
    int w, h;
} view_target;
/* The post chain's lit-sized images, used in turn (pass n writes chain[n & 1]). */
static view_target chain[2];
/* The lit image when depth of field is the only pass after it (else the lit pass writes to the window): 32-bit
 * float, so the 2D the composite passes through reaches the window as exactly what the lit pass drew (a 16-bit
 * one rounds it twice, to half and then to 8 bits: a level off here and there). */
#define LIT32_FORMAT VK_FORMAT_R32G32B32A32_SFLOAT
static vk_image lit32;
static int lit32_stage; /* this frame's stage 0 writes lit32 */
/* SMAA (antialias.h): its edges and blending weights at the lit image's
 * size, and the reference lookup textures. */
static vk_image smaa_edges, smaa_weights, smaa_area, smaa_search;

static VkDescriptorSetLayout scaled_set, single_set, triple_set;
static VkPipelineLayout scaled_layout, fxaa_layout, movie_layout, smaa_layout, downsample_layout;
static VkPipeline scaled_to_lit32;
static VkPipeline scaled_to_window, scaled_to_view, fxaa_pipeline, fxaa_to_view,
    movie_pipeline, smaa_edges_pipeline, smaa_weights_pipeline, smaa_blend_to_window, smaa_blend_to_view,
    downsample_pipeline;
typedef struct {
    float metrics[4]; /* 1 / width, 1 / height, width, height */
    int rect[4]; /* the display area (VRAM pixels) */
    int info[4]; /* scale, geometric edges only */
} smaa_push;
typedef struct {
    float src_size[2], dst_size[2];
    int filter;
} downsample_push;

#define WINDOW_FORMAT VK_FORMAT_R8G8B8A8_UNORM
#define VIEW_FORMAT VK_FORMAT_R16G16B16A16_SFLOAT

typedef struct {
    int rect[4];
    int i0[4]; /* scale, filtered, show_depth, post */
    int i1[4]; /* view_mode, light_count, gi_on */
    int i2[4]; /* gi_size, the target's pixels per VRAM pixel (x, y) */
    float view[4];
    float f0[4]; /* focus_sz, dof_radius, aperture, baked */
    float f1[4]; /* gi_strength, fog_density, shadow_softness, normal_smoothing */
    float tilt[4], fog[4], fog_range[4], room_lo[4], room_hi[4], projection[4], screen_offset[4];
    float inverse_rotation[3][4], normal_to_world[3][4], camera_translation[4];
    int haze_grid[4]; /* the froxel volume (vk_rt.inc): GX, GY, GZ, on */
    float haze_range[4]; /* znear, log(zfar / znear) */
    /* Lighting quality (lighting_quality.cpp): unshadowed haze density,
     * anisotropy, screen-space AO radius, strength; shadow map filter, SSAO
     * on; light size (PCSS). */
    float quality0[4];
    int quality1[4];
    float quality2[4];
    pc_env_gpu env; /* the room's sun and sky (environment.h) */
    int env_mode[4]; /* the sun's shadows (-2 traced, 0 its shadow map, -1 none), the sky's ambient term, any on */
    float sun_matrix[16], sun_light[4], sun_tile[4]; /* its shadow map (vk_shadows.c) */
    pc_medium_gpu medium; /* the unshadowed haze (haze Low): the room's medium (medium.glsl) */
    int fogvol[4]; /* the fog volumes' renderer (vk_fogvol.inc): its image's size, on, the debug view */
    float fogvol_scale[4]; /* its pixels per display pixel */
    /* The modern menu's model view (gl_present.c "The modern menu's backdrop"): the ground colour and
     * opacity; mode (0 off, 1 the ground alone, 2 the kept picture at binding 20 under it); [1] the
     * model's studio light (menu_studio.glsl) on. */
    float backdrop_color[4];
    int backdrop[4];
    /* The studio light's rig (ui/menu_light.h pc_menu_light_pack; scaled.frag studio_). */
    float studio[PC_MENU_LIGHT_VEC4S][4];
    int particles[4]; /* the particles (vk_particles.inc): on, the display's size in game pixels */
    float look[4]; /* post.h pc_post_frame: the soft shoulder's start and width, tilt-shift's feather, the focus range's far edge */
    /* Material response (emissive.h): specular strength, roughness bias, the material target lit,
     * a traced reflection result bound (binding 24). */
    float material[4];
    /* The relief and the environment (emissive.h): bump_strength, bump_occlusion, env_specular,
     * baked_energy (scaled.frag material2_). */
    float material2[4];
    /* The baked shadow (lights.cpp pc_baked_shadow_params): level, curve, sky, indirect; lights. */
    float baked_shadow[2][4];
    /* The relief under the baked and indirect light (emissive.h): relief_baked, relief_indirect,
     * relief_reach, relief_overhead (scaled.frag material3_). */
    float material3[4];
    /* The room's key light (room_settings.cpp pc_key_light_params): [0] azimuth, elevation (radians), relative to
     * the view (0/1), relief share; [1] colour x intensity, highlight share (scaled.frag key_). */
    float key[3][4];
    /* The battle range disk (range_disk.c; scaled.frag disk_): [0] the circle's centre (world), w on; [1] its axes' inverse (row-major 2 x 2);
     * [2] colour, mean radius; [3] the ramp's top and bottom, the rim's softness; [4] a surface above the plane still takes the disk up to x, fading over z, if it faces up (w). */
    float disk[5][4];
    /* A character's rim light (actor_rim.h pc_actor_rim_slots; scaled.frag rim_): per slot its colour and in use, its
     * view-space offset; [16] the look (strength, softness, width). */
    float rim[PC_ACTOR_RIM_SLOTS * 2 + 1][4];
    /* The grade pass's exposure, tonemappers (from, to; 0 none) and their mix; [1][0] its white point (scaled.frag glow_burn). */
    float glow[2][4];
} present_ubo;

/* ---- swapchain ---- */

const char* pc_vk_present_mode_name(void);
/* ROOD_PERF: the swapchain just made: why, the present mode, what the surface supports, images asked and got, size, window mode. */
static void log_swapchain(const VkPresentModeKHR* modes, uint32_t mode_count, VkSurfaceCapabilitiesKHR caps, uint32_t asked)
{
    static const char* const names[] = { "immediate", "mailbox", "fifo", "fifo_relaxed" };
    static unsigned made;
    char supported[96] = "";
    for (uint32_t i = 0; i < mode_count; i++)
        snprintf(supported + strlen(supported), sizeof supported - strlen(supported), "%s%s", i ? "," : "",
            modes[i] < 4 ? names[modes[i]] : "other");
    const char* window_mode = "windowed";
    if (window) {
        SDL_WindowFlags flags = SDL_GetWindowFlags(window);
        if (flags & SDL_WINDOW_FULLSCREEN)
            window_mode = SDL_GetWindowFullscreenMode(window) ? "exclusive" : "borderless";
    }
    fprintf(stderr,
        "[perf] swapchain #%u (%s): mode %s, supported %s, images asked %u got %u (surface min %u max %u), extent %ux%u, "
        "window %s, vsync %d\n",
        ++made, swapchain_why, pc_vk_present_mode_name(), supported, asked, swapchain_count, caps.minImageCount,
        caps.maxImageCount, swapchain_extent.width, swapchain_extent.height, window_mode, swapchain_vsync);
}
static void destroy_swapchain(void)
{
    if (!swapchain)
        return;
    vkDeviceWaitIdle(vk.device);
    for (uint32_t i = 0; i < swapchain_count; i++)
        if (rendered[i])
            vkDestroySemaphore(vk.device, rendered[i], NULL), rendered[i] = VK_NULL_HANDLE;
    vkDestroySwapchainKHR(vk.device, swapchain, NULL);
    swapchain = VK_NULL_HANDLE;
}
static int make_swapchain_now(void);
static int make_swapchain(void)
{
    if (!surface)
        return 0;
    uint64_t making = pc_cost_begin();
    pthread_mutex_lock(&swap_lock);
    int made = make_swapchain_now();
    pthread_mutex_unlock(&swap_lock);
    pc_cost_end(PC_COST_SWAPCHAIN, making);
    return made;
}
static int make_swapchain_now(void)
{
    destroy_swapchain();
    VkSurfaceCapabilitiesKHR caps;
    if (!vk_check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.gpu, surface, &caps), "surface capabilities"))
        return 0;
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk.gpu, surface, &count, NULL);
    VkSurfaceFormatKHR formats[64];
    if (count > 64)
        count = 64;
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk.gpu, surface, &count, formats);
    VkSurfaceFormatKHR format = formats[0];
    for (uint32_t i = 0; i < count; i++)
        if (formats[i].format == VK_FORMAT_B8G8R8A8_UNORM || formats[i].format == VK_FORMAT_R8G8B8A8_UNORM) {
            format = formats[i];
            break;
        }
    uint32_t mode_count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(vk.gpu, surface, &mode_count, NULL);
    VkPresentModeKHR modes[16];
    if (mode_count > 16)
        mode_count = 16;
    vkGetPhysicalDeviceSurfacePresentModesKHR(vk.gpu, surface, &mode_count, modes);
    /* The frame loop paces itself (as GL's swap interval 0): never block, unless settings vsync asks to
     * wait for the display's refresh (FIFO, every Vulkan driver has it). */
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    static const VkPresentModeKHR preferred[2] = { VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR };
    swapchain_vsync = VSYNC_NOW();
    for (int p = 1; p >= 0 && !swapchain_vsync; p--)
        for (uint32_t i = 0; i < mode_count; i++)
            if (modes[i] == preferred[p])
                mode = preferred[p];
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) {
        /* The surface leaves the size to us (Wayland): the window's pixels now, from SDL.
         * Not window_w / window_h: sync_swapchain sets those from the previous swapchain,
         * so every resize rebuilt it at the size the window was created at, which the
         * compositor then scaled into the window (letterboxed, never native, the pointer
         * off by the scale). */
        int w = 0, h = 0;
        pc_ph_window_pixels(&w, &h); /* (the window's, SDL's: the header carries it inside a present) */
        if (w <= 0 || h <= 0)
            w = window_w, h = window_h;
        extent.width = (uint32_t)w < caps.minImageExtent.width ? caps.minImageExtent.width
            : (uint32_t)w > caps.maxImageExtent.width          ? caps.maxImageExtent.width
                                                               : (uint32_t)w;
        extent.height = (uint32_t)h < caps.minImageExtent.height ? caps.minImageExtent.height
            : (uint32_t)h > caps.maxImageExtent.height           ? caps.maxImageExtent.height
                                                                 : (uint32_t)h;
    }
    if (!extent.width || !extent.height)
        return 0;
    uint32_t images = caps.minImageCount + 1;
    if (caps.maxImageCount && images > caps.maxImageCount)
        images = caps.maxImageCount;
    VkSwapchainCreateInfoKHR info = { .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = surface,
        .minImageCount = images,
        .imageFormat = format.format,
        .imageColorSpace = format.colorSpace,
        .imageExtent = extent,
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = caps.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .presentMode = mode,
        .clipped = VK_TRUE };
    if (!(caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR))
        info.compositeAlpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    if (!vk_check(vkCreateSwapchainKHR(vk.device, &info, NULL, &swapchain), "vkCreateSwapchainKHR"))
        return 0;
    present_id_before = present_id, ++swapchains_made;
    swapchain_mode = mode;
    swapchain_format = format.format;
    swapchain_extent = extent;
    swapchain_count = 8;
    vkGetSwapchainImagesKHR(vk.device, swapchain, &swapchain_count, swapchain_images);
    VkSemaphoreCreateInfo semaphore = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    for (uint32_t i = 0; i < swapchain_count; i++)
        vkCreateSemaphore(vk.device, &semaphore, NULL, &rendered[i]);
    swapchain_stale = 0;
    if (pc_cost_on)
        log_swapchain(modes, mode_count, caps, images);
    swapchain_why = "unknown";
    return 1;
}

/* ---- pipelines ---- */

static VkPipelineLayout make_layout(VkDescriptorSetLayout set, uint32_t push_bytes)
{
    VkPushConstantRange range = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, push_bytes };
    VkPipelineLayoutCreateInfo info = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &set,
        .pushConstantRangeCount = push_bytes ? 1 : 0,
        .pPushConstantRanges = &range };
    VkPipelineLayout layout = VK_NULL_HANDLE;
    vk_check(vkCreatePipelineLayout(vk.device, &info, NULL, &layout), "vkCreatePipelineLayout");
    return layout;
}
#define EDGES_FORMAT VK_FORMAT_R8G8_UNORM
#define WEIGHTS_FORMAT VK_FORMAT_R8G8B8A8_UNORM
static VkPipeline fullscreen(VkShaderModule vs, VkShaderModule fs, VkPipelineLayout layout, VkFormat format)
{
    vk_pipeline_desc d = { .vertex = vs,
        .fragment = fs,
        .layout = layout,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        .color_count = 1,
        .color_formats = &format,
        .depth_format = VK_FORMAT_UNDEFINED,
        .write_masks = { 15 },
        .blend = -1 };
    return vk_pipeline(&d);
}
static int make_pipelines(void)
{
    /* 12-15: the probe field (vk_probes.inc); 16: the lights; 17: the medium's texture; 18, 19: the fog volumes;
     * 20: the menu's backdrop (backdrop_keep); 21, 22: the particles (vk_particles.inc) */
    VkDescriptorType scaled_types[32];
    for (int i = 0; i < 32; i++)
        scaled_types[i] = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    scaled_types[0] = scaled_types[12] = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    scaled_types[16] = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    /* 23: the material target; 24: traced reflections; 25-30: the target's translucent layer; 31: its effects record (32: the
     * push descriptors' least limit, all taken) */
    scaled_set = vk_push_layout(scaled_types, 32);
    single_set = vk_push_layout(&scaled_types[1], 1);
    triple_set = vk_push_layout(&scaled_types[1], 3);
    scaled_layout = make_layout(scaled_set, 0);
    fxaa_layout = make_layout(single_set, 8);
    movie_layout = make_layout(single_set, 8); /* the intro movie's picture, and its crop */
    smaa_layout = make_layout(triple_set, sizeof(smaa_push));
    downsample_layout = make_layout(single_set, sizeof(downsample_push));
    VkShaderModule vs = VK_SHADER(fullscreen_vert),
                   scaled = VK_SHADER(scaled_frag),
                   fxaa = VK_SHADER(fxaa_frag),
                   movie = VK_SHADER(present_movie_frag),
                   edges = VK_SHADER(smaa_edges_frag),
                   weights = VK_SHADER(smaa_weights_frag),
                   blend = VK_SHADER(smaa_blend_frag),
                   down = VK_SHADER(downsample_frag);
    scaled_to_window = fullscreen(vs, scaled, scaled_layout, WINDOW_FORMAT);
    scaled_to_view = fullscreen(vs, scaled, scaled_layout, VIEW_FORMAT);
    scaled_to_lit32 = fullscreen(vs, scaled, scaled_layout, LIT32_FORMAT); /* (optional: without it, 16-bit) */
    fxaa_pipeline = fullscreen(vs, fxaa, fxaa_layout, WINDOW_FORMAT);
    fxaa_to_view = fullscreen(vs, fxaa, fxaa_layout, VIEW_FORMAT);
    movie_pipeline = fullscreen(vs, movie, movie_layout, WINDOW_FORMAT);
    smaa_edges_pipeline = fullscreen(vs, edges, smaa_layout, EDGES_FORMAT);
    smaa_weights_pipeline = fullscreen(vs, weights, smaa_layout, WEIGHTS_FORMAT);
    smaa_blend_to_window = fullscreen(vs, blend, smaa_layout, WINDOW_FORMAT);
    smaa_blend_to_view = fullscreen(vs, blend, smaa_layout, VIEW_FORMAT);
    downsample_pipeline = fullscreen(vs, down, downsample_layout, WINDOW_FORMAT);
    VkShaderModule modules[8] = { vs, scaled, fxaa, movie, edges, weights, blend, down };
    for (int i = 0; i < 8; i++)
        vkDestroyShaderModule(vk.device, modules[i], NULL);
    return scaled_to_window && scaled_to_view && fxaa_pipeline && fxaa_to_view
        && movie_pipeline && smaa_edges_pipeline && smaa_weights_pipeline && smaa_blend_to_window && smaa_blend_to_view
        && downsample_pipeline;
}

/* ---- window ---- */

/* X11: the swapchain gets its own connection to the X server. SDL's surface would use the window's, whose events only the window
 * thread reads (host_thread.c); while that thread's pump is held (the title bar dragged, a compositor round trip) the events back up
 * on the shared connection, the X server stops taking its requests, and every present waits on the pump (host_pump_stall_smoke). With
 * its own connection the presents go on. Elsewhere, or when the X library or the xcb surface is missing: SDL's surface. */
#ifdef __linux__
#include <dlfcn.h>
typedef struct xcb_connection_t xcb_connection_t;
typedef struct {
    VkStructureType sType;
    const void* pNext;
    VkFlags flags;
    xcb_connection_t* connection;
    uint32_t window;
} xcb_surface_info; /* (VkXcbSurfaceCreateInfoKHR, without the xcb headers) */
typedef VkResult(VKAPI_PTR* create_xcb_surface_fn)(VkInstance, const xcb_surface_info*, const VkAllocationCallbacks*, VkSurfaceKHR*);
static xcb_connection_t* surface_connection;
static void (*xcb_disconnect_fn)(xcb_connection_t*);
static int own_x_surface(SDL_Window* win, const char* const* extensions, Uint32 count)
{
    int xcb_surface = 0;
    for (Uint32 i = 0; extensions && i < count; i++)
        xcb_surface |= !strcmp(extensions[i], "VK_KHR_xcb_surface");
    Sint64 xwindow = SDL_GetNumberProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
    create_xcb_surface_fn create = xcb_surface && xwindow
        ? (create_xcb_surface_fn)vk_get_instance_proc_addr(vk.instance, "vkCreateXcbSurfaceKHR") : NULL;
    static void* library;
    if (create && !library)
        library = dlopen("libxcb.so.1", RTLD_NOW | RTLD_LOCAL);
    xcb_connection_t* (*connect)(const char*, int*) = library ? (xcb_connection_t * (*)(const char*, int*)) dlsym(library, "xcb_connect") : NULL;
    int (*has_error)(xcb_connection_t*) = library ? (int (*)(xcb_connection_t*))dlsym(library, "xcb_connection_has_error") : NULL;
    xcb_disconnect_fn = library ? (void (*)(xcb_connection_t*))dlsym(library, "xcb_disconnect") : NULL;
    if (!create || !connect || !has_error || !xcb_disconnect_fn)
        return 0;
    xcb_connection_t* c = connect(NULL, NULL); /* ($DISPLAY, as SDL's) */
    if (!c || has_error(c)) {
        if (c)
            xcb_disconnect_fn(c);
        return 0;
    }
    xcb_surface_info info = { VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR, NULL, 0, c, (uint32_t)xwindow };
    if (create(vk.instance, &info, NULL, &surface) != VK_SUCCESS) {
        xcb_disconnect_fn(c);
        return 0;
    }
    surface_connection = c;
    return 1;
}
static void own_x_surface_gone(void) /* (after the surface) */
{
    if (surface_connection)
        xcb_disconnect_fn(surface_connection);
    surface_connection = NULL;
}
#else
static int own_x_surface(SDL_Window* win, const char* const* extensions, Uint32 count)
{
    (void)win, (void)extensions, (void)count;
    return 0;
}
static void own_x_surface_gone(void) {}
#endif

extern SDL_Window* pc_window_create(SDL_PropertiesID props); /* boot_window.c: kept across an engine reload */
extern void pc_window_place(SDL_PropertiesID props, int width, int height); /* boot_window.c */
/* An engine reload (engine_reload.c): the device and everything on it, the
 * surface and the instance go; the window stays for the next library. */
static void release_carried_picture(void);
static void free_shows(void);
void pc_vk_shutdown(void)
{
    release_carried_picture(); /* (a quit before the first present; an unload has handed it on: pc_vk_window_picture) */
    if (!vk.instance)
        return;
    pc_vk_hw_release_reads();
    if (vk.device) {
        vkDeviceWaitIdle(vk.device);
        free_shows();
    }
    vk_core_teardown(surface);
    surface = VK_NULL_HANDLE;
    own_x_surface_gone();
    swapchain = VK_NULL_HANDLE;
}
static SDL_Window* abandon(SDL_Window* win)
{
    SDL_DestroyWindow(win);
    return NULL;
}
SDL_Window* pc_vk_create_window(const char* title, int width, int height)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title);
    pc_window_place(props, width, height); /* boot_window.c: a remembered place, else (40, 40) */
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
    SDL_Window* win = pc_window_create(props);
    SDL_DestroyProperties(props);
    if (!win) {
        /* The offscreen driver (headless runs) may lack a Vulkan surface:
         * a plain window still carries input and the overlay. */
        props = SDL_CreateProperties();
        SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, width);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, height);
        win = pc_window_create(props);
        SDL_DestroyProperties(props);
        if (!win || !SDL_Vulkan_LoadLibrary(NULL)) {
            fprintf(stderr, "[vk] no Vulkan window: %s\n", SDL_GetError());
            return win ? abandon(win) : NULL;
        }
    }
    Uint32 extension_count = 0;
    const char* const* extensions = SDL_Vulkan_GetInstanceExtensions(&extension_count);
    if (!vk_core_init(extensions, extensions ? extension_count : 0))
        return abandon(win);
    window = win;
    SDL_GetWindowSizeInPixels(win, &window_w, &window_h);
    int headless = !strcmp(SDL_GetCurrentVideoDriver(), "offscreen") || getenv("ROOD_VK_HEADLESS");
    int x11 = !strcmp(SDL_GetCurrentVideoDriver(), "x11");
    if (!headless && vkCreateSwapchainKHR
        && ((x11 && own_x_surface(win, extensions, extension_count)) || SDL_Vulkan_CreateSurface(win, vk.instance, NULL, &surface))) {
        VkBool32 supported = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(vk.gpu, vk.queue_family, surface, &supported);
        if (!supported || !make_swapchain()) {
            fprintf(stderr, "[vk] cannot present to this window; rendering offscreen\n");
            swapchain = VK_NULL_HANDLE;
            vkDestroySurfaceKHR(vk.instance, surface, NULL); /* offscreen from now on (sizes from the events) */
            surface = VK_NULL_HANDLE;
            own_x_surface_gone();
        }
    } else if (!headless)
        fprintf(stderr, "[vk] no Vulkan surface (%s); rendering offscreen\n", SDL_GetError());
    VkSemaphoreCreateInfo semaphore = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    for (int i = 0; i < VK_FRAMES; i++)
        vkCreateSemaphore(vk.device, &semaphore, NULL, &acquired[i]);
    if (!make_pipelines())
        return abandon(win);
    if (!vk_image_create(&present_movie, 320, 224, VK_FORMAT_R8G8B8A8_UNORM, /* the intro movie's picture */
            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        return abandon(win);
    pc_vk_active = 1;
    pc_hw_init();
    pc_overlay_init(win, NULL);
    /* As gl_present.c: the variables apply only when set (the settings keep theirs). */
    const char* widescreen = getenv("ROOD_WIDESCREEN");
    if (widescreen && *widescreen) {
        pc_view_set_env(widescreen);
        if (pc_settings_env_override)
            pc_settings_env_override("view_aspect"); /* not saved as the user's (project_settings.cpp) */
    }
    const char* perspective = getenv("ROOD_PERSPECTIVE");
    if (perspective && *perspective) {
        pc_hw_perspective = *perspective != '0';
        if (pc_settings_env_override)
            pc_settings_env_override("perspective_textures");
    }
    fprintf(stderr, "[vk] presenting %s\n", swapchain ? "to a swapchain" : "offscreen (headless)");
    return win;
}
/* SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED (boot_window.c, between frames). With
 * a swapchain only marks it stale: the next frame recreates it at the
 * surface's extent, which is the window image's size from then on (the
 * event can lag the surface, or carry a passing size, while the window
 * switches to or from fullscreen). */
void pc_vk_resize(int width, int height)
{
    if (!swapchain) {
        window_w = width;
        window_h = height;
    }
    if (surface && (!swapchain || (int)swapchain_extent.width != width || (int)swapchain_extent.height != height))
        mark_stale("resize");
}
/* At the frame's start (nothing drawn into the window image yet): a stale
 * swapchain is recreated (make_swapchain waits for the device to go idle
 * first, so no frame in flight still uses the old one) and the window image
 * takes its size. Every pass of the frame then draws at that size, and the
 * blit to the swapchain image matches it exactly: a window image larger
 * than the swapchain (the window image kept a fullscreen size while the
 * surface was already back to windowed) wrote outside the swapchain image
 * and lost the device. */
/* The swapchain's present mode for the system RPC and tests: "fifo" (waits for the refresh: vsync), "mailbox", "immediate", or "none"
 * before the first swapchain. */
const char* pc_vk_present_mode_name(void)
{
    if (!swapchain)
        return "none";
    return swapchain_mode == VK_PRESENT_MODE_FIFO_KHR ? "fifo" : swapchain_mode == VK_PRESENT_MODE_MAILBOX_KHR ? "mailbox" : "immediate";
}
static void sync_swapchain(void)
{
    if (!surface || vk.lost)
        return;
    if (swapchain && swapchain_vsync != VSYNC_NOW())
        mark_stale("vsync setting changed"); /* settings vsync changed: another present mode */
    if (swapchain_stale)
        make_swapchain(); /* fails while the window has no area (minimised): stays stale, tried next frame */
    if (swapchain) {
        window_w = (int)swapchain_extent.width;
        window_h = (int)swapchain_extent.height;
    }
}

/* ---- present passes ---- */

static int ensure_view(view_target* v, int w, int h)
{
    if (v->w == w && v->h == h && v->image.image)
        return 1;
    vk_image_destroy_later(&v->image);
    v->w = v->h = 0;
    if (!vk_image_create(&v->image, w, h, VIEW_FORMAT,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                | VK_IMAGE_USAGE_TRANSFER_SRC_BIT /* (backdrop_keep reads the brightness input) */))
        return 0;
    v->w = w, v->h = h;
    return 1;
}
static int window_image_shown; /* the window image holds a presented picture (one kept after a restore: pc_hw_restore_held) */
static int ensure_window_image(void)
{
    if (window_image.image && window_image.width == window_w && window_image.height == window_h && window_image.format == WINDOW_FORMAT)
        return 1;
    vk_image_destroy_later(&window_image);
    window_image_shown = 0;
    return vk_image_create(&window_image, window_w, window_h, WINDOW_FORMAT,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
            | VK_IMAGE_USAGE_SAMPLED_BIT);
}
static int ensure_image(vk_image* image, int w, int h, VkFormat format)
{
    if (image->image && image->width == w && image->height == h)
        return 1;
    vk_image_destroy_later(image);
    return vk_image_create(image, w, h, format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
}
/* The medium's texture (atmosphere.h pc_medium_texture: the detail noise,
 * the interactive fog's fields), for the present pass's Low haze and the
 * traced haze (vk_rt.inc): uploaded whole once, then its field slices when
 * they change (once a vsync at most). Call outside a render pass. */
VkImageView pc_vk_medium_texture(void)
{
    /* One image per frame in flight: the slot's last frame has finished
     * when it records again, so an upload needs no wait for earlier reads,
     * and only the passes after it wait for the copy (not a full barrier:
     * the fields change every vsync while the fog moves). */
    static vk_image images[VK_FRAMES];
    static unsigned uploaded[VK_FRAMES];
    static int whole[VK_FRAMES];
    vk_image* image = &images[vk.frame];
    const pc_present_header* header = pc_ph();
    unsigned serial = header->medium_texture_serial;
    if (!image->image) {
        if (!vk_image_create_3d(image, PC_MEDIUM_TEX_SIZE, PC_MEDIUM_TEX_SIZE, PC_MEDIUM_TEX_DEPTH, VK_FORMAT_R8G8B8A8_UNORM,
                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
            return VK_NULL_HANDLE;
        whole[vk.frame] = 1;
    }
    if (whole[vk.frame] || serial != uploaded[vk.frame]) {
        int z0 = whole[vk.frame] ? 0 : PC_MEDIUM_TEX_NOISE, depth = PC_MEDIUM_TEX_DEPTH - z0;
        size_t slice = (size_t)PC_MEDIUM_TEX_SIZE * PC_MEDIUM_TEX_SIZE * 4, bytes = slice * depth; /* RGBA8 */
        vk_slice staging = vk_arena(bytes, 16);
        if (staging.data) {
            size_t noise_bytes = whole[vk.frame] ? slice * PC_MEDIUM_TEX_NOISE : 0;
            if (noise_bytes)
                memcpy(staging.data, pc_medium_noise(), noise_bytes);
            memcpy((unsigned char*)staging.data + noise_bytes, header->medium_fields, sizeof header->medium_fields);
            vk_end_rendering();
            VkCommandBuffer cmd = vk_cmd();
            VkBufferImageCopy region = { .bufferOffset = staging.offset,
                .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                .imageOffset = { 0, 0, z0 },
                .imageExtent = { PC_MEDIUM_TEX_SIZE, PC_MEDIUM_TEX_SIZE, (uint32_t)depth } };
            vkCmdCopyBufferToImage(cmd, staging.buffer, image->image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
            VkMemoryBarrier2 copied = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
                .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                .dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT };
            VkDependencyInfo dependency = { .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                .memoryBarrierCount = 1,
                .pMemoryBarriers = &copied };
            vkCmdPipelineBarrier2(cmd, &dependency);
            whole[vk.frame] = 0, uploaded[vk.frame] = serial;
        }
    }
    return image->view;
}
/* SMAA's lookup textures, uploaded once (antialias.c). */
static int smaa_upload(vk_image* image, VkFormat format, const unsigned char* data, int w, int h, int texel_bytes)
{
    if (!vk_image_create(image, w, h, format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        return 0;
    size_t bytes = (size_t)w * h * texel_bytes;
    vk_slice staging = vk_arena(bytes, 16);
    if (!staging.data)
        return 0;
    memcpy(staging.data, data, bytes);
    vk_end_rendering();
    VkBufferImageCopy region = { .bufferOffset = staging.offset,
        .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .imageExtent = { (uint32_t)w, (uint32_t)h, 1 } };
    vkCmdCopyBufferToImage(vk_cmd(), staging.buffer, image->image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    vk_barrier();
    return 1;
}
static int smaa_ready(void)
{
    static int state; /* 0 not yet, 1 ready, -1 failed */
    if (!state) {
        int aw, ah, sw, sh;
        const unsigned char* area = pc_smaa_area_texture(&aw, &ah);
        const unsigned char* search = pc_smaa_search_texture(&sw, &sh);
        state = smaa_upload(&smaa_area, VK_FORMAT_R8G8_UNORM, area, aw, ah, 2)
                && smaa_upload(&smaa_search, VK_FORMAT_R8_UNORM, search, sw, sh, 1)
            ? 1
            : -1;
    }
    return state > 0;
}
static void begin_single(const vk_image* image, int x, int y, int w, int h);
/* Pass `stage` of the post chain renders into the window's view rectangle
 * when it is the last of `stages`, else into the next lit-sized image;
 * returns that image (the input of the pass after it). */
static int brightness_stage; /* this frame's chain ends with the brightness curve (brightness_on) */
static view_target brightness_input; /* its input: the chain's last image, view-sized 16-bit float */
static const vk_image* stage_begin(int stage, int stages, int lit_w, int lit_h, int view_x, int view_y, int view_w,
    int view_h)
{
    if (stage + 1 >= stages) {
        begin_single(&window_image, view_x, view_y, view_w, view_h);
        return &window_image;
    }
    if (stage == 0 && lit32_stage) {
        begin_single(&lit32, 0, 0, lit_w, lit_h);
        return &lit32;
    }
    if (brightness_stage && stage + 2 >= stages) { /* settings brightness: its 16-bit input, view-sized */
        begin_single(&brightness_input.image, 0, 0, view_w, view_h);
        return &brightness_input.image;
    }
    const vk_image* out = &chain[stage & 1].image;
    begin_single(out, 0, 0, lit_w, lit_h);
    return out;
}
static void begin_single(const vk_image* image, int x, int y, int w, int h)
{
    vk_attachments a = { .colors = { image->view }, .color_count = 1, .width = image->width, .height = image->height };
    vk_begin_rendering(&a);
    VkViewport viewport = { (float)x, (float)y, (float)w, (float)h, 0, 1 };
    VkRect2D scissor = { { x, y }, { (uint32_t)w, (uint32_t)h } };
    VkCommandBuffer cmd = vk_cmd();
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdSetDepthTestEnable(cmd, VK_FALSE);
    vkCmdSetDepthWriteEnable(cmd, VK_FALSE);
    vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_ALWAYS);
}

/* Brightness (settings brightness; gl_present.c's brightness block, the
 * same rule): at 50 nothing runs; otherwise the post chain gets one more
 * stage: what would have gone to the window goes to a view-sized 16-bit
 * float image (brightness_input), drawn into the window's view through
 * brightness.frag. The pipelines are made on first use: the curve's, and
 * the downsample and native-VRAM passes into the 16-bit format (the other
 * passes have theirs already). */
extern float pc_present_brightness_factor(void);
static VkPipelineLayout brightness_layout;
static VkPipeline brightness_pipeline, downsample_to_view, movie_to_view;
static int brightness_on(int view_w, int view_h)
{
    static int state; /* 0 not yet, 1 ready, -1 failed */
    if (pc_ph()->present_brightness == 50 || state < 0 || view_w <= 0 || view_h <= 0)
        return 0;
    if (!state) {
        VkShaderModule vs = VK_SHADER(fullscreen_vert),
                       fs = VK_SHADER(brightness_frag),
                       down = VK_SHADER(downsample_frag),
                       movie = VK_SHADER(present_movie_frag);
        brightness_layout = make_layout(single_set, 16);
        if (vs && fs && down && movie && brightness_layout) {
            brightness_pipeline = fullscreen(vs, fs, brightness_layout, WINDOW_FORMAT);
            downsample_to_view = fullscreen(vs, down, downsample_layout, VIEW_FORMAT);
            movie_to_view = fullscreen(vs, movie, movie_layout, VIEW_FORMAT);
        }
        VkShaderModule modules[4] = { vs, fs, down, movie };
        for (int i = 0; i < 4; i++)
            if (modules[i])
                vkDestroyShaderModule(vk.device, modules[i], NULL);
        state = brightness_pipeline && downsample_to_view && movie_to_view ? 1 : -1;
        if (state < 0) {
            fprintf(stderr, "[vk] brightness unavailable (its pipelines did not build)\n");
            return 0;
        }
    }
    return ensure_view(&brightness_input, view_w, view_h);
}
/* The modern menu's backdrop (Ashley tab; gl_present.c "The modern menu's backdrop" says why and how):
 * every present while the modern menu is up and shows the world keeps the chain's finished picture
 * (before game text and the brightness curve); a present of the menu's model view shows it, under the
 * menu's ground colour and opacity, where the frame has 2D (the present shader, binding 20). */
extern int pc_ui_menu_active(void) __attribute__((weak));            /* ui/menu_bridge.c */
extern int pc_ui_menu_backdrop(float rgba[4]) __attribute__((weak)); /* ui/ui_theme.cpp: ground, opacity */
extern int pc_hw_present_menu_model(void) __attribute__((weak));     /* gpu_hw.c */
extern int pc_hw_present_menu_studio(void) __attribute__((weak));    /* gpu_hw.c: its studio light */
extern int pc_ui_menu_model_light(pc_menu_light* out) __attribute__((weak)); /* ui/menu_light.cpp: its rig */
static view_target backdrop;
static int backdrop_valid;
static unsigned backdrop_keeps; /* pictures kept so far */
/* gl_present.c pc_gl_menu_backdrop_kept */
int pc_vk_menu_backdrop_kept(void) { return backdrop_valid ? (int)(backdrop_keeps & 0x3FFFFFFF) + 1 : 0; }
/* The present shader's backdrop fields and its image (binding 20). */
static VkImageView backdrop_fill(present_ubo* u)
{
    float rgba[4] = { 0, 0, 0, 1 };
    int mode = 0;
    if (pc_hw_present_menu_model && pc_hw_present_menu_model() && pc_ph()->menu_backdrop_ok) {
        memcpy(rgba, pc_ph()->menu_backdrop, sizeof rgba);
        mode = backdrop_valid ? 2 : 1;
    }
    if (mode == 1)
        rgba[3] = 1;
    memcpy(u->backdrop_color, rgba, sizeof rgba);
    u->backdrop[0] = mode;
    u->backdrop[1] = pc_hw_present_menu_studio && pc_hw_present_menu_studio(); /* scaled.frag menu_studio */
    pc_menu_light light = pc_ph()->menu_light; /* the rig as data (theme.json "menu_model_light"; RPC graphics menu_light) */
    if (!pc_ph()->menu_light_ok)
        pc_ui_menu_model_light_defaults(&light);
    pc_menu_light_pack(&light, u->studio);
    return mode == 2 ? backdrop.image.view : vk_hw.dummy_color.view;
}
static void backdrop_keep(int view_x, int view_y, int view_w, int view_h)
{
    if (!pc_ph()->menu_active) {
        backdrop_valid = 0;
        if (backdrop.image.image) { /* the menu closed: give the picture's memory back */
            vk_image_destroy_later(&backdrop.image);
            backdrop.w = backdrop.h = 0;
        }
        return;
    }
    if ((pc_hw_present_menu_model && pc_hw_present_menu_model()) || !ensure_view(&backdrop, view_w, view_h))
        return;
    const vk_image* from = brightness_stage ? &brightness_input.image : &window_image;
    int x = brightness_stage ? 0 : view_x, y = brightness_stage ? 0 : view_y;
    vk_end_rendering();
    VkImageBlit region = { .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .srcOffsets = { { x, y, 0 }, { x + view_w, y + view_h, 1 } },
        .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .dstOffsets = { { 0, 0, 0 }, { view_w, view_h, 1 } } };
    vkCmdBlitImage(vk_cmd(), from->image, VK_IMAGE_LAYOUT_GENERAL, backdrop.image.image, VK_IMAGE_LAYOUT_GENERAL, 1,
        &region, VK_FILTER_NEAREST);
    vk_barrier();
    backdrop_valid = 1;
    ++backdrop_keeps;
}
/* The last stage: brightness_input through the curve into the window's view. */
static void brightness_draw(int view_x, int view_y, int view_w, int view_h)
{
    vk_section("brightness");
    begin_single(&window_image, view_x, view_y, view_w, view_h);
    VkCommandBuffer cmd = vk_cmd();
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, brightness_pipeline);
    vk_descriptors d = { 0 };
    vk_descriptors_image(&d, 0, brightness_input.image.view, vk.nearest);
    vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_GRAPHICS, brightness_layout);
    struct {
        int origin[2];
        float factor, unused;
    } push = { { view_x, view_y }, powf(2.5f, (pc_ph()->present_brightness - 50) / 50.0f), 0 };
    vkCmdPushConstants(cmd, brightness_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
        sizeof push, &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

#include "post_vk.inc" /* the post stack: grade pass, Gaussian and convolution bloom, meter */
#include "game_clock.h"
#include "input_latency.h"
#include <stddef.h>

static pc_light_gpu present_lights[PC_LIGHTS_MAX];
static int present_light_count;
static void fill_present_ubo(present_ubo* u, int x, int y, int w, int h, int view_w, int view_h, int gi,
    int gi_w, int gi_h, const float lo[3], const float hi[3])
{
    memset(u, 0, sizeof *u);
    u->rect[0] = x, u->rect[1] = y, u->rect[2] = w, u->rect[3] = h;
    const pc_post_frame* pf = &post_frame;
    u->i0[0] = pc_hw_scale, u->i0[1] = pc_ph()->gl_filter, u->i0[2] = pc_ph()->gl_show_depth;
    /* 16: emissive texels in the shade target (emissive.h); 32: the grade pass runs (they may exceed 1 for bloom). */
    u->i0[3] = pf->flags | post_hdr | (pc_ph()->emissive_active ? 16 : 0) | (post_grade_on ? 32 : 0);
    u->view[0] = (float)view_w, u->view[1] = (float)view_h;
    u->f0[0] = pf->focus_sz;
    u->f0[1] = pf->dof_radius * view_h / 720.0f;
    u->f0[2] = pf->aperture;
    u->tilt[0] = pf->tilt[0], u->tilt[1] = pf->tilt[1], u->tilt[2] = pf->tilt[2] * view_h / 720.0f;
    u->tilt[3] = pf->near_blur; /* scaled.frag: the share of the blur in front of the focal plane */
    u->look[0] = pf->shoulder[0], u->look[1] = pf->shoulder[1], u->look[2] = pf->tilt_feather, u->look[3] = pf->focus_far;
    memset(u->glow, 0, sizeof u->glow);
    if (pf->grade && pf->hdr) {
        u->glow[0][0] = pf->exposure_scale, u->glow[0][1] = pf->tone[0], u->glow[0][2] = pf->tone[1], u->glow[0][3] = pf->tone[2];
        u->glow[1][0] = pf->tone[3];
    }
    memcpy(u->fog, pf->fog, sizeof u->fog);
    u->fog_range[0] = pf->fog_range[0], u->fog_range[1] = pf->fog_range[1];
    /* Lighting: world-space lights (every one: a storage buffer, binding
     * 16) and the projection to invert. */
    static float lw[PC_LIGHTS_MAX][4];
    static int wants[PC_LIGHTS_MAX], slots[PC_LIGHTS_MAX];
    float hh, ox, oy;
    int count = 0;
    if (pc_ph_scene_projection(&hh, &ox, &oy)) { /* the picture's projection (the renderer's choice, applied now) */
        count = pc_ph()->light_count;
        memcpy(present_lights, pc_ph()->lights, (size_t)count * sizeof *present_lights);
        for (int i = 0; i < count; ++i) {
            memcpy(lw[i], present_lights[i].world, sizeof lw[i]);
            wants[i] = present_lights[i].info[0];
        }
        if (gi && pc_ph()->rt_shadows)
            for (int i = 0; i < count; i++)
                slots[i] = wants[i] ? -2 : -1;
        else { /* no traced visibility: shadow maps (vk_shadows.c) for the most important casters */
            pc_ph_lights_shadow_pick(count, wants, pc_vk_shadows_slots());
            pc_vk_shadows_update(count, (const float(*)[4])lw, wants, slots);
        }
        float r[3][3], t[3], a, b, r_inverse[3][3];
        if (pc_ph_scene_camera_get(r, t, &hh, &a, &b) && pc_ph_scene_camera_inverse(r_inverse)) {
            for (int col = 0; col < 3; col++)
                for (int row = 0; row < 3; row++) {
                    u->inverse_rotation[col][row] = r_inverse[row][col];
                    u->normal_to_world[col][row] = r[col][row];
                }
            u->camera_translation[0] = t[0], u->camera_translation[1] = t[1], u->camera_translation[2] = t[2];
        }
        pc_ph_scene_projection(&hh, &ox, &oy);
        u->projection[0] = hh * pc_view_k(pc_ph()->view_n);
        u->projection[1] = hh;
        u->screen_offset[0] = ox, u->screen_offset[1] = oy;
    }
    for (int i = 0; i < count; i++)
        present_lights[i].info[0] = slots[i];
    present_light_count = count;
    {
        /* The battle range disk, between the game frames as the image is (range_disk.c); nothing in the depth view. */
        float origin[3], inverse[4], radius;
        const pc_range_disk_header* rd = &pc_ph()->range_disk;
        if (!pc_ph()->gl_show_depth && pc_range_disk_blend(rd, pc_hw_present_blend(), origin, inverse, &radius)) {
            for (int i = 0; i < 3; i++)
                u->disk[0][i] = origin[i], u->disk[2][i] = rd->color[i];
            u->disk[0][3] = 1.0f;
            for (int i = 0; i < 4; i++)
                u->disk[1][i] = inverse[i];
            u->disk[2][3] = radius;
            u->disk[3][0] = rd->top, u->disk[3][1] = rd->bottom, u->disk[3][2] = rd->rim;
            u->disk[4][0] = rd->above, u->disk[4][1] = rd->below, u->disk[4][2] = rd->soft, u->disk[4][3] = rd->up;
        }
    }
    if (!pc_ph()->gl_show_depth) /* the rims drawn into the target (actor_rim.c: the renderer's slots) */
        pc_actor_rim_slots((float(*)[2][4])u->rim, u->rim[PC_ACTOR_RIM_SLOTS * 2]);
    u->i1[0] = pc_ph()->gl_view_mode;
    u->i1[1] = count;
    u->i1[2] = gi ? (pc_ph()->gi_enabled ? (pc_ph()->gi_debug == 1 ? 2 : 1) : 0) | (pc_ph()->rt_shadows ? 4 : 0)
                  | (pc_ph()->gi_debug == 2 ? 8 : 0) | (pc_ph()->baked_shadows_active || pc_ph()->ao_traced ? 16 : 0)
                  | (pc_ph()->gi_debug == 3 ? 32 : 0)
                  : 0;
    u->i2[0] = gi_w, u->i2[1] = gi_h, u->i2[2] = vk_hw.scale_x, u->i2[3] = vk_hw.scale_y;
    u->f0[3] = pc_ph()->baked_scale;
    {
        const float* b = pc_ph()->baked_shadow;
        for (int i = 0; i < 4; i++)
            u->baked_shadow[0][i] = b[i];
        u->baked_shadow[1][0] = b[4];
    }
    u->f1[0] = pc_ph()->gi_strength;
    u->f1[1] = gi ? pc_ph()->fog_density : 0;
    u->f1[2] = pc_ph()->shadow_softness;
    u->f1[3] = pc_ph()->normal_smoothing;
    if (gi) {
        u->room_lo[0] = lo[0], u->room_lo[1] = lo[1], u->room_lo[2] = lo[2];
        u->room_hi[0] = hi[0], u->room_hi[1] = hi[1], u->room_hi[2] = hi[2];
    } else {
        memcpy(u->room_lo, pc_ph()->room_lo, sizeof u->room_lo), memcpy(u->room_hi, pc_ph()->room_hi, sizeof u->room_hi); /* the unshadowed haze fills the room too */
    }
    /* Lighting quality: haze Low (set after the froxel haze binds), AO, shadow map filter. */
    u->quality0[1] = pc_ph()->fog_anisotropy;
    u->quality0[2] = pc_ph()->ao_radius;
    u->quality0[3] = pc_ph()->ao_strength;
    u->quality1[0] = pc_ph()->shadow_map_filter;
    u->quality1[1] = pc_ph()->ssao[gi ? 1 : 0];
    u->quality1[2] = pc_ph()->haze_debug; /* the haze alone (atmosphere.h) */
    u->quality2[0] = pc_ph()->light_size;
    /* The sun and sky: the trace weighs a shadow-casting sun into the visibility. */
    u->env_mode[2] = pc_ph_env_gpu_get(&u->env);
    u->env_mode[0] = gi && pc_ph()->rt_shadows && u->env.sun_col[3] > 0.5f ? -2 : -1;
    if (u->env_mode[0] == -1 && u->env.sun_col[3] > 0.5f
        && pc_vk_shadows_sun(u->env.sun_dir, u->sun_matrix, u->sun_light, u->sun_tile))
        u->env_mode[0] = 0; /* no traced visibility: the sun's shadow map */
    if (!u->sun_tile[2])
        u->sun_tile[2] = 1;
    u->env_mode[1] = 0; /* the sky's ambient: set once the probe field is known */
}

/* ---- capture (RPC present_dump) ---- */

typedef struct {
    vk_buffer buffer;
    char name[420];
    int w, h;
} capture;
/* gl_present.c: written beside the name, then renamed (complete when it exists). */
extern void pc_write_ppm_atomic(const char* name, const unsigned char* pixels, int w, int h, int stride, int flip);
extern unsigned pc_presents;
extern int pc_present_sample_pending(int xy[2]); /* gl_present.c: the eyedropper's pixel */
extern void pc_present_sample_store(const unsigned char* pixels, int stride);
static void write_capture(const char* name, const unsigned char* rgba, int w, int h)
{
    pc_write_ppm_atomic(name, rgba, w, h, 4, 0);
}
static void capture_done(void* context)
{
    capture* c = context;
    write_capture(c->name, c->buffer.mapped, c->w, c->h);
    vk_buffer_destroy(&c->buffer);
    free(c);
}
static int burst_index;
static void capture_present(void)
{
    ++pc_presents;
    int sample_at[2];
    if (pc_present_sample_pending(sample_at)) { /* the eyedropper's pixel */
        unsigned char px[36];
        int w = window_image.width, h = window_image.height;
        int x = sample_at[0] - 1, y = sample_at[1] - 1;
        x = x < 0 ? 0 : x > w - 3 ? w - 3 : x;
        y = y < 0 ? 0 : y > h - 3 ? h - 3 : y;
        if (vk_read_image(&window_image, VK_IMAGE_ASPECT_COLOR_BIT, x, y, 3, 3, px, 4))
            pc_present_sample_store(px, 4);
    }
    if (!pc_present_capture[0])
        return;
    int w = window_image.width, h = window_image.height;
    if (pc_present_burst <= 0) {
        unsigned char* pixels = malloc((size_t)w * h * 4);
        if (pixels && vk_read_image(&window_image, VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, w, h, pixels, 4)) {
            pc_hw_presented_scene(pc_present_capture_scene);
            write_capture(pc_present_capture, pixels, w, h);
        }
        free(pixels);
        pc_present_capture[0] = 0;
        return;
    }
    /* A burst reads back asynchronously: written when the frame's slot comes
     * round, so frame timing (and interpolation) stays as in normal play. */
    capture* c = calloc(1, sizeof *c);
    if (c && vk_buffer_create(&c->buffer, (VkDeviceSize)w * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 2)) {
        vk_end_rendering();
        VkBufferImageCopy region = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
            .imageExtent = { (uint32_t)w, (uint32_t)h, 1 } };
        vkCmdCopyImageToBuffer(vk_cmd(), window_image.image, VK_IMAGE_LAYOUT_GENERAL, c->buffer.buffer, 1, &region);
        vk_barrier();
        snprintf(c->name, sizeof c->name, "%s.%04d.ppm", pc_present_capture, burst_index++);
        c->w = w, c->h = h;
        vk_on_frame_done(capture_done, c);
    } else
        free(c);
    if (--pc_present_burst <= 0) {
        burst_index = 0;
        pc_present_capture[0] = 0;
    }
}

/* photo.cpp (rood.capture.photo): the picture as presented (post applied, the overlay not drawn yet),
 * the view's rectangle of the window image read back for a photo when one waits. */
extern void pc_photo_publish_pixels(int id, float aspect, unsigned char* rgba, int w, int h) __attribute__((weak));
static void photo_capture(void)
{
    static int last_capture;
    int capture = pc_ph()->photo_wanted;
    if (!pc_photo_publish_pixels || !capture || capture == last_capture || pc_gl_view[2] <= 0 || pc_gl_view[3] <= 0)
        return;
    int x = pc_gl_view[0], y = pc_gl_view[1], w = pc_gl_view[2], h = pc_gl_view[3];
    if (x < 0 || y < 0 || x + w > (int)window_image.width || y + h > (int)window_image.height)
        return;
    unsigned char* pixels = malloc((size_t)w * h * 4);
    if (pixels && vk_read_image(&window_image, VK_IMAGE_ASPECT_COLOR_BIT, x, y, w, h, pixels, 4)) {
        pc_photo_publish_pixels(capture, pc_ph()->photo_aspect, pixels, w, h);
        last_capture = capture;
    } else {
        free(pixels);
    }
}

/* ---- the frame ---- */

/* The window image to the swapchain. The swapchain is only ever recreated
 * at a frame's start (sync_swapchain): here a frame whose window image does
 * not match it (cannot happen, but a blit outside the swapchain image loses
 * the device) or whose image cannot be acquired (OUT_OF_DATE: the window
 * changed) is submitted without presenting, and the next frame recreates
 * the swapchain. */
/* A probe's image (input_latency.h) tells its steps; pc_vk_latency_wait waits for the last two, on the thread that presented it. */
static int latency_image;
static VkFence latency_fence;
void pc_vk_latency_image(int on) { latency_image = on; }
/* ROOD_TEST_DISPLAY_HZ: when a display of so many refreshes a second, at times of its own, would show a picture that can be shown from `from` on. */
static double test_display_ns(void)
{
    static double ns = -1;
    if (ns < 0) {
        const char* hz = getenv("ROOD_TEST_DISPLAY_HZ");
        ns = hz && atof(hz) > 0 ? 1e9 / atof(hz) : 0;
    }
    return ns;
}
static long long test_refresh(long long from) { return (long long)(ceil(((double)from + 4e5) / test_display_ns()) * test_display_ns()); }
static long long test_shown; /* when it shows the last picture given to it */
/* A picture is given to it: one a refresh, and with two waiting its giver waits. */
static void test_present(void)
{
    const double ns = test_display_ns();
    if (ns <= 0)
        return;
    const long long now = pc_clock_now(), at = test_refresh(now), next = test_shown + (long long)ns;
    test_shown = at > next - (long long)ns / 2 ? at : next;
    const long long wait = test_shown - now - (long long)(2 * ns);
    if (wait > 0)
        nanosleep(&(struct timespec) { .tv_nsec = (long)wait }, NULL);
}
void pc_vk_latency_wait(void)
{
    if (!latency_fence || !swapchain || vk.lost)
        return;
    vkWaitForFences(vk.device, 1, &latency_fence, VK_TRUE, 1000ull * 1000 * 1000);
    const long long drawn = pc_clock_now();
    pc_latency_mark(offsetof(pc_latency_record, drawn), drawn);
    vkDestroyFence(vk.device, latency_fence, NULL);
    latency_fence = VK_NULL_HANDLE;
    if (test_display_ns() > 0)
        pc_latency_mark(offsetof(pc_latency_record, seen), test_refresh(drawn) > test_shown ? test_refresh(drawn) : test_shown);
    else if (vk.present_wait && vkWaitForPresentKHR(vk.device, swapchain, present_id, 200ull * 1000 * 1000) == VK_SUCCESS)
        pc_latency_mark(offsetof(pc_latency_record, seen), pc_clock_now());
}
static int into_slot;
static int keep_in_slot(void);
/* An image to present into, its semaphore signalled when it is free; 0: none (the next frame recreates the swapchain). */
static int acquire_image(VkSemaphore free, uint32_t* index)
{
    uint64_t acquiring = pc_cost_begin();
    VkResult result = vkAcquireNextImageKHR(vk.device, swapchain, 1000ull * 1000 * 1000, free, VK_NULL_HANDLE, index); /* (bounded: a window being reconfigured may hold its images for a while) */
    pc_cost_end(PC_COST_ACQUIRE, acquiring);
    pc_cost_mark("acquire");
    if (result == VK_SUCCESS)
        return 1;
    if (result == VK_SUBOPTIMAL_KHR) {
        mark_stale("suboptimal (acquire)"); /* still presentable: present this one, recreate for the next frame */
        return 1;
    }
    if (result == VK_ERROR_OUT_OF_DATE_KHR)
        mark_stale("out of date (acquire)");
    else if (result == VK_ERROR_DEVICE_LOST)
        vk_device_lost("vkAcquireNextImageKHR");
    else if (result != VK_TIMEOUT && result != VK_NOT_READY) {
        fprintf(stderr, "[vk] vkAcquireNextImageKHR failed (%d): recreating the swapchain\n", (int)result);
        mark_stale("acquire failed");
    }
    return 0;
}
static void blit_to_swapchain(VkCommandBuffer cmd, const vk_image* from, uint32_t index)
{
    VkImageMemoryBarrier2 to_transfer = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = swapchain_images[index],
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    VkMemoryBarrier2 drawn = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, /* (the picture, an earlier submission's) */
        .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        .dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT };
    VkDependencyInfo dependency = { .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .memoryBarrierCount = 1,
        .pMemoryBarriers = &drawn,
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &to_transfer };
    vkCmdPipelineBarrier2(cmd, &dependency);
    VkImageBlit blit = { .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .srcOffsets = { { 0, 0, 0 }, { from->width, from->height, 1 } },
        .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .dstOffsets = { { 0, 0, 0 }, { from->width, from->height, 1 } } };
    vkCmdBlitImage(cmd, from->image, VK_IMAGE_LAYOUT_GENERAL, swapchain_images[index],
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
    VkImageMemoryBarrier2 to_present = to_transfer;
    to_present.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    to_present.dstAccessMask = 0;
    to_present.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    to_present.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    dependency.memoryBarrierCount = 0, dependency.pImageMemoryBarriers = &to_present;
    vkCmdPipelineBarrier2(cmd, &dependency);
}
static void queue_present(uint32_t index)
{
    VkPresentInfoKHR present = { .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &rendered[index],
        .swapchainCount = 1,
        .pSwapchains = &swapchain,
        .pImageIndices = &index };
    VkPresentIdKHR id = { .sType = VK_STRUCTURE_TYPE_PRESENT_ID_KHR, .swapchainCount = 1, .pPresentIds = &present_id };
    if (vk.present_wait)
        ++present_id, present.pNext = &id;
    if (latency_image) {
        pc_latency_mark(offsetof(pc_latency_record, submitted), pc_clock_now());
        VkFenceCreateInfo fence = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        if (vkCreateFence(vk.device, &fence, NULL, &latency_fence) == VK_SUCCESS)
            vkQueueSubmit(vk.queue, 0, NULL, latency_fence); /* (signalled when all given before is done) */
        pc_latency_mark(offsetof(pc_latency_record, presented), pc_clock_now());
    }
    uint64_t presenting = pc_cost_begin();
    vk_show_lock(); /* (the two queues may be one) */
    VkResult result = vkQueuePresentKHR(vk.queue, &present);
    vk_show_unlock();
    test_present();
    pc_cost_end(PC_COST_QPRESENT, presenting);
    pc_cost_mark("queue_present");
    if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR)
        ++pc_window_presents;
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
        mark_stale(result == VK_SUBOPTIMAL_KHR ? "suboptimal (present)" : "out of date (present)");
    else if (result == VK_ERROR_DEVICE_LOST)
        vk_device_lost("vkQueuePresentKHR");
    else if (result != VK_SUCCESS) {
        fprintf(stderr, "[vk] vkQueuePresentKHR failed (%d): recreating the swapchain\n", (int)result);
        mark_stale("present failed");
    }
}
static void present_now(void);
static void present_to_swapchain(void)
{
    if (into_slot >= 0) {
        if (!keep_in_slot())
            vk_frame_submit(VK_NULL_HANDLE, 0, VK_NULL_HANDLE);
        return;
    }
    pthread_mutex_lock(&swap_lock);
    present_now();
    pthread_mutex_unlock(&swap_lock);
}
static void present_now(void)
{
    if (!swapchain || vk.lost || window_image.width != (int)swapchain_extent.width
        || window_image.height != (int)swapchain_extent.height) {
        if (swapchain && !vk.lost)
            mark_stale("window image size differs");
        vk_frame_submit(VK_NULL_HANDLE, 0, VK_NULL_HANDLE);
        return;
    }
    uint32_t index = 0;
    VkSemaphore wait = acquired[vk.frame];
    if (!acquire_image(wait, &index)) {
        vk_frame_submit(VK_NULL_HANDLE, 0, VK_NULL_HANDLE);
        return;
    }
    vk_section("blit");
    VkCommandBuffer cmd = vk_cmd();
    vk_end_rendering();
    blit_to_swapchain(cmd, &window_image, index);
    VkSemaphore done = rendered[index];
    pc_cost_mark("blit_record");
    vk_frame_submit(wait, VK_PIPELINE_STAGE_TRANSFER_BIT, done);
    pc_cost_mark("frame_submit");
    if (vk.lost)
        return; /* not submitted: nothing signals `done` */
    queue_present(index);
}


static int present_frame(const pc_present_display* display);
/* The window image as it is (the picture it presented last; black when it has presented none) goes to the window again. */
static void present_kept(void)
{
    vk_end_rendering();
    if (window_image.image
        && (window_image.width != window_w || window_image.height != window_h || window_image.format != WINDOW_FORMAT)) {
        /* The window was resized meanwhile (sync_swapchain), or the picture is one carried across an engine reload at another size or
         * format: the kept picture is drawn into an image of the window's size, fitted whole with its proportions and black around it, so
         * the swaps go on at the new extent. */
        vk_image old = window_image;
        int shown = window_image_shown;
        memset(&window_image, 0, sizeof window_image);
        if (!ensure_window_image()) { /* (cleared: shown 0, black below) */
            window_image = old;
            present_to_swapchain();
            return;
        }
        if (shown) {
            double scale = fmin((double)window_w / old.width, (double)window_h / old.height);
            int w = (int)(old.width * scale + 0.5), h = (int)(old.height * scale + 0.5);
            int x = (window_w - w) / 2, y = (window_h - h) / 2;
            VkImageBlit blit = { .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                .srcOffsets = { { 0, 0, 0 }, { old.width, old.height, 1 } },
                .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                .dstOffsets = { { x, y, 0 }, { x + w, y + h, 1 } } };
            vkCmdBlitImage(vk_cmd(), old.image, VK_IMAGE_LAYOUT_GENERAL, window_image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit,
                VK_FILTER_LINEAR);
            vk_barrier();
            window_image_shown = 1;
        }
        vk_image_destroy_later(&old);
    }
    if (!window_image_shown) {
        VkClearColorValue black = { { 0, 0, 0, 1 } };
        VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        vkCmdClearColorImage(vk_cmd(), window_image.image, VK_IMAGE_LAYOUT_GENERAL, &black, 1, &range);
        vk_barrier();
        window_image_shown = 1;
    }
    capture_present();
    present_to_swapchain();
}
/* A save picture's capture (save_picture.h): the present draws into an image of its own size, and the window is presented the picture
 * it showed last, as every vsync's image (the swaps go on: save_picture.cpp starts the capture once that picture is the menu's still,
 * covered view). The window image, its size and the view are swapped for the call; every size-keyed pass follows them. */
static int offscreen;
static vk_image capture_image;
/* An engine reload (engine_reload.c): the device goes, and the new one's window image has presented nothing (black), while the reload's
 * restore hold keeps "the image presented last" (pc_hw_restore_held). The window image's picture crosses in the carry store as its pixels,
 * at the window image's own size and format; the next library's first present makes it the window image again, and present_kept fits it
 * to the window when the size or format differs. A head, then the texels (WINDOW_FORMAT's 4 bytes each). */
typedef struct {
    int width, height;
    VkFormat format;
} window_picture_head;
enum { WINDOW_TEXEL_BYTES = 4 };
static unsigned char* carried_picture; /* pc_vk_window_picture's, from the library before: uploaded by the first present */
static size_t carried_picture_size;
/* The window image's picture (malloc'd, its size in `size`); NULL when it holds none. The renderer thread has stopped. A picture carried
 * from the library before and not presented yet (a second reload before the first present: pc_rpc_reloaded's poll) is the one handed on. */
void* pc_vk_window_picture(size_t* size)
{
    *size = 0;
    if (carried_picture) {
        void* pending = carried_picture;
        *size = carried_picture_size;
        carried_picture = NULL, carried_picture_size = 0;
        return pending;
    }
    if (!vk.device || vk.lost || !window_image.image || !window_image_shown)
        return NULL;
    window_picture_head head = { window_image.width, window_image.height, window_image.format };
    size_t bytes = (size_t)head.width * head.height * WINDOW_TEXEL_BYTES;
    unsigned char* blob = malloc(sizeof head + bytes);
    if (!blob
        || !vk_read_image(&window_image, VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, head.width, head.height, blob + sizeof head,
            WINDOW_TEXEL_BYTES)) {
        free(blob);
        return NULL;
    }
    memcpy(blob, &head, sizeof head);
    *size = sizeof head + bytes;
    return blob;
}
/* engine_reload.c, before the window starts: the picture is the presenter's to upload (and free). */
void pc_vk_window_picture_keep(void* picture, size_t size)
{
    free(carried_picture);
    carried_picture = picture;
    carried_picture_size = size;
}
static void release_carried_picture(void)
{
    pc_vk_window_picture_keep(NULL, 0);
}
static void upload_carried_picture(void)
{
    unsigned char* blob = carried_picture;
    size_t size = carried_picture_size;
    carried_picture = NULL, carried_picture_size = 0;
    window_picture_head head;
    if (!blob || size < sizeof head) {
        free(blob);
        return;
    }
    memcpy(&head, blob, sizeof head);
    size_t bytes = (size_t)head.width * head.height * WINDOW_TEXEL_BYTES;
    vk_buffer staging = { 0 };
    vk_image image = { 0 };
    if (head.width <= 0 || head.height <= 0 || size != sizeof head + bytes
        || !vk_buffer_create(&staging, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 1)) {
        free(blob);
        return;
    }
    memcpy(staging.mapped, blob + sizeof head, bytes);
    free(blob); /* (the carry is released at once: the staging buffer holds it until the copy has run) */
    if (!vk_image_create(&image, head.width, head.height, head.format,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                | VK_IMAGE_USAGE_SAMPLED_BIT)) {
        vk_buffer_destroy_later(&staging);
        return;
    }
    vk_end_rendering();
    VkBufferImageCopy region = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .imageExtent = { (uint32_t)head.width, (uint32_t)head.height, 1 } };
    vkCmdCopyBufferToImage(vk_cmd(), staging.buffer, image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    vk_barrier();
    vk_buffer_destroy_later(&staging);
    vk_image_destroy_later(&window_image);
    window_image = image;
    window_image_shown = 1;
}
/* Pictures drawn ahead of their time (boot_window.c: a field's images are all drawn when it begins, and shown at their refreshes while the renderer
 * goes on with the game's next frame). A present draws into the window image as ever; with a slot set, what would go to the swapchain is copied into the
 * slot instead. Showing one is another thread's, and uses nothing of the frame being recorded (vk_core's): its own commands, fences and, where the driver
 * has a second one, queue. A present may block until the display's next refresh (some drivers' do, in vkQueuePresentKHR itself), and neither the renderer
 * nor the game is to wait for that. */
static struct {
    vk_image image;
    int filled, timed; /* timed: its times on the graphics card are asked for and not read yet */
    VkFence drawn;     /* the graphics card is done with it */
    int given;         /* the fence was handed to the graphics card */
} slots[PC_PACE_SLOTS];
static struct {
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkFence copied;
    VkSemaphore acquired;
    int made;
    int ready; /* a picture is in the swapchain's image `index`, and waits for its time */
    uint32_t index;
    unsigned swapchain; /* swapchains_made then */
    int copying;     /* its copy is given to the graphics card and not waited for yet */
    long long begun; /* when making it ready began */
    long long test_seen[PC_PACE_QUEUE]; /* (ROOD_TEST_DISPLAY_HZ) */
} shows;
static VkQueryPool slot_times; /* two a slot: before the image, after it */
static uint64_t card_done;     /* when the card was done with the image read last (its clock) */
static int into_slot = -1;
void pc_vk_present_into(int slot)
{
    into_slot = slot;
    if (slot < 0)
        return;
    slots[slot].filled = slots[slot].timed = 0;
    if (!slot_times) {
        VkQueryPoolCreateInfo info = { .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 2 * PC_PACE_SLOTS };
        if (!vk_check(vkCreateQueryPool(vk.device, &info, NULL, &slot_times), "vkCreateQueryPool (slots)"))
            return;
    }
    vk_end_rendering();
    vkCmdResetQueryPool(vk_cmd(), slot_times, (uint32_t)slot * 2, 2);
    vkCmdWriteTimestamp(vk_cmd(), VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, slot_times, (uint32_t)slot * 2);
}
/* What the slot's image took on the card (ns), once it is known: 0 before, -1 never (read already, or drawn over). Ask in the order they were drawn: one that waited for the one before
 * it counts from that one's end. */
long long pc_vk_slot_took(int slot)
{
    uint64_t t[2];
    if (slot < 0 || !slots[slot].timed || !slot_times || vk.lost)
        return -1;
    if (vkGetQueryPoolResults(vk.device, slot_times, (uint32_t)slot * 2, 2, sizeof t, t, sizeof t[0], VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
        return 0;
    slots[slot].timed = 0;
    uint64_t from = t[0] > card_done ? t[0] : card_done;
    card_done = t[1];
    return t[1] > from ? (long long)((double)(t[1] - from) * vk.timestamp_period) : 1;
}
int pc_vk_slot_filled(int slot) { return slot >= 0 && slots[slot].filled; }
static void pinned_copy(const vk_image* from, const vk_image* to);
/* (by the renderer, before the first picture is kept) */
static int make_shows(void)
{
    if (shows.made)
        return shows.made > 0;
    shows.made = -1;
    VkCommandPoolCreateInfo pool = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = vk.queue_family };
    if (!vk_check(vkCreateCommandPool(vk.device, &pool, NULL, &shows.pool), "vkCreateCommandPool (shows)"))
        return 0;
    VkCommandBufferAllocateInfo buffer = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = shows.pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1 };
    VkSemaphoreCreateInfo semaphore = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkFenceCreateInfo fence = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    if (!vk_check(vkAllocateCommandBuffers(vk.device, &buffer, &shows.cmd), "vkAllocateCommandBuffers (shows)")
        || !vk_check(vkCreateSemaphore(vk.device, &semaphore, NULL, &shows.acquired), "vkCreateSemaphore (shows)")
        || !vk_check(vkCreateFence(vk.device, &fence, NULL, &shows.copied), "vkCreateFence (shows)"))
        return 0;
    for (int i = 0; i < PC_PACE_SLOTS; i++)
        if (!vk_check(vkCreateFence(vk.device, &fence, NULL, &slots[i].drawn), "vkCreateFence (slots)"))
            return 0;
    shows.made = 1;
    return 1;
}
static int keep_in_slot(void)
{
    vk_image* to = &slots[into_slot].image;
    if (!make_shows())
        return 0;
    if (!to->image || to->width != window_image.width || to->height != window_image.height) {
        vk_image_destroy_later(to);
        if (!vk_image_create(to, window_image.width, window_image.height, WINDOW_FORMAT, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
            return 0;
    }
    vk_end_rendering();
    pinned_copy(&window_image, to);
    if (slot_times) {
        vkCmdWriteTimestamp(vk_cmd(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, slot_times, (uint32_t)into_slot * 2 + 1);
        slots[into_slot].timed = 1;
    }
    vk_frame_submit(VK_NULL_HANDLE, 0, VK_NULL_HANDLE);
    if (vk.lost)
        return 1;
    if (latency_image)
        pc_latency_mark(offsetof(pc_latency_record, submitted), pc_clock_now());
    if (slots[into_slot].given) /* (a picture left out was never waited for) */
        vkWaitForFences(vk.device, 1, &slots[into_slot].drawn, VK_TRUE, 1000ull * 1000 * 1000);
    vkResetFences(vk.device, 1, &slots[into_slot].drawn);
    slots[into_slot].given = slots[into_slot].filled = vkQueueSubmit(vk.queue, 0, NULL, slots[into_slot].drawn) == VK_SUCCESS; /* (signalled when all given before is done) */
    return 1;
}
static void free_shows(void) /* (the device is idle, and nothing is shown any more) */
{
    for (int i = 0; i < PC_PACE_SLOTS; i++) {
        vk_image_destroy(&slots[i].image);
        if (slots[i].drawn)
            vkDestroyFence(vk.device, slots[i].drawn, NULL);
        slots[i].drawn = VK_NULL_HANDLE, slots[i].filled = slots[i].timed = slots[i].given = 0;
    }
    if (shows.copied)
        vkDestroyFence(vk.device, shows.copied, NULL);
    if (shows.acquired)
        vkDestroySemaphore(vk.device, shows.acquired, NULL);
    if (shows.pool)
        vkDestroyCommandPool(vk.device, shows.pool, NULL);
    if (slot_times)
        vkDestroyQueryPool(vk.device, slot_times, NULL);
    slot_times = VK_NULL_HANDLE, card_done = 0;
    memset(&shows, 0, sizeof shows);
}
int pc_vk_show_apart(void) { return vk.show_queue != vk.queue; }
/* The copy is done: the slot may be drawn into again. */
static void wait_copied(pc_vk_shown* shown)
{
    vkWaitForFences(vk.device, 1, &shows.copied, VK_TRUE, 1000ull * 1000 * 1000);
    vkResetFences(vk.device, 1, &shows.copied);
    shown->rest = pc_clock_now() - shows.begun, shows.copying = 0;
}
int pc_vk_show_ready(int slot, long long at, pc_vk_shown* shown)
{
    memset(shown, 0, sizeof *shown);
    if (vk.lost || !pc_vk_slot_filled(slot))
        return 0;
    shows.ready = 0;
    if (pc_vk_show_apart() && vkGetFenceStatus(vk.device, slots[slot].drawn) == VK_NOT_READY) { /* (on the one queue it comes after its drawing by itself) */
        vkWaitForFences(vk.device, 1, &slots[slot].drawn, VK_TRUE, 1000ull * 1000 * 1000);
        shown->drawn = pc_clock_now();
    }
    shows.begun = pc_clock_now();
    pthread_mutex_lock(&swap_lock);
    uint32_t index = 0;
    VkResult result = VK_SUCCESS;
    if (!swapchain || vk.lost || swapchain_stale || slots[slot].image.width != (int)swapchain_extent.width
        || slots[slot].image.height != (int)swapchain_extent.height)
        goto done; /* (the next image drawn recreates the swapchain) */
    long long from = pc_clock_now();
    result = vkAcquireNextImageKHR(vk.device, swapchain, 1000ull * 1000 * 1000, shows.acquired, VK_NULL_HANDLE, &index);
    shown->waited = pc_clock_now() - from;
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
        goto done;
    VkCommandBufferBeginInfo begin = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    vkBeginCommandBuffer(shows.cmd, &begin);
    blit_to_swapchain(shows.cmd, &slots[slot].image, index);
    vkEndCommandBuffer(shows.cmd);
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo info = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &shows.acquired,
        .pWaitDstStageMask = &stage,
        .commandBufferCount = 1,
        .pCommandBuffers = &shows.cmd,
        .signalSemaphoreCount = 1,
        .pSignalSemaphores = &rendered[index] };
    vk_show_lock();
    VkResult given = vk_show_submit(&info, shows.copied);
    vk_show_unlock();
    if (given != VK_SUCCESS) {
        vk_device_lost("vkQueueSubmit (show)"); /* (the image acquired can never be given back: nothing to go on with) */
        goto done;
    }
    shows.copying = 1;
    if (pc_clock_now() < at) /* (waited for here, the present's own wait is the display's alone) */
        wait_copied(shown);
    shows.index = index, shows.swapchain = swapchains_made, shows.ready = 1;
done:
    if (result == VK_ERROR_DEVICE_LOST)
        vk_device_lost("a picture's present");
    else if (result != VK_SUCCESS && result != VK_TIMEOUT && result != VK_NOT_READY)
        mark_stale("a picture's present");
    pthread_mutex_unlock(&swap_lock);
    return shows.ready;
}
int pc_vk_show_present(pc_vk_shown* shown)
{
    VkPresentInfoKHR present = { .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &rendered[shows.index],
        .swapchainCount = 1,
        .pSwapchains = &swapchain,
        .pImageIndices = &shows.index };
    VkPresentIdKHR id = { .sType = VK_STRUCTURE_TYPE_PRESENT_ID_KHR, .swapchainCount = 1, .pPresentIds = &present_id };
    pthread_mutex_lock(&swap_lock);
    if (shows.ready && swapchain && shows.swapchain == swapchains_made && !vk.lost) { /* (made again meanwhile: its image is gone with the old one) */
        if (vk.present_wait)
            ++present_id, present.pNext = &id;
        vk_show_lock();
        shown->presented = pc_clock_now();
        const VkResult result = vkQueuePresentKHR(vk.show_queue, &present);
        vk_show_unlock();
        test_present();
        shown->returned = pc_clock_now();
        shown->waited += shown->returned - shown->presented, shown->id = present_id;
        if (test_display_ns() > 0)
            shows.test_seen[present_id % PC_PACE_QUEUE] = test_shown;
        if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR)
            __atomic_add_fetch(&pc_window_presents, 1, __ATOMIC_RELAXED);
        if (result == VK_ERROR_DEVICE_LOST)
            vk_device_lost("a picture's present");
        else if (result != VK_SUCCESS)
            mark_stale("a picture's present");
    }
    if (shows.copying)
        wait_copied(shown);
    shows.ready = 0;
    pthread_mutex_unlock(&swap_lock);
    return shown->returned != 0;
}
int pc_vk_show_tells(void)
{
    static int off = -1;
    if (off < 0) {
        const char* e = getenv("ROOD_TEST_PRESENT_WAIT");
        off = e && atoi(e) == 0;
    }
    return !off && ((vk.present_wait && swapchain_vsync) || test_display_ns() > 0);
}
long long pc_vk_shown_seen(unsigned long long id, long long wait_ns)
{
    long long seen = 0;
    if (test_display_ns() > 0) {
        seen = shows.test_seen[id % PC_PACE_QUEUE];
        const long long wait = seen - pc_clock_now();
        if (wait > 0)
            nanosleep(&(struct timespec) { .tv_nsec = (long)(wait < wait_ns ? wait : wait_ns) }, NULL);
        return wait < wait_ns ? seen : 0;
    }
    pthread_mutex_lock(&swap_lock);
    if (vk.present_wait && swapchain && !vk.lost && id > present_id_before) {
        const VkResult result = vkWaitForPresentKHR(vk.device, swapchain, id, (uint64_t)wait_ns);
        if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR)
            seen = pc_clock_now();
        else if (result == VK_ERROR_DEVICE_LOST)
            vk_device_lost("vkWaitForPresentKHR");
    }
    pthread_mutex_unlock(&swap_lock);
    return seen;
}
void pc_vk_present(const pc_present_display* display)
{
    /* (lighting quality's sync ran in the header's fill, on the game thread) */
    sync_swapchain(); /* a resize or window mode switch: the frame boundary */
    if (carried_picture)
        upload_carried_picture();
    pc_cost_mark("sync_swapchain");
    const pc_present_header* header = pc_ph();
    if (header->capture_w <= 0 || header->capture_h <= 0) {
        present_frame(display);
        return;
    }
    vk_image saved_image = window_image;
    int saved_w = window_w, saved_h = window_h, saved_shown = window_image_shown; /* (the capture image's own creation clears it) */
    window_image = capture_image;
    window_w = header->capture_w, window_h = header->capture_h;
    offscreen = 1;
    int submitted = present_frame(display);
    offscreen = 0;
    capture_image = window_image;
    window_image = saved_image;
    window_w = saved_w, window_h = saved_h, window_image_shown = saved_shown;
    if (!submitted)
        present_kept();
}
/* RPC graphics pin_tick (a test's reference): an image after the newest frame's tick, inside its interval, is the whole picture the tick's
 * image presented (the game's picture, the post passes, the classic and modern UI as they were there), copied when it was made; the copy is
 * of the frame it was made for (pc_hw_frame_serial). pc_window_ui_held: pinned, an image after the tick's first (boot_window.c). */
extern int pc_hw_pin_tick __attribute__((weak));
extern int pc_hw_pin_live(void);
extern int pc_window_ui_held(void);
extern unsigned pc_hw_frame_serial(void);
static vk_image pinned_image;
static unsigned pinned_frame;
static int pinned_valid;
static void pinned_copy(const vk_image* from, const vk_image* to)
{
    vk_end_rendering();
    VkImageCopy region = { .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .extent = { (uint32_t)from->width, (uint32_t)from->height, 1 } };
    vkCmdCopyImage(vk_cmd(), from->image, VK_IMAGE_LAYOUT_GENERAL, to->image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    vk_barrier();
}
/* After the image is made (all of it, as every image is: what a present does besides its pixels stays the same in both runs), the tick's
 * image is kept, or an image after it shows the kept one. */
static void pinned_finish(void)
{
    if (!(&pc_hw_pin_tick && pc_hw_pin_tick && pc_hw_active)) {
        pinned_valid = 0;
        return;
    }
    if (pc_window_ui_held()) {
        if (pinned_valid && pc_hw_pin_live() && pinned_frame == pc_hw_frame_serial() && pinned_image.width == window_image.width
            && pinned_image.height == window_image.height)
            pinned_copy(&pinned_image, &window_image);
        return;
    }
    if (!pinned_image.image || pinned_image.width != window_image.width || pinned_image.height != window_image.height) {
        vk_image_destroy_later(&pinned_image);
        if (!vk_image_create(&pinned_image, window_image.width, window_image.height, WINDOW_FORMAT,
                VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
            pinned_valid = 0;
            return;
        }
    }
    pinned_copy(&window_image, &pinned_image);
    pinned_frame = pc_hw_frame_serial(), pinned_valid = 1;
}
/* 1 when it ended the frame itself (a frame that cannot be drawn) */
static int present_frame(const pc_present_display* display)
{
    int at[4]; /* (where the display lies in the target) */
    pc_present_display_place(display, at);
    int x = at[0], y = at[1], w = at[2], h = at[3];
    const pc_present_header* header = pc_ph();
    int area[4];
    pc_view_area(window_w, window_h, header->gl_inset, area);
    float crop[2];
    /* After a restore the window image is the picture presented last until the presenter draws from the game's frames begun after it
     * (pc_hw_restore_held, asked once this present's frame is finished, as gl_present.c does): kept, it is not made again here, and a resize
     * meanwhile is present_kept's to fit. */
    const int kept = pc_hw_active && !offscreen && pc_hw_restore_holding() && window_image.image && window_image_shown;
    if (!kept && !ensure_window_image()) {
        vk_frame_submit(VK_NULL_HANDLE, 0, VK_NULL_HANDLE);
        return 1;
    }
    if (pc_hw_active && w > 0 && h > 0) { /* supersampling: the internal resolution the view needs */
        pc_present_view_n = pc_view_place_picture(area, header->gl_inset, header->gl_aspect, header->view_n,
            header->picture, pc_gl_view, crop);
        const int view_w = pc_gl_view[2], view_h = pc_gl_view[3];
        pc_hw_supersample((pc_view_sampling){ view_w, view_h, w, h, pc_ph()->view_square, pc_ph()->aa_ssaa });
    }
    pc_cost_mark("window_image");
    if (pc_hw_active)
        pc_hw_set_display(display);
    pc_cost_mark("hw_set_display");
    unsigned target = pc_hw_active ? pc_hw_target() : 0; /* the in-between image's replay: the game's drawing again */
    pc_cost_mark("hw_target");
    const int held = pc_hw_active && !offscreen && pc_hw_restore_held();
    if (!held && kept && !ensure_window_image()) { /* (released by this present's frame: the window image as the window is now) */
        vk_frame_submit(VK_NULL_HANDLE, 0, VK_NULL_HANDLE);
        return 1;
    }
    if (held) {
        /* The window keeps the image it presented last (black when it has presented none). Nothing of the target is shown, nor the
         * overlay drawn over it. */
        pc_hw_present_done();
        present_kept();
        return 0;
    }
    post_frame = pc_ph()->post; /* the post profile for this present */
    if (pc_hw_active) /* the screen fade at this image's own moment: the header's was filled once per game frame */
        apply_present_fade(&post_frame);
    /* The intro movie's picture is its own texture: the scaled target does not hold it, so present the native path. */
    if (header->picture != PC_VIEW_GAME)
        target = 0;
    /* An interpolated frame may come from another area of the target (the
     * off-screen buffer the game shows next). */
    if (target)
        pc_hw_present_origin(&x, &y);
    vk_end_rendering();
    VkCommandBuffer cmd = vk_cmd();
    VkClearColorValue black = { { 0, 0, 0, 1 } };
    VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdClearColorImage(cmd, window_image.image, VK_IMAGE_LAYOUT_GENERAL, &black, 1, &range);
    vk_barrier();
    if (w > 0 && h > 0 && !header->display_masked) { /* SetDispMask(0): black */
        pc_present_view_n = pc_view_place_picture(area, header->gl_inset, header->gl_aspect, header->view_n,
            header->picture, pc_gl_view, crop);
        const int view_w = pc_gl_view[2], view_h = pc_gl_view[3];
        pc_gl_display[0] = x, pc_gl_display[1] = y, pc_gl_display[2] = w, pc_gl_display[3] = h;
        int view_x = pc_gl_view[0], view_y = pc_gl_view[1];
        brightness_stage = brightness_on(view_w, view_h); /* settings brightness: one more stage (above) */
        if (target) {
            int replay = pc_hw_present_replayed();
            const vk_target* t = target == VK_TOKEN_UI ? &vk_hw.ui : replay ? &vk_hw.replay : &vk_hw.live;
            int gi = 0, gi_w = 1, gi_h = 1;
            float lo[3] = { 0, 0, 0 }, hi[3] = { 0, 0, 0 };
            VkImageView gi_views[4] = { vk_hw.dummy_color.view, vk_hw.dummy_color.view, vk_hw.dummy_color.view,
                vk_hw.dummy_color.view };
            if (!pc_ph()->gl_show_depth && pc_vk_gi_update && pc_vk_gi_update(x, y, w, h, replay)) {
                gi = 1;
                pc_vk_gi_bind(gi_views, &gi_w, &gi_h, lo, hi);
            }
            pc_cost_mark("gi_update");
            int probes = !pc_ph()->gl_show_depth && pc_vk_probes_update ? pc_vk_probes_update(x, y, w, h, replay) : 0;
            pc_cost_mark("probes_update");
            if (probes == 3) /* the field at GI resolution, in place of a traced result */
                pc_vk_probes_gi_bind(gi_views, &gi_w, &gi_h);
            int fogvol = !pc_ph()->gl_show_depth && pc_vk_fogvol_update ? pc_vk_fogvol_update(x, y, w, h, replay, gi) : 0;
            pc_cost_mark("fogvol_update");
            int particles = !pc_ph()->gl_show_depth && pc_vk_particles_update ? pc_vk_particles_update(x, y, w, h, gi) : 0;
            pc_cost_mark("particles_update");
            /* The post chain (antialias.h): the lit image -> [FXAA | SMAA] -> [depth of field blur]
             * -> [supersampling's downsample] -> the window. The lit image is view-sized, or with
             * supersampling as large as the display area at the internal resolution. */
            int lit_w = view_w, lit_h = view_h, ssaa = 0;
            if (pc_ph()->aa_ssaa > 1.0f && w * pc_hw_scale_x > view_w && h * pc_hw_scale > view_h)
                ssaa = 1, lit_w = w * pc_hw_scale_x, lit_h = h * pc_hw_scale;
            int post = pc_ph()->gl_aa == PC_AA_FXAA || (pc_ph()->gl_aa == PC_AA_SMAA && smaa_ready()) ? pc_ph()->gl_aa : PC_AA_OFF;
            int blur = !pc_ph()->gl_show_depth && (post_frame.flags & 3);
            /* The post stack's grade pass (post.h): only when an effect is on; never on the depth view. */
            int grade = !pc_ph()->gl_show_depth && post_frame.grade && post_vk_ready();
            pc_post_active_grade = grade;
            if (!grade)
                pc_post_active_bloom = 0;
            post_hdr = grade && post_frame.hdr ? 8 : 0;
            post_grade_on = grade;
            int stages = 1 + (post != PC_AA_OFF) + blur + grade + ssaa;
            if ((stages > 1 && !ensure_view(&chain[0], lit_w, lit_h))
                || (stages > 2 && !ensure_view(&chain[1], lit_w, lit_h)))
                stages = 1, post = PC_AA_OFF, blur = ssaa = grade = post_hdr = post_grade_on = 0, lit_w = view_w,
                lit_h = view_h;
            if (post == PC_AA_SMAA
                && (!ensure_image(&smaa_edges, lit_w, lit_h, EDGES_FORMAT)
                    || !ensure_image(&smaa_weights, lit_w, lit_h, WEIGHTS_FORMAT))) {
                post = PC_AA_OFF;
                stages = 1 + blur + grade + ssaa;
            }
            stages += brightness_stage;
            lit32_stage = blur && stages - brightness_stage == 2 && scaled_to_lit32
                && ensure_image(&lit32, lit_w, lit_h, LIT32_FORMAT);
            vk_slice ubo = vk_arena(sizeof(present_ubo), vk.properties.limits.minUniformBufferOffsetAlignment);
            if (!ubo.data)
                goto overlay;
            vk_section("present");
            pc_cost_mark("post_setup");
            fill_present_ubo(ubo.data, x, y, w, h, lit_w, lit_h, gi, gi_w, gi_h, lo, hi);
            VkDeviceSize light_bytes = (VkDeviceSize)(present_light_count ? present_light_count : 1) * sizeof(pc_light_gpu);
            vk_slice light_slice = vk_arena(light_bytes, vk.properties.limits.minStorageBufferOffsetAlignment);
            if (!light_slice.data)
                goto overlay;
            memcpy(light_slice.data, present_lights, (size_t)present_light_count * sizeof(pc_light_gpu));
            VkImageView haze_view = vk_hw.dummy_color.view;
            present_ubo* pu = ubo.data;
            if (t->color.format == VK_FORMAT_R16G16B16A16_SFLOAT)
                pu->i0[3] |= 64; /* PS1 blend highlights may exceed display white */
            if (gi && pc_vk_haze_bind && pc_vk_haze_bind(&haze_view, pu->haze_grid, pu->haze_range))
                pu->f1[1] = 0; /* no per-pixel haze */
            /* gi_on 128: a GI result is bound; 64: add the probe field per pixel; 256: the bound result's
             * rgb is the probe field (no traced result); 2 shows it alone. With probes a traced result's
             * rgb is the field (or zero, per pixel), plus the glows. */
            pu->i1[2] |= (gi || probes == 3 ? 128 : 0) | (probes == 1 ? 64 : 0) | (probes == 3 ? 256 : 0)
                       | (probes && pc_ph()->gi_debug == 1 ? 2 : 0) | (probes && gi && pc_ph()->gi_debug != 1 ? 1 : 0);
            pc_cost_mark("ubo_and_lights");
            VkImageView medium_view = pc_vk_medium_texture(); /* before the pass begins: may upload */
            pc_cost_mark("medium_texture");
            /* The room's medium every frame (whatever the haze path: scaled.frag reads its void switch
             * and the interior for haze_debug 2); haze Low (or High where nothing traced it this frame)
             * marches it per pixel, unshadowed but for the sun's map. */
            int medium_any = !pc_ph()->gl_show_depth
                && pc_ph_medium_gpu_get(&pu->medium, pc_ph()->low_haze, pu->room_lo, pu->room_hi);
            pu->quality0[0] = !pu->haze_grid[3] && medium_any
                /* the uniform haze alone with nothing to light it would only darken: as before, none */
                && (present_light_count > 0 || pu->env_mode[2] || pc_ph()->medium_has_fog);
            /* The sky's ambient term where neither the path tracer nor the probes trace the sky. */
            pu->env_mode[1] = pu->env.zenith[3] > 0.5f && !(gi && pc_ph()->gi_enabled) && !probes;
            /* The depth of field's focus probe (post.h focus_probe): the depth around its point, read back. */
            if (post_frame.focus_probe && !pc_ph()->gl_show_depth)
                vk_dof_probe(&post_frame, t->depth.view, x, y, w, h);
            int stage = 0;
            const vk_image* input = stage_begin(stage, stages, lit_w, lit_h, view_x, view_y, view_w, view_h);
            cmd = vk_cmd();
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, stages > 1 ? lit32_stage ? scaled_to_lit32 : scaled_to_view : scaled_to_window);
            vk_descriptors d = { 0 };
            vk_descriptors_buffer(&d, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, ubo.buffer, ubo.offset, sizeof(present_ubo));
            vk_descriptors_image(&d, 1, t->color.view, vk.linear);
            vk_descriptors_image(&d, 2, t->depth.view, vk.nearest);
            vk_descriptors_image(&d, 3, t->normal.view, vk.nearest);
            vk_descriptors_image(&d, 4, t->albedo.view, vk.nearest);
            vk_descriptors_image(&d, 5, t->shade.view, vk.nearest);
            for (int i = 0; i < 4; i++)
                vk_descriptors_image(&d, 6 + i, gi_views[i], vk.nearest);
            vk_descriptors_image(&d, 10, haze_view, vk.linear);
            vk_descriptors_image(&d, 11, pc_vk_shadows_view(), vk.linear);
            if (pc_vk_probes_bind && pc_vk_probes_bind(&d, 12))
                pu->i1[2] |= 512; /* the probe field is readable (the relief's indirect light) */
            vk_descriptors_buffer(&d, 16, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, light_slice.buffer, light_slice.offset,
                light_bytes);
            vk_descriptors_image(&d, 17, medium_view, vk.linear);
            VkImageView fogvol_light = vk_hw.dummy_color.view, fogvol_aux = vk_hw.dummy_color.view;
            if (fogvol && pc_vk_fogvol_bind(&fogvol_light, &fogvol_aux, pu->fogvol, pu->fogvol_scale))
                pu->fogvol[2] = 1;
            pu->fogvol[3] = pc_ph()->gl_show_depth ? 0 : pc_ph()->fog_volume_debug; /* (nothing drawn: black, clear) */
            vk_descriptors_image(&d, 18, fogvol_light, vk.nearest);
            vk_descriptors_image(&d, 19, fogvol_aux, vk.nearest);
            vk_descriptors_image(&d, 20, backdrop_fill(pu), vk.linear); /* the menu's model view (above) */
            /* The particles (vk_particles.inc): off, a uint and a float image nothing fetches. */
            VkImageView particle_keys = vk_hw.vram.view, particle_colours = vk_hw.dummy_color.view;
            if (particles && pc_vk_particles_bind && pc_vk_particles_bind(&particle_keys, &particle_colours))
                pu->particles[0] = 1, pu->particles[1] = w, pu->particles[2] = h;
            vk_descriptors_image(&d, 21, particle_keys, vk.nearest);
            vk_descriptors_image(&d, 22, particle_colours, vk.nearest);
            /* Material response (emissive.h): the material target, and the traced reflections when bound. */
            VkImageView reflect_view = vk_hw.dummy_color.view;
            pu->material[0] = pc_ph()->specular_strength < 0 ? 0 : pc_ph()->specular_strength > 4 ? 4 : pc_ph()->specular_strength;
            pu->material[1] = pc_ph()->roughness_bias < -1 ? -1 : pc_ph()->roughness_bias > 1 ? 1 : pc_ph()->roughness_bias;
            pu->material2[0] = pc_ph()->bump_strength < 0 ? 0 : pc_ph()->bump_strength > 4 ? 4 : pc_ph()->bump_strength;
            pu->material2[1] = pc_ph()->bump_occlusion < 0 ? 0 : pc_ph()->bump_occlusion > 1 ? 1 : pc_ph()->bump_occlusion;
            pu->material2[2] = pc_ph()->env_specular < 0 ? 0 : pc_ph()->env_specular > 1 ? 1 : pc_ph()->env_specular;
            pu->material2[3] = pc_ph()->baked_energy < 0 ? 0 : pc_ph()->baked_energy > 1 ? 1 : pc_ph()->baked_energy;
            pu->material3[0] = pc_ph()->relief_baked < 0 ? 0 : pc_ph()->relief_baked > 4 ? 4 : pc_ph()->relief_baked;
            pu->material3[1] = pc_ph()->relief_indirect < 0 ? 0 : pc_ph()->relief_indirect > 4 ? 4 : pc_ph()->relief_indirect;
            pu->material3[2] = pc_ph()->relief_reach < 0 ? 0 : pc_ph()->relief_reach > 4096 ? 4096 : pc_ph()->relief_reach;
            pu->material3[3] = pc_ph()->relief_overhead < 0 ? 0 : pc_ph()->relief_overhead > 1 ? 1 : pc_ph()->relief_overhead;
            pu->material[2] = !pc_ph()->gl_show_depth && pc_ph()->material_active ? 1.0f : 0.0f;
            /* The key light shows the maps' relief: nothing to show (no material in view, the specular switch off)
             * leaves the frame exactly as it was. */
            if (pu->material[2] > 0)
                for (int i = 0; i < 4; i++)
                    pu->key[0][i] = pc_ph()->key_light[i], pu->key[1][i] = pc_ph()->key_light[4 + i], pu->key[2][i] = i ? 0 : pc_ph()->key_light[8];
            if (pu->material[2] > 0 && gi && pc_vk_reflect_bind && pc_vk_reflect_bind(&reflect_view))
                pu->material[3] = 1;
            vk_descriptors_image(&d, 23, t->material.view, vk.nearest);
            vk_descriptors_image(&d, 24, reflect_view, vk.linear);
            /* The target's translucent layer (vk_hw.h vk_layer): lit where it stands, over the surface behind it. */
            const vk_layer* layer = vk_hw_layer_shown(t);
            const vk_image* layer_images[6] = { layer ? &layer->color : NULL, layer ? &layer->normal : NULL,
                layer ? &layer->albedo : NULL, layer ? &layer->shade : NULL, layer ? &layer->material : NULL,
                layer ? &layer->depth : NULL };
            for (int i = 0; i < 6; i++)
                vk_descriptors_image(&d, 25 + i, layer_images[i] ? layer_images[i]->view : i == 5 ? vk_hw.dummy_depth.view : vk_hw.dummy_color.view,
                    vk.nearest);
            /* The target's effects record (vk_hw.h vk_target fx): the effects over its surfaces composed over their light. */
            vk_descriptors_image(&d, 31, t->fx.view ? t->fx.view : vk_hw.dummy_color.view, vk.linear); /* (as the colour: scaled.frag base_of) */
            pu->i1[3] = (layer != NULL) | (t->fx.view ? 2 : 0);
            vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_GRAPHICS, scaled_layout);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            pc_cost_mark("lit_pass_record");
            if (post != PC_AA_OFF)
                vk_section("aa");
            if (post == PC_AA_FXAA) {
                const vk_image* source = input;
                input = stage_begin(++stage, stages, lit_w, lit_h, view_x, view_y, view_w, view_h);
                cmd = vk_cmd();
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, stage + 1 < stages ? fxaa_to_view : fxaa_pipeline);
                vk_descriptors_image(&d, 0, source->view, vk.linear);
                vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_GRAPHICS, fxaa_layout);
                float push[2] = { 1.0f / lit_w, 1.0f / lit_h };
                vkCmdPushConstants(cmd, fxaa_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                    sizeof push, push);
                vkCmdDraw(cmd, 3, 1, 0, 0);
            } else if (post == PC_AA_SMAA) {
                const vk_image* source = input;
                smaa_push push = { { 1.0f / lit_w, 1.0f / lit_h, (float)lit_w, (float)lit_h }, { x, y, w, h },
                    { pc_hw_scale, pc_ph()->aa_geometry_edges && !pc_ph()->gl_show_depth, vk_hw.scale_x, vk_hw.scale_y } };
                /* 1: edges (the reference discards pixels without any: cleared first). */
                begin_single(&smaa_edges, 0, 0, lit_w, lit_h);
                cmd = vk_cmd();
                VkClearAttachment none = { VK_IMAGE_ASPECT_COLOR_BIT, 0, { .color = { { 0, 0, 0, 0 } } } };
                VkClearRect all = { { { 0, 0 }, { (uint32_t)lit_w, (uint32_t)lit_h } }, 0, 1 };
                vkCmdClearAttachments(cmd, 1, &none, 1, &all);
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, smaa_edges_pipeline);
                vk_descriptors e = { 0 };
                vk_descriptors_image(&e, 0, source->view, vk.linear);
                vk_descriptors_image(&e, 1, t->depth.view, vk.nearest);
                vk_descriptors_image(&e, 2, t->normal.view, vk.nearest);
                vk_descriptors_push(&e, VK_PIPELINE_BIND_POINT_GRAPHICS, smaa_layout);
                vkCmdPushConstants(cmd, smaa_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                    sizeof push, &push);
                vkCmdDraw(cmd, 3, 1, 0, 0);
                /* 2: blending weights. */
                begin_single(&smaa_weights, 0, 0, lit_w, lit_h);
                cmd = vk_cmd();
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, smaa_weights_pipeline);
                vk_descriptors wd = { 0 };
                vk_descriptors_image(&wd, 0, smaa_edges.view, vk.linear);
                vk_descriptors_image(&wd, 1, smaa_area.view, vk.linear);
                vk_descriptors_image(&wd, 2, smaa_search.view, vk.nearest);
                vk_descriptors_push(&wd, VK_PIPELINE_BIND_POINT_GRAPHICS, smaa_layout);
                vkCmdPushConstants(cmd, smaa_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                    sizeof push, &push);
                vkCmdDraw(cmd, 3, 1, 0, 0);
                /* 3: neighbourhood blending. */
                input = stage_begin(++stage, stages, lit_w, lit_h, view_x, view_y, view_w, view_h);
                cmd = vk_cmd();
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                    stage + 1 < stages ? smaa_blend_to_view : smaa_blend_to_window);
                vk_descriptors b = { 0 };
                vk_descriptors_image(&b, 0, source->view, vk.linear);
                vk_descriptors_image(&b, 1, smaa_weights.view, vk.linear);
                vk_descriptors_image(&b, 2, smaa_weights.view, vk.linear); /* unused binding */
                vk_descriptors_push(&b, VK_PIPELINE_BIND_POINT_GRAPHICS, smaa_layout);
                vkCmdPushConstants(cmd, smaa_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                    sizeof push, &push);
                vkCmdDraw(cmd, 3, 1, 0, 0);
            }
            if (blur) {
                vk_section("dof");
                const vk_image* source = input;
                int layers = vk_dof_layers(&post_frame, source, lit_w, lit_h);
                input = stage_begin(++stage, stages, lit_w, lit_h, view_x, view_y, view_w, view_h);
                vk_dof_composite(source, lit_w, lit_h, stage + 1 < stages, grade, layers);
            }
            if (grade) {
                const vk_image* source = input;
                input = stage_begin(++stage, stages, lit_w, lit_h, view_x, view_y, view_w, view_h);
                int last = stage + 1 >= stages;
                vk_grade(&post_frame, source, lit_w, lit_h, view_w, view_h, input, last ? view_x : 0, last ? view_y : 0,
                    last);
            }
            if (ssaa) {
                vk_section("downsample");
                const vk_image* source = input;
                stage_begin(++stage, stages, lit_w, lit_h, view_x, view_y, view_w, view_h);
                cmd = vk_cmd();
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                    stage + 1 < stages ? downsample_to_view : downsample_pipeline);
                vk_descriptors_image(&d, 0, source->view, vk.linear);
                vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_GRAPHICS, downsample_layout);
                downsample_push push = { { (float)lit_w, (float)lit_h }, { (float)view_w, (float)view_h },
                    pc_ph()->aa_downsample };
                vkCmdPushConstants(cmd, downsample_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                    sizeof push, &push);
                vkCmdDraw(cmd, 3, 1, 0, 0);
            }
            /* The modern menu's backdrop: keep this picture of the world (backdrop_keep, above). */
            if (!pc_ph()->gl_show_depth)
                backdrop_keep(view_x, view_y, view_w, view_h);
            /* Text held back for the window's resolution (gpu_hw.c ui_text_overlay), over the picture, before
             * the brightness curve (into the chain's last image, its view as the viewport). */
            vk_section("text"); /* (ROOD_PERF: the passes of the presenter after the downsample, each its own section) */
            if (pc_ph()->gl_show_depth || !pc_ph()->fog_volume_debug)
                pc_hw_text_overlay_prepare(); /* (its palettes' uploads, before the rendering opens) */
            if (brightness_stage)
                begin_single(&brightness_input.image, 0, 0, view_w, view_h);
            else
                begin_single(&window_image, view_x, view_y, view_w, view_h);
            pc_cost_mark("post_chain_record");
            /* (the fog volumes' debug view shows the game's 2D as nothing there: their light black, their transmittance clear;
             * the held text is 2D too, and drawn over the view it read as the volumes' own) */
            if (pc_ph()->gl_show_depth || !pc_ph()->fog_volume_debug)
                pc_hw_text_overlay(view_x, view_y, view_w, view_h, brightness_stage, pc_ph()->gl_show_depth);
            pc_cost_mark("text_overlay");
        } else if (header->movie_picture_ok) { /* the intro movie: its own layer, its picture as the movie decoded it */
            vk_slice staging = vk_arena(320 * 224 * 4, 16);
            if (staging.data) {
                vk_end_rendering();
                cmd = vk_cmd();
                unsigned char* out = staging.data;
                for (int i = 0; i < 320 * 224; i++, out += 4) {
                    memcpy(out, header->movie_picture + i * 3, 3);
                    out[3] = 255;
                }
                VkBufferImageCopy movie_region = { .bufferOffset = staging.offset,
                    .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                    .imageExtent = { 320, 224, 1 } };
                vkCmdCopyBufferToImage(cmd, staging.buffer, present_movie.image, VK_IMAGE_LAYOUT_GENERAL, 1, &movie_region);
                vk_barrier();
                if (brightness_stage) /* settings brightness: into its 16-bit input */
                    begin_single(&brightness_input.image, 0, 0, view_w, view_h);
                else
                    begin_single(&window_image, view_x, view_y, view_w, view_h);
                cmd = vk_cmd();
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, brightness_stage ? movie_to_view : movie_pipeline);
                vk_descriptors d = { 0 };
                vk_descriptors_image(&d, 0, present_movie.view, pc_ph()->movie_filter ? vk.linear : vk.nearest);
                vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_GRAPHICS, movie_layout);
                float push[2] = { crop[0], crop[1] };
                vkCmdPushConstants(cmd, movie_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, push);
                vkCmdDraw(cmd, 3, 1, 0, 0);
            } else
                brightness_stage = 0;
        } else
            brightness_stage = 0; /* (no target and no movie: the window stays black) */
        if (brightness_stage) /* settings brightness (above) */
            brightness_draw(view_x, view_y, view_w, view_h);
    }
overlay:
    vk_section("photo");
    photo_capture();
    pc_cost_mark("photo_capture");
    if (offscreen) { /* (no overlay, no screenshot: the picture is read back above; the window's image is the caller's) */
        vk_end_rendering();
        return 0;
    }
    /* (the overlay was built on the game thread, with the header: pc_overlay_build; its draw data is the copy below) */
    {
        vk_section("overlay");
        vk_attachments a = { .colors = { window_image.view }, .color_count = 1, .width = window_w, .height = window_h };
        vk_begin_rendering(&a);
        pc_vk_overlay_render(vk_cmd());
    }
    pc_cost_mark("overlay_record");
    pinned_finish();
    if (!offscreen)
        window_image_shown = 1;
    vk_section("capture");
    if (pc_hw_active)
        pc_hw_present_done();
    capture_present();
    pc_cost_mark("capture");
    present_to_swapchain();
    return 0;
}
