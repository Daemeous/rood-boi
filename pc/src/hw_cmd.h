/* The draw walk's commands to the hardware renderer (T1 plan R1, pc/docs/plans/2026-11-12-t1-renderer-thread.md).
 *
 * The walk (boot_runtime.c, boot_polygons.inc, boot_lines.inc, ui_bubbles.c) is the producer: it appends a record for each
 * renderer call that carries its whole description and needs no answer, instead of calling the hook. The renderer is the
 * consumer: it applies the records, in order, by calling the hooks (gpu_hw.c), at the first of
 *   - any other hook of the renderer (every pc_hw_* hook begins with PC_HWC_SYNC through PC_HW_METER),
 *   - the end of a walk (pc_draw_table, a draw item: item_end),
 *   - a full buffer.
 * Today the consumer runs inline on the game thread, so the split is invisible: the renderer sees the same calls in the same
 * order with the same arguments (pointer arguments are copied into the record). When the consumer becomes a thread the
 * buffer is what it reads.
 *
 * The records so far: the primitive state setters (pc_hw_set_2d, _narrowed, _precise, _depth, _packet, _flipped_uv,
 * _bounds, _draw_area) the draw calls without an answer (_rect, _line) and the walk's native-list marks (pc_hw_anchor_packet, _native_marker, _native_translucent, _ot_native_area). */
#ifndef ROOD_HW_CMD_H
#define ROOD_HW_CMD_H
#include "renderer_rq.h"
#include <stdint.h>
#include "gpu_attr.h"
#include "tex_window.h"
#include "hw_registry.h"
#include "upload_mode.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int vertex_snap, room_order, actor_order, scale_hold, msaa, widescreen_cover;
    int specular, auto_height, auto_height_preview, materials_baked;
    float room_slack[2], actor_window, relief_aniso, relief_footprint, ssaa;
    float emissive, auto_height_strength, baked_texture_relief, painted_texture_relief;
} pc_native_draw_settings;
const pc_native_draw_settings* pc_hwc_native_draw_settings(void);
int pc_hwc_scene_camera(float rotation[3][3], float translation[3], float* h, float* ofx, float* ofy);

/* The primitive state the walk has set (what the setter records will make the renderer's), as the producer side reads it. */
extern struct pc_hwc_mirror_t {
    int is_2d, cur_effect, poly_effect; /* the current packet's effect range (pc_hwc_set_attr), and its value at the last set_packet */
    int view_n, suppress; /* view narrowing last sent to the renderer */
    int settings[5];          /* the draw settings the renderer last got (pc_hwc_sync_settings: perspective, texture filter, subpixel, interpolate, menu studio) */
} pc_hwc_mirror;
/* The drawing area (A4 frame space): the frame drawn into (frames.h), the area and the draw offset in the frame's own logical units, and
 * where the area lies (`clip`: x, y, w, h, as pc_frames_place had it when the area was set; the producer's decisions read it). Frame -1:
 * no frame (an area the raw GPU commands set in texture space), `local` and `offset` are then where it lies. The stream carries the frame
 * and its local area and offset (a record when they change); the renderer maps them through its own frames state (gpu_hw.c
 * pc_hw_draw_area), so no record of a draw carries a place. The draws' positions (vertices, precise and flipped corners, bounds, a
 * rectangle's or line's, a text piece's, the attributes' screen, the stale area a draw leaves) are in the frame's units too: the walk
 * adds the offset, and the renderer adds where the frame lies when it applies them. */
typedef struct {
    int frame, local[4], offset[2];
    int clip[4];
} pc_hwc_draw_area;
void pc_hwc_set_draw_area(const pc_hwc_draw_area* area);
/* A triangle's treatment, decided on the producer side (gpu_hw.c pc_hw_triangle_decide): ignore it (the renderer is off), drop
 * the pending depth and precise positions (left out, or suppressed), or draw it with this classification. */
enum { PC_HW_TRI_IGNORE, PC_HW_TRI_RESET, PC_HW_TRI_DRAW };
typedef struct {
    int skip;   /* 1: a native draw covers it (only the digest notes it now) */
    int action; /* PC_HW_TRI_* */
    int ui, other;
    int suppress;   /* the suppress flag it was decided with (the digest takes it) */
    int mark;       /* it marked `area` stale (the renderer marks its own set when it applies the decision) */
    int area[4];    /* x, y, w, h: what it marked (the primitive's bounds inside the drawing area; a covered effect polygon: the whole area) */
    unsigned stats; /* bits: the packet counters the renderer adds when it applies the triangle (gpu_hw.c) */
} pc_hw_tri_decision;
void pc_hw_triangle_decide(const int* uv, unsigned code, unsigned tpage, const int* clip, int is_2d, int effect, int mark,
    int suppress, const int* bounds, pc_hw_tri_decision* out);
void pc_hw_triangle_apply(const int* xy, const int* uv, const int* rgb, unsigned code, unsigned tpage, unsigned clut,
    pc_tex_window window, const int* clip, int mask_set, int mask_check, const pc_hw_tri_decision* decision);

extern int pc_hwc_pending; /* bytes recorded and not yet applied */
/* Set when a record was made that is not known to be self-contained where it is applied (hw_cmd.c `batchable`). */
extern int pc_hwc_reads_game;
void pc_hwc_flush(void);
void pc_hwc_publish_content(void); /* the renderer's copies of the content catalogs brought up to date */
void pc_hwc_post(void); /* hand the recorded batch to the renderer without waiting for it */
/* The first thing a hook does: apply what the walk recorded before it. */
#include "view.h"
#include "render_thread.h"
extern int pc_hw_suppress;
void pc_hwc_sync_view(void);
void pc_hwc_sync_suppress(void);
void pc_hwc_sync_settings(void); /* a record when one of the draw settings the renderer reads changed (the header fill calls it) */
void pc_hwc_sync_ui_draw_settings(void);
extern int pc_render_thread;
static inline void pc_hwc_sync(void)
{
    if (pc_rt_on_thread())
        return;
    if (pc_view_n() != pc_hwc_mirror.view_n)
        pc_hwc_sync_view();
    if (pc_hw_suppress != pc_hwc_mirror.suppress)
        pc_hwc_sync_suppress();
    if (pc_hwc_pending || pc_render_thread >= 2)
        pc_hwc_flush();
}
#define PC_HWC_SYNC() pc_hwc_sync()

#include "hud/ui_damage.h"
uint64_t pc_hwc_next_2d_order(void);
void pc_hwc_ui_position(uint64_t order);
void pc_hwc_ui(const pc_ui_record* ui, int count);
void pc_hwc_ui_shapes(const pc_ui_shape* shapes, int count);
void pc_hwc_frame_menu_model(int on);
void pc_hwc_set_2d(int is_2d);
void pc_hwc_set_narrowed(void);
void pc_hwc_set_precise(const float* xy6);
/* A triangle: decided now, queued for the renderer. */
void pc_hwc_triangle_effect(const int* xy, const int* uv, const int* rgb, unsigned code, unsigned tpage, unsigned clut, pc_tex_window window,
    const pc_hwc_draw_area* area, int mask_set, int mask_check, const short delta[6]);
void pc_hwc_skip_present(void);
void pc_hwc_set_depth(const int* depth3);
void pc_hwc_set_packet(const void* packet);
void pc_hwc_set_flipped_uv(const int* xy6, const int* uv6);
/* The walk's marks for the native lists: anchor, native list at a marker packet, translucent run, the drawing area a table's native
 * draws leave stale. */
/* The packet about to be drawn, with its attributes by value (gpu_attr.h; resolved when its table was adopted): the renderer's
 * set_attr, and the producer's own copy for the decisions that need them. */
void pc_hwc_set_attr(const pc_hw_attr* attr, const pc_hwc_draw_area* area, int screen_w);
void pc_hwc_native_marker(unsigned list, const pc_hwc_draw_area* area, pc_tex_window window, int mask_set);
void pc_hwc_native_translucent(unsigned list, int first, int count, const pc_hwc_draw_area* area, pc_tex_window window, int mask_set);
void pc_hwc_ot_native_area(const pc_hwc_draw_area* area);
/* The draw calls that return nothing: a sprite or tile rectangle (the packet it came from, pc_gpu_command, travels with it) and
 * a line. */
void pc_hwc_rect(int x, int y, int w, int h, int u, int v, unsigned color, unsigned code, unsigned tpage, unsigned clut,
    pc_tex_window window, const pc_hwc_draw_area* area, int mask_set, int mask_check);
void pc_hwc_line(int x0, int y0, int x1, int y1, unsigned ca, unsigned cb, int semi, unsigned tpage, const pc_hwc_draw_area* area,
    int mask_set, const short* delta);
void pc_hwc_begin_ot(void);
void pc_hwc_end_ot(void);
void pc_hwc_frame_begun(void); /* a game frame begins (draw_items.c pc_frame_begin): the first after a restore is whole (pc_hwc_begin_ot) */
void pc_hwc_vsync_boundary(void); /* the game's vsync boundary: no linear-light blend session spans it (gpu_hw.c pc_hw_vsync_boundary) */
void pc_hwc_frame_background(pc_view_background background, const pc_hwc_draw_area* area);
/* The VRAM hooks (T1 R1b): what the game's VRAM commands tell the renderer. The two read-backs are fences: they apply every
 * record, then run on the renderer and return when the rectangle's pixels are in the game's VRAM array (the game continues with
 * them): a frame read (pc_frames_capture) and sample_texture (a sprite or polygon about to sample what only the GPU target holds). */
/* The VRAM events (T1 R4e): fill, upload (LoadImage) and copy carry the rectangle they leave in the texture memory, so the renderer applies
 * them without reading the game's memory. Call them where pc_hw_fill, pc_hw_upload and pc_hw_copy were called. */
/* `frame`: the frame in use the fill lies in (frames.h pc_frames_holding_in; -1 texture space). */
void pc_hwc_vram_fill(int x, int y, int w, int h, int r, int g, int b, int frame); /* (the diagnostic fill of the target alone: it carries no pixels, the texture memory is left as it is) */
void pc_hwc_vram_filled(int x, int y, int w, int h, int r, int g, int b, unsigned colour, int frame); /* a fill the game made: `colour` is the 15-bit word it leaves */
void pc_hwc_vram_upload(int x, int y, int w, int h, const uint16_t* pixels, pc_upload_role role); /* an upload: its rows, w texels apart */
/* Palette object `slot` (tex_provider.h: the row PC_TEX_PALETTE_Y + slot of the palette rows) gets colours [first, first + count): the write that sets a
 * palette (boot_runtime.c sends one for each palette a write into the palette rows changes). */
void pc_hwc_palette_set(int slot, int first, int count, const uint16_t* colours, pc_upload_role role);
void pc_hwc_vram_copy(int sx, int sy, int dx, int dy, int w, int h, int mask_set, int mask_check); /* (no pixels: the renderer applies the copy to its own VRAM) */
int pc_hwc_frame_read(int x, int y, int w, int h, uint16_t* out); /* the game's read of the drawn frame: the target's pixels as halfwords in `out` (0: no renderer, read the array) */
void pc_hwc_resync_texmem(const uint16_t* image); /* pc_hwc_resync from a given texture memory (a state's) instead of the renderer's own */
int pc_hwc_texmem_read(int x, int y, int w, int h, uint16_t* out); /* a rectangle of the renderer's texture memory (1: read; 0: no renderer) */
int pc_hwc_texmem_view(uint16_t* out); /* the renderer's texture memory, from the provider's layers (1: read; 0: no renderer) */
/* Host images (tex_provider.h pc_tex_image_*: words with no place in the space, by id): made (words zero), written and given up in the renderer's store in
 * the order of the other records; read back as a request (1: read; 0: no renderer, or no such image or rectangle). */
/* Columns x..x+w-1 of palette row y given up by their owner (boot_sdk.c pc_image_gone): a draw that reads them before a write is counted (render_stats
 * palette_reads_released). */
void pc_hwc_palette_released(int x, int y, int w);
void pc_hwc_image_set(unsigned id, int w, int h, int depth);
void pc_hwc_image_write(unsigned id, int x, int y, int w, int h, const uint16_t* words);
void pc_hwc_image_drop(unsigned id);
/* ... a rectangle of the space (sx, sy, w, h) copied into (x, y) of image `id`, as the renderer's space holds it when the record is applied (an actor's
 * twin brought up to date with its place, in the records' order: boot_sdk.c pc_image_twins_space_written). */
void pc_hwc_image_from_space(unsigned id, int sx, int sy, int x, int y, int w, int h);
int pc_hwc_image_read(unsigned id, int x, int y, int w, int h, uint16_t* out);
void pc_hwc_renderer_stats(pc_renderer_stats* out); /* what the renderer counts, every record before applied (RPC render_stats) */
void pc_hwc_capture_view(pc_rq_readback* reply, int x, int y, int w, int h); /* the display rectangle's pixels, in the reply alone */
/* The fences of the snapshot, rewind, photo and reload paths (renderer_rq.h): pc_hwc_drain returns when every record is applied and the
 * GPU is idle; pc_hwc_resync rebuilds the renderer's state from the game's VRAM after a restore. */
void pc_hwc_drain(void);
void pc_hwc_resync(void);
void pc_hwc_texture_sample(unsigned tpage, unsigned clut, pc_tex_window window, int u0, int v0, int u1, int v1, const pc_hwc_draw_area* area);
/* A scaled glyph cell (ui_text layout): 1 when the layout takes it. The producer decides; the piece and its end are records. The
 * caller draws the quad's triangles, then calls pc_hwc_text_piece_done when it got 1. */
int pc_hwc_text_quad(const float* xy, const int* uv, const int* rgb, unsigned code, unsigned tpage, unsigned clut, pc_tex_window window,
    const pc_hwc_draw_area* area, int mask_set, int mask_check);
void pc_hwc_text_piece_done(void);
/* The emissive matcher's inputs from the game side (T1 R4d). emissive.cpp is the renderer's: it matches the textures the walk's
 * meshes use, against the renderer's VRAM copy, once per frame. What it needs from the game arrives as records, in order with
 * the draws: the mesh uses (copied: the mesh may be destroyed before the renderer applies the note), a mesh's end, a mesh's
 * kind, and the room the frame is drawn in (the frame value its scopes follow). */
void pc_hwc_emissive_note(uint32_t mesh, const void* polygons, int count, int override, unsigned tpage, unsigned clut);
void pc_hwc_emissive_mesh_gone(uint32_t mesh);
void pc_hwc_emissive_room_mesh(uint32_t mesh, unsigned offset, unsigned tris, unsigned quads);
void pc_hwc_frame_room(void);
/* uv4 may be NULL (an untextured rectangle). */
void pc_hwc_set_bounds(int x0, int y0, int x1, int y1, unsigned code, unsigned tpage, const int* uv4, const pc_hwc_draw_area* area, uint64_t order);

#ifdef __cplusplus
}
#endif
#endif
