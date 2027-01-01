#include "scene_capture.h"
/* The draw walk's commands to the hardware renderer (hw_cmd.h). Host state: nothing here is game state. */
#include "hw_cmd.h"
#include "frames.h"
#include "photo_effects.h"
#include "renderer_rq.h"
#include "hw_registry.h"
#include "render_thread.h"
#include "present_guard.h" /* pc_render_guard_refuse */
#include "ui_text.h"
#include "ui_upscale.h"
#include "ui_draw_settings.h"
#include "ui_bubbles.h"
#include "render.h"
#include "emissive.h"
#include "antialias.h"
#include "dev_state.h"
#include "tex_provider.h" /* PC_TEX_PALETTE_X, PC_TEX_PALETTE_Y */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

/* The renderer's hooks, applied by the consumer (gpu_hw.c). */
extern void pc_hw_set_2d(int);
extern void pc_hw_set_narrowed(void) __attribute__((weak));
extern void pc_hw_set_precise(const float*);
extern void pc_hw_screen_line_delta(const short*);
extern void pc_hw_screen_effect_delta(const short*);
extern void pc_hw_set_depth(const int*);
extern void pc_hw_set_packet(const void*);
extern void pc_hw_set_flipped_uv(const int*, const int*);
extern void pc_hw_set_bounds(int, int, int, int, unsigned, unsigned, const int*, const int*, uint64_t);
extern void pc_hw_set_attr(const pc_hw_attr*, int, int);
extern void pc_hw_set_sphere(const pc_hw_sphere_seg*);
extern int pc_sphere_segment(int, pc_hw_sphere_seg*);
extern void pc_hw_set_view(int);
extern void pc_hw_set_settings(const int*);
extern void pc_hw_skip_present_now(unsigned);
extern unsigned pc_ph_vsync(void) __attribute__((weak));
extern unsigned pc_vsync_count(void);
extern int pc_hw_scale_hold, pc_materials_baked, pc_widescreen_cover;
extern int pc_vk_active __attribute__((weak));
extern void pc_material_graph_publish(void) __attribute__((weak));
extern void pc_material_detail_publish(void) __attribute__((weak));
extern void pc_materials_publish(void) __attribute__((weak));
extern void pc_emissive_catalog_publish(void) __attribute__((weak));
extern int pc_hw_perspective, pc_hw_texture_filter, pc_hw_subpixel, pc_hw_interpolate, pc_hw_menu_studio;
extern void pc_hw_frame_menu_model(int);
extern void pc_hw_ui_position(uint64_t order);
extern void pc_hw_frame_ui(const pc_ui_record*, int);
extern void pc_hw_frame_shapes(const pc_ui_shape*, int, int);
extern void pc_hw_set_suppress(int);
extern void pc_hw_set_call(unsigned, float, int, int);
#include "view.h"
extern __thread int pc_present_inside;
extern void pc_hw_draw_area(int frame, const int* local, const int* offset, int* clip, int* origin);
extern void pc_hw_native_marker(unsigned, int, int, const int*, pc_tex_window, int) __attribute__((weak));
extern void pc_hw_native_translucent(unsigned, int, int, int, int, const int*, pc_tex_window, int) __attribute__((weak));
extern void pc_hw_ot_native_area(const int*) __attribute__((weak));
extern void pc_hw_rect(int, int, int, int, int, int, unsigned, unsigned, unsigned, unsigned, pc_tex_window, const int*, int, int);
extern void pc_hw_line(int, int, int, int, unsigned, unsigned, int, unsigned, const int*, int);
extern void pc_vram_census_sample(unsigned tpage, unsigned clut, int u0, int v0, int u1, int v1) __attribute__((weak)); /* boot_runtime.c: the VRAM role census (T5-0) */
extern void pc_hw_mark_drawn(const int*);
extern void pc_hw_drawn_area(const int* clip, const int* bounds, int* area);
extern int pc_hw_text_quad_decide(int, const float*, const int*, unsigned, unsigned, unsigned, const int*, pc_ui_text_piece_info*);
extern void pc_hw_text_piece_apply(const pc_ui_text_piece_info*, unsigned, unsigned, pc_tex_window, int, int, const void*);
extern void pc_hw_text_piece_end(void);
extern void pc_emissive_note_instance(uint32_t, const void*, int, int, unsigned, unsigned);
extern void pc_emissive_mesh_gone(uint32_t);
extern void pc_emissive_room_mesh(uint32_t, unsigned, unsigned, unsigned);
extern void pc_emissive_frame_room(int valid, int zone, int room);
extern void pc_hw_frame_background(pc_view_background, const int[4]);
extern void pc_hw_fill(int, int, int, int, int, int, int, int, const uint16_t*, uint64_t);
extern void pc_hw_upload(int, int, int, int, const uint16_t*, pc_upload_role, uint64_t);
extern void pc_hw_palette_set(int, int, int, const uint16_t*, pc_upload_role, uint64_t);
extern void pc_hw_palette_released(int, int, int);
extern void pc_hw_copy(int, int, int, int, int, int, int, int, uint64_t);
extern void pc_hw_image(unsigned, int, int, int, int, int, int, int, int, const uint16_t*);
extern void pc_hw_sample_texture(unsigned, unsigned, pc_tex_window, int, int, int, int, const int*);
extern void pc_stream_apply(int op, unsigned tag, const int* v, int n); /* boot_runtime.c: the digest's side of a record */
extern void pc_stream_apply_words(const uint32_t* p, unsigned n);
extern void pc_hw_begin_ot(void);
extern void pc_hw_restore_begun(void);
extern void pc_hw_end_ot(void);
extern void pc_hw_vsync_boundary(void);
extern void pc_hw_frames(const pc_frames_state* state);
extern int pc_hw_active;
extern int pc_hw_store; /* gpu_hw.c: the null renderer keeps the texture memory */
extern int pc_gpu_immediate; /* DrawPrim, not an ordering table: ui_text identifies the info signs by it */
extern const void* pc_gpu_command; /* the packet a rectangle or text quad draws (boot_runtime.c) */

enum { C_SET_2D = 1, C_SET_NARROWED, C_SET_PRECISE, C_SET_DEPTH, C_SET_PACKET, C_SET_FLIPPED_UV, C_SET_BOUNDS, C_SET_ATTR, C_NATIVE_MARKER, C_NATIVE_TRANSLUCENT, C_OT_NATIVE_AREA, C_RECT, C_LINE, C_TRIANGLE, C_TEXT_PIECE, C_TEXT_PIECE_DONE, C_EMISSIVE_NOTE, C_EMISSIVE_GONE, C_EMISSIVE_ROOM_MESH, C_FRAME_ROOM, C_VRAM_FILL, C_VRAM_UPLOAD, C_VRAM_COPY, C_SET_VIEW, C_BEGIN_OT, C_END_OT, C_SET_SUPPRESS, C_TEXTURE_SAMPLE, C_STREAM, C_STREAM_WORDS, C_FRAME_MENU_MODEL, C_SET_SETTINGS, C_SKIP_PRESENT, C_SPHERE, C_FRAME_UI };

enum { C_PHOTO_EFFECT = C_FRAME_UI + 1, C_PHOTO_EFFECT_END };
enum { C_FRAME_BACKGROUND = C_PHOTO_EFFECT_END + 1, C_PHOTO_PLACEMENT, C_PHOTO_PLACEMENT_END, C_SCREEN_EFFECT, C_UI_POSITION, C_UI_DRAW_SETTINGS, C_VSYNC_BOUNDARY, C_PALETTE_SET, C_FRAMES, C_DRAW_AREA, C_UI_SHAPES, C_RESTORE_BEGUN, C_IMAGE, C_PALETTE_RELEASED };

struct pc_hwc_mirror_t pc_hwc_mirror = { .cur_effect = -1, .poly_effect = -1, .settings = { 1, 0, 1, 1, 1 } }; /* (the settings: the renderer's defaults, gpu_hw.c) */
int pc_hwc_pending;
/* ROOD_HWC_INLINE=1: every record is applied at once, as the walk called the hooks before the buffer (the proof's reference:
 * the same binary, identical frames expected with and without). */
static int inline_mode = -1;
static int inline_now(void)
{
    if (inline_mode < 0)
        inline_mode = getenv("ROOD_HWC_INLINE") != NULL;
    return inline_mode;
}
/* A batch: the records of a stretch of the walk and the pixel payload of its raster posts (a pool the apply empties, and a block of its own
 * for a post too big for it). The producer fills the current batch; a flush hands it over (applied in place when there is no renderer
 * thread, posted to it otherwise, and the producer goes on in a free one). */
#define POOL_PIXELS (1 << 21)
typedef struct {
    unsigned char buffer[1 << 18]; /* a walk's records: about 40 bytes each, a few thousand a frame at most */
    unsigned vsync;                /* the game clock when the batch was published */
    int pending;                   /* bytes recorded (while the batch is current, pc_hwc_pending is the count) */
    uint16_t pool[POOL_PIXELS];
    size_t pool_used;
    int busy;                      /* posted and not yet applied */
} batch;
enum { BATCHES = 3 };
static batch batches[BATCHES];
static batch* current = &batches[0];
#define ROOM_FOR(n) ((int)sizeof current->buffer - pc_hwc_pending >= (n) + 1)
static void hwc_post(void);

/* The records whose hooks need nothing of the game's where they are applied (all they use is in the record or the renderer's
 * own state): a draw item that made only these can stay pending (boot_runtime.c item_end). The others (a rectangle: its hook finds
 * the packet among the frame's items and the printers' strings; text pieces, native lists, VRAM, emissive, ...) set
 * pc_hwc_reads_game, and the item is applied at once, as every item was. */
#define BATCHABLE(t) (1ull << (t))
static const unsigned long long batchable = BATCHABLE(C_SET_2D) | BATCHABLE(C_SET_NARROWED) | BATCHABLE(C_SET_PRECISE)
    | BATCHABLE(C_SET_DEPTH) | BATCHABLE(C_SET_PACKET) | BATCHABLE(C_SET_FLIPPED_UV) | BATCHABLE(C_SET_BOUNDS)
    | BATCHABLE(C_SET_ATTR) | BATCHABLE(C_LINE) | BATCHABLE(C_TRIANGLE) | BATCHABLE(C_SET_VIEW)
    | BATCHABLE(C_SET_SUPPRESS) | BATCHABLE(C_STREAM) | BATCHABLE(C_FRAMES) | BATCHABLE(C_DRAW_AREA);
int pc_hwc_reads_game;
/* The records are the game thread's: one made on the renderer thread while the game thread runs on (inside an apply or a present) would be
 * written into the batch the game thread is filling, both moving the count (a torn batch: the renderer then reads a record from the wrong
 * bytes). Refused, its bytes go here (fatal with ROOD_RENDER_GUARD_FATAL=1). A call the game thread waits for (pc_rt_call: the photo mode's
 * restore destroys its meshes there) records as the game thread would. */
static unsigned char refused[sizeof batches[0].buffer];
static unsigned char* record_raw(int type, int size)
{
    if (pc_rt_on_thread() && !pc_rt_caller_waits()) {
        pc_render_guard_refuse("[hwc] error: a record from the renderer thread (refused)\n");
        return refused;
    }
    if (type >= 64 || !(batchable >> type & 1))
        pc_hwc_reads_game = 1;
    if (!ROOM_FOR(size))
        hwc_post();
    unsigned char* at = current->buffer + pc_hwc_pending;
    at[0] = (unsigned char)type;
    pc_hwc_pending += 1 + size;
    return at + 1;
}
/* The viewport record's narrowing (view.h: the Hor+ layout the renderer's drawing reads) travels in the stream: a record when it changed, ahead of the
 * record that follows (and at each present's header fill), so the renderer never reads the game's variable. */
void pc_hwc_sync_view(void)
{
    if (pc_present_inside || pc_rt_on_thread() || pc_view_n() == pc_hwc_mirror.view_n)
        return; /* (inside a present the game's variable is not the stream's to read: the canary poisons it) */
    pc_hwc_mirror.view_n = pc_view_n();
    memcpy(record_raw(C_SET_VIEW, sizeof(int)), &pc_hwc_mirror.view_n, sizeof(int));
}
/* The suppress flag (the game side leaves this packet out of the hardware picture: ui_bubbles) travels in the stream like the viewport narrowing: a record
 * when it changed, ahead of the record that follows, so the renderer never reads the game's variable. */
void pc_hwc_sync_suppress(void)
{
    if (pc_rt_on_thread() || pc_present_inside || pc_hw_suppress == pc_hwc_mirror.suppress)
        return;
    pc_hwc_mirror.suppress = pc_hw_suppress;
    memcpy(record_raw(C_SET_SUPPRESS, sizeof(int)), &pc_hwc_mirror.suppress, sizeof(int));
}
static pc_native_draw_settings native_sent, native_renderer;
static int native_sent_valid;
static pc_native_draw_settings native_live(void)
{
    if (pc_widescreen_cover < 0) {
        const char* cover = getenv("ROOD_WIDESCREEN_COVER");
        pc_widescreen_cover = !cover || *cover != '0';
    }
    return (pc_native_draw_settings){
        .vertex_snap = pc_vertex_snap,
        .room_order = pc_native_room_order,
        .actor_order = pc_native_actor_order,
        .scale_hold = pc_hw_scale_hold,
        .msaa = pc_aa_msaa,
        .widescreen_cover = pc_widescreen_cover,
        .ssaa = pc_aa_ssaa,
        .specular = pc_specular,
        .auto_height = pc_auto_height,
        .auto_height_preview = pc_auto_height_preview,
        .materials_baked = pc_materials_baked,
        .room_slack = { pc_native_room_slack[0], pc_native_room_slack[1] },
        .actor_window = pc_native_actor_window,
        .relief_aniso = pc_relief_aniso,
        .relief_footprint = pc_relief_footprint,
        .emissive = pc_emissive,
        .auto_height_strength = pc_auto_height_strength,
        .baked_texture_relief = pc_baked_texture_relief,
        .painted_texture_relief = pc_painted_texture_relief,
    };
}
const pc_native_draw_settings* pc_hwc_native_draw_settings(void)
{
    static _Thread_local pc_native_draw_settings live;
    if (pc_rt_on_thread())
        return &native_renderer;
    live = native_live();
    return &live;
}
typedef struct {
    int valid;
    float rotation[3][3], translation[3], h, ofx, ofy;
} draw_camera_record;

static draw_camera_record camera_sent, camera_renderer;

int pc_hwc_scene_camera(float rotation[3][3], float translation[3], float* h, float* ofx, float* ofy)
{
    if (!pc_rt_on_thread() && !pc_present_inside)
        return pc_scene_game_camera(rotation, translation, h, ofx, ofy);
    if (!camera_renderer.valid)
        return 0;
    memcpy(rotation, camera_renderer.rotation, sizeof camera_renderer.rotation);
    memcpy(translation, camera_renderer.translation, sizeof camera_renderer.translation);
    *h = camera_renderer.h, *ofx = camera_renderer.ofx, *ofy = camera_renderer.ofy;
    return 1;
}

typedef struct {
    int draw[5];
    pc_native_draw_settings native;
    draw_camera_record camera;
} draw_settings_record;

/* Renderer settings travel with the draw stream and are also refreshed at
 * the present boundary, for draws from the recorded frame. */
void pc_hwc_sync_settings(void)
{
    if (pc_present_inside || pc_rt_on_thread())
        return;
    draw_settings_record now = {
        .draw = { pc_hw_perspective, pc_hw_texture_filter, pc_hw_subpixel, pc_hw_interpolate, pc_hw_menu_studio },
        .native = native_live(),
    };
    now.camera.valid = pc_scene_game_camera(now.camera.rotation, now.camera.translation,
        &now.camera.h, &now.camera.ofx, &now.camera.ofy);
    if (native_sent_valid && !memcmp(&now.camera, &camera_sent, sizeof now.camera)
        && !memcmp(now.draw, pc_hwc_mirror.settings, sizeof now.draw)
        && !memcmp(&now.native, &native_sent, sizeof now.native))
        return;
    memcpy(pc_hwc_mirror.settings, now.draw, sizeof now.draw);
    native_sent = now.native;
    camera_sent = now.camera;
    native_sent_valid = 1;
    memcpy(record_raw(C_SET_SETTINGS, sizeof now), &now, sizeof now);
}
extern float pc_ui_glide_curve, pc_ui_glide_max;

void pc_hwc_sync_ui_draw_settings(void)
{
    if (pc_present_inside || pc_rt_on_thread())
        return;
    static pc_ui_draw_settings sent;
    pc_ui_draw_settings now = {
        .text = pc_ui_text, .layout = pc_ui_text_layout,
        .snap = pc_ui_text_snap, .overlay = pc_ui_text_overlay,
        .upscale = pc_ui_upscale, .subpixel = pc_ui_subpixel, .bubbles = pc_ui_bubbles,
        .lines = pc_ui_lines, .outline_boost = pc_ui_outline_boost, .bubble_outline = pc_ui_bubble_outline, .wire_width = pc_ui_wire_width,
        .glide_curve = pc_ui_glide_curve, .glide_max = pc_ui_glide_max,
    };
    pc_ui_text_capture(&now);
    pc_button_prompts_capture(&now.prompts);
    if (!memcmp(&sent, &now, sizeof now))
        return;
    sent = now;
    memcpy(record_raw(C_UI_DRAW_SETTINGS, sizeof now), &now, sizeof now);
}

/* The frames in use and the buffers' size (frames.c), as the records after it are drawn with: a record when they changed (pc_frames_sync
 * asks before each record). What was sent is the engine's own, so a reloaded engine's renderer is sent them again. */
void pc_hwc_frames(const pc_frames_state* state)
{
    static pc_frames_state sent = { ~0u, -1, -1 };
    if (state->live == sent.live && state->buffer_w == sent.buffer_w && state->buffer_h == sent.buffer_h)
        return;
    sent = *state;
    memcpy(record_raw(C_FRAMES, sizeof *state), state, sizeof *state);
}

static unsigned char* record(int type, int size)
{
    pc_frames_sync();
    if (!pc_hwc_pending)
        pc_hwc_sync_ui_draw_settings();
    pc_hwc_sync_settings();
    pc_hwc_sync_suppress();
    pc_hwc_sync_view();
    return record_raw(type, size);
}

/* The drawing area the records after it are drawn in (hw_cmd.h pc_hwc_set_draw_area): a record when it changed, before the draw that needs
 * it. The record is the frame, local area and offset; the key also holds where the game placed the area (`clip`), so the same frame and
 * local area placed elsewhere (the frames changed: a buffer of another width moves buffer 1) is sent again, and the renderer maps it with
 * the frames as the game had them when it placed it (the C_FRAMES record goes first). The game sets the area (boot_runtime.c) and every
 * draw names the one it is drawn in, so a restored state's area reaches the renderer at its first draw. What was sent is hw_cmd.c's: a
 * reloaded engine sends it again. */
static struct {
    int frame, local[4], offset[2];
} area_sent = { -2, { 0, 0, 0, 0 }, { 0, 0 } };
static int area_sent_clip[4];
static void area_sync(const pc_hwc_draw_area* area)
{
    if (area->frame == area_sent.frame && !memcmp(area->local, area_sent.local, sizeof area_sent.local)
        && !memcmp(area->offset, area_sent.offset, sizeof area_sent.offset) && !memcmp(area->clip, area_sent_clip, sizeof area_sent_clip))
        return;
    area_sent.frame = area->frame;
    memcpy(area_sent.local, area->local, sizeof area_sent.local);
    memcpy(area_sent.offset, area->offset, sizeof area_sent.offset);
    memcpy(area_sent_clip, area->clip, sizeof area_sent_clip);
    memcpy(record(C_DRAW_AREA, sizeof area_sent), &area_sent, sizeof area_sent);
}
/* Where the area's frame lies (x, y): what turns the frame's units into where they lie, for the decisions made here that are the renderer's
 * (they compare with what lies in texture space). */
static void area_place(const pc_hwc_draw_area* area, int place[2])
{
    place[0] = area->clip[0] - area->local[0], place[1] = area->clip[1] - area->local[1];
}
void pc_hwc_set_draw_area(const pc_hwc_draw_area* area)
{
    area_sync(area);
    if (inline_now())
        pc_hwc_flush();
}

/* The game submits 2D in painter order. Keep the sequence across frames
 * because the display may still hold glyphs from a preceding frame. */
uint64_t pc_hwc_next_2d_order(void)
{
    static uint64_t order;
    return ++order;
}

void pc_hwc_ui_position(uint64_t order)
{
    memcpy(record(C_UI_POSITION, sizeof order), &order, sizeof order);
    if (inline_now())
        pc_hwc_flush();
}

void pc_hwc_ui(const pc_ui_record* ui, int count)
{
    const int limit = ((int)sizeof current->buffer - 1 - (int)sizeof count) / (int)sizeof *ui;
    while (count > 0) {
        int n = count < limit ? count : limit;
        const size_t bytes = (size_t)n * sizeof *ui;
        unsigned char* at = record(C_FRAME_UI, (int)(sizeof n + bytes));
        memcpy(at, &n, sizeof n);
        memcpy(at + sizeof n, ui, bytes);
        ui += n;
        count -= n;
    }
    if (inline_now())
        pc_hwc_flush();
}

/* The shapes the next records index (pc_ui_shapes: draw_items.c submit_shapes), in pieces the buffer holds. */
void pc_hwc_ui_shapes(const pc_ui_shape* shapes, int count)
{
    const int limit = ((int)sizeof current->buffer - 1 - 2 * (int)sizeof count) / (int)sizeof *shapes;
    for (int start = 1; count > 0; start = 0) {
        int n = count < limit ? count : limit;
        const size_t bytes = (size_t)n * sizeof *shapes;
        unsigned char* at = record(C_UI_SHAPES, (int)(2 * sizeof n + bytes));
        memcpy(at, &start, sizeof start);
        memcpy(at + sizeof start, &n, sizeof n);
        memcpy(at + 2 * sizeof n, shapes, bytes);
        shapes += n;
        count -= n;
    }
    if (inline_now())
        pc_hwc_flush();
}

void pc_hwc_frame_menu_model(int on)
{
    memcpy(record(C_FRAME_MENU_MODEL, sizeof on), &on, sizeof on);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_set_2d(int is_2d)
{
    pc_hwc_mirror.is_2d = is_2d;
    memcpy(record(C_SET_2D, sizeof is_2d), &is_2d, sizeof is_2d);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_set_narrowed(void)
{
    record(C_SET_NARROWED, 0);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_set_precise(const float* xy6)
{
    memcpy(record(C_SET_PRECISE, 6 * sizeof(float)), xy6, 6 * sizeof(float));
    if (inline_now())
        pc_hwc_flush();
}

void pc_hwc_photo_effect(const photo_effect_submission* submission,
    const void* state, const void* table)
{
    if (!pc_hw_active)
        return;
    int bytes = (int)(sizeof *submission + submission->state_bytes + submission->table_bytes);
    unsigned char* dst = record(C_PHOTO_EFFECT, bytes);
    memcpy(dst, submission, sizeof *submission);
    dst += sizeof *submission;
    if (submission->state_bytes)
        memcpy(dst, state, submission->state_bytes);
    if (submission->table_bytes)
        memcpy(dst + submission->state_bytes, table, submission->table_bytes);
    if (inline_now())
        pc_hwc_flush();
}

void pc_hwc_photo_effect_end(void)
{
    if (!pc_hw_active)
        return;
    record(C_PHOTO_EFFECT_END, 0);
    if (inline_now())
        pc_hwc_flush();
}

void pc_hwc_photo_placement(const int64_t* keys, int count, int64_t origin)
{
    if (!pc_hw_active)
        return;
    for (int first = 0; first < count;) {
        /* A command must fit in the regular command batch even for a large
         * coalesced range. Keep the original part index across chunks. */
        int n = count - first < 128 ? count - first : 128;
        int header[] = { n, first, count };
        unsigned char* dst = record(C_PHOTO_PLACEMENT, (int)(sizeof header + n * sizeof *keys));
        memcpy(dst, header, sizeof header);
        dst += sizeof header;
        for (int i = 0; i < n; ++i) {
            int64_t key = keys[first + i] - origin;
            memcpy(dst + i * sizeof key, &key, sizeof key);
        }
        first += n;
        if (inline_now())
            pc_hwc_flush();
    }
}

void pc_hwc_photo_placement_end(void)
{
    if (!pc_hw_active)
        return;
    record(C_PHOTO_PLACEMENT_END, 0);
    if (inline_now())
        pc_hwc_flush();
}
/* A frame ends without being presented (the hidden charge skip): the batch is closed as at a present, at the vsync the game is at. */
void pc_hwc_skip_present(void)
{
    unsigned vsync = pc_ph_vsync ? pc_ph_vsync() : pc_vsync_count();
    memcpy(record(C_SKIP_PRESENT, sizeof vsync), &vsync, sizeof vsync);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_set_depth(const int* depth3)
{
    memcpy(record(C_SET_DEPTH, 3 * sizeof(int)), depth3, 3 * sizeof(int));
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_set_packet(const void* packet)
{
    pc_hwc_mirror.poly_effect = pc_hwc_mirror.cur_effect;
    memcpy(record(C_SET_PACKET, sizeof packet), &packet, sizeof packet);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_set_flipped_uv(const int* xy6, const int* uv6)
{
    unsigned char* at = record(C_SET_FLIPPED_UV, 12 * sizeof(int));
    memcpy(at, xy6, 6 * sizeof(int));
    memcpy(at + 6 * sizeof(int), uv6, 6 * sizeof(int));
    if (inline_now())
        pc_hwc_flush();
}
typedef struct {
    uint64_t order;
    int x0, y0, x1, y1;
    unsigned code, tpage;
    int has_uv, uv[4];
} bounds_record;

void pc_hwc_set_bounds(int x0, int y0, int x1, int y1, unsigned code, unsigned tpage, const int* uv4, const pc_hwc_draw_area* area, uint64_t order)
{
    area_sync(area);
    bounds_record b = { .order = order, .x0 = x0, .y0 = y0, .x1 = x1, .y1 = y1,
        .code = code, .tpage = tpage, .has_uv = uv4 != NULL };
    if (uv4)
        memcpy(b.uv, uv4, sizeof b.uv);
    memcpy(record(C_SET_BOUNDS, sizeof b), &b, sizeof b);
    if (inline_now())
        pc_hwc_flush();
}

void pc_hwc_set_attr(const pc_hw_attr* attr, const pc_hwc_draw_area* area, int screen_w)
{
    area_sync(area);
    struct {
        pc_hw_attr attr;
        int x, w;
    } a = { *attr, area->offset[0], screen_w }; /* (the screen from the draw offset, in the frame's units) */
    pc_hwc_mirror.cur_effect = attr->effect;
    memcpy(record(C_SET_ATTR, sizeof a), &a, sizeof a);
    pc_hw_sphere_seg segment;
    if (attr->sphere && pc_sphere_segment(attr->sphere, &segment)) /* (a segment of the targeting sphere: its shape as this game frame has it, the game's variable is not the stream's to read) */
        memcpy(record(C_SPHERE, sizeof segment), &segment, sizeof segment);
    if (inline_now())
        pc_hwc_flush();
}
/* A restore lands at a vsync the game waits at, after building the frame it draws next: that frame's table, drawn after the restore, was begun
 * before it (its draw book came back with the state, the classic UI's records of it did not: draw_items.c pc_frame_restored). A frame begins
 * at pc_frame_begin (the field's) or after a drawn table (a loop that draws a table a frame without it); the first table begun after the
 * restore tells the renderer, which keeps the picture of before it until it draws from frames begun after it (gpu_hw.c pc_hw_restore_held).
 * 0: no restore pending; 1: restored, no frame begun since; 2: one begun, its table not yet drawn. */
static int restore_begun;
void pc_hwc_frame_begun(void)
{
    if (restore_begun == 1)
        restore_begun = 2;
}
/* An ordering table starts and ends (DrawOTag, a frame's items): the producer's side (the registrations, the suppress flag, the
 * bubbles' frame) now, and the renderer's as a record. */
void pc_hwc_begin_ot(void)
{
    render_frame_drawn(); /* (a game frame: the serial moves at this field's present) */
    pc_hwr_begin_ot();
    pc_hwc_sync_ui_draw_settings();
    if (restore_begun == 2) {
        restore_begun = 0;
        record(C_RESTORE_BEGUN, 0);
    }
    record(C_BEGIN_OT, 0);
}
void pc_hwc_end_ot(void)
{
    record(C_END_OT, 0);
    pc_hwc_frame_begun(); /* (what the game draws next is its next frame's) */
}
/* The game's vsync boundary (boot_sdk.c pc_vblank_wait), before a save state or a mark is taken there: gpu_hw.c pc_hw_vsync_boundary. */
void pc_hwc_vsync_boundary(void)
{
    record(C_VSYNC_BOUNDARY, 0);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_frame_background(pc_view_background background, const pc_hwc_draw_area* area)
{
    area_sync(area);
    int v = background;
    memcpy(record(C_FRAME_BACKGROUND, sizeof v), &v, sizeof v);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_native_marker(unsigned list, const pc_hwc_draw_area* area, pc_tex_window window, int mask_set)
{
    pc_hwr_marker(list, area->clip); /* (the coverage and stale marks the renderer's draw will make, assumed) */
    area_sync(area);
    struct {
        unsigned list;
        pc_tex_window window;
        int mask;
    } m = { list, window, mask_set };
    memcpy(record(C_NATIVE_MARKER, sizeof m), &m, sizeof m);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_native_translucent(unsigned list, int first, int count, const pc_hwc_draw_area* area, pc_tex_window window, int mask_set)
{
    pc_hwr_translucent(list);
    area_sync(area);
    struct {
        unsigned list;
        int first, count;
        pc_tex_window window;
        int mask;
    } m = { list, first, count, window, mask_set };
    memcpy(record(C_NATIVE_TRANSLUCENT, sizeof m), &m, sizeof m);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_ot_native_area(const pc_hwc_draw_area* area)
{
    area_sync(area);
    record(C_OT_NATIVE_AREA, 0);
    if (inline_now())
        pc_hwc_flush();
}

typedef struct {
    int x, y, w, h, u, v;
    unsigned color, code, tpage, clut;
    pc_tex_window window;
    int mask_set, mask_check;
    const void* command;
    int immediate;
    int marked, area[4]; /* the producer marked `area` stale (the renderer marks its own set when it applies the record) */
    int align;       /* what the printer said of its string's alignment (ui_text.h PC_TEXT_ALIGN_*), carried with the string below */
    int list;        /* ... and which list or text box it is of (PC_TEXT_LIST_*) */
    unsigned string; /* the printer's string and advance the packet belongs to, read where the walk is (the call table is the game's) */
    float advance;
} rect_record;
void pc_hwc_rect(int x, int y, int w, int h, int u, int v, unsigned color, unsigned code, unsigned tpage, unsigned clut,
    pc_tex_window window, const pc_hwc_draw_area* area, int mask_set, int mask_check)
{
    area_sync(area);
    if (code & 4 && &pc_vram_census_sample)
        pc_vram_census_sample(tpage, clut, u, v, u + w - 1, v + h - 1);
    rect_record r = { .x = x, .y = y, .w = w, .h = h, .u = u, .v = v, .color = color,
        .code = code, .tpage = tpage, .clut = clut, .window = window, .mask_set = mask_set,
        .mask_check = mask_check, .command = pc_gpu_command, .immediate = pc_gpu_immediate };
    {   /* what it draws is the target's alone: the area is stale in the game's VRAM (the decision a triangle of it would get) */
        pc_hw_tri_decision d;
        int place[2];
        area_place(area, place);
        const int uv[6] = { u, v, u + w, v, u, v + h };
        const int bounds[4] = { x + place[0], y + place[1], x + w + place[0], y + h + place[1] };
        pc_hw_triangle_decide(uv, code, tpage, area->clip, pc_hwc_mirror.is_2d, pc_hwc_mirror.poly_effect, 1, pc_hw_suppress, bounds, &d);
        r.marked = d.mark;
        memcpy(r.area, d.area, sizeof r.area);
        r.area[0] -= place[0], r.area[1] -= place[1]; /* (in the frame's units, as the rectangle) */
    }
    {
        pc_ui_text_piece_info call = { 0 };
        if (pc_ui_text_piece_call(pc_gpu_command, &call))
            r.string = call.string, r.advance = call.advance, r.align = call.align, r.list = call.list;
    }
    memcpy(record(C_RECT, sizeof r), &r, sizeof r);
    if (inline_now())
        pc_hwc_flush();
}
typedef struct {
    int x0, y0, x1, y1;
    unsigned ca, cb;
    int semi;
    unsigned tpage;
    int mask_set, marked, area[4];
    short delta[4];
} line_record;
void pc_hwc_line(int x0, int y0, int x1, int y1, unsigned ca, unsigned cb, int semi, unsigned tpage, const pc_hwc_draw_area* area,
    int mask_set, const short* delta)
{
    area_sync(area);
    line_record r = { .x0 = x0, .y0 = y0, .x1 = x1, .y1 = y1, .ca = ca, .cb = cb,
        .semi = semi, .tpage = tpage, .mask_set = mask_set };
    if (delta)
        memcpy(r.delta, delta, sizeof r.delta);
    if (pc_hw_active && !pc_hw_suppress) { /* (pc_hw_line draws it: its bounds are the target's alone) */
        int place[2];
        area_place(area, place);
        const int bounds[4] = { (x0 < x1 ? x0 : x1) + place[0], (y0 < y1 ? y0 : y1) + place[1], (x0 > x1 ? x0 : x1) + 1 + place[0],
            (y0 > y1 ? y0 : y1) + 1 + place[1] };
        pc_hw_drawn_area(area->clip, bounds, r.area);
        r.area[0] -= place[0], r.area[1] -= place[1]; /* (in the frame's units, as the line) */
        r.marked = 1;
    }
    memcpy(record(C_LINE, sizeof r), &r, sizeof r);
    if (inline_now())
        pc_hwc_flush();
}

typedef struct {
    int xy[6], uv[6], rgb[9];
    unsigned code, tpage, clut;
    pc_tex_window window;
    int mask_set, mask_check;
    pc_hw_tri_decision decision;
} triangle_record;
void pc_hwc_triangle_effect(const int* xy, const int* uv, const int* rgb, unsigned code, unsigned tpage, unsigned clut, pc_tex_window window,
    const pc_hwc_draw_area* area, int mask_set, int mask_check, const short delta[6])
{
    triangle_record t;
    if (code & 4 && &pc_vram_census_sample) {
        int u0 = uv[0], v0 = uv[1], u1 = uv[0], v1 = uv[1];
        for (int i = 1; i < 3; i++)
            u0 = uv[2 * i] < u0 ? uv[2 * i] : u0, u1 = uv[2 * i] > u1 ? uv[2 * i] : u1,
            v0 = uv[2 * i + 1] < v0 ? uv[2 * i + 1] : v0, v1 = uv[2 * i + 1] > v1 ? uv[2 * i + 1] : v1;
        pc_vram_census_sample(tpage, clut, u0, v0, u1, v1);
    }
    {
        int x0 = xy[0], y0 = xy[1], x1 = xy[0], y1 = xy[1];
        for (int i = 1; i < 3; i++)
            x0 = xy[2 * i] < x0 ? xy[2 * i] : x0, x1 = xy[2 * i] > x1 ? xy[2 * i] : x1,
            y0 = xy[2 * i + 1] < y0 ? xy[2 * i + 1] : y0, y1 = xy[2 * i + 1] > y1 ? xy[2 * i + 1] : y1;
        int place[2];
        area_place(area, place);
        const int bounds[4] = { x0 + place[0], y0 + place[1], x1 + 1 + place[0], y1 + 1 + place[1] };
        pc_hw_triangle_decide(uv, code, tpage, area->clip, pc_hwc_mirror.is_2d, pc_hwc_mirror.poly_effect, 1, pc_hw_suppress, bounds, &t.decision);
        t.decision.area[0] -= place[0], t.decision.area[1] -= place[1]; /* (in the frame's units, as the triangle) */
    }
    if (t.decision.action != PC_HW_TRI_IGNORE) {
        memcpy(t.xy, xy, sizeof t.xy), memcpy(t.uv, uv, sizeof t.uv), memcpy(t.rgb, rgb, sizeof t.rgb);
        t.code = code, t.tpage = tpage, t.clut = clut, t.window = window;
        t.mask_set = mask_set, t.mask_check = mask_check;
        area_sync(area);
        if (delta && (delta[0] || delta[1] || delta[2] || delta[3] || delta[4] || delta[5]))
            memcpy(record(C_SCREEN_EFFECT, 6 * sizeof(short)), delta, 6 * sizeof(short));
        memcpy(record(C_TRIANGLE, sizeof t), &t, sizeof t);
        if (inline_now())
            pc_hwc_flush();
    }
}

/* The game's writes into the texture memory, as they are made (game thread): the readers on the game side that keep
 * something read from it (room_flames.c: the flames' bright centres) look again at those that cover what they read. */
extern void pc_room_flames_texture_written(int x0, int y0, int x1, int y1, int from_x, int from_y) __attribute__((weak));
static void texture_written(int x0, int y0, int x1, int y1, int from_x, int from_y)
{
    if (pc_room_flames_texture_written)
        pc_room_flames_texture_written(x0, y0, x1, y1, from_x, from_y);
}
/* After a write into the space is recorded: the actors' twins whose place it reached are copied again from it, their records right after it (boot_sdk.c;
 * `moved` 0 an upload, 1 a copy or a fill). */
extern void pc_image_twins_space_written(int x0, int y0, int x1, int y1, int moved) __attribute__((weak));
extern void pc_image_twins_stale(void) __attribute__((weak));
static void texture_wrote(int x0, int y0, int x1, int y1, int moved)
{
    if (pc_image_twins_space_written)
        pc_image_twins_space_written(x0, y0, x1, y1, moved);
}
typedef struct {
    pc_ui_text_piece_info info;
    unsigned rgb, code;
    pc_tex_window window;
    int mask_set, mask_check;
    const void* command;
    int immediate;
} text_piece_record;
static int text_emitting; /* the producer's knowledge: a piece's triangles are being drawn */
int pc_hwc_text_quad(const float* xy, const int* uv, const int* rgb, unsigned code, unsigned tpage, unsigned clut, pc_tex_window window,
    const pc_hwc_draw_area* area, int mask_set, int mask_check)
{
    text_piece_record q;
    if (!pc_hw_text_quad_decide(text_emitting, xy, uv, code, tpage, clut, area->local, &q.info)) /* (its place and area in the frame's units) */
        return 0;
    pc_ui_text_piece_call(pc_gpu_command, &q.info);
    q.rgb = (unsigned)(rgb[0] | rgb[1] << 8 | rgb[2] << 16), q.code = code, q.window = window;
    q.mask_set = mask_set, q.mask_check = mask_check, q.command = pc_gpu_command, q.immediate = pc_gpu_immediate;
    memcpy(record(C_TEXT_PIECE, sizeof q), &q, sizeof q);
    text_emitting = 1;
    if (inline_now())
        pc_hwc_flush();
    return 1;
}
void pc_hwc_text_piece_done(void)
{
    text_emitting = 0;
    record(C_TEXT_PIECE_DONE, 0);
    if (inline_now())
        pc_hwc_flush();
}

/* The stream digest\'s events (boot_runtime.c): records, in order with everything else, applied by the renderer. */
typedef struct {
    int op, n;
    unsigned tag;
    int v[32]; /* (a record has up to 16 values, the vertices digest note; a deferred note, 12) */
} stream_record_t;
void pc_hwc_stream(int op, unsigned tag, const int* v, int n)
{
    stream_record_t q = { op, n > 32 ? 32 : n, tag, { 0 } };
    if (v && q.n > 0)
        memcpy(q.v, v, (size_t)q.n * sizeof *v);
    memcpy(record(C_STREAM, sizeof q), &q, sizeof q);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_stream_words(const uint32_t* p, unsigned n)
{
    unsigned char* at = record(C_STREAM_WORDS, (int)(sizeof n + n * sizeof *p));
    memcpy(at, &n, sizeof n);
    memcpy(at + sizeof n, p, n * sizeof *p);
    if (inline_now())
        pc_hwc_flush();
}
typedef struct {
    unsigned tpage, clut;
    pc_tex_window window;
    int u0, v0, u1, v1;
} texture_sample_record;
void pc_hwc_texture_sample(unsigned tpage, unsigned clut, pc_tex_window window, int u0, int v0, int u1, int v1, const pc_hwc_draw_area* area)
{
    area_sync(area);
    /* A record, not a round trip: the renderer takes the sampled rows of a drawn area as own copies (pc_hw_sample_texture), on the GPU, and
     * nothing reaches the game's memory. */
    texture_sample_record q = { tpage, clut, window, u0, v0, u1, v1 };
    memcpy(record(C_TEXTURE_SAMPLE, sizeof q), &q, sizeof q);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_drain(void)
{
    pc_rq rq = { .kind = PC_RQ_DRAIN };
    pc_renderer_rq(&rq);
}
void pc_hwc_resync(void) { pc_hwc_resync_texmem(NULL); }
/* The same from a given texture memory (1024 x 512 halfwords, valid until it returns): the image a state file's chunk gave, which the renderer's store is
 * rebuilt from as its cells; NULL: the renderer's own texture memory stays and the target is made from it. */
extern void pc_frame_restored(void) __attribute__((weak)); /* draw_items.c */
void pc_hwc_resync_texmem(const uint16_t* image)
{
    if (pc_frame_restored)
        pc_frame_restored(); /* (a save state put back: the classic UI's records of the frame before are another time's) */
    restore_begun = 1;
    pc_frames_sync(); /* (the restored frames in use, before the renderer makes the target from the texture memory) */
    area_sent.frame = -2; /* (and the restored drawing area, at the next draw) */
    pc_rq rq = { .kind = PC_RQ_RESYNC, .in = image, .in_bytes = 1024 * 512 * sizeof(uint16_t) };
    pc_renderer_rq(&rq);
    texture_written(0, 0, 1023, 511, -1, -1); /* (all of it: a state's) */
    if (pc_image_twins_stale) /* (a save state, a rewind or an engine reload: every actor's twin is brought up to date before its next draw) */
        pc_image_twins_stale();
}
int pc_hwc_texmem_read(int x, int y, int w, int h, uint16_t* out)
{
    pc_rq rq = { .kind = PC_RQ_TEXMEM_READ, .arg = { x, y, w, h }, .out = out, .out_bytes = (size_t)w * (size_t)h * sizeof *out };
    return pc_renderer_rq(&rq);
}
void pc_hwc_renderer_stats(pc_renderer_stats* out)
{
    pc_rq rq = { .kind = PC_RQ_STATS, .out = out, .out_bytes = sizeof *out };
    pc_renderer_rq(&rq);
}
/* The renderer's texture memory as the provider holds it (1024 x 512 halfwords into `out`): 1 when it was there to read, 0 with no renderer (the caller's array is the owner then). */
int pc_hwc_texmem_view(uint16_t* out)
{
    pc_rq rq = { .kind = PC_RQ_TEXMEM_VIEW, .out = out, .out_bytes = 1024 * 512 * sizeof(uint16_t) };
    return pc_renderer_rq(&rq);
}
/* The game's read of the drawn frame (StoreImage of a rectangle the renderer drew in): the target's pixels of exactly this rectangle as a capture reads them, packed to
 * halfwords into `out` (w * h, rows tight), and nowhere else: the renderer has every record before it applied first. The renderer's texture memory takes the pixels
 * too, as a read-back's (the caller notes the cells). 0 when there was nothing to read (no target: the null renderer). */
int pc_hwc_frame_read(int x, int y, int w, int h, uint16_t* out)
{
    pc_rq_readback reply;
    memset(&reply, 0, sizeof reply);
    pc_rq rq = { .kind = PC_RQ_CAPTURE, .arg = { x, y, w, h, PC_CAPTURE_GAME_FRAME }, .out = &reply, .out_bytes = sizeof reply };
    pc_renderer_rq(&rq);
    int ok = reply.count == 1 && reply.rect[0].x == x && reply.rect[0].y == y && reply.rect[0].w == w && reply.rect[0].h == h && reply.rect[0].pixels;
    if (ok)
        memcpy(out, reply.rect[0].pixels, (size_t)w * (size_t)h * sizeof *out);
    pc_rq_readback_free(&reply);
    return ok;
}
/* The display rectangle as a capture reads it (a screenshot, a checkpoint), in `reply` (the caller frees it: pc_rq_readback_free) and nowhere else: neither the game's
 * VRAM nor the renderer's texture memory takes it, so looking at the game does not change it. The renderer has every record before it applied first. */
void pc_hwc_capture_view(pc_rq_readback* reply, int x, int y, int w, int h)
{
    memset(reply, 0, sizeof *reply);
    pc_rq rq = { .kind = PC_RQ_CAPTURE, .arg = { x, y, w, h, PC_CAPTURE_DISPLAY }, .out = reply, .out_bytes = sizeof *reply };
    pc_renderer_rq(&rq);
}
/* ---- the emissive matcher's inputs (hw_cmd.h) ---- */
/* The instance keys already noted, as emissive.cpp keys them (a mesh and, with a texture override, its page and CLUT): the
 * producer sends a note once, as the matcher counts it once. An open-addressing table, rebuilt when a mesh goes. */
static uint64_t* noted;
static size_t noted_cap, noted_count;
static int noted_find(uint64_t ik, size_t* at)
{
    size_t i = (size_t)(ik * 0x9e3779b97f4a7c15ull >> 40) & (noted_cap - 1);
    while (noted[i]) {
        if (noted[i] == ik + 1)
            return *at = i, 1;
        i = (i + 1) & (noted_cap - 1);
    }
    return *at = i, 0;
}
static void noted_add(uint64_t ik)
{
    if ((noted_count + 1) * 2 > noted_cap) {
        uint64_t* old = noted;
        size_t old_cap = noted_cap;
        noted_cap = noted_cap ? noted_cap * 2 : 4096;
        noted = calloc(noted_cap, sizeof *noted);
        noted_count = 0;
        for (size_t i = 0; i < old_cap; i++)
            if (old[i])
                noted_add(old[i] - 1);
        free(old);
    }
    size_t at;
    if (!noted_find(ik, &at))
        noted[at] = ik + 1, ++noted_count;
}
typedef struct {
    uint32_t mesh;
    int count, override;
    unsigned tpage, clut;
    void* polygons; /* a copy, freed when applied */
} emissive_note_record;
void pc_hwc_emissive_note(uint32_t mesh, const void* polygons, int count, int override, unsigned tpage, unsigned clut)
{
    if (!mesh || !polygons || count <= 0)
        return;
    int texture = (override & RENDER_OVERRIDE_TEXTURE) != 0;
    uint64_t ik = (uint64_t)mesh << 32 | (texture ? ((uint64_t)(tpage & 0xffff) << 16 | (clut & 0xffff)) : 0xffffffffu);
    size_t at;
    if (noted_cap && noted_find(ik, &at))
        return;
    noted_add(ik);
    emissive_note_record q = { mesh, count, override, tpage, clut, malloc((size_t)count * sizeof(render_polygon)) };
    if (!q.polygons)
        return;
    memcpy(q.polygons, polygons, (size_t)count * sizeof(render_polygon));
    memcpy(record(C_EMISSIVE_NOTE, sizeof q), &q, sizeof q);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_emissive_mesh_gone(uint32_t mesh)
{
    if (noted_count) { /* forget the mesh's keys: rebuild without them */
        uint64_t* old = noted;
        size_t old_cap = noted_cap;
        noted = calloc(noted_cap, sizeof *noted);
        noted_count = 0;
        for (size_t i = 0; i < old_cap; i++)
            if (old[i] && (uint32_t)((old[i] - 1) >> 32) != mesh)
                noted_add(old[i] - 1);
        free(old);
    }
    memcpy(record(C_EMISSIVE_GONE, sizeof mesh), &mesh, sizeof mesh);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_emissive_room_mesh(uint32_t mesh, unsigned offset, unsigned tris, unsigned quads)
{
    unsigned v[4] = { mesh, offset, tris, quads };
    memcpy(record(C_EMISSIVE_ROOM_MESH, sizeof v), v, sizeof v);
    if (inline_now())
        pc_hwc_flush();
}
/* The room the frame is drawn in: sent when it changes, and with every ordering table's start. */
void pc_hwc_frame_room(void)
{
    static int last[3] = { -2, 0, 0 };
    struct pc_dev_state s;
    memset(&s, 0, sizeof s);
    if (pc_dev_state)
        pc_dev_state(&s);
    int v[3] = { s.valid != 0, s.valid ? s.zone : -1, s.valid ? s.room : -1 };
    if (!memcmp(v, last, sizeof v))
        return;
    memcpy(last, v, sizeof v);
    memcpy(record(C_FRAME_ROOM, sizeof v), v, sizeof v);
    if (inline_now())
        pc_hwc_flush();
}

/* ---- VRAM events with their payload (hw_cmd.h) ---- */
/* The rectangle the event leaves in the texture memory (rows in order), taken into the pool (or a block of its own) the way a raster post's
 * pixels are: from the event's own pixels (an upload's rows, a fill's colour); the diagnostic fill (the undrawn debug's, which changes the target alone)
 * carries none. */
typedef struct {
    size_t offset;
    uint16_t* block;
} vram_pixels;
static unsigned char* vram_reserve(int kind, size_t record_bytes, size_t pixels)
{
    if (pixels > POOL_PIXELS - current->pool_used)
        hwc_post(); /* the pool is empty in the next batch */
    return record(kind, (int)record_bytes); /* (may hand the batch over: before the pool is used) */
}
static void vram_take(vram_pixels* p, int x, int y, int w, int h, const uint16_t* rows, int colour)
{
    size_t total = (size_t)w * (size_t)h;
    uint16_t* at;
    p->block = NULL, p->offset = 0;
    if (!rows && colour < 0) { /* the diagnostic fill (the undrawn debug's): the target alone, the texture memory is left as it is */
        p->offset = (size_t)-1;
        return;
    }
    if (total <= POOL_PIXELS - current->pool_used) {
        p->offset = current->pool_used;
        at = current->pool + current->pool_used;
        current->pool_used += total;
    } else
        at = p->block = malloc(total * sizeof *at);
    if (rows) { /* an upload: its rows, w apart */
        memcpy(at, rows, total * sizeof *at);
        return;
    }
    if (colour >= 0) { /* a fill: one colour */
        for (size_t i = 0; i < total; i++)
            at[i] = (uint16_t)colour;
        return;
    }
}
static const uint16_t* vram_pixels_of(const batch* b, const vram_pixels* p) { return p->block ? p->block : p->offset == (size_t)-1 ? NULL : b->pool + p->offset; }
typedef struct {
    vram_pixels p;
    uint64_t order;
    int x, y, w, h;
    uint8_t r, g, b;
    int8_t frame; /* the frame it fills, decided by the producer (-1: texture space) */
} vram_fill_record;
typedef struct {
    vram_pixels p;
    uint64_t order;
    int x, y, w, h;
    pc_upload_role role;
} vram_upload_record;
typedef struct {
    uint64_t order;
    int sx, sy, dx, dy, w, h, mask_set, mask_check;
} vram_copy_record;
/* A host image's record (pc_hwc_image_*): `make` 1 makes it (iw x ih at `depth`), -1 gives it up, 0 writes the rectangle's words, 2 copies the
 * rectangle from the space at (iw, ih). */
typedef struct {
    vram_pixels p;
    unsigned id;
    int make, iw, ih, depth, x, y, w, h;
} image_record;
static void vram_fill_event(int x, int y, int w, int h, int r, int g, int b, int colour, int frame)
{
    if (!(pc_hw_active || pc_hw_store) || w <= 0 || h <= 0)
        return;
    vram_fill_record q = { .order = pc_hwc_next_2d_order(), .x = x, .y = y,
        .w = w, .h = h, .r = (uint8_t)r, .g = (uint8_t)g, .b = (uint8_t)b, .frame = (int8_t)frame };
    if (colour >= 0)
        texture_written(x, y, x + w - 1, y + h - 1, -1, -1);
    unsigned char* slot = vram_reserve(C_VRAM_FILL, sizeof q, (size_t)w * (size_t)h);
    vram_take(&q.p, x, y, w, h, NULL, colour);
    memcpy(slot, &q, sizeof q);
    if (colour >= 0)
        texture_wrote(x, y, x + w - 1, y + h - 1, 1);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_vram_fill(int x, int y, int w, int h, int r, int g, int b, int frame) { vram_fill_event(x, y, w, h, r, g, b, -1, frame); }
void pc_hwc_vram_filled(int x, int y, int w, int h, int r, int g, int b, unsigned colour, int frame) { vram_fill_event(x, y, w, h, r, g, b, (int)(colour & 0xffff), frame); }
void pc_hwc_vram_upload(int x, int y, int w, int h, const uint16_t* pixels, pc_upload_role role)
{
    if (!(pc_hw_active || pc_hw_store) || w <= 0 || h <= 0)
        return;
    vram_upload_record q = { .order = pc_hwc_next_2d_order(), .x = x, .y = y, .w = w, .h = h, .role = role };
    texture_written(x, y, x + w - 1, y + h - 1, -1, -1);
    unsigned char* slot = vram_reserve(C_VRAM_UPLOAD, sizeof q, (size_t)w * (size_t)h);
    vram_take(&q.p, x, y, w, h, pixels, -1);
    memcpy(slot, &q, sizeof q);
    texture_wrote(x, y, x + w - 1, y + h - 1, 0);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_palette_set(int slot, int first, int count, const uint16_t* colours, pc_upload_role role)
{
    if (!(pc_hw_active || pc_hw_store) || count <= 0)
        return;
    vram_upload_record q = { .order = pc_hwc_next_2d_order(), .x = first, .y = slot, .w = count, .h = 1, .role = role }; /* (an upload's record: x the first colour, y the slot) */
    texture_written(PC_TEX_PALETTE_X + first, PC_TEX_PALETTE_Y + slot, PC_TEX_PALETTE_X + first + count - 1, PC_TEX_PALETTE_Y + slot, -1, -1);
    unsigned char* at = vram_reserve(C_PALETTE_SET, sizeof q, (size_t)count);
    vram_take(&q.p, first, slot, count, 1, colours, -1);
    memcpy(at, &q, sizeof q);
    if (inline_now())
        pc_hwc_flush();
}
static void image_event(image_record q, const uint16_t* words)
{
    if (!(pc_hw_active || pc_hw_store))
        return;
    size_t n = words ? (size_t)q.w * (size_t)q.h : 0;
    unsigned char* slot = vram_reserve(C_IMAGE, sizeof q, n);
    if (words)
        vram_take(&q.p, 0, 0, q.w, q.h, words, -1);
    else
        q.p.block = NULL, q.p.offset = (size_t)-1;
    memcpy(slot, &q, sizeof q);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_palette_released(int x, int y, int w)
{
    if (!(pc_hw_active || pc_hw_store) || w <= 0)
        return;
    vram_upload_record q = { .x = x, .y = y, .w = w, .h = 1 }; /* (no words: the columns given up) */
    q.p.block = NULL, q.p.offset = (size_t)-1;
    memcpy(vram_reserve(C_PALETTE_RELEASED, sizeof q, 0), &q, sizeof q);
    if (inline_now())
        pc_hwc_flush();
}
void pc_hwc_image_set(unsigned id, int w, int h, int depth) { image_event((image_record) { .id = id, .make = 1, .iw = w, .ih = h, .depth = depth }, NULL); }
void pc_hwc_image_drop(unsigned id) { image_event((image_record) { .id = id, .make = -1 }, NULL); }
void pc_hwc_image_from_space(unsigned id, int sx, int sy, int x, int y, int w, int h)
{
    if (w > 0 && h > 0)
        image_event((image_record) { .id = id, .make = 2, .iw = sx, .ih = sy, .x = x, .y = y, .w = w, .h = h }, NULL);
}
void pc_hwc_image_write(unsigned id, int x, int y, int w, int h, const uint16_t* words)
{
    if (w > 0 && h > 0 && words)
        image_event((image_record) { .id = id, .x = x, .y = y, .w = w, .h = h }, words);
}
int pc_hwc_image_read(unsigned id, int x, int y, int w, int h, uint16_t* out)
{
    if (w <= 0 || h <= 0)
        return 0;
    pc_rq rq = { .kind = PC_RQ_IMAGE_READ, .arg = { (int)id, x, y, w, h }, .out = out, .out_bytes = (size_t)w * (size_t)h * sizeof *out };
    return pc_renderer_rq(&rq);
}
void pc_hwc_vram_copy(int sx, int sy, int dx, int dy, int w, int h, int mask_set, int mask_check)
{
    if (!(pc_hw_active || pc_hw_store) || w <= 0 || h <= 0)
        return;
    vram_copy_record q = { pc_hwc_next_2d_order(), sx, sy, dx, dy, w, h, mask_set, mask_check };
    texture_written(dx, dy, dx + w - 1, dy + h - 1, sx, sy);
    memcpy(record(C_VRAM_COPY, (int)sizeof q), &q, sizeof q);
    texture_wrote(dx, dy, dx + w - 1, dy + h - 1, 1);
    if (inline_now())
        pc_hwc_flush();
}

/* Apply the records in order. The pending count is cleared first: the hooks called here begin with PC_HWC_SYNC and must find
 * nothing to apply. */
/* The renderer's side of the drawing area (C_DRAW_AREA): where it lies and where its draw offset is, in the target's units, as the renderer
 * mapped them (gpu_hw.c pc_hw_draw_area); the draws applied after it are drawn there. */
static int draw_clip[4] = { 0, 0, 1024, 512 }, draw_origin[2];
/* Where the area's frame lies (x, y): the draws' positions come in the frame's units, and the renderer's hooks take them where they lie. */
static int draw_place[2];
static void apply_batch(batch* b)
{
    int end = b->pending, at = 0;
    while (at < end) {
        const unsigned char* r = b->buffer + at;
        int type = r[0];
        ++r;
        switch (type) {
        case C_SET_2D: {
            int v;
            memcpy(&v, r, sizeof v);
            pc_hw_set_2d(v);
            at += 1 + (int)sizeof v;
            break;
        }
        case C_SET_NARROWED:
            if (pc_hw_set_narrowed)
                pc_hw_set_narrowed();
            at += 1;
            break;
        case C_SCREEN_EFFECT: {
            short delta[6];
            memcpy(delta, r, sizeof delta);
            pc_hw_screen_effect_delta(delta);
            at += 1 + (int)sizeof delta;
            break;
        }
        case C_SET_PRECISE: {
            float v[6];
            memcpy(v, r, sizeof v);
            for (int k = 0; k < 6; k++)
                v[k] += (float)draw_place[k & 1];
            pc_hw_set_precise(v);
            at += 1 + (int)sizeof v;
            break;
        }
        case C_SET_DEPTH: {
            int v[3];
            memcpy(v, r, sizeof v);
            pc_hw_set_depth(v);
            at += 1 + (int)sizeof v;
            break;
        }
        case C_SET_PACKET: {
            const void* v;
            memcpy(&v, r, sizeof v);
            pc_hw_set_packet(v);
            at += 1 + (int)sizeof v;
            break;
        }
        case C_SET_FLIPPED_UV: {
            int v[12];
            memcpy(v, r, sizeof v);
            for (int k = 0; k < 6; k++)
                v[k] += draw_place[k & 1];
            pc_hw_set_flipped_uv(v, v + 6);
            at += 1 + (int)sizeof v;
            break;
        }
        case C_SET_BOUNDS: {
            bounds_record b;
            memcpy(&b, r, sizeof b);
            pc_hw_set_bounds(b.x0 + draw_place[0], b.y0 + draw_place[1], b.x1 + draw_place[0], b.y1 + draw_place[1], b.code, b.tpage, b.has_uv ? b.uv : NULL, draw_clip, b.order);
            at += 1 + (int)sizeof b;
            break;
        }
        case C_FRAME_MENU_MODEL: {
            int on;
            memcpy(&on, r, sizeof on);
            pc_hw_frame_menu_model(on);
            at += 1 + (int)sizeof on;
            break;
        }
        case C_STREAM: {
            stream_record_t q;
            memcpy(&q, r, sizeof q);
            pc_stream_apply(q.op, q.tag, q.v, q.n);
            at += 1 + (int)sizeof q;
            break;
        }
        case C_UI_POSITION: {
            uint64_t order;
            memcpy(&order, r, sizeof order);
            pc_hw_ui_position(order);
            at += 1 + (int)sizeof order;
            break;
        }
        case C_FRAME_UI: {
            int count;
            memcpy(&count, r, sizeof count);
            static pc_ui_record ui[PC_UI_RECORDS];
            size_t bytes = (size_t)count * sizeof *ui;
            memcpy(ui, r + sizeof count, bytes);
            pc_hw_frame_ui(ui, count);
            at += 1 + (int)(sizeof count + bytes);
            break;
        }
        case C_UI_SHAPES: {
            int start, count;
            memcpy(&start, r, sizeof start);
            memcpy(&count, r + sizeof start, sizeof count);
            static pc_ui_shape shapes[PC_UI_SHAPES_MAX];
            size_t bytes = (size_t)count * sizeof *shapes;
            memcpy(shapes, r + 2 * sizeof count, bytes);
            pc_hw_frame_shapes(shapes, count, start);
            at += 1 + (int)(2 * sizeof count + bytes);
            break;
        }
        case C_STREAM_WORDS: {
            unsigned n;
            memcpy(&n, r, sizeof n);
            uint32_t words[256];
            memcpy(words, r + sizeof n, n * sizeof *words);
            pc_stream_apply_words(words, n);
            at += 1 + (int)(sizeof n + n * sizeof *words);
            break;
        }
        case C_TEXTURE_SAMPLE: {
            texture_sample_record q;
            memcpy(&q, r, sizeof q);
            pc_hw_sample_texture(q.tpage, q.clut, q.window, q.u0, q.v0, q.u1, q.v1, draw_clip);
            at += 1 + (int)sizeof q;
            break;
        }
        case C_SET_SUPPRESS: {
            int v;
            memcpy(&v, r, sizeof v);
            pc_hw_set_suppress(v);
            at += 1 + (int)sizeof v;
            break;
        }
        case C_PHOTO_EFFECT: {
            photo_effect_submission submission;
            memcpy(&submission, r, sizeof submission);
            pc_hw_photo_effect_now(&submission, r + sizeof submission);
            at += 1 + (int)(sizeof submission + submission.state_bytes + submission.table_bytes);
            break;
        }
        case C_PHOTO_EFFECT_END:
            pc_hw_photo_effect_end_now();
            ++at;
            break;
        case C_PHOTO_PLACEMENT: {
            int header[3];
            memcpy(header, r, sizeof header);
            pc_hw_photo_placement_now(r + sizeof header, header[0], header[1], header[2]);
            at += 1 + (int)(sizeof header + header[0] * sizeof(int64_t));
            break;
        }
        case C_PHOTO_PLACEMENT_END:
            pc_hw_photo_placement_end_now();
            ++at;
            break;
        case C_SKIP_PRESENT: {
            unsigned v;
            memcpy(&v, r, sizeof v);
            pc_hw_skip_present_now(v);
            at += 1 + (int)sizeof v;
            break;
        }
        case C_UI_DRAW_SETTINGS: {
            pc_ui_draw_settings settings;
            memcpy(&settings, r, sizeof settings);
            pc_hw_set_ui_draw_settings(&settings);
            at += 1 + (int)sizeof settings;
            break;
        }
        case C_SET_SETTINGS: {
            draw_settings_record v;
            memcpy(&v, r, sizeof v);
            pc_hw_set_settings(v.draw);
            native_renderer = v.native;
            camera_renderer = v.camera;
            at += 1 + (int)sizeof v;
            break;
        }
        case C_SET_VIEW: {
            int narrowing;
            memcpy(&narrowing, r, sizeof narrowing);
            pc_hw_set_view(narrowing);
            at += 1 + (int)sizeof narrowing;
            break;
        }
        case C_SET_ATTR: {
            struct {
                pc_hw_attr attr;
                int x, w;
            } a;
            memcpy(&a, r, sizeof a);
            pc_hw_set_attr(&a.attr, a.x + draw_place[0], a.w);
            at += 1 + (int)sizeof a;
            break;
        }
        case C_SPHERE: {
            pc_hw_sphere_seg segment;
            memcpy(&segment, r, sizeof segment);
            pc_hw_set_sphere(&segment);
            at += 1 + (int)sizeof segment;
            break;
        }
        case C_NATIVE_MARKER: {
            struct {
                unsigned list;
                pc_tex_window window;
                int mask;
            } m;
            memcpy(&m, r, sizeof m);
            if (pc_hw_native_marker)
                pc_hw_native_marker(m.list, draw_origin[0], draw_origin[1], draw_clip, m.window, m.mask);
            at += 1 + (int)sizeof m;
            break;
        }
        case C_NATIVE_TRANSLUCENT: {
            struct {
                unsigned list;
                int first, count;
                pc_tex_window window;
                int mask;
            } m;
            memcpy(&m, r, sizeof m);
            if (pc_hw_native_translucent)
                pc_hw_native_translucent(m.list, m.first, m.count, draw_origin[0], draw_origin[1], draw_clip, m.window, m.mask);
            at += 1 + (int)sizeof m;
            break;
        }
        case C_OT_NATIVE_AREA:
            if (pc_hw_ot_native_area)
                pc_hw_ot_native_area(draw_clip);
            at += 1;
            break;
        case C_RECT: {
            rect_record q;
            memcpy(&q, r, sizeof q);
            const void* was = pc_gpu_command; /* the hook reads the packet it draws from here */
            pc_gpu_command = q.command;
            int was_immediate = pc_gpu_immediate;
            pc_gpu_immediate = q.immediate;
            pc_hw_set_call(q.string, q.advance, q.align, q.list);
            q.x += draw_place[0], q.y += draw_place[1], q.area[0] += draw_place[0], q.area[1] += draw_place[1];
            if (q.marked)
                pc_hw_mark_drawn(q.area);
            pc_hw_rect(q.x, q.y, q.w, q.h, q.u, q.v, q.color, q.code, q.tpage, q.clut, q.window, draw_clip, q.mask_set, q.mask_check);
            pc_hw_set_call(0, -1.0f, 0, 0);
            pc_gpu_immediate = was_immediate;
            pc_gpu_command = was;
            at += 1 + (int)sizeof q;
            break;
        }
        case C_LINE: {
            line_record q;
            memcpy(&q, r, sizeof q);
            q.x0 += draw_place[0], q.y0 += draw_place[1], q.x1 += draw_place[0], q.y1 += draw_place[1];
            q.area[0] += draw_place[0], q.area[1] += draw_place[1];
            if (q.marked)
                pc_hw_mark_drawn(q.area);
            pc_hw_screen_line_delta(q.delta);
            pc_hw_line(q.x0, q.y0, q.x1, q.y1, q.ca, q.cb, q.semi, q.tpage, draw_clip, q.mask_set);
            at += 1 + (int)sizeof q;
            break;
        }
        case C_TRIANGLE: {
            triangle_record t;
            memcpy(&t, r, sizeof t);
            for (int k = 0; k < 6; k++)
                t.xy[k] += draw_place[k & 1];
            t.decision.area[0] += draw_place[0], t.decision.area[1] += draw_place[1];
            pc_hw_triangle_apply(t.xy, t.uv, t.rgb, t.code, t.tpage, t.clut, t.window, draw_clip, t.mask_set, t.mask_check,
                &t.decision);
            at += 1 + (int)sizeof t;
            break;
        }
        case C_TEXT_PIECE: {
            text_piece_record q;
            memcpy(&q, r, sizeof q);
            q.info.x += (float)draw_place[0], q.info.y += (float)draw_place[1];
            q.info.clip[0] += draw_place[0], q.info.clip[1] += draw_place[1];
            int was_immediate = pc_gpu_immediate;
            pc_gpu_immediate = q.immediate;
            pc_hw_text_piece_apply(&q.info, q.rgb, q.code, q.window, q.mask_set, q.mask_check, q.command);
            pc_gpu_immediate = was_immediate;
            at += 1 + (int)sizeof q;
            break;
        }
        case C_TEXT_PIECE_DONE:
            pc_hw_text_piece_end();
            at += 1;
            break;
        case C_EMISSIVE_NOTE: {
            emissive_note_record q;
            memcpy(&q, r, sizeof q);
            pc_emissive_note_instance(q.mesh, q.polygons, q.count, q.override, q.tpage, q.clut);
            free(q.polygons);
            at += 1 + (int)sizeof q;
            break;
        }
        case C_EMISSIVE_GONE: {
            uint32_t mesh;
            memcpy(&mesh, r, sizeof mesh);
            pc_emissive_mesh_gone(mesh);
            at += 1 + (int)sizeof mesh;
            break;
        }
        case C_EMISSIVE_ROOM_MESH: {
            unsigned v[4];
            memcpy(v, r, sizeof v);
            pc_emissive_room_mesh(v[0], v[1], v[2], v[3]);
            at += 1 + (int)sizeof v;
            break;
        }
        case C_FRAME_ROOM: {
            int v[3];
            memcpy(v, r, sizeof v);
            pc_emissive_frame_room(v[0], v[1], v[2]);
            at += 1 + (int)sizeof v;
            break;
        }
        case C_RESTORE_BEGUN:
            pc_hw_restore_begun();
            at += 1;
            break;
        case C_BEGIN_OT:
            pc_hw_begin_ot();
            at += 1;
            break;
        case C_END_OT:
            pc_hw_end_ot();
            at += 1;
            break;
        case C_VSYNC_BOUNDARY:
            pc_hw_vsync_boundary();
            at += 1;
            break;
        case C_FRAMES: {
            pc_frames_state state;
            memcpy(&state, r, sizeof state);
            pc_hw_frames(&state);
            at += 1 + (int)sizeof state;
            break;
        }
        case C_FRAME_BACKGROUND: {
            int v;
            memcpy(&v, r, sizeof v);
            pc_hw_frame_background((pc_view_background)v, draw_clip);
            at += 1 + (int)sizeof v;
            break;
        }
        case C_DRAW_AREA: {
            struct {
                int frame, local[4], offset[2];
            } a;
            memcpy(&a, r, sizeof a);
            pc_hw_draw_area(a.frame, a.local, a.offset, draw_clip, draw_origin);
            draw_place[0] = draw_clip[0] - a.local[0], draw_place[1] = draw_clip[1] - a.local[1];
            at += 1 + (int)sizeof a;
            break;
        }
        case C_VRAM_FILL: {
            vram_fill_record q;
            memcpy(&q, r, sizeof q);
            pc_hw_fill(q.x, q.y, q.w, q.h, q.r, q.g, q.b, q.frame, vram_pixels_of(b, &q.p), q.order);
            free(q.p.block);
            at += 1 + (int)sizeof q;
            break;
        }
        case C_VRAM_UPLOAD: {
            vram_upload_record q;
            memcpy(&q, r, sizeof q);
            pc_hw_upload(q.x, q.y, q.w, q.h, vram_pixels_of(b, &q.p), q.role, q.order);
            free(q.p.block);
            at += 1 + (int)sizeof q;
            break;
        }
        case C_PALETTE_SET: {
            vram_upload_record q;
            memcpy(&q, r, sizeof q);
            pc_hw_palette_set(q.y, q.x, q.w, vram_pixels_of(b, &q.p), q.role, q.order);
            free(q.p.block);
            at += 1 + (int)sizeof q;
            break;
        }
        case C_PALETTE_RELEASED: {
            vram_upload_record q;
            memcpy(&q, r, sizeof q);
            pc_hw_palette_released(q.x, q.y, q.w);
            at += 1 + (int)sizeof q;
            break;
        }
        case C_IMAGE: {
            image_record q;
            memcpy(&q, r, sizeof q);
            pc_hw_image(q.id, q.make, q.iw, q.ih, q.depth, q.x, q.y, q.w, q.h, vram_pixels_of(b, &q.p));
            free(q.p.block);
            at += 1 + (int)sizeof q;
            break;
        }
        case C_VRAM_COPY: {
            vram_copy_record q;
            memcpy(&q, r, sizeof q);
            pc_hw_copy(q.sx, q.sy, q.dx, q.dy, q.w, q.h, q.mask_set, q.mask_check, q.order);
            at += 1 + (int)sizeof q;
            break;
        }
        default:
            return; /* (cannot happen: the records are this file's) */
        }
    }
    b->pool_used = 0; /* (the payloads are applied) */
}
struct apply_args {
    batch* b;
};
static void apply_call(void* arg)
{
    batch* b = ((struct apply_args*)arg)->b;
    pc_rt_set_frame_vsync(b->vsync);
    apply_batch(b);
    __atomic_store_n(&b->busy, 0, __ATOMIC_RELEASE);
}
/* The content the renderer thread reads from its own copies (the emissive catalog, the materials, their graphs and detail): the game thread's
 * changes posted to it. With each batch, and before a call that runs on the renderer for the game thread (hw_calls.c): a paused game's
 * redraw then shows an edit made since its last frame. */
void pc_hwc_publish_content(void)
{
    if (pc_rt_on_thread() || !(pc_render_thread && &pc_vk_active && pc_vk_active))
        return;
    if (pc_emissive_catalog_publish)
        pc_emissive_catalog_publish();
    if (pc_materials_publish)
        pc_materials_publish();
    if (pc_material_graph_publish)
        pc_material_graph_publish();
    if (pc_material_detail_publish)
        pc_material_detail_publish();
}
/* Hand the current batch over: the renderer applies it in order (in place, or on its thread), and the producer's count starts again. The
 * records the apply's own hooks find pending are none: the count is cleared first. */
static void hwc_post(void)
{
    if (pc_rt_on_thread() || !pc_hwc_pending)
        return;
    batch* b = current;
    b->pending = pc_hwc_pending;
    b->vsync = pc_vsync_count();
    pc_hwc_pending = 0;
    struct apply_args args = { b };
    pc_hwc_publish_content();
    if (pc_render_thread >= 2) {
        __atomic_store_n(&b->busy, 1, __ATOMIC_RELAXED);
        pc_rt_post(apply_call, &args, sizeof args);
        /* the next free batch (the renderer gives them back as it applies) */
        for (;;) {
            for (int k = 1; k <= BATCHES; k++)
                if (!__atomic_load_n(&batches[(b - batches + k) % BATCHES].busy, __ATOMIC_ACQUIRE)) {
                    current = &batches[(b - batches + k) % BATCHES];
                    return;
                }
            pc_rt_drain();
        }
    }
    if (pc_render_thread)
        pc_rt_call(apply_call, &args); /* (lockstep: the thread applies it, the game thread waits) */
    else
        apply_call(&args);
}
void pc_hwc_post(void) { hwc_post(); }
/* Before a hook that reads or writes the renderer's state from the game thread (PC_HWC_SYNC): everything recorded is applied, and with a
 * renderer thread running on its own, everything posted before (frames included) is done. */
/* ROOD_RT_TRACE=3: who calls the draining flush from the game thread (a histogram by return address, printed at exit). */
static struct {
    void* at;
    unsigned long long n;
} flush_callers[32];
static void flush_caller_note(void* at)
{
    for (int i = 0; i < 32; i++) {
        if (flush_callers[i].at == at || !flush_callers[i].at) {
            flush_callers[i].at = at, ++flush_callers[i].n;
            return;
        }
    }
}
void pc_hwc_flush_report(void)
{
    for (int i = 0; i < 32; i++)
        if (flush_callers[i].at)
            fprintf(stderr, "[render]   flush from %p: %llu\n", flush_callers[i].at, flush_callers[i].n);
}
void pc_hwc_flush(void)
{
    if (pc_rt_on_thread())
        return;
    if (pc_render_thread >= 2)
        flush_caller_note(__builtin_return_address(0));
    hwc_post();
    if (pc_render_thread >= 2)
        pc_rt_drain();
}
