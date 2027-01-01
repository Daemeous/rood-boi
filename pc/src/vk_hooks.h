/* Hooks from the OpenGL path's files (gpu_hw.c, render.c, boot_window.c,
 * dev_overlay.cpp) into the Vulkan backend (ROOD_RENDERER=vulkan, built with
 * -DROOD_VULKAN by build_boot.py --arch 64; pc/docs/Vulkan_Renderer.md).
 *
 * gpu_hw.c keeps all of its logic (packet batching, native ranges, frame
 * recording and interpolation, statistics) and only hands its GL calls to
 * vk_hw.c when Vulkan is active. Its GL object names become tokens that
 * name the Vulkan targets, so the logic that passes them around is
 * unchanged. */
#ifndef ROOD_VK_HOOKS_H
#define ROOD_VK_HOOKS_H
#include <stddef.h>
#include <stdint.h>
#include "tex_provider.h"
#include "present_service.h"

#ifdef __cplusplus
extern "C" {
#endif

extern int pc_vk_active;
static inline int pc_vk_on(void) { return pc_vk_active; }

/* Tokens standing for gpu_hw.c's GL framebuffers and textures. */
enum {
    VK_TOKEN_LIVE = 1, /* target_fbo / target_texture: the live target (colour, G-buffer, depth) */
    VK_TOKEN_REPLAY = 2, /* replay.fbo / replay.color: the interpolated frame's target */
    VK_TOKEN_ROOM_DEPTH = 3, /* room_depth_fbo / room_depth_texture: the native surfaces' depth */
    VK_TOKEN_BEFORE = 4, /* before_fbo / before_texture: room depth before an object list */
    VK_TOKEN_OBJECT = 5, /* object_fbo: live colours + room depth */
    VK_TOKEN_OBJECT_REPLAY = 6, /* object_replay_fbo: replay colours + room depth */
    VK_TOKEN_VRAM = 7, /* native_texture: native VRAM (R16_UINT) */
    /* MSAA (antialias.h): the multisampled twins gpu_hw.c draws 3D into. */
    VK_TOKEN_MS = 8, /* multisampled colours, G-buffer and depth */
    VK_TOKEN_MS_OBJECT = 9, /* multisampled colours + the multisampled native surfaces' depth */
    VK_TOKEN_MS_ROOM_DEPTH = 10, /* the multisampled native surfaces' depth */
    VK_TOKEN_MS_BEFORE = 11, /* its copy from before an object list */
    /* A room list in PS1 order (vk_render.inc vk_draw_room_ordered): the
     * winning polygon's order key, and the room's own depth, for object lists
     * to give the room's ordering-table order near its surfaces
     * (pc_native_actor_window). */
    VK_TOKEN_ROOM_KEY = 12,
    VK_TOKEN_ROOM_ONLY = 13,
    VK_TOKEN_MS_ROOM_KEY = 14, /* their multisampled twins */
    VK_TOKEN_MS_ROOM_ONLY = 15,
    VK_TOKEN_UI = 16,
};

/* ---- gpu_hw.c -> vk_hw.c ---- */
int pc_vk_hw_blend_format_pending(void);
void pc_vk_hw_update_blend_format(void);
int pc_vk_hw_init(int scale, size_t vertex_size);
int pc_vk_hw_resize(int* scale_x, int* scale_y); /* writes the scales tried, returns their cap, 0 on failure */
/* The target's size, VRAM pixels from (0, 0): the far corner of the frames in use (made again keeping what it holds; 0: not made). */
int pc_vk_hw_set_extent(int w, int h);
void pc_vk_hw_idle(void); /* the GPU has finished everything submitted (a drain) */
/* The texture resources (vk_hw.h tex_pages and the others): physical page layer `layer` from 256 x 256 halfwords; palette `slot` (256 halfwords); the table entries that name them; a layer or slot read back (synchronously). 0 when the resources are not made. */
int pc_vk_hw_tex_ready(void);
void pc_vk_hw_tex_page(int layer, const uint16_t* texels);
void pc_vk_hw_tex_palette(int slot, const uint16_t* colours);
void pc_vk_hw_tex_ray_table(const uint16_t* head, const uint16_t* pairs, int count);
void pc_vk_hw_tex_ray_images(const uint16_t* images);
int pc_vk_hw_image_cells_room(int rows);
void pc_vk_hw_upload_image_cells(const uint8_t* cells, int rows, int row0, int row1);
int pc_vk_hw_read_image_cells(int row, int count, uint8_t* out);
int pc_vk_hw_tex_read_ray_table(uint16_t* head, uint16_t* pairs, int count); /* (ROOD_TEX_CHECK: the table as the GPU holds it; 0 on failure) */ /* the rays' table: 97 head words (layers + 1, the count), `count` (key, slot) pairs */
int pc_vk_hw_tex_read_page(int layer, int u0, int v0, int u1, int v1, uint16_t* out);
int pc_vk_hw_tex_read_palette(int slot, uint16_t* out);
/* Emissive texels' slot map (emissive.h): rows [row0, row1) of the CPU copy. */
void pc_vk_hw_upload_emissive(const uint8_t* map, int row0, int row1);
/* The material planes (emissive.h PC_MATERIAL_*) into the slot map image. */
void pc_vk_hw_upload_material(const uint8_t* planes, int row0, int row1);
/* The game's vsync boundary: a linear-light blend session open or held ends (vk_hw.c). */
void pc_vk_hw_linear_break(void);
/* A host picture (full colour, RGBA top row first) a draw shows in place of a sprite's texels: array layer `layer`, none with rgba NULL (vk_hw.c). */
void pc_vk_hw_picture_set(int layer, const uint8_t* rgba, int width, int height);
void pc_vk_hw_upload_tint(const uint8_t* planes, int row0, int row1); /* the studio's tint planes (emissive.h PC_TINT_*) */
void pc_vk_hw_upload_detail_tiles(const uint8_t* rgba, int rows); /* material detail's tile atlas (material_detail.h), 256 x rows RGBA8; the image is made again when the rows change */
void pc_vk_hw_upload_variants(const uint8_t* map, int rows); /* the variants' map (emissive.h pc_material_variants): all `rows` rows, the image grown to hold them */
void pc_vk_hw_draw_batch(unsigned fbo, const void* vertices, int count, int blend, const int* clip, int occlusion,
    const int* occlusion_rect);
void pc_vk_hw_fill(unsigned fbo, int x, int y, int w, int h, int r, int g, int b);
void pc_vk_hw_upload_rect(int x, int y, int w, int h, const uint16_t* words); /* an upload's picture (w x h halfwords) into the target */
void pc_vk_hw_copy(int sx, int sy, int dx, int dy, int w, int h);
/* Immutable colour observations kept in pages owned by the frame recorder.
 * Dimensions and copy coordinates are in scaled target pixels. */
struct pc_vk_recorded_colour;
struct pc_vk_recorded_colour* pc_vk_hw_make_recorded_colour(int w, int h);
int pc_vk_hw_recorded_colour_matches(const struct pc_vk_recorded_colour* page);
int pc_vk_hw_rescale_recorded_colour(struct pc_vk_recorded_colour* page);
void pc_vk_hw_drop_recorded_colour(struct pc_vk_recorded_colour* page);
void pc_vk_hw_keep_recorded_colour(struct pc_vk_recorded_colour* page, int sx, int sy, int dx, int dy, int w, int h);
int pc_vk_hw_keep_recorded_opening(struct pc_vk_recorded_colour* page, int from_replay);
void pc_vk_hw_use_recorded_opening(const struct pc_vk_recorded_colour* page);
void pc_vk_hw_observed_upload(int x, int y, int w, int h, const uint16_t* words);
void pc_vk_hw_observed_colour(const struct pc_vk_recorded_colour* page, int capture,
    int sx, int sy, int dx, int dy, int w, int h);
/* Depth rectangle (scaled pixels, x1/y1 exclusive) between depth tokens. */
void pc_vk_hw_copy_depth(unsigned from, unsigned to, int x0, int y0, int x1, int y1);
/* A depth token's rectangle (scaled pixels, x1/y1 exclusive) to far (1). */
void pc_vk_hw_clear_depth(unsigned token, int x0, int y0, int x1, int y1);
/* The live target's colours and depth over a rectangle (scaled pixels) into
 * the replay target. */
int pc_vk_hw_ui_copy(unsigned source, int x0, int y0, int x1, int y1);
int pc_vk_hw_dump(const char* path, unsigned target, const uint16_t* vram);
/* Renderer-owned photo presentation checkpoint (all target attachments). */
int pc_vk_hw_photo_mark(void);
int pc_vk_hw_photo_restore(void);
void pc_vk_hw_photo_drop(void);
/* The text overlay (gpu_hw.c pc_hw_text_overlay): `count` vertices of
 * distance-texel text, PS1 mode `mode` (4: opaque; -1: the depth view, its 2D colour where the text covers a pixel whole), over the presented
 * picture in the rendering open now: the view at (view_x, view_y) of the
 * window image, or of the brightness input (to_view, 16-bit float, from 0,
 * 0); rect: the presented VRAM area; clip: the drawing area in pixels from
 * the view's top-left (x0, y0, x1, y1). */
void pc_vk_hw_text_overlay(const void* vertices, int count, int mode, const float* rect, const float* clip, int view_x,
    int view_y, int to_view);
/* Normal (RGBA8) and depth (0..1) of the live target at scaled pixel x, y. */
int pc_vk_hw_pick(int x, int y, float* depth, unsigned char normal[4]);
/* The render-target capture: the live (replay: the replay) target's colour over native rectangle x0..x1, y0..y1 at the
 * target's own resolution, for the draws after it that sample a frame buffer (WINDOW_CAPTURE); 1 when taken. */
int pc_vk_hw_capture(int from, int x0, int y0, int x1, int y1); /* from: 0 the live target, 1 the replay */
/* Game-frame pictures kept (gpu_hw.c keep_frame): the replay's over native x, y, w, h into a slot; a capture from a slot whose picture lies at
 * x, y. */
#define PC_VK_KEPT_FRAMES 3
int pc_vk_hw_keep_frame(int slot, int x, int y, int w, int h);
int pc_vk_hw_capture_kept(int slot, int x, int y, int x0, int y0, int x1, int y1);
void pc_vk_hw_text_colour_only(int on); /* text drawn from here on: colour only (G-buffer and depth untouched) */
void pc_vk_hw_scratch(int restore, int x0, int y0, int x1, int y1); /* the live colour over the rectangle kept aside / put back (held text drawn in for a read, taken out again) */
/* The live target (replay: the replay target) over native rectangle x0..x1,
 * y0..y1 at native resolution (RGBA8, tightly packed), for VRAM readers
 * (gpu_hw.c pc_hw_sync) and replayed batches that sample the frame's own
 * picture. */
int pc_vk_hw_sync_read(int replay, int x0, int y0, int x1, int y1, unsigned char* pixels);
void pc_vk_hw_release_reads(void); /* the read images, before the device goes (pc_vk_shutdown) */
/* MSAA (rectangles in scaled pixels, x1/y1 exclusive): the most samples the
 * device runs (0: none); make the twins (`samples`, covering width x height
 * from (0, 0)); load the live or replay target (`fbo`) into them (`room`:
 * the native surfaces' depth too); resolve them back into it; and copy the
 * multisampled surfaces' depth into the single-sampled one (sample 0). */
int pc_vk_hw_ms_max(void);
/* Bytes the multisampled twins may take: an eighth of the largest device-local heap, 1 to 6 GiB. */
double pc_vk_hw_ms_budget(void);
double pc_vk_hw_ms_bytes(void); /* the twins' bytes a sample: GL's 24, and the effects record (vk_hw.h vk_target fx) */
int pc_vk_hw_ms_make(int samples); /* the twins at the target's size */
void pc_vk_hw_ms_fit(int samples); /* let the twins go when `samples` is 0 or they are not the target's size */
/* Make the pipelines the first 3D frames need now (at start-up), for `samples` (0: none) and the colour format the blend settings want. */
void pc_vk_hw_prewarm(int samples);
void pc_vk_native_prewarm(int samples); /* render.c: the native list pipelines, single-sampled and at `samples` */
void pc_vk_hw_ms_load(unsigned fbo, int x0, int y0, int x1, int y1, int room);
void pc_vk_hw_ms_resolve(unsigned fbo, int x0, int y0, int x1, int y1);
void pc_vk_hw_ms_sync_room(int x0, int y0, int x1, int y1);

/* ---- render.c -> vk_render.inc ---- */
uint32_t pc_vk_mesh_create(const void* vertices, size_t bytes);
void pc_vk_mesh_destroy(uint32_t mesh);

/* ---- ptgi.c, vk_rt.inc, render.c -> gpu_hw.c: the texture resources the ray readers use (T5-7b slice 4) ---- */
/* The resources for (tpage, clut) a ray's triangle reads, brought up to date (and kept so by pc_tex_resources_refresh, up to gi_tex_pairs_max pairs). */
void pc_tex_resource_for(unsigned tpage, unsigned clut);
/* Host image `id` (an actor's twin a mover's triangles read, rt_skin.comp) made current for the rays at the next refreshes. */
void pc_tex_resource_image(unsigned id);
void pc_tex_resources_refresh(void); /* before a dispatch that reads flagged triangles */
void pc_tex_resources_room_begin(int serial); /* a new room's triangles (scene capture `serial`) are about to be flagged: the pairs the rooms before it held are let go */

/* ---- boot_window.c -> vk_present.c ---- */
struct SDL_Window;
struct SDL_Window* pc_vk_create_window(const char* title, int width, int height);
void pc_vk_resize(int width, int height);
void pc_vk_present(const pc_present_display* display);
void pc_vk_present_into(int slot); /* the presents from now on are kept in a slot, not shown (-1: shown) */
int pc_vk_slot_filled(int slot);
long long pc_vk_slot_took(int slot); /* its image's time on the graphics card (ns); 0: not known yet, -1: never */
/* Shows a slot's picture, from one thread, not the renderer's: first it is made ready (copied to an image of the window's), then presented. 0: there was
 * nothing to show it on. With time left until `at` the copy is waited for before the present, else after it. */
typedef struct {
    long long waited;                     /* what the display made it wait (ns) */
    long long drawn;                      /* when the graphics card was done with its drawing; 0: before it was asked (pc_clock_now) */
    long long rest;                       /* how long the copy took (ns) */
    long long presented, returned;        /* when its present was called, and when that returned */
    unsigned long long id;                /* for pc_vk_shown_seen */
} pc_vk_shown;
int pc_vk_show_ready(int slot, long long at, pc_vk_shown* shown);
int pc_vk_show_present(pc_vk_shown* shown);
int pc_vk_show_tells(void); /* the display says when a picture was seen (VK_KHR_present_wait, and the swapchain waits for the refresh) */
long long pc_vk_shown_seen(unsigned long long id, long long wait_ns); /* waits until it is seen, no longer than that: when it was, 0: not known */
int pc_vk_show_apart(void); /* it has a queue of its own: what the graphics card has to draw does not hold it up */

/* An input latency probe's image (input_latency.h): the next present marks its steps; then, after it returned, wait until it is seen. */
void pc_vk_latency_image(int on);
void pc_vk_latency_wait(void);

/* ---- dev_overlay.cpp -> vk_overlay.cpp ---- */
int pc_vk_overlay_init(void);
void pc_vk_overlay_new_frame(void);

#ifdef __cplusplus
}
#endif
#endif
