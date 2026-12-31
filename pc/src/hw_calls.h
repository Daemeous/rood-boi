/* The game side's calls into the renderer, as requests (T1 R4e): each keeps the name it always had, runs the renderer's own function (its _now
 * form in gpu_hw.c) on the renderer's thread after every record the caller made is applied, and returns when it has run. Called on the renderer's
 * own thread (the renderer's internal uses) they just run. */
#ifndef PC_HW_CALLS_H
#define PC_HW_CALLS_H
#include <stddef.h>
#include <stdint.h>
#include "tex_provider.h"
#include "frames.h"
#include "view.h"
#ifdef __cplusplus
extern "C" {
#endif
void pc_hw_init(void);
pc_tex_view pc_hw_emissive_tex_view(int renderer_side); /* emissive.cpp: the renderer's copy with its versions (none: no versions to key on) */
typedef enum {
    PC_HW_DUMP_LIVE,
    PC_HW_DUMP_REPLAY,
    PC_HW_DUMP_COMPOSED
} pc_hw_dump_target;
/* rect is optional and receives the sampled image's display region in native pixels. */
int pc_hw_dump(const char* path, pc_hw_dump_target target, int rect[4]);
int pc_hw_redraw(int area[4]);
int pc_hw_redraw_present(void);
int pc_hw_set_scale(int scale);
/* A host picture (full colour, RGBA, top row first): the texels of a 15-bit sprite whose CLUT word is 0x8000 | layer (the save list's
 * pictures: a texture of the renderer's own, outside the texture space; Vulkan only, elsewhere the sprite draws nothing). rgba NULL: none
 * in that layer. */
void pc_hw_picture_set(int layer, const unsigned char* rgba, int width, int height);
void pc_hw_text_overlay_stats(long* held, long* baked, long* presented, long* own);
void pc_hw_display_rect(int r[4]);
void pc_hw_recorded_frames(int counts[2][PC_FRAME_COUNT + 1]); /* RPC graphics: the newest frame's ops by frame */
void pc_hw_arrivals(unsigned at[2]); /* RPC graphics: the vsyncs the two newest frames arrived at, those posted before it counted */
/* Editor picking at native VRAM (vram_x, vram_y): the depth and normal of the target pixel there, and `at` the centre of that pixel (what it
 * shows: unprojected from anywhere else in it, its depth lands on a part of the surface it did not draw). */
int pc_hw_pick(float vram_x, float vram_y, float* sz, float normal[3], float at[2]);
float pc_hw_native_per_output(void);
int pc_hw_present_all_lists(uint32_t* lists, int max);
int pc_hw_present_lists(uint32_t* lists, int max, float* t);
uint32_t pc_hw_present_room_list(void); /* the presented frame's room list (0: none) */
/* The shadow casters' world triangles and their surfaces as of the renderer's last table: copies (refreshed when the serial changed), the editors read
 * them without touching the renderer's arrays. */
const float* pc_hw_casters(int* count, int* serial);
const void* pc_hw_caster_surfaces(void);
unsigned pc_hw_native_texture(void); /* GLuint: the native VRAM as an R16UI texture, fully up to date */
int pc_hw_present_world(void);
int pc_hw_present_menu_model(void);
void pc_hw_detail_view(int on);
void pc_hw_supersample(pc_view_sampling sampling);
int pc_hw_view_camera(float r[3][3], float t[3], float* h, float* ofx, float* ofy);
int pc_hw_replay_camera(float r[3][3], float t[3]);
int pc_hw_replay_projection(float* h, float* ofx, float* ofy);
int pc_hw_photo_needs_frame(void);
int pc_hw_photo_has_displayed_room(void);
int pc_hw_photo_prepare(int require_scene);
void pc_hw_photo_drop(void);
int pc_hw_photo_mark(void);
int pc_hw_photo_restore(void);
void pc_hw_forget_timeline(void);
#ifdef __cplusplus
}
#endif
#endif
