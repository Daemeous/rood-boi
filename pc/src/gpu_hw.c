/* Upscaled hardware rasterizer (OpenGL 3.3).
 *
 * The renderer draws every pixel (the CPU rasterizer was retired in T5-6): the game's VRAM array holds what
 * transfers wrote, and what the stale-area read-backs copied from the target for StoreImage, a sprite sampling
 * the frame, screenshots and checkpoints. Every primitive,
 * fill, copy and upload is mirrored here into an RGBA8 render target of
 * the VRAM dimensions scaled per axis, which is what the window displays. Textures are always
 * decoded from native VRAM (an R16UI texture), re-uploaded per 64x256 tile only
 * when a draw samples a tile the CPU changed since the last upload. Colors
 * keep 8-bit precision (no 5-bit quantization or dithering), and the PS1's
 * semi-transparency modes map to GL blending; textured primitives draw their
 * opaque and translucent texels in separate passes, as the hardware decides
 * per texel. Mask-bit testing is not mirrored yet (reported once if used). */
#define _POSIX_C_SOURCE 200809L
#include "frames.h"
#include "tex_window.h"
#include "kept_frames.h"
#include "present_service.h"
#include "gl_api.h"
#include <stddef.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "render_gl.h"
#include "photo_effects.h"
#include "photo_view.h"
#include "photo.h"
#include "gpu_attr.h"
#include "view.h"
#include "hud/ui_damage.h"
#include "hud/hud.h"
extern void pc_stream_note(unsigned tag, const int* v, int n);
#include "glow_overrides.h"
#include "ui_upscale.h" /* 2D / UI texture magnification (MMPX) */
#include "ui_text.h"    /* 2D / UI: glyphs drawn from fonts (ui_text) */
#include "ui_draw_settings.h"
#include "draw_items.h" /* the targeting sphere as a world object (pc_sphere_*) */
#include "ui_bubbles.h" /* 2D / UI: joined lines, vector talk bubbles */
#include "button_prompts.h" /* 2D / UI: button prompts drawn from icon fonts */
#include "antialias.h" /* anti-aliasing: supersampling's scale, MSAA */
#include "emissive.h" /* emissive texels: the slot map the draw shader reads */
#include "image_cells.h" /* the actors' images' key cells */
#include "material_detail.h" /* material detail: its tile atlas (Vulkan) */
#include "frame_cost.h" /* ROOD_PERF sections */
#include "hw_meter.h" /* ROOD_HW_METER: the hooks counted (T1 plan R0) */
#include "upload_mode.h"
#include "renderer_rq.h" /* the read-backs reply with their pixels */
#include "renderer_frame_state.h"
#include "hw_registry.h" /* the producer-owned registrations of a table */
#include "tex_provider.h" /* handles and versions over the renderer's VRAM */
#include "vram_texels.h" /* the texture decode (pc_tex_index_at) the resources are filled with */
#include "texel_cover.h" /* where a sprite really draws: overlay_bake_under */
#include "tex_oracle.h"  /* ROOD_TEX_CHECK's oracle: tex_note */
#include "hud_figure.h" /* the HUD figure as the model */
#include "screen_fade.h" /* the published screen fade and its evaluation at an image */
#include "render_list_need.h" /* the recordings' arrays: grown while filled, fitted to the measured need at each opening */
#include "hw_calls.h"    /* the game side's calls into the renderer: requests (the renderer's own uses of them just run) */
#include "gl_shaders.h" /* PC_GLSL_MS_RESOLVE (pc/shaders/vulkan/ms_resolve.glsl) */
#ifdef ROOD_VULKAN
#include "vk_hooks.h" /* ROOD_RENDERER=vulkan: the GL calls below go to vk_hw.c */
#endif
extern void pc_settings_env_override(const char* key) __attribute__((weak)); /* project_settings.cpp */
extern int pc_present_rate; /* below */
extern int pc_hw_scale_setting; /* below */
extern float pc_present_phase;
static uint32_t photo_studio_lists[4];
static uint16_t* photo_studio_game_textures;
static int rewind_presented;
static int photo_restored; /* the restored presentation, until the next game draw */
static int photo_preparing; /* keep the selected presentation until the host can checkpoint it */
static render_camera photo_restored_camera;
static int photo_restored_camera_valid;

typedef struct {
    float x, y; /* VRAM pixels; fractional only for widescreen-compressed 2D */
    float z;    /* GTE view depth (SZ) for projected 3D vertices, 0 for 2D */
    uint8_t r, g, b, flags; /* FLAG_* */
    uint16_t u, v;
    uint16_t tpage, clut;
    uint32_t window;
    int8_t nx, ny, nz, lit; /* view-space face normal; lit = 1 for 3D surfaces */
    uint8_t uv_min[2], uv_max[2]; /* the primitive's texel bounds, both inclusive: the first and last texel it samples (filtering stays inside) */
    int16_t ui[2]; /* FLAG_UI: the magnified region's atlas origin - uv_min, in texels (ui_upscale.c) */
    uint16_t res[2]; /* WINDOW_RESOURCE (Vulkan): the physical layer and the palette slot the draw reads, resolved where it is made (tex_note) */
} hw_vertex;

/* FLAG_UI: a 2D texture region magnified into the UI atlas (pc_ui_upscale). */
/* FLAG_CLAMP: 2D, texels kept inside the primitive's [uv_min, uv_max]. */
/* FLAG_COVER: untextured 2D shape with coverage (anti-aliased edges, ui_bubbles.c):
 * U is the coverage, 0..256, blended over what is drawn (BLEND_COVER). */
/* FLAG_FADE: 2D drawn at an opacity (pc_hw_opacity_packets), nx its opacity
 * (0..127: 0..1), in a text batch (BLEND_TEXT, or BLEND_TEXT_TARGET). */
enum { FLAG_TEXTURED = 1, FLAG_RAW = 2, FLAG_SEMI = 4, FLAG_MASK = 8, FLAG_UI = 16, FLAG_CLAMP = 32, FLAG_COVER = 64,
    FLAG_FADE = 128 };
#define BLEND_WORLD_SCREEN 8 /* depthless in-world effects, with the screen depth rules */
/* Batch blend for FLAG_COVER: colour over the target by coverage, the
 * target's mask bit kept. */
#define BLEND_COVER 12
/* Batch blends for text and icons from distance texels (ui_text.h), + the
 * PS1 mode (0-3) of a semi-transparent primitive or 4: anti-aliased by
 * coverage at the target's pixels (draw_batch: the solid pixels' G-buffer
 * and depth as UI, then the colour over by coverage, the mask bit kept). */
#define BLEND_TEXT 16
/* The same passes for 2D at an opacity that is not text from distance texels
 * (FLAG_FADE: the PS1's glyphs, sprites): + the PS1 mode or 4, drawn into the
 * target, never held for the overlay (whose shader draws distance texels only). */
#define BLEND_TEXT_TARGET (BLEND_TEXT + 8)
/* Batch blend for a screen fade (pc_hw_triangle: a full-screen flat
 * subtractive 2D quad, the door fade of BATTLE _drawScreenTransition): it
 * subtracts from the 2D under it (depth "UI") and from what fills and uploads
 * left (far depth) only; the 3D keeps its depth and surface (so it stays
 * lit) and the presenter fades it after lighting and post-processing
 * (pc_hw_present_fade, the grade pass). */
#define BLEND_FADE 13
/* The same for a screen fade that adds (a flash, a fade to white): B + F over the 2D under it, and over the 3D at the presenter (a negative fade). */
#define BLEND_FADE_ADD 14
static void record_fade(float amount, const float rect[4]);
extern int pc_window_display_images(void) __attribute__((weak)); /* boot_window.c: the images a vsync can show at the display's refresh */
static uint32_t edge_generation; /* 2D polygon edges of this ordering table (pc_hw_line) */
#define MAX_VERTICES 65536

int pc_hw_active;
int pc_hw_store; /* the null renderer: no GPU, but the provider's texture store takes every write, so the game has one owner of the texture memory in every mode */
int pc_hw_scale = 1, pc_hw_scale_x = 1; /* target multiples: vertical, horizontal */
/* Frames left unpresented (battle charging's skip, charge_skip.c): each
 * still ends as at a present (pc_hw_skip_present). pc_hw_history_cut counts
 * the skips that ended: the temporal filters (path-traced GI's history, NRD;
 * ptgi.c, vk_rt.inc) restart at the first frame presented after one, and
 * that frame is shown as drawn, not blended from the one before (the camera
 * and the scene jumped while nothing was shown). */
unsigned pc_hw_history_cut;
/* Widescreen (16:9 Hor+): the GTE compresses projected X by 3/4
 * (the view record, view.h); 2D primitives, which the GTE did not project, are
 * compressed here about the drawing area's centre so they keep their shape. */
/* The renderer's copy of the view record, set by the stream (hw_cmd.c C_SET_VIEW). */
static int hw_n; /* the viewport record's narrowing (view.h), as the stream gave it */
static float hw_k = 1.0f; /* the squeeze it makes: 3/4 at 16:9 */
void pc_hw_set_view(int n) { hw_n = n, hw_k = pc_view_k(n); }
static int primitive_2d, primitive_cover;
static uint64_t primitive_order; /* the game submission currently being lowered */
/* Widescreen: untextured 2D reaching the screen's right (1) or left (-1)
 * edge (menu bars, title bars) stretches to that edge of the view from its
 * compressed other end (pc_hw_set_bounds); primitive_span is its x0, x1. */
static int primitive_extend;
static float primitive_span[2];
/* 2D whose vertices the GTE projected (narrowed) this frame although the
 * projection log is off (pc_hw_set_narrowed): it is not compressed again. */
static int primitive_narrowed;
static uintptr_t current_packet; /* the GPU packet being drawn (pc_hw_set_packet) */
static int primitive_uv_shift[2]; /* pc_hw_set_flipped_uv */
static int primitive_anchor; /* of the packet being drawn (pc_hw_set_attr) */
static int primitive_opacity = 256; /* of the packet being drawn (pc_hw_opacity_packets): 0..256 */
static int primitive_direct; /* untextured 2D in a 15-bit colour (the frame buffer's): its channels x 8 in the vertex colour, shown as the texel would be (FLAG_RAW untextured) */
static int8_t primitive_rgb_fraction; /* the UI pass's 2D: a colour between two whole levels (0..127 of one level; the shader adds it), for art drawn at a level between the game frames' */
/* The fade of a menu list's end rows (the top and bottom row of a list that goes on): the game dims them with twelve one-pixel lines,
 * each a step darker, which at a higher resolution is a stair of bands. The producer (MAINMENU 58EC.c) draws the row as a plain one
 * instead and fades it: draw_items.h pc_frame_fade gives an opacity that runs down the screen, one value to a vertex (the hardware
 * path's 2D opacity, here per vertex). Setting menu_end_fade: its strength, 0 the game's own lines (the classic look, exactly); and
 * menu_end_fade_length, the lines it takes to fade out. */
float pc_menu_end_fade = 1.0f, pc_menu_end_fade_length = 12.0f;
static int primitive_edge_fade;        /* of the packet being drawn (pc_hw_set_attr) */
static int weather_primitive; /* the weather draw scope, even for depthless sparkles */
static int primitive_screen;           /* of the packet being drawn: a screen quad (draw_items.h PC_ITEM_SCREEN) */
static float edge_fade_y[2], edge_fade_a[2]; /* its two lines and opacities (0..1) */
/* The opacity (0..127, the normal's x) at screen line `y` of the packet's edge fade. */
static int8_t edge_fade_at(float y)
{
    float t = edge_fade_y[1] != edge_fade_y[0] ? (y - edge_fade_y[0]) / (edge_fade_y[1] - edge_fade_y[0]) : 1.0f;
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    float a = (edge_fade_a[0] + (edge_fade_a[1] - edge_fade_a[0]) * t) * (float)primitive_opacity / 256.0f;
    return (int8_t)(a * 127.0f + 0.5f);
}
void pc_hw_set_2d(int is_2d)
{ PC_HW_METER(set_2d);
    primitive_2d = is_2d;
    primitive_order = 0;
    primitive_cover = 0;
    primitive_extend = 0;
    /* (A range of 2D made from projections, PC_VIEW_PROJECTED: narrowed
     * whatever the projection log finds.) */
    primitive_narrowed = is_2d && primitive_anchor == PC_VIEW_PROJECTED;
    primitive_uv_shift[0] = primitive_uv_shift[1] = 0;
}
/* Widescreen with the projection log off (every 3D draw native): 2D packets
 * whose vertices all came from the GTE this frame (the map screen's rooms,
 * effects drawn as packets) are already narrowed by the projection; they
 * keep their positions instead of being compressed a second time. */
static int layout_enabled(void);
void pc_hw_set_narrowed(void) { PC_HW_METER(set_narrowed); primitive_narrowed = layout_enabled(); }
/* A flipped 2D sprite drawn as a polygon (U or V decreasing along X or Y,
 * no change along the other axis), as beetle-psx and DuckStation detect it.
 * The PS1 takes a pixel's texel at its top-left corner: a quad whose U runs
 * from 87 down to 63 over 24 pixels samples 87..64. Sampled at pixel centres
 * (as this renderer does, more finely when upscaled) it would sample 86..63,
 * one texel past the image (the neighbour in the page shows as a line at
 * the edge, or the image shifts by a texel). Shifting that coordinate by one
 * samples what the PS1 does at native scale and stays inside it upscaled.
 * Called after pc_hw_set_2d for 2D textured polygons with the packet's
 * first three vertices (xy, uv pairs); applies to the whole polygon. */
void pc_hw_set_flipped_uv(const int* xy, const int* uv)
{ PC_HW_METER(set_flipped_uv);
    float abx = (float)(xy[2] - xy[0]), aby = (float)(xy[3] - xy[1]);
    float bcx = (float)(xy[4] - xy[2]), bcy = (float)(xy[5] - xy[3]);
    float cax = (float)(xy[0] - xy[4]), cay = (float)(xy[1] - xy[5]);
    float area = bcx * cay - bcy * cax;
    int tex_area = (uv[2] - uv[0]) * (uv[5] - uv[1]) - (uv[4] - uv[0]) * (uv[3] - uv[1]);
    primitive_uv_shift[0] = primitive_uv_shift[1] = 0;
    if (area == 0.0f || !tex_area)
        return;
    for (int k = 0; k < 2; k++) {
        /* Plane derivatives (scaled by the area; only signs and zeros matter). */
        float ddx = -aby * (float)uv[4 + k] - bcy * (float)uv[k] - cay * (float)uv[2 + k];
        float ddy = abx * (float)uv[4 + k] + bcx * (float)uv[k] + cax * (float)uv[2 + k];
        if (area < 0.0f)
            ddx = -ddx, ddy = -ddy;
        if ((ddx < 0.0f && ddy == 0.0f) || (ddy < 0.0f && ddx == 0.0f))
            primitive_uv_shift[k] = 1;
    }
}
/* Widescreen: 2D that stands for the whole screen draws uncompressed, over
 * the full 16:9 view. The game draws its full-screen effects over the 4:3
 * screen (0..320); compressed like other 2D they covered only the view's
 * central 3/4 and its sides kept the picture underneath (the old room
 * during a door fade, the unfaded scene beside a black centre). A 2D
 * primitive covers the view when it
 *
 * - spans the drawing area's full width (a few pixels' tolerance): fades,
 *   flashes, the battle-mode message bar;
 * - is untextured and reaches well past the top or bottom: wipe quads (sized
 *   beyond the screen and rotated) and fans of gradient triangles about the
 *   centre, as a whole;
 * - is a screen copy: 15-bit texels sampling a frame buffer (a recent
 *   display area, or a VRAM copy of one) about where it draws (the map's
 *   rippling transition redraws the last frame in strips; menus dim a copy
 *   of the field). In widescreen the frame buffers are read from the target
 *   (pc_hw_set_display marks them stale), so the copy is the widescreen
 *   picture and draws 1:1.
 *
 * Called by the CPU rasterizer after pc_hw_set_2d with the primitive's bounds
 * (x1, y1 exclusive, drawing offset applied) and, textured, the texel
 * rectangle it samples (u0, v0, u1, v1 inclusive; NULL: untextured).
 * ROOD_WIDESCREEN_DEBUG=1 logs them. */
int pc_widescreen_cover = -1; /* ROOD_WIDESCREEN_COVER=0: compress them too (as before; for comparisons) */
static int cover_enabled(void)
{
    return pc_hwc_native_draw_settings()->widescreen_cover;
}
/* Frame buffer pictures in VRAM: x, y, w, h and the VRAM position of the
 * screen's top-left corner (a copy keeps its source's). */
typedef struct {
    int rect[4], origin[2];
} screen_picture;
#define MAX_SCREEN_AREAS 2
#define MAX_SCREEN_COPIES 8
static screen_picture screen_areas[MAX_SCREEN_AREAS], screen_copies[MAX_SCREEN_COPIES];
static int screen_area_count, screen_copy_count;
static int rects_overlap(const int* a, const int* b)
{
    return a[0] < b[0] + b[2] && b[0] < a[0] + a[2] && a[1] < b[1] + b[3] && b[1] < a[1] + a[3];
}
/* The picture whose pixels r covers (the larger share), or NULL. */
static const screen_picture* screen_find(const int* r)
{
    const screen_picture* best = NULL;
    int best_area = 0;
    for (int list = 0; list < 2; list++) {
        const screen_picture* p = list ? screen_copies : screen_areas;
        for (int i = 0, n = list ? screen_copy_count : screen_area_count; i < n; i++) {
            const int* q = p[i].rect;
            int w = (r[0] + r[2] < q[0] + q[2] ? r[0] + r[2] : q[0] + q[2]) - (r[0] > q[0] ? r[0] : q[0]);
            int h = (r[1] + r[3] < q[1] + q[3] ? r[1] + r[3] : q[1] + q[3]) - (r[1] > q[1] ? r[1] : q[1]);
            if (w > 0 && h > 0 && w * h > best_area)
                best = &p[i], best_area = w * h;
        }
    }
    return best;
}
/* Add to a list of `limit` pictures (the oldest goes when it is full). */
static void screen_list_add(screen_picture* list, int* count, int limit, const screen_picture* p)
{
    for (int i = 0; i < *count; i++)
        if (!memcmp(&list[i], p, sizeof *p))
            return;
    if (*count == limit) {
        memmove(list, list + 1, sizeof *list * (size_t)(limit - 1));
        --*count;
    }
    list[(*count)++] = *p;
}
static void screen_display(int x, int y, int w, int h)
{
    screen_picture p = { { x, y, w, h }, { x, y } };
    if (w > 0 && h > 0)
        screen_list_add(screen_areas, &screen_area_count, MAX_SCREEN_AREAS, &p);
}
/* A VRAM write: a copy from a frame buffer makes its destination a screen
 * copy; anything written over a screen copy ends it (uploads and fills too). */
static void screen_copy_write(int sx, int sy, int dx, int dy, int w, int h, int copy)
{
    int src[4] = { sx, sy, w, h }, dst[4] = { dx, dy, w, h };
    for (int i = 0; i < screen_copy_count;)
        if (rects_overlap(screen_copies[i].rect, dst)) {
            memmove(&screen_copies[i], &screen_copies[i + 1], sizeof *screen_copies * (size_t)(screen_copy_count - i - 1));
            --screen_copy_count;
        } else
            ++i;
    const screen_picture* from = copy ? screen_find(src) : NULL;
    if (from) {
        screen_picture p = { { dx, dy, w, h }, { from->origin[0] + dx - sx, from->origin[1] + dy - sy } };
        screen_list_add(screen_copies, &screen_copy_count, MAX_SCREEN_COPIES, &p);
    }
}
/* Widescreen layout of compressed 2D (ROOD_WIDESCREEN_LAYOUT=0 turns it off,
 * for comparisons): it is clipped to the compressed drawing area, so what
 * the game parks beyond the screen's edges (hidden by the PS1's drawing
 * area) stays hidden instead of showing in the view's sides, and untextured
 * shapes that reach one edge of the screen (menu and title bars running off
 * its right side) stretch to that edge of the view. */
int pc_widescreen_layout = -1;
static int layout_enabled(void)
{
    if (pc_widescreen_layout < 0)
        pc_widescreen_layout = !getenv("ROOD_WIDESCREEN_LAYOUT") || *getenv("ROOD_WIDESCREEN_LAYOUT") != '0';
    return pc_widescreen_layout;
}
/* RPC widescreen_trace: log every 2D primitive of the next N ordering
 * tables (bounds relative to the drawing area, how widescreen places it). */
int pc_widescreen_trace;
static int primitive_exact; /* the viewport placement bypasses geometry heuristics */
static void trace_bounds(int x0, int y0, int x1, int y1, unsigned code, unsigned tpage, const int* uv, const int* clip)
{
    if (!pc_widescreen_trace)
        return;
    char texture[64] = "";
    if (uv)
        snprintf(texture, sizeof texture, " textured (page %d,%d depth %u, uv %d,%d-%d,%d)", (int)(tpage & 15) * 64,
            (int)((tpage >> 4) & 1) * 256, (tpage >> 7) & 3, uv[0], uv[1], uv[2], uv[3]);
    fprintf(stderr, "[widescreen trace] code 0x%02x (%d,%d)-(%d,%d) area %d,%d %dx%d%s: %s\n", code & 0xff,
        x0 - clip[0], y0 - clip[1], x1 - clip[0], y1 - clip[1], clip[0], clip[1], clip[2], clip[3], texture,
        primitive_narrowed ? "projected" : primitive_cover ? "cover"
        : primitive_anchor == PC_VIEW_WORLD ? "scene (compressed, whole view)"
        : primitive_anchor == PC_VIEW_SLIDE ? "slide (compressed, clipped to the whole view)"
        : primitive_anchor ? (primitive_anchor == 1 ? "anchor left" : primitive_anchor == 2 ? "anchor right" : "fill")
        : primitive_extend > 0 ? "extend right" : primitive_extend < 0 ? "extend left" : "compress");
}
static void side_paint_primitive(int x0, int y0, int x1, int y1, unsigned code, const int* clip);
static int side_paint_count;
static void side_paint_forget(int x, int y, int w, int h);
/* The frame of the drawing area the stream named last (C_DRAW_AREA, pc_hw_draw_area; -1: none, the area lies in texture space): what a
 * recorded op is filed under, and the frame first looked in for what it samples (record_vertices: frames.h pc_frames_holding_in, a pure
 * mapping of the recorded op). Nothing is inferred from earlier draws: what holds a draw keeps its frame with it, as it keeps its clip (the
 * batch: batch_frame, part of its key; text pieces, held glyphs, the pending translucent range). */
static int primitive_frame = -1;
void pc_hw_set_bounds(int x0, int y0, int x1, int y1, unsigned code, unsigned tpage, const int* uv, const int* clip, uint64_t order)
{ PC_HW_METER(set_bounds);
    primitive_order = order;
    if (!primitive_2d || clip[2] <= 0 || clip[3] <= 0)
        return;
    pc_ui_text_box_note(clip, x0, y0, x1, y1); /* (the boxes a text string is set inside: ui_text.c) */
    if (primitive_narrowed) {
        trace_bounds(x0, y0, x1, y1, code, tpage, uv, clip);
        side_paint_primitive(x0, y0, x1, y1, code, clip);
        return;
    }
    if (primitive_exact) { /* placed by data: its anchor, nothing guessed */
        primitive_extend = 0;
        primitive_cover = 0;
        trace_bounds(x0, y0, x1, y1, code, tpage, uv, clip);
        side_paint_primitive(x0, y0, x1, y1, code, clip);
        return;
    }
    if (layout_enabled() && !uv && (code & 0xe0) != 0x40) { /* (a line is covered or compressed, never extended) */
        /* Reaching one edge (within a pixel; a bar's drop shadow runs a
         * little past it) from at least a tenth of the screen away. */
        int left = clip[0], right = clip[0] + clip[2], reach = clip[2] / 10;
        if (x1 >= right - 1 && x0 > left + 1 && right - x0 >= reach)
            primitive_extend = 1;
        else if (x0 <= left + 1 && x1 < right - 1 && x1 - left >= reach)
            primitive_extend = -1;
        primitive_span[0] = (float)x0;
        primitive_span[1] = (float)x1;
    }
    static int debug = -1, logged;
    if (debug < 0)
        debug = getenv("ROOD_WIDESCREEN_DEBUG") && *getenv("ROOD_WIDESCREEN_DEBUG") == '1';
    if (!cover_enabled()) {
        trace_bounds(x0, y0, x1, y1, code, tpage, uv, clip);
        side_paint_primitive(x0, y0, x1, y1, code, clip);
        return;
    }
    int tolerance = clip[2] / 64; /* 5 pixels at 320 */
    int wide = x0 <= clip[0] + tolerance && x1 >= clip[0] + clip[2] - tolerance;
    /* Untextured shapes reaching well past the top or bottom (wipes; fans
     * of gradient triangles about the centre) are screen effects as a whole. */
    int tall = !uv && (y0 < clip[1] - 32 || y1 > clip[1] + clip[3] + 32 || (y0 < clip[1] && y1 > clip[1] + clip[3]));
    int copy = 0;
    if (uv && ((tpage >> 7) & 3) >= 2) {
        /* 15-bit texels (depth 3 reads as 15-bit too): the sampled VRAM
         * is the texture page plus UV; a screen copy samples the screen
         * position it draws at. */
        int tx = (int)(tpage & 15) * 64, ty = (int)((tpage >> 4) & 1) * 256;
        int sampled[4] = { tx + uv[0], ty + uv[1], uv[2] - uv[0] + 1, uv[3] - uv[1] + 1 };
        const screen_picture* p = screen_find(sampled);
        if (p) {
            int dx = (sampled[0] - p->origin[0]) - (x0 - clip[0]), dy = (sampled[1] - p->origin[1]) - (y0 - clip[1]);
            copy = dx >= -40 && dx <= 40 && dy >= -16 && dy <= 16; /* (the map ripples by up to 32) */
        }
    }
    /* 2D of the 3D view (PC_VIEW_WORLD) keeps its place among the rest of
     * the view: a polygon of it never stands for the screen, however large
     * (the background sphere's triangles reach far past the top and bottom;
     * drawn uncompressed they left gaps between them and the compressed
     * ones). A screen-wide rectangle in it is a clear (the black tile behind
     * the sky panorama) and covers the view. */
    if (primitive_anchor == PC_VIEW_WORLD) {
        tall = copy = 0;
        wide = wide && (code & 0xe0) == 0x60;
    }
    primitive_cover = wide || tall || copy || primitive_anchor == PC_VIEW_PIXELS;
    if (primitive_cover || primitive_anchor == PC_VIEW_WORLD)
        primitive_extend = 0;
    trace_bounds(x0, y0, x1, y1, code, tpage, uv, clip);
    side_paint_primitive(x0, y0, x1, y1, code, clip);
    /* (Debug: 2D drawn compressed although it reaches well past the screen's
     * sides, e.g. a full-screen effect in pieces.) */
    if (debug && !primitive_cover && hw_n && (x0 < clip[0] - 8 || x1 > clip[0] + clip[2] + 8)
        && x1 - x0 >= clip[2] / 4 && logged < 400) {
        static int seen[64][5], seen_count;
        int key[5] = { (int)code, x0 - clip[0], y0 - clip[1], x1 - clip[0], y1 - clip[1] };
        for (int i = 0; i < seen_count; i++)
            if (!memcmp(seen[i], key, sizeof key))
                return;
        memcpy(seen[seen_count], key, sizeof key);
        seen_count = (seen_count + 1) % 64;
        ++logged;
        fprintf(stderr, "[widescreen] compressed 2D code 0x%02x (%d,%d)-(%d,%d) reaches past the screen (area %d,%d %dx%d)%s\n",
            code & 0xff, key[1], key[2], key[3], key[4], clip[0], clip[1], clip[2], clip[3], uv ? " textured" : "");
    }
    if (debug && primitive_cover && logged < 400) {
        static int seen[64][5], seen_count;
        int key[5] = { (int)code, x0 - clip[0], y0 - clip[1], x1 - clip[0], y1 - clip[1] };
        for (int i = 0; i < seen_count; i++)
            if (!memcmp(seen[i], key, sizeof key))
                return;
        memcpy(seen[seen_count], key, sizeof key);
        seen_count = (seen_count + 1) % 64;
        ++logged;
        fprintf(stderr, "[widescreen] full-view 2D code 0x%02x (%d,%d)-(%d,%d) in area %d,%d %dx%d: %s\n", code & 0xff,
            key[1], key[2], key[3], key[4], clip[0], clip[1], clip[2], clip[3],
            wide ? "full width" : tall ? "past the top or bottom" : "a copy of the screen");
    }
}

/* Native lists drawn in this ordering table. */
#define MAX_DRAWN_LISTS 256
static uint32_t drawn_lists[MAX_DRAWN_LISTS];
static int drawn_list_count;
/* Triangles the hardware path drew from packets in the frame being drawn (render_stats). */
static render_stats packet_stats;

/* The attributes of the packet being drawn (pc_hw_set_attr, once per packet). */
static pc_hw_attr cur_attr = { .effect = -1, .span = -1, .opacity = 256, .precise = -1 };
static int poly_effect = -1; /* its effect range at the last pc_hw_set_packet (what the decision is asked about) */
/* Widescreen HUD anchoring: packet ranges of screen furniture that hugs a
 * screen edge (the status display at the left, the area map at the right),
 * recorded while an OT is built and made active at its DrawOTag like the room
 * ranges. Their primitives are scaled by 3/4 about that edge of the screen
 * instead of the drawing area's centre, so they keep their shape and sit at
 * the edges of the 16:9 picture. Nested ranges are allowed: the innermost
 * wins (PC_VIEW_CENTER inside a range keeps the centred behaviour).
 * PC_VIEW_FILL: a full-screen picture (a cutscene still) is magnified by
 * 4/3 about the screen's centre instead, so it fills the 16:9 view in its
 * own proportions (its top and bottom eighths fall outside). */
/* (The anchor kinds: above, with primitive_anchor.) */
/* PC_VIEW_WORLD: 2D the game draws as part of the 3D view (the sky
 * panorama's tiles, particles at projected points): compressed about the
 * centre like the narrowed 3D, but clipped to the whole view, not to the
 * compressed drawing area, so what the game draws past the 4:3 screen's
 * sides fills the 16:9 view's sides. PC_VIEW_PIXELS: screen-space 2D
 * spread over the whole screen (the floating dust motes), drawn over the
 * whole view like screen-covering 2D. Both off with ROOD_WIDESCREEN_SCENE=0
 * (RPC graphics widescreen_scene; for comparisons). */
int pc_widescreen_scene = -1;
static int scene_enabled(void)
{
    if (pc_widescreen_scene < 0)
        pc_widescreen_scene = !getenv("ROOD_WIDESCREEN_SCENE") || *getenv("ROOD_WIDESCREEN_SCENE") != '0';
    return pc_widescreen_scene;
}
/* PC_VIEW_SLIDE: 2D the menu slides in from (or out to) a screen edge, compressed like the rest of the 2D but clipped to the
 * whole 16:9 view, so it travels from the view's own edge to its place in the 4:3 screen (the game's clip is the compressed
 * 4:3 drawing area, which made it appear from nothing a fifth of the view in). Setting menu_slide (on), ROOD_MENU_SLIDE over it;
 * off: the original's clipped slide. */
int pc_menu_slide = 1;
static int slide_enabled(void)
{
    static int env = -2;
    if (env == -2)
        env = getenv("ROOD_MENU_SLIDE") && *getenv("ROOD_MENU_SLIDE") ? atoi(getenv("ROOD_MENU_SLIDE")) != 0 : -1;
    return env >= 0 ? env : pc_menu_slide != 0;
}
int pc_hw_slide_enabled(void) { return slide_enabled(); }
/* Scaled about a screen edge (the HUD's anchors). */
static int edge_anchored(void)
{
    return hw_n && (primitive_anchor == PC_VIEW_LEFT || primitive_anchor == PC_VIEW_RIGHT);
}
/* primitive_anchor (above): of the packet being drawn */
static float anchor_left, anchor_right; /* the screen's edges in VRAM X */
/* The next primitives come from GPU packet `p`, drawn with the screen at
 * VRAM X screen_x..screen_x + screen_w (drawing offset, display width). */
extern void pc_stream_note(unsigned tag, const int* v, int n);
/* The next primitives come from the packet with these attributes, drawn with the screen at VRAM X screen_x..screen_x +
 * screen_w (drawing offset, display width). */
static pc_hw_sphere_seg sphere_seg; /* the segment of the targeting sphere the packet is (pc_hw_set_sphere), when cur_attr.sphere */
static int has_sphere_seg;
void pc_hw_set_sphere(const pc_hw_sphere_seg* segment)
{ PC_HW_METER(set_sphere);
    sphere_seg = *segment;
    has_sphere_seg = 1;
}
void pc_hw_set_attr(const pc_hw_attr* a, int screen_x, int screen_w)
{ PC_HW_METER(set_attr);
    cur_attr = *a;
    has_sphere_seg = 0;
    primitive_anchor = a->placement.geometry;
    primitive_exact = a->placement.exact;
    primitive_opacity = a->opacity;
    primitive_edge_fade = a->has_fade;
    primitive_screen = a->screen;
    if (a->has_fade)
        edge_fade_y[0] = a->fade_y[0], edge_fade_y[1] = a->fade_y[1], edge_fade_a[0] = a->fade_a[0] / 255.0f, edge_fade_a[1] = a->fade_a[1] / 255.0f;
    anchor_left = (float)screen_x;
    anchor_right = (float)(screen_x + screen_w);
    float span_note[6] = { 0 };
    if (a->has_span)
        memcpy(span_note, a->span_shape, sizeof a->span_shape), span_note[5] = 1;
    int note[11] = { primitive_anchor, primitive_exact, primitive_opacity, screen_x, screen_w };
    memcpy(note + 5, span_note, sizeof span_note); /* (the row's fill shape too: how an upscaled scanline fill joins its neighbours) */
    pc_stream_note(3, note, 11);
}
/* Anchored line quads: their final X (pc_hw_line), for the next triangle. */
static float line_x[3];
static int has_line_x;
/* VRAM X of an anchored primitive in widescreen: 3/4 about its edge. */
static float anchor_x(float x)
{
    float edge = primitive_anchor == PC_VIEW_LEFT ? anchor_left : anchor_right;
    return edge + (x - edge) * hw_k;
}

/* Native lists hide the packets drawn after them where those are behind
 * (pc_native_occlusion): the room list's depth is copied to room_depth
 * (surface_valid), object lists depth-test against it and add their own
 * (object_fbo: the colour target with room_depth as its depth), and the draw
 * shader tests 3D fragments against it inside occlusion_rect. */
static int occlusion_on, occlusion_rect[4], surface_valid;
static GLuint room_depth_texture, room_depth_fbo, object_fbo, object_replay_fbo, before_texture, before_fbo;
/* A room list's order keys and its own depth (render_gl.h room_key, room_only). */
static GLuint room_key_texture, room_key_fbo, room_only_texture, room_only_fbo;
/* MSAA (antialias.h; "MSAA" below): the scope (target_fbo or replay.fbo while
 * its drawing area lives in the multisampled twins), its area (VRAM pixels
 * x0, y0, x1, y1, exclusive) and its helpers. */
static GLuint ms_scope;
/* The surfaces before an object list (its PS1 order tests against them) are a copy of their depth. Where nothing but the room
 * has drawn, they are the room's own depth, which the room list kept (VK_TOKEN_ROOM_ONLY): a list whose area no list since the
 * room's touches reads that instead, and no copy is made (each is a break in the pass and two barriers, and bandwidth).
 * kept: the room's depth is that of the surfaces over clip, but for the areas drawn since. ROOD_SURFACE_COPIES=1: always copy (without
 * MSAA the whole drawing area), to compare. */
static struct {
    int kept, count;
    int clip[4], drawn[32][4];
} room_surfaces;
static int ms_rect[4];
static void ms_end(void);
static void ms_end_over(int x, int y, int w, int h);
static int ms_touches(int x, int y, int w, int h);
static int ms_holds(GLuint fbo, const int* clip);
static GLuint ms_target(int object);

/* Dynamic shadow casters: world-space triangles of opaque 3D primitives that
 * are not room geometry (characters, props), collected while an OT draws;
 * the previous OT's complete set is what the shadow pass uses. */
#define MAX_CASTER_TRIANGLES 32768
static float caster_collect[MAX_CASTER_TRIANGLES * 9], caster_ready[MAX_CASTER_TRIANGLES * 9];
static int collect_count, ready_count, caster_serial;
/* Their surface (colours, texture coordinates and state), index for index,
 * so the editor view can draw characters textured. */
typedef struct {
    uint8_t rgb[9], uv[6], code;
    uint16_t tpage, clut;
} pc_hw_surface;
static pc_hw_surface surface_collect[MAX_CASTER_TRIANGLES], surface_ready[MAX_CASTER_TRIANGLES];
static float studio_casters[MAX_CASTER_TRIANGLES * 9];
static pc_hw_surface studio_surfaces[MAX_CASTER_TRIANGLES];
static int studio_caster_count;
const float* pc_hw_casters_now(int* count, int* serial)
{ PC_HW_METER(casters);
    *serial = caster_serial;
    *count = photo_studio_lists[0] ? studio_caster_count : ready_count;
    return photo_studio_lists[0] ? studio_casters : caster_ready;
}
const void* pc_hw_caster_surfaces_now(void)
{ PC_HW_METER(caster_surfaces);
    return photo_studio_lists[0] ? studio_surfaces : surface_ready;
}
size_t pc_hw_caster_surface_size(void) { return sizeof surface_ready[0]; }
/* Glowing things: additive translucent 3D triangles that are not room
 * geometry (flames, glows, effects), in world space with their surfaces;
 * the path tracer turns them into light sources. */
#define MAX_EMISSIVE_TRIANGLES 4096
static float emissive_collect[MAX_EMISSIVE_TRIANGLES * 9], emissive_ready[MAX_EMISSIVE_TRIANGLES * 9];
static pc_hw_surface emissive_surface_collect[MAX_EMISSIVE_TRIANGLES], emissive_surface_ready[MAX_EMISSIVE_TRIANGLES];
static int emissive_count, emissive_ready_count;
/* What emitted each one (glows.c identity): PC_GLOW_ORIGIN_* in the top
 * four bits, the source's tag below (glow_overrides.h). */
static uint32_t emissive_source_collect[MAX_EMISSIVE_TRIANGLES], emissive_source_ready[MAX_EMISSIVE_TRIANGLES];
const float* pc_hw_emissives(int* count, const void** surfaces)
{ PC_HW_METER(emissives);
    *count = emissive_ready_count;
    *surfaces = emissive_surface_ready;
    return emissive_ready;
}
const uint32_t* pc_hw_emissive_sources(void) { PC_HW_METER(emissive_sources); return emissive_source_ready; }
static uint32_t texture_tag(unsigned tpage, unsigned clut)
{
    return ((tpage & 0x19f) * 0x9e3779b1u ^ clut * 0x85ebca6bu) & 0x0fffffffu;
}
static int has_pending_translucent;
static void flush(void);
static int rec_drawn(int x0, int y0, int x1, int y1);
static uint32_t rec_cells[16]; /* (see rec_note) */
/* ui_text_layout line (ui_text.h): glyph sprites buffered until something
 * else is drawn, then laid out as lines (text_run_flush, below). */
static int text_piece_count, text_emitting;
static void text_run_flush(void);
/* The drawn areas (hw_registry.h): where the target holds what the game's VRAM lacks; a draw that samples one takes own copies of it. */
static pc_stale_set cstale;
/* Since a restore: the game's tables are of frames begun after it (pc_hw_restore_begun); the recording holds a table of a frame begun before
 * it; the frames finished since the last such one, up to 2 (close_frame, pc_hw_restore_held); the frames finished that were begun before it
 * (RPC render_stats restore_partial). */
static int restore_begun, restore_stale;
static unsigned restore_whole, restore_partial, restore_frames;
void pc_hw_end_ot(void) { PC_HW_METER(end_ot); cstale.in_ot = 0; }
static void sync_blend_format(void);
/* The game's vsync boundary (hw_cmd.c pc_hwc_vsync_boundary): the draws so far are drawn and a linear-light blend session ends here
 * (vk_hw.c), so no session spans two vsyncs: a save state or a mark is taken, and restored, at this boundary, and a replay from it
 * draws the vsync after it exactly as the run that made it did. The target's colour format follows the blend settings here too, from
 * the first vsync: it was changed at the first ordering table, so the opening's logo (no table) was drawn in an 8-bit target when
 * played from the start and in a 16-bit float one when replayed after a table had begun (the logo's fades then differed). */
void pc_hw_vsync_boundary(void)
{
    if (!pc_hw_active)
        return;
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        flush();
        pc_vk_hw_linear_break();
    }
#endif
    sync_blend_format();
}
static int msaa_samples(void);
static int ms_samples_in_budget(int samples);
static void sync_blend_format(void)
{
#ifdef ROOD_VULKAN
    static int prewarmed;
    if (!prewarmed && pc_vk_on()) {
        /* The first frame (the settings are in): the pipelines a room's first frames need, made now, not under them. */
        prewarmed = 1;
        int want = msaa_samples();
        pc_vk_hw_prewarm(want ? ms_samples_in_budget(want) : 0);
    }
    if (pc_vk_on() && pc_vk_hw_blend_format_pending()) {
        flush();
        ms_end();
        pc_vk_hw_update_blend_format();
    }
#endif
}

static void restore_table(void); /* (a table of a frame begun before a restore: pc_hw_resync, below) */
/* The renderer's part of a table's start; the registrations, the bubbles' frame and the suppress flag are the producer's
 * (hw_registry.c pc_hwr_begin_ot, called by pc_hwc_begin_ot). */
void pc_hw_begin_ot(void)
{ PC_HW_METER(begin_ot);
    restore_table();
    photo_restored = 0;
    cstale.in_ot = 1;
    if (text_piece_count && !text_emitting)
        text_run_flush(); /* the previous table's last text */
    if (pc_widescreen_trace > 0 && !--pc_widescreen_trace)
        fprintf(stderr, "[widescreen trace] end\n");
    if (has_pending_translucent)
        flush(); /* the previous table's last translucent range */
    occlusion_on = surface_valid = 0;
    drawn_list_count = 0;
    cur_attr.span = -1;
    primitive_anchor = PC_VIEW_CENTER;
    primitive_exact = 0;
    primitive_opacity = 256;
    primitive_edge_fade = 0;
    ++edge_generation;
    if (collect_count) {
        memcpy(caster_ready, caster_collect, (size_t)collect_count * 9 * sizeof(float));
        memcpy(surface_ready, surface_collect, (size_t)collect_count * sizeof *surface_ready);
        ready_count = collect_count;
        ++caster_serial;
    }
    if (collect_count || emissive_count) {
        memcpy(emissive_ready, emissive_collect, (size_t)emissive_count * 9 * sizeof(float));
        memcpy(emissive_surface_ready, emissive_surface_collect, (size_t)emissive_count * sizeof *emissive_surface_ready);
        memcpy(emissive_source_ready, emissive_source_collect, (size_t)emissive_count * sizeof *emissive_source_ready);
        emissive_ready_count = emissive_count;
    }
    collect_count = 0;
    emissive_count = 0;
}
extern int pc_scene_camera_get(float rotation[3][3], float translation[3], float* h, float* ofx, float* ofy);
extern int pc_scene_camera_inverse(float inverse[3][3]);
extern int pc_scene_invert_camera(const float r[3][3], float inverse[3][3]);
static GLuint native_texture, target_texture, target_fbo, copy_texture, copy_fbo, depth_texture;
/* G-buffer beside the VRAM colour target, for lighting in the present pass:
 * view-space normals (rgb = n * 0.5 + 0.5, a = 1 for lit 3D surfaces) and
 * albedo (the unlit texel, or the vertex colour of untextured surfaces). */
static GLuint normal_texture, albedo_texture, shade_texture; /* shade: vertex colour (editor view modes) */
static const GLenum all_buffers[4] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2,
    GL_COLOR_ATTACHMENT3 };
extern int pc_scene_projection(float* h, float* ofx, float* ofy);
static GLuint draw_program, upload_program, vertex_buffer, vertex_array, empty_array;
static GLint u_draw_occlusion, u_draw_occlusion_rect, u_draw_room_depth;
static GLint u_draw_filtering, u_draw_pass, u_draw_vram, u_draw_perspective, u_upload_vram, u_upload_rect, u_upload_scale;
float pc_hw_native_per_output_now(void);
static GLint u_draw_ui_scale, u_draw_ui_atlas, u_draw_text_factor, u_draw_darkening, u_draw_emissive_map, u_draw_emissive_on;
/* Perspective-correct texturing: on by default (settings perspective_textures;
 * ROOD_PERSPECTIVE=0 or 0 there restores the PS1's affine mapping). */
int pc_hw_perspective = 1; /* the settings' variable: the game side's (the renderer reads its own copy, pc_hw_draw_perspective) */
/* Bilinear texture filtering on 3D surfaces (off: the PS1 samples nearest). */
int pc_hw_texture_filter; /* (the game side's; the renderer's copy is pc_hw_draw_filter) */
/* The renderer's copies of the draw settings, set by the stream (hw_cmd.c C_SET_SETTINGS): perspective, texture filter, subpixel, interpolate, menu studio. */
#ifndef ROOD_DRAW_PERSPECTIVE_DEFAULT
#define ROOD_DRAW_PERSPECTIVE_DEFAULT 1 /* (engine_reload_render_smoke builds the library with 0: a visible engine edit) */
#endif
int pc_hw_draw_perspective = ROOD_DRAW_PERSPECTIVE_DEFAULT, pc_hw_draw_filter;
int pc_hw_draw_interpolate = 1; /* (render.c reads it too) */
/* RPC graphics {pin_tick}: every image shows the picture the display showed at the newest game frame's tick (the first image of the vsync
 * it arrived at, phase 0), composed as there (hw_target, the UI, the screen fade), the display's images and everything else as they are: a
 * test's reference. A test hook, set while the game is paused; boot_window.c presents its images at phase 0 meanwhile. */
int pc_hw_pin_tick;
int pc_hw_pin_between; /* pinned, an image after the newest frame's tick: it shows the tick's picture (boot_window.c holds the UI's too) */
static int r_subpixel = 1, r_menu_studio = 1;
void pc_hw_set_settings(const int* v)
{
    pc_hw_draw_perspective = v[0], pc_hw_draw_filter = v[1], r_subpixel = v[2], pc_hw_draw_interpolate = v[3], r_menu_studio = v[4];
}

pc_ui_draw_settings pc_ui_draw_published;
void pc_hw_set_ui_draw_settings(const pc_ui_draw_settings* settings)
{
    /* Pending glyphs belong to the configuration of the draws that queued them. */
    flush();
    pc_ui_draw_published = *settings;
}

static int pending_depth[3], has_pending_depth;
static short pending_screen_delta[6];
static int has_screen_delta;
void pc_hw_screen_effect_delta(const short* delta)
{
    memcpy(pending_screen_delta, delta, sizeof pending_screen_delta);
    has_screen_delta = 1;
}
static float pending_precise[6];
static int has_pending_precise;
/* The next triangle's exact positions (and coverage blending), set by
 * pc_hw_shape_triangle for shapes the port builds: joined lines, vector
 * talk bubbles (ui_bubbles.c). */
static float exact_xy[6];
static int has_exact, exact_cover;
/* A laid-out glyph's quad (text_run_flush): its unrounded positions and its
 * image's atlas origin (ui_text_layout line). */
static float text_xy[6];
static int has_text_xy, text_use_image;
static int16_t text_offset[2];
static int text_bounds[4]; /* the image's texels (0, 0, w, h) */
/* Text drawn three ways in one recorded frame, so redraws (RPC ui_upscale
 * redraw) compare the layouts and the original on the very same frame: the
 * original glyph sprites (drawn while the layout is off: ui_text original,
 * 1x), the glyphs laid out each in its cell (ui_text_layout glyph) and as
 * lines (line), tagged in the vertices' texture window word (bits 0-19 are
 * the window) and filtered by draw_batch. */
#define TEXT_TAG_GLYPH (1u << 29)
#define TEXT_TAG_CELL (1u << 30)
#define TEXT_TAG_LINE (1u << 31)
/* The vertex's window word (texture window: bits 0..19): the screen copy it samples is the render-target capture, at the
 * target's resolution (Vulkan: pc_vk_hw_capture, hw_frag.glsl binding 4), not the PS1-resolution copy of VRAM. */
#define WINDOW_CAPTURE (1u << 28)
#define WINDOW_PICTURE (1u << 26) /* the draw shows a host picture (pc_hw_picture_set) in place of its texels: the layer is in the vertex's CLUT word (hw_frag.glsl) */
#define WINDOW_RESOURCE (1u << 27) /* the draw samples the texture resources (tex_resources.glsl; tex_note) */
/* What draws without its texture resources made current (Vulkan has no VRAM image to fall back on since T5 slice 4: such a draw reads
 * whatever the table names), RPC render_stats tex_unresolved, 0 everywhere: textured triangles (live, replayed, held, photo), text triangles
 * whose palette is not current, native lists, native lists with actor atlas motion (render.c), and ray triangles without a resource. */
enum { UNRESOLVED_DRAWS, UNRESOLVED_TEXT, UNRESOLVED_LISTS, UNRESOLVED_ATLAS, UNRESOLVED_RAYS_FULL, UNRESOLVED_READERS };
static unsigned long long tex_unresolved[UNRESOLVED_READERS];
/* A captured indexed draw, drawn live, whose palette could not be made current: never expected (pc_hw_sample_texture takes the capture only
 * once that palette is current, so the draw asks again for a resource just made), so it is an alarm: counted on its own and with the
 * unresolved draws (its palette handle is 0), logged the first time, and fatal in a test run (ROOD_TEST=1, pc/tools/rood_rpc.py). A rewind
 * restore that cannot resolve such a triangle again is not one (a full pool is a normal outcome there: tex_resolve). */
static unsigned long long tex_capture_alarms;
static void capture_unresolved(void)
{
    static int test = -1;
    if (test < 0)
        test = getenv("ROOD_TEST") && getenv("ROOD_TEST")[0] == '1';
    ++tex_unresolved[UNRESOLVED_DRAWS];
    if (!tex_capture_alarms++ || test)
        fprintf(stderr, "[tex] a captured indexed draw's palette could not be made current: it reads palette slot 0\n");
    if (test)
        abort();
}
static void unresolved_batch(const hw_vertex* v, int count, int text)
{
    for (int i = 0; i + 2 < count; i += 3)
        if ((v[i].flags & FLAG_TEXTURED) && !(v[i].window & (WINDOW_RESOURCE | WINDOW_CAPTURE | WINDOW_PICTURE))) {
            if (!(v[i].flags & FLAG_UI))
                ++tex_unresolved[UNRESOLVED_DRAWS];
            else if (text) /* (distance texels: their palette; a magnified region reads only the atlas) */
                ++tex_unresolved[UNRESOLVED_TEXT];
        }
}
extern unsigned long long render_atlas_motion_lists __attribute__((weak)); /* render.c */
void pc_hw_tex_unresolved(unsigned long long* out)
{
    memcpy(out, tex_unresolved, sizeof tex_unresolved);
    out[UNRESOLVED_ATLAS] = &render_atlas_motion_lists ? render_atlas_motion_lists : 0;
}
/* The host pictures the renderer holds (pc_hw_picture_set): a sprite names one in its CLUT word (triangle_apply_body). */
enum { PICTURE_LAYERS = 8 };
static unsigned char picture_held[PICTURE_LAYERS];
void pc_hw_picture_set_now(int layer, const unsigned char* rgba, int width, int height)
{
    if (layer < 0 || layer >= PICTURE_LAYERS)
        return;
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        pc_vk_hw_picture_set(layer, rgba, width, height);
        picture_held[layer] = rgba != NULL;
        return;
    }
#endif
    picture_held[layer] = 0; /* (OpenGL and the CPU path hold none: the sprite draws nothing) */
}
static int capture_taken; /* the primitive being drawn: a capture of the texels it samples is in place */
extern unsigned pc_vsync_count(void);
static int capture_log = -1; /* ROOD_CAPTURE_LOG=1: each capture triangle's corners (VRAM pixels) and the vsync, on stderr */
static uint32_t triangle_tag;
#define RUN_TIE 0.05f /* pixels: a glyph a half pixel (or just under) from its string's reference rounds up whichever frame it is drawn in (the layouts of two images differ by a few thousandths) */
static uint32_t text_emit_calls; /* layout calls laid out so far (a run's number is the call's own) */
static uint32_t triangle_run; /* the laid-out string (ui_text.h pc_ui_text_quad.run, mixed with the layout call's number) the triangles being made belong to; 0: none */
/* RPC text_glyphs (tests): where each glyph of a laid-out string drawn into the target ends up, per layout call, as the batch holds it
 * (target pixels, after every snap; the text held for the window: its window pixels at each presented image). A string's glyphs keep their distances from one another while it moves. */
typedef struct {
    uint32_t call, vsync, tag, path, id; /* path 0: drawn into the target; 1: held for the window (x, y in window pixels from the view's top-left, call the presented image's number) */
    int32_t piece, image;
    float x, y;
} glyph_record;
enum { GLYPH_LOG_MAX = 1 << 17 };
static glyph_record* glyph_log;
static int glyph_log_on;
static uint32_t glyph_log_count, glyph_log_dropped, glyph_calls, overlay_frames;
static int glyph_piece = -1, glyph_image; /* (the glyph texels in the font page) */
int pc_hw_text_glyphs(int start)
{
    if (start && !glyph_log)
        glyph_log = calloc(GLYPH_LOG_MAX, sizeof *glyph_log);
    if (start)
        __atomic_store_n(&glyph_log_count, 0, __ATOMIC_RELEASE), glyph_log_dropped = 0;
    glyph_log_on = start != 0 && glyph_log != NULL;
    return (int)__atomic_load_n(&glyph_log_count, __ATOMIC_ACQUIRE);
}
/* Record i: call, vsync, layout, piece, image, x, y, path, id (false past the end). */
int pc_hw_text_glyph_at(int i, double out[9])
{
    if (!glyph_log || i < 0 || i >= (int)__atomic_load_n(&glyph_log_count, __ATOMIC_ACQUIRE))
        return 0;
    const glyph_record* r = &glyph_log[i];
    out[0] = r->call, out[1] = r->vsync, out[2] = r->tag >> 29, out[3] = r->piece, out[4] = r->image, out[5] = r->x, out[6] = r->y, out[7] = r->path, out[8] = r->id;
    return 1;
}
/* Sub-pixel vertex positions (PGXP-style); off restores PS1 vertex snapping. */
int pc_hw_subpixel = 1;
void pc_hw_set_precise(const float* xy)
{ PC_HW_METER(set_precise);
    memcpy(pending_precise, xy, sizeof pending_precise);
    has_pending_precise = 1;
}
static hw_vertex batch[MAX_VERTICES];
static int batch_count, batch_blend = -2;
/* The texture resources' passes (gpu_hw.c "the texture resources"): every layer and slot a draw resolves is stamped with tex_pass_serial, and
 * none stamped with it is taken by a fill. The serial moves on when what was resolved has been drawn: at the end of a flush, and at the end
 * of a pass (tex_pass_begin/end: a native list's walk, held text, the rays' refresh), when no pass is open and nothing is batched. */
static uint32_t tex_pass_serial = 1;
static int tex_pass_open;
/* The photo layer (draw_items.h PC_ITEM_PHOTO_*) of each triangle of the batch: the open photo marker's
 * (gpu_hw_photo.inc pc_hw_photo_effect_now), kept by text held for the window so a held photo can hide it. */
static unsigned char batch_photo_layer[MAX_VERTICES / 3];
static int photo_open_layer;
static uint64_t batch_order[MAX_VERTICES / 3];
static uint32_t batch_run[MAX_VERTICES / 3]; /* per triangle of the batch: triangle_run */
typedef struct {
    uint32_t call;
    int32_t piece, image; /* piece -1: not a laid-out glyph */
} glyph_id;
static glyph_id batch_glyph[MAX_VERTICES / 3]; /* per triangle of the batch: which laid-out glyph (RPC text_glyphs) */
static int batch_clip[4] = { -1, -1, -1, -1 };
static int batch_frame = -1; /* the drawing area's frame (primitive_frame): the batch's, as its clip */
/* Own copies (pc_hw_sample_texture): the rectangles of the target the primitive being drawn samples. A frame sample is a capture of the
 * frame (own_want, own_frame); what no capture serves is read back into the renderer's VRAM at its first triangle (capture_into_renderer). */
static int own_rects[4][4], own_count, own_active;
static int own_want[4], own_want_valid; /* the texels the primitive samples (x0, y0, x1, y1, exclusive): what a capture takes whole */
static unsigned own_tpage, own_clut, own_window; /* (and the page, CLUT and texture window it samples them with: an indexed page over the frame is sampled from the capture too) */
static unsigned capture_tpage, capture_clut; /* the page and CLUT the capture of an indexed page (depth 0 or 1) was taken for */
static int own_frame = -1; /* the frame (frames.h) the primitive samples (the capture is of it), -1: none */
/* The frames in use and the buffers' size as the game had them when it made the records being drawn (C_FRAMES, frames.c pc_frames_sync). */
static pc_frames_state hw_frames = { 0, 320, 240 };
static void frames_changed(const pc_frames_state* old);
void pc_hw_frames(const pc_frames_state* state)
{
    const pc_frames_state old = hw_frames;
    if (pc_hw_active && (old.live != state->live || old.buffer_w != state->buffer_w || old.buffer_h != state->buffer_h))
        flush(); /* (what was batched is drawn with the frames it came before) */
    hw_frames = *state;
    frames_changed(&old);
}
/* The drawing area (hw_cmd.h pc_hwc_draw_area): the frame drawn into (-1: none, the area lies in texture space), the area and the draw offset
 * in its logical units; out: where they lie in the target's units (x, y, w, h; x, y), mapped with the frames as the records were made. The
 * draws after it are clipped there. */
void pc_hw_draw_area(int frame, const int* local, const int* offset, int* clip, int* origin)
{
    const int at[4] = { offset[0], offset[1], 0, 0 };
    int o[4];
    if (frame < 0 || frame >= PC_FRAME_COUNT || !pc_frames_place_in(&hw_frames, frame, local, clip)
        || !pc_frames_place_in(&hw_frames, frame, at, o)) {
        memcpy(clip, local, 4 * sizeof *clip);
        origin[0] = offset[0], origin[1] = offset[1];
        primitive_frame = -1;
        return;
    }
    origin[0] = o[0], origin[1] = o[1];
    primitive_frame = frame;
}
/* Where the frame's logical rectangle (x, y, w, h) lies in the target, in its pixels (out: x, y, w, h; a negative size is empty). Frame -1:
 * `local` is in the target's units already (a drawing area as pc_hw_draw_area mapped it, a recording's clip). The one mapping from
 * a frame to the target's pixels: scissors, fills, the MSAA scope and the native surfaces go through it. */
static void frame_target_rect(int frame, const int* local, int* out)
{
    int r[4] = { local[0], local[1], local[2], local[3] };
    if (frame >= 0 && !pc_frames_place_in(&hw_frames, frame, local, r))
        r[0] = r[1] = r[2] = r[3] = 0;
    out[0] = r[0] * pc_hw_scale_x, out[1] = r[1] * pc_hw_scale;
    out[2] = r[2] > 0 ? r[2] * pc_hw_scale_x : 0, out[3] = r[3] > 0 ? r[3] * pc_hw_scale : 0;
}
/* A recording's rectangle (x, y, w, h in `frame`'s units, frame -1: the target's) where it lies in the target's units, with the frames `s` it was
 * recorded with (the vertices recorded with it lie where the frame did then). */
static void frame_rect_in(const pc_frames_state* s, int frame, const int* local, int* out)
{
    if (frame < 0 || !pc_frames_place_in(s, frame, local, out))
        memcpy(out, local, 4 * sizeof *out);
}
/* Whether `frame` is in use and holds the target's rectangle r (x, y, w, h) whole; where that frame lies in `place`. */
static int frame_whole(int frame, const int* r, int place[4])
{
    int whole[4] = { 0, 0, 0, 0 };
    if (frame < 0 || !(hw_frames.live & 1u << frame))
        return 0;
    pc_frames_size_in(&hw_frames, frame, &whole[2], &whole[3]);
    return pc_frames_place_in(&hw_frames, frame, whole, place) && r[0] >= place[0] && r[1] >= place[1] && r[0] + r[2] <= place[0] + place[2]
        && r[1] + r[3] <= place[1] + place[3];
}
/* Writes by space (A4): texture space is what meets no frame in use. RPC vram_stream "spaces". [0] texture space, [1] a frame in use,
 * copies [2] from one into the other. */
struct { unsigned long long upload[2], fill[2], copy[3]; } pc_hw_space;
static int in_frame(int x, int y, int w, int h)
{
    for (int frame = 0; frame < PC_FRAME_COUNT; frame++) {
        int local[4] = { 0, 0, 0, 0 }, r[4];
        if (!(hw_frames.live & 1u << frame))
            continue;
        pc_frames_size_in(&hw_frames, frame, &local[2], &local[3]);
        if (pc_frames_place_in(&hw_frames, frame, local, r) && x < r[0] + r[2] && r[0] < x + w && y < r[1] + r[3] && r[1] < y + h)
            return 1;
    }
    return 0;
}
/* Texture space is the texture memory's alone (A4 step 6): uploads, fills and copies there change the texture memory, and the target takes
 * them only where frames are in use. Its texels elsewhere are unused: nothing reads texture space from the target (captures, read-backs,
 * copy sources and dumps take the texture memory's picture there), and no draw or fill without pixels goes there (the texture memory
 * would never see it; ROOD_SPACE_CHECK=1 stops the game at the first). Where a frame comes into use, the target takes the texture
 * memory's picture once (frames_changed); where one goes out of use, what only the target held there (stale) is read back first. */
/* The parts of rectangle (x, y, w, h) inside the places of the frames in use in `s` (inside: 1) or outside them (0), as disjoint
 * rectangles into out (at most `max`); returns their count. */
static int space_parts(const pc_frames_state* s, int inside, int x, int y, int w, int h, int (*out)[4], int max)
{
    int xs[2 * PC_FRAME_COUNT + 2], ys[2 * PC_FRAME_COUNT + 2], places[PC_FRAME_COUNT][4], nx = 0, ny = 0, np = 0, n = 0;
    const int x1 = x + w, y1 = y + h;
    if (w <= 0 || h <= 0)
        return 0;
    xs[nx++] = x, xs[nx++] = x1, ys[ny++] = y, ys[ny++] = y1;
    for (int frame = 0; frame < PC_FRAME_COUNT; frame++) {
        int local[4] = { 0, 0, 0, 0 }, *r = places[np];
        if (!(s->live & 1u << frame))
            continue;
        pc_frames_size_in(s, frame, &local[2], &local[3]);
        if (!pc_frames_place_in(s, frame, local, r) || r[2] <= 0 || r[3] <= 0)
            continue;
        ++np;
        if (r[0] > x && r[0] < x1)
            xs[nx++] = r[0];
        if (r[0] + r[2] > x && r[0] + r[2] < x1)
            xs[nx++] = r[0] + r[2];
        if (r[1] > y && r[1] < y1)
            ys[ny++] = r[1];
        if (r[1] + r[3] > y && r[1] + r[3] < y1)
            ys[ny++] = r[1] + r[3];
    }
    for (int i = 1; i < nx; i++) /* (sorted: a few edges) */
        for (int j = i; j > 0 && xs[j - 1] > xs[j]; j--)
            xs[j] ^= xs[j - 1], xs[j - 1] ^= xs[j], xs[j] ^= xs[j - 1];
    for (int i = 1; i < ny; i++)
        for (int j = i; j > 0 && ys[j - 1] > ys[j]; j--)
            ys[j] ^= ys[j - 1], ys[j - 1] ^= ys[j], ys[j] ^= ys[j - 1];
    for (int j = 0; j + 1 < ny; j++) {
        if (ys[j + 1] <= ys[j])
            continue;
        for (int i = 0; i + 1 < nx;) {
            if (xs[i + 1] <= xs[i]) {
                ++i;
                continue;
            }
            int run = i;
            for (; run + 1 < nx; run++) { /* (the cells of this band on the wanted side, run together) */
                int cx = xs[run], cy = ys[j], in = 0;
                if (xs[run + 1] <= cx)
                    continue;
                for (int k = 0; k < np && !in; k++)
                    in = cx >= places[k][0] && cx < places[k][0] + places[k][2] && cy >= places[k][1] && cy < places[k][1] + places[k][3];
                if (in != inside)
                    break;
            }
            if (run > i && n < max) {
                out[n][0] = xs[i], out[n][1] = ys[j], out[n][2] = xs[run] - xs[i], out[n][3] = ys[j + 1] - ys[j];
                ++n;
            }
            i = run > i ? run : i + 1;
        }
    }
    return n;
}
enum { SPACE_PARTS = 4 * (2 * PC_FRAME_COUNT + 2) * (2 * PC_FRAME_COUNT + 2) };
/* The parts of (x, y, w, h) where frames are in use now: what the target holds of it. */
static int live_parts(int x, int y, int w, int h, int (*out)[4])
{
    return space_parts(&hw_frames, 1, x, y, w, h, out, SPACE_PARTS);
}
static int wholly_live(int x, int y, int w, int h)
{
    int parts[SPACE_PARTS][4], n = live_parts(x, y, w, h, parts), covered = 0;
    for (int i = 0; i < n; i++)
        covered += parts[i][2] * parts[i][3];
    return w > 0 && h > 0 && covered == w * h;
}
/* ROOD_SPACE_CHECK=1: a draw or a fill without pixels that reaches texture space (outside every frame in use) stops the game, naming it.
 * Nothing the game draws goes there (a census of the gate's routes, the fight lane, the save screen and the opening: none does). */
static int space_check_on(void)
{
    static int on = -1;
    if (on < 0)
        on = getenv("ROOD_SPACE_CHECK") && atoi(getenv("ROOD_SPACE_CHECK"));
    return on;
}
static void space_check(const char* what, int x, int y, int w, int h)
{
    if (!space_check_on() || w <= 0 || h <= 0 || wholly_live(x, y, w, h))
        return;
    fprintf(stderr, "[hw] CHECK: %s at %d,%d %dx%d reaches texture space (frames in use %#x, drawing area's frame %d)\n", what, x, y, w, h,
        hw_frames.live, primitive_frame);
    fflush(stderr);
    abort();
}
static void upload_target_part(int x, int y, int w, int h);
static void record_image_upload(int x, int y, int w, int h, const uint16_t* pixels, int compressed, uint64_t order);
/* The texture memory's picture of (x, y, w, h) into the target where frames are in use (the sampled copy brought up to it first), and
 * into the recording there, so a replay has it too (texture space is not the replays' either). */
static void target_from_texture(int x, int y, int w, int h, uint64_t order)
{
    int parts[SPACE_PARTS][4], n = live_parts(x, y, w, h, parts);
    if (!n)
        return;
    for (int i = 0; i < n; i++) {
        upload_target_part(parts[i][0], parts[i][1], parts[i][2], parts[i][3]);
        record_image_upload(parts[i][0], parts[i][1], parts[i][2], parts[i][3], NULL, 0, order);
    }
}
static int capture_into_renderer(int x0, int y0, int x1, int y1);
/* What only the target holds (stale) in (x, y, w, h), wrapping at VRAM's edges, read back into the texture memory. */
static void read_back_stale(int x, int y, int w, int h)
{
    for (int a = 0; a < 2; a++)
        for (int b = 0; b < 2; b++) {
            int px = a ? 0 : x, py = b ? 0 : y;
            int pw = a ? x + w - 1024 : (x + w > 1024 ? 1024 - x : w), ph = b ? y + h - 512 : (y + h > 512 ? 512 - y : h);
            int box[4];
            if (pw <= 0 || ph <= 0 || px < 0 || py < 0
                || !(pc_stale_bbox_rows(&cstale, 0, px, py, pw, ph, box) || pc_stale_bbox_rows(&cstale, 1, px, py, pw, ph, box)))
                continue;
            if (capture_into_renderer(px, py, px + pw, py + ph)) /* (not read: still stale, read at the next chance) */
                pc_stale_clear_covered(&cstale, px, py, pw, ph);
        }
}
static int target_w = 1024, target_h = 512; /* how far the target reaches from (0, 0), VRAM pixels (GL: the whole VRAM) */
/* The far corner (x, y) of the places of the frames in use in `s` (the buffers alone when none are: vs_main_setFrames' set), in VRAM
 * pixels: the target reaches from (0, 0) to it. */
static void target_corner(const pc_frames_state* s, int corner[2])
{
    pc_frames_state in_use = *s;
    if (!in_use.live)
        in_use.live = 1u << PC_FRAME_0 | 1u << PC_FRAME_1;
    int parts[SPACE_PARTS][4];
    corner[0] = corner[1] = 0;
    for (int i = 0, n = space_parts(&in_use, 1, 0, 0, 1024, 512, parts, SPACE_PARTS); i < n; i++) {
        const int* p = parts[i];
        corner[0] = p[0] + p[2] > corner[0] ? p[0] + p[2] : corner[0];
        corner[1] = p[1] + p[3] > corner[1] ? p[1] + p[3] : corner[1];
    }
}
/* The target's size in its pixels (the dev panel's Render target line). */
void pc_hw_target_size(int* w, int* h) { *w = target_w * pc_hw_scale_x, *h = target_h * pc_hw_scale; }
/* The target made again to reach the far corner of the frames in use in `s` (Vulkan; GL's target stays the whole VRAM). */
static void target_reach(const pc_frames_state* s)
{
#ifdef ROOD_VULKAN
    if (!pc_vk_on())
        return;
    int corner[2];
    target_corner(s, corner);
    if (corner[0] == target_w && corner[1] == target_h)
        return;
    ms_end(); /* (the twins resolved into the target first) */
    if (pc_vk_hw_set_extent(corner[0], corner[1]))
        target_w = corner[0], target_h = corner[1];
#else
    (void)s;
#endif
}
/* The frames in use changed (from `old`): what only the target held where a frame went out of use is read back, then the target is made
 * again to reach the new far corner, and where a frame came into use it takes the texture memory's picture. */
static void frames_changed(const pc_frames_state* old)
{
    if (!pc_hw_active || (old->live == hw_frames.live && old->buffer_w == hw_frames.buffer_w && old->buffer_h == hw_frames.buffer_h))
        return;
    const pc_frames_state now = hw_frames;
    for (int pass = 0; pass < 2; pass++) {
        const pc_frames_state* from = pass ? &now : old; /* pass 0: the places going out of use; 1: those coming into use */
        const pc_frames_state* other = pass ? old : &now;
        hw_frames = *from;
        if (pass) { /* (what is read back is read from the target as it was; what comes into use is filled in the new one) */
            /* What left use is read back: no cell meeting no frame in use stays stale (a cell is 64 x 16, so the edge cells of a frame
             * that does not line up with them, and the cells of a read-back that failed, would stay marked, and every draw sampling
             * there would take own copies of texture space until a resync). */
            int kept[SPACE_PARTS][4], n = space_parts(&now, 1, 0, 0, 1024, 512, kept, SPACE_PARTS);
            pc_stale_outside(&cstale, (const int (*)[4])kept, n, 1);
            target_reach(&now);
        }
        for (int frame = 0; frame < PC_FRAME_COUNT; frame++) {
            int local[4] = { 0, 0, 0, 0 }, r[4], parts[SPACE_PARTS][4];
            if (!(from->live & 1u << frame))
                continue;
            pc_frames_size_in(from, frame, &local[2], &local[3]);
            if (!pc_frames_place_in(from, frame, local, r))
                continue;
            for (int i = 0, n = space_parts(other, 0, r[0], r[1], r[2], r[3], parts, SPACE_PARTS); i < n; i++) {
                const int* p = parts[i];
                if (!pass) {
                    read_back_stale(p[0], p[1], p[2], p[3]);
                    continue;
                }
                if (ms_scope == target_fbo)
                    ms_end_over(p[0], p[1], p[2], p[3]);
                target_from_texture(p[0], p[1], p[2], p[3], 0);
            }
        }
    }
    hw_frames = now;
}
static void own_apply(void);
/* The renderer's VRAM (T5 S2): the texture memory, the one image of it: what the stream's commands (upload, fill, copy: each applied at its event) and the read-backs have made, and
 * nothing else. The sampled copy, the UI text and upscale lookups and the replays' undo read this array; the game keeps no image of its own. */
/* The command-menu dim transforms room CLUT slots 0 through 2. Record their
 * channel sums for replay, excluding unrelated actor and effect palettes in
 * the same upload. */
static float palette_sum[3];
static int room_dim_upload;
static pc_tex_versions texture_versions;
static pc_tex_view renderer_view(void)
{
    pc_tex_view view = { NULL, &texture_versions };
    return view;
}
static void palette_measure(int x, int y, int w, int h)
{
    if (x + w <= 768 || x >= 1024 || y + h <= 224 || y >= 227)
        return;
    unsigned long long sum[3] = { 0, 0, 0 };
    pc_tex_view view = renderer_view();
    for (unsigned row = 224; row < 227; row++) {
        uint16_t colours[256];
        pc_tex_clut(view, (row << 6) | (768 / 16), 1, colours);
        for (int col = 0; col < 256; col++) {
            unsigned v = colours[col];
            sum[0] += v & 31, sum[1] += v >> 5 & 31, sum[2] += v >> 10 & 31;
        }
    }
    for (int c = 0; c < 3; c++)
        palette_sum[c] = (float)sum[c];
}
/* Export an immutable copy to readers on the game thread. */
void pc_hw_texture_snapshot_now(uint16_t* dst, pc_tex_versions* versions)
{
    pc_tex_read(renderer_view(), 0, 0, 1024, 512, dst);
    *versions = texture_versions;
}

pc_tex_view pc_hw_emissive_tex_view_now(void) { return renderer_view(); }

static uint16_t* texture_copy_scratch(size_t halfwords)
{
    static uint16_t* buf;
    static size_t cap;
    if (halfwords > cap) {
        free(buf);
        cap = halfwords;
        buf = malloc(cap * sizeof *buf);
        if (!buf)
            abort();
    }
    return buf;
}

static int texture_rect_matches(int x, int y, int w, int h, const uint16_t* pixels)
{
    uint16_t words[1024];
    for (int row = 0; row < h; row++) {
        pc_tex_read(renderer_view(), x, y + row, w, 1, words);
        if (memcmp(words, pixels + (size_t)row * w, (size_t)w * sizeof *words))
            return 0;
    }
    return 1;
}

static void texture_put(int x, int y, int w, int h, const uint16_t* pixels)
{
    if (!pixels || w <= 0 || h <= 0 || w > 1024 || h > 512)
        return;
    if (x >= 0 && y >= 0 && x + w <= 1024 && y + h <= 512 && texture_rect_matches(x, y, w, h, pixels))
        return;
    pc_tex_uploaded(&texture_versions, x, y, w, h, pixels);
}

/* The copy sees its own earlier writes, in rows of 16-word blocks. */
static void texture_copy(int sx, int sy, int dx, int dy, int w, int h, int mask_set, int mask_check)
{
    if (w <= 0 || h <= 0 || w > 1024 || h > 512)
        return;
    pc_tex_view view = renderer_view();
    uint16_t* now = texture_copy_scratch((size_t)w * (size_t)h * 2);
    uint16_t* src = now + (size_t)w * (size_t)h;
    pc_tex_read(view, dx, dy, w, h, now);
    pc_tex_read(view, sx, sy, w, h, src);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x += 16) {
            uint16_t block[16];
            int count = w - x < 16 ? w - x : 16;
            for (int j = 0; j < count; j++) {
                int rx = (sx + x + j - dx) & 1023, ry = (sy + y - dy) & 511;
                block[j] = rx < w && ry < h ? now[(size_t)ry * w + rx] : src[(size_t)y * w + x + j];
            }
            for (int j = 0; j < count; j++) {
                uint16_t* dst = &now[(size_t)y * w + x + j];
                if (!mask_check || !(*dst & 0x8000))
                    *dst = (uint16_t)(block[j] | (mask_set ? 0x8000 : 0));
            }
        }
    texture_put(dx, dy, w, h, now);
}

static const char* draw_vertex_source =
    "#version 330 core\n"
    "layout(location = 0) in vec3 a_pos;\n"
    "layout(location = 1) in uvec4 a_color;\n"
    "layout(location = 2) in uvec2 a_uv;\n"
    "layout(location = 3) in uvec2 a_page;\n"
    "layout(location = 4) in uint a_window;\n"
    "layout(location = 5) in vec4 a_normal;\n"
    "layout(location = 6) in uvec4 a_bounds;\n"
    "layout(location = 7) in ivec2 a_ui;\n"
    "uniform int perspective;\n" /* perspective-correct UVs/colours for 3D */
    "noperspective centroid out vec3 v_color_affine;\n"
    "noperspective centroid out vec2 v_uv_affine;\n"
    "smooth centroid out vec3 v_color_persp;\n"
    "smooth centroid out vec2 v_uv_persp;\n"
    "flat out uvec4 v_state;\n" /* flags, tpage, clut, window */
    "flat out vec4 v_normal;\n"
    "flat out uvec4 v_bounds;\n"
    "flat out ivec2 v_ui;\n"
    "smooth out float v_fade;\n"
    "smooth centroid out float v_z_persp;\n"
    "noperspective centroid out float v_z_affine;\n"
    "void main() {\n"
    "    v_z_persp = v_z_affine = a_pos.z;\n"
    "    v_normal = a_normal;\n"
    "    v_fade = a_normal.x;\n"
    "    v_bounds = a_bounds;\n"
    "    v_ui = a_ui;\n"
    "    float rgb_fraction = a_pos.z == 0.0 ? a_normal.y : 0.0;\n"
    "    v_color_affine = v_color_persp = (vec3(a_color.rgb) + rgb_fraction) / 255.0;\n"
    "    v_uv_affine = v_uv_persp = vec2(a_uv);\n"
    "    v_state = uvec4(a_color.a, a_page, a_window);\n"
    /* Depth: GTE SZ (0..65535) for 3D, nearest (0) for 2D/UI. The clip w
     * only changes interpolation (positions are divided back out). */
    "    float depth = a_pos.z > 0.0 ? a_pos.z / 65536.0 : 0.0;\n"
    "    float w = (perspective != 0 && a_pos.z > 0.0) ? a_pos.z / 1024.0 : 1.0;\n"
    "    gl_Position = vec4((a_pos.x / 512.0 - 1.0) * w, (a_pos.y / 256.0 - 1.0) * w, (depth * 2.0 - 1.0) * w, w);\n"
    "}\n";
static const char* draw_fragment_source =
    "#version 330 core\n"
    "noperspective centroid in vec3 v_color_affine;\n"
    "noperspective centroid in vec2 v_uv_affine;\n"
    "smooth centroid in vec3 v_color_persp;\n"
    "smooth centroid in vec2 v_uv_persp;\n"
    "flat in uvec4 v_state;\n"
    "flat in vec4 v_normal;\n"
    "flat in uvec4 v_bounds;\n" /* u min, v min, u max, v max */
    "flat in ivec2 v_ui;\n"
    "smooth in float v_fade;\n"
    "smooth centroid in float v_z_persp;\n"
    "noperspective centroid in float v_z_affine;\n"
    "uniform int perspective;\n"
    /* Behind a native list's surface (room_depth, SZ / 65536) by more than
     * a small tolerance: hidden. Depth here is exact per pixel when
     * perspective-correct (the written depth stays the PS1-like affine one). */
    "uniform int occlusion;\n"
    "uniform vec4 occlusion_rect;\n" /* scaled pixels: x0, y0, x1, y1 */
    "uniform sampler2D room_depth;\n"
    "uniform int filtering;\n" /* bilinear texels on 3D surfaces */
    /* 2D regions magnified into the UI atlas (ui_upscale.c): the texel's
     * block at ui_scale per texel, clamped to the region; 0: nearest. */
    "uniform int ui_scale;\n"
    "uniform usampler2D ui_atlas;\n"
    /* Text from distance texels (BLEND_TEXT, passes 3-5): the colour pass's
     * alpha factor for the PS1 mode (B/2 + F/2: 0.5, B + F/4: 0.25). */
    "uniform float text_factor;\n"
    "uniform vec4 darkening;\n" /* text's stem darkening (pc_ui_text_darkening), the target's pixels per output pixel */
    /* Emissive texels (emissive.h; lit 3D only): the slot map, on. */
    "uniform usampler2D emissive_map;\n"
    "uniform int emissive_on;\n"
    "layout(location = 0) out vec4 color;\n"
    "layout(location = 1) out vec4 normal_out;\n"
    "layout(location = 2) out vec4 albedo_out;\n"
    "layout(location = 3) out vec4 shade_out;\n"
    "uniform usampler2D vram;\n"
    "uniform int pass;\n" /* 0 all, 1 opaque texels only, 2 translucent texels only */
    "uint fetch(int x, int y) { return texelFetch(vram, ivec2(x & 1023, y & 511), 0).r; }\n"
    /* One texel through the texture window and the page's colour depth. */
    "uint texel_at(uint u, uint v, uint tpage, uint clut, uint win) {\n"
    "    uint mx = (win & 31u) * 8u, my = ((win >> 5) & 31u) * 8u;\n"
    "    u = ((u & ~mx) | ((((win >> 10) & 31u) * 8u) & mx)) & 255u;\n"
    "    v = ((v & ~my) | ((((win >> 15) & 31u) * 8u) & my)) & 255u;\n"
    "    int tx = int(tpage & 15u) * 64, ty = int((tpage >> 4) & 1u) * 256;\n"
    "    int cx = int(clut & 63u) * 16, cy = int((clut >> 6) & 511u);\n"
    "    uint depth = (tpage >> 7) & 3u;\n"
    "    if (depth == 0u)\n"
    "        return fetch(cx + int((fetch(tx + int(u >> 2), ty + int(v)) >> ((u & 3u) * 4u)) & 15u), cy);\n"
    "    if (depth == 1u)\n"
    "        return fetch(cx + int((fetch(tx + int(u >> 1), ty + int(v)) >> ((u & 1u) * 8u)) & 255u), cy);\n"
    "    return fetch(tx + int(u), ty + int(v));\n"
    "}\n"
    "vec3 rgb(uint t) { return vec3(float(t & 31u), float((t >> 5) & 31u), float((t >> 10) & 31u)); }\n"
    PC_GLSL_TEXT_DIST PC_GLSL_EMISSIVE
    "void main() {\n"
    /* A pixel's footprint in texels (text from distance texels: edges one pixel wide). */
    "    vec2 footprint = fwidth(perspective != 0 ? v_uv_persp : v_uv_affine);\n"
    "    float text_alpha = -1.0;\n"
    "    if (occlusion != 0 && v_z_affine > 0.0 && all(greaterThanEqual(gl_FragCoord.xy, occlusion_rect.xy))\n"
    "        && all(lessThan(gl_FragCoord.xy, occlusion_rect.zw))) {\n"
    "        float room = texelFetch(room_depth, ivec2(gl_FragCoord.xy), 0).r * 65536.0;\n"
    "        float z = perspective != 0 ? v_z_persp : v_z_affine;\n"
    /* Room packets (translucent room polygons) are the same mesh: almost no
     * slack; characters, decals and drop shadows get some. */
    "        float slack = v_normal.w > 0.9 ? room * 0.002 + 1.0 : room * 0.02 + 8.0;\n"
    "        if (room < 65535.0 && z > room + slack) discard;\n"
    "    }\n"
    "    uint flags = v_state.x, tpage = v_state.y, clut = v_state.z, win = v_state.w;\n"
    "    bool semi = (flags & 4u) != 0u;\n"
    "    uint mask = (flags & 8u) >> 3;\n"
    "    vec3 v_color = perspective != 0 ? v_color_persp : v_color_affine;\n"
    "    vec2 v_uv = perspective != 0 ? v_uv_persp : v_uv_affine;\n"
    "    vec3 c = v_color;\n"
    "    vec3 albedo = v_color;\n"
    "    vec4 shade = vec4(v_color, 0.5);\n"
    "    if ((flags & 1u) != 0u) {\n"
    "        uint t;\n"
    "        vec3 texel;\n"
    "        if ((flags & 16u) != 0u && ui_scale > 0) {\n"
    "            ivec2 lo = ivec2(v_bounds.xy), hi = max(ivec2(v_bounds.zw), lo);\n"
    "            ivec2 q = clamp(ivec2(floor(v_uv * float(ui_scale) + 0.0001)), lo * ui_scale, (hi + 1) * ui_scale - 1);\n"
    "            t = texelFetch(ui_atlas, q + v_ui * ui_scale, 0).r;\n"
    "            texel = rgb(t);\n"
    "            if ((t & 0x80000000u) != 0u) {\n" /* text: anti-aliased by its distance */
    "                ivec2 o = v_ui * ui_scale;\n"
    "                float d = text_distance(ui_atlas, v_uv * float(ui_scale), lo * ui_scale, (hi + 1) * ui_scale - 1, o);\n"
    "                float w = max(max(footprint.x, footprint.y), 1.0 / 64.0);\n"
    "                text_alpha = text_colour(t, d + text_darken(t, w * darkening.w, darkening.xyz), w, clut, false, texel, t);\n"
    "                if (text_alpha < 0.002) discard;\n"
    "            }\n"
    "        } else {\n"
    "            ivec2 q = ivec2(floor(v_uv + 0.0001));\n"
    /* FLAG_CLAMP (2D): the texels the PS1 samples, [min, max] (the far
     * edge is never reached: finer samples than whole pixels would take it). */
    "            if ((flags & 32u) != 0u) q = clamp(q, ivec2(v_bounds.xy), max(ivec2(v_bounds.zw), ivec2(v_bounds.xy)));\n"
    "            t = texel_at(uint(q.x) & 255u, uint(q.y) & 255u, tpage, clut, win);\n"
    "            texel = rgb(t);\n"
    "        }\n"
    "        if (filtering != 0 && v_normal.w > 0.5) {\n"
    /* Bilinear between the four nearest texels, kept inside the primitive's
     * texel bounds (pages are atlases); transparent texels drop out and the
     * pixel is cut where they dominate. */
    "            vec2 p = v_uv - 0.5;\n"
    "            vec2 f = fract(p);\n"
    "            ivec2 base = ivec2(floor(p));\n"
    "            vec3 sum = vec3(0.0);\n"
    "            float cover = 0.0;\n"
    "            for (int k = 0; k < 4; k++) {\n"
    "                ivec2 q = clamp(base + ivec2(k & 1, k >> 1), ivec2(v_bounds.xy), ivec2(v_bounds.zw));\n"
    "                uint tk = texel_at(uint(q.x) & 255u, uint(q.y) & 255u, tpage, clut, win);\n"
    "                float w = ((k & 1) != 0 ? f.x : 1.0 - f.x) * ((k >> 1) != 0 ? f.y : 1.0 - f.y);\n"
    "                if (tk != 0u) { sum += rgb(tk) * w; cover += w; }\n"
    "            }\n"
    "            if (cover < 0.5) discard;\n"
    "            texel = sum / cover;\n"
    "            if (t == 0u) t = 0x7fffu;\n" /* a kept edge pixel over a clear texel: opaque */
    "        }\n"
    "        if (t == 0u) discard;\n"
    "        semi = semi && (t & 0x8000u) != 0u;\n"
    "        mask |= t >> 15;\n"
    "        c = (flags & 2u) != 0u ? texel / 31.0 : min(texel * v_color * (255.0 / 128.0), 31.0) / 31.0;\n"
    "        albedo = texel / 31.0;\n"
    "        shade = (flags & 2u) != 0u ? vec4(vec3(128.0 / 255.0), 1.0) : vec4(v_color, 1.0);\n"
    /* Emissive texels: at least their own colour x tint x strength, never
     * darkened; the G-buffer's shade carries the emission (a 0.25, rgb / 2). */
    "        if (emissive_on != 0 && v_normal.w > 0.5 && (flags & 16u) == 0u) {\n"
    "            ivec2 eq = ivec2(floor(v_uv + 0.0001));\n"
    "            emissive_apply(uint(eq.x) & 255u, uint(eq.y) & 255u, tpage, win, t, 0u, c, albedo, shade);\n" /* packets: no scope bits */
    "        }\n"
    "    }\n"
    "    if ((pass == 1 && semi) || (pass == 2 && !semi)) discard;\n"
    /* Text: 3 its solid pixels' G-buffer and depth (opaque texels, half
     * covered and more), 4 its opaque texels' colour, 5 its translucent
     * texels' colour, by coverage (texels of a recorded frame redrawn with
     * ui_text original: whole). */
    /* FLAG_FADE (2D at an opacity, text batches): v_normal.x the opacity. */
    "    float fade = (flags & 128u) != 0u ? clamp(v_fade, 0.0, 1.0) : 1.0;\n"
    "    float claim = (flags & 128u) != 0u && v_normal.z > 0.5 ? 1.0 - 0.5 / 127.0 : 0.5;\n" /* (a ramp: UI where whole; see hw_frag.glsl) */
    "    if ((pass == 3 && (semi || fade < claim || (text_alpha >= 0.0 && text_alpha < 0.5))) || (pass == 4 && semi)\n"
    "        || (pass == 5 && !semi)) discard;\n"
    "    color = vec4(c, float(mask));\n"
    "    if (pass >= 4) color.a = (text_alpha < 0.0 ? 1.0 : text_alpha) * (pass == 5 ? text_factor : 1.0) * fade;\n"
    /* FLAG_COVER (untextured 2D shapes, BLEND_COVER): U is the coverage. */
    "    if ((flags & 65u) == 64u) {\n"
    "        float cover = clamp(v_uv.x / 256.0, 0.0, 1.0);\n"
    "        if (cover < 0.002) discard;\n"
    "        color = vec4(c, cover);\n"
    "    }\n"
    "    bool lit = v_normal.w > 0.5;\n"
    /* a: 1 room surface, 0.75 something moving (character, prop), 0 unlit */
    "    normal_out = lit ? vec4(normalize(v_normal.xyz) * 0.5 + 0.5, v_normal.w > 0.9 ? 1.0 : 0.75) : vec4(0.0);\n"
    "    albedo_out = lit ? vec4(albedo, 1.0) : vec4(0.0);\n"
    "    shade_out = lit ? shade : vec4(0.0);\n"
    "}\n";
/* Copy a native VRAM rectangle into the scaled target (uploads, LoadImage). */
static const char* upload_vertex_source =
    "#version 330 core\n"
    "uniform ivec4 rect;\n"
    "void main() {\n"
    "    vec2 p = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "    vec2 xy = vec2(rect.xy) + p * vec2(rect.zw);\n"
    "    gl_Position = vec4(xy.x / 512.0 - 1.0, xy.y / 256.0 - 1.0, 0.0, 1.0);\n"
    "}\n";
static const char* upload_fragment_source =
    "#version 330 core\n"
    "out vec4 color;\n"
    "uniform usampler2D vram;\n"
    "uniform vec2 scale;\n"
    "void main() {\n"
    "    ivec2 p = ivec2(floor(gl_FragCoord.xy / scale));\n"
    "    uint t = texelFetch(vram, ivec2(p.x & 1023, p.y & 511), 0).r;\n"
    "    color = vec4(float(t & 31u), float((t >> 5) & 31u), float((t >> 10) & 31u), 31.0 * float(t >> 15)) / 31.0;\n"
    "}\n";

/* Depth for post effects: written in draw order (the PS1 sorts back to
 * front), never tested. 2D primitives write 0 (nearest), fills reset to 1. */
static void make_depth(GLuint fbo, GLuint* texture)
{
    gl_GenTextures(1, texture);
    gl_BindTexture(GL_TEXTURE_2D, *texture);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl_TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, 1024 * pc_hw_scale_x, 512 * pc_hw_scale, 0,
        GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
    gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl_FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, *texture, 0);
}
static GLuint make_color(GLenum attachment)
{
    GLuint texture;
    gl_GenTextures(1, &texture);
    gl_BindTexture(GL_TEXTURE_2D, texture);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1024 * pc_hw_scale_x, 512 * pc_hw_scale, 0, GL_RGBA,
        GL_UNSIGNED_BYTE, NULL);
    gl_FramebufferTexture2D(GL_FRAMEBUFFER, attachment, GL_TEXTURE_2D, texture, 0);
    return texture;
}
static void make_gbuffer(GLuint fbo, GLuint* normal, GLuint* albedo, GLuint* shade)
{
    gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
    *normal = make_color(GL_COLOR_ATTACHMENT1);
    *albedo = make_color(GL_COLOR_ATTACHMENT2);
    *shade = make_color(GL_COLOR_ATTACHMENT3);
    gl_DrawBuffers(4, all_buffers);
    static const float zero[4] = { 0, 0, 0, 0 };
    gl_ClearBufferfv(GL_COLOR, 1, zero);
    gl_ClearBufferfv(GL_COLOR, 2, zero);
    gl_ClearBufferfv(GL_COLOR, 3, zero);
}
static void make_target(GLuint* texture, GLuint* fbo)
{
    gl_GenTextures(1, texture);
    gl_BindTexture(GL_TEXTURE_2D, *texture);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1024 * pc_hw_scale_x, 512 * pc_hw_scale, 0, GL_RGBA,
        GL_UNSIGNED_BYTE, NULL);
    gl_GenFramebuffers(1, fbo);
    gl_BindFramebuffer(GL_FRAMEBUFFER, *fbo);
    gl_FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *texture, 0);
}

/* The replay target: a second colour/G-buffer/depth set that interpolated
 * frames are drawn into (see "frame interpolation" below). */
static struct {
    GLuint fbo, color, normal, albedo, shade, depth;
} replay, ui_target;
/* Nonzero only while emitting present-time UI through the triangle path. */
static GLuint ui_pass_fbo;
static struct {
    unsigned frame, sequence;
    int rect[4], valid, overlay;
    int replayed; /* its scene is the replay target's (present_ui drew the frame again under its records) */
    unsigned redrawn; /* that frame's recording (its seq), 0 for an in-between's */
    GLuint source;
    float time, figure_fade, fade_time; /* (the fade the model figure was drawn at: a present at another level redraws; the image's moment for a published fade layer) */
} ui_image;
/* The scene of the image presented is the replay target's: an in-between, or a game frame present_ui drew again with its UI records among the
 * draws. The lighting's inputs (GI, probes, fog) are read from that target's G-buffer, which is the picture's own (a talk bubble composed among
 * the draws covers the room there; the live target has no bubble). */
static int scene_replayed;
/* The recording present_ui drew again for the picture under the UI (its seq; 0: the picture is a target as the game or the in-between left it). */
static unsigned scene_redrawn;
/* The recording whose picture is on screen (its seq; 0: none): the one that drew the buffer shown. */
static unsigned scene_shown;

static void make_ui_target(void)
{
    make_target(&ui_target.color, &ui_target.fbo);
    make_depth(ui_target.fbo, &ui_target.depth);
    make_gbuffer(ui_target.fbo, &ui_target.normal, &ui_target.albedo, &ui_target.shade);
}
static void drop_ui_target(void)
{
    if (ui_target.fbo) {
        const GLuint textures[] = { ui_target.color, ui_target.normal, ui_target.albedo, ui_target.shade, ui_target.depth };
        gl_DeleteFramebuffers(1, &ui_target.fbo);
        gl_DeleteTextures(5, textures);
        memset(&ui_target, 0, sizeof ui_target);
    }
}
static void make_replay_target(void)
{
    make_target(&replay.color, &replay.fbo);
    make_depth(replay.fbo, &replay.depth);
    make_gbuffer(replay.fbo, &replay.normal, &replay.albedo, &replay.shade);
}
typedef enum { FORGET_ALL, FORGET_KEEP_RECORDS } forget_kind;
static void forget_recordings(forget_kind kind);
static unsigned long long recordings_forgotten; /* forget_recordings: the replay's frames let go (render_stats) */
static void cut_presented(void);
static void open_first_recording(void);
/* The native lists' own depth (occlusion of the packets drawn after them). */
static void make_room_depth(void)
{
    gl_GenFramebuffers(1, &room_depth_fbo);
    make_depth(room_depth_fbo, &room_depth_texture);
    gl_DrawBuffer(GL_NONE);
    gl_ReadBuffer(GL_NONE);
    gl_GenFramebuffers(1, &room_key_fbo);
    make_depth(room_key_fbo, &room_key_texture);
    gl_DrawBuffer(GL_NONE);
    gl_ReadBuffer(GL_NONE);
    gl_GenFramebuffers(1, &room_only_fbo);
    make_depth(room_only_fbo, &room_only_texture);
    gl_DrawBuffer(GL_NONE);
    gl_ReadBuffer(GL_NONE);
}
/* The colour/G-buffer textures of a target with room_depth as the depth:
 * where object lists draw. */
static void make_object_fbo(GLuint* fbo, GLuint color, GLuint normal, GLuint albedo, GLuint shade)
{
    gl_GenFramebuffers(1, fbo);
    gl_BindFramebuffer(GL_FRAMEBUFFER, *fbo);
    GLuint textures[4] = { color, normal, albedo, shade };
    for (int i = 0; i < 4; i++)
        gl_FramebufferTexture2D(GL_FRAMEBUFFER, all_buffers[i], GL_TEXTURE_2D, textures[i], 0);
    gl_FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, room_depth_texture, 0);
    gl_DrawBuffers(4, all_buffers);
    if (gl_CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "[gpu] object target incomplete: native objects off\n");
        gl_DeleteFramebuffers(1, fbo);
        *fbo = 0;
    }
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}
static void make_object_fbos(void)
{
    gl_GenFramebuffers(1, &before_fbo);
    make_depth(before_fbo, &before_texture);
    gl_DrawBuffer(GL_NONE);
    gl_ReadBuffer(GL_NONE);
    make_object_fbo(&object_fbo, target_texture, normal_texture, albedo_texture, shade_texture);
    make_object_fbo(&object_replay_fbo, replay.color, replay.normal, replay.albedo, replay.shade);
}

/* Called once the GL context exists. ROOD_SCALE picks the internal resolution
 * multiple (1-8, default 4); ROOD_SCALE=0 disables the hardware path. */
void pc_hw_init_now(void)
{ PC_HW_METER(init);
    const char* backend = getenv("ROOD_RENDERER");
    if (backend && !strcmp(backend, "null")) {
        /* No graphics target, even if called explicitly; the texture memory is kept all the same (no draws reach it). */
        pc_tex_init_store(&texture_versions);
        pc_hw_store = 1;
        return;
    }
    const char* setting = getenv("ROOD_SCALE");
    int scale = setting ? atoi(setting) : 4;
    pc_hw_scale = scale < 1 ? 1 : scale > 8 ? 8 : scale; /* (there is no CPU rasterizer to fall back to: ROOD_SCALE 0 is 1) */
    pc_hw_scale_x = pc_hw_scale;
    pc_hw_scale_setting = pc_hw_scale;
    if (setting && pc_settings_env_override)
        pc_settings_env_override("internal_resolution"); /* not saved as the user's (project_settings.cpp) */
    pc_tex_init_store(&texture_versions);
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        int corner[2];
        target_corner(&hw_frames, corner);
        pc_vk_hw_set_extent(corner[0], corner[1]); /* (the targets are made at it) */
        target_w = corner[0], target_h = corner[1];
        if (!pc_vk_hw_init(pc_hw_scale, sizeof(hw_vertex)))
            return;
        /* GL names become tokens for the Vulkan targets (vk_hooks.h). */
        target_fbo = target_texture = VK_TOKEN_LIVE;
        replay.fbo = replay.color = VK_TOKEN_REPLAY;
        room_depth_fbo = room_depth_texture = VK_TOKEN_ROOM_DEPTH;
        before_fbo = before_texture = VK_TOKEN_BEFORE;
        object_fbo = VK_TOKEN_OBJECT;
        object_replay_fbo = VK_TOKEN_OBJECT_REPLAY;
        native_texture = VK_TOKEN_VRAM;
        goto natives;
    }
#endif
    draw_program = pc_gl_program(draw_vertex_source, draw_fragment_source);
    upload_program = pc_gl_program(upload_vertex_source, upload_fragment_source);
    if (!draw_program || !upload_program)
        return;
    u_draw_pass = gl_GetUniformLocation(draw_program, "pass");
    u_draw_vram = gl_GetUniformLocation(draw_program, "vram");
    u_draw_perspective = gl_GetUniformLocation(draw_program, "perspective");
    u_draw_filtering = gl_GetUniformLocation(draw_program, "filtering");
    u_draw_occlusion = gl_GetUniformLocation(draw_program, "occlusion");
    u_draw_occlusion_rect = gl_GetUniformLocation(draw_program, "occlusion_rect");
    u_draw_room_depth = gl_GetUniformLocation(draw_program, "room_depth");
    u_draw_ui_scale = gl_GetUniformLocation(draw_program, "ui_scale");
    u_draw_ui_atlas = gl_GetUniformLocation(draw_program, "ui_atlas");
    u_draw_text_factor = gl_GetUniformLocation(draw_program, "text_factor");
    u_draw_darkening = gl_GetUniformLocation(draw_program, "darkening");
    u_draw_emissive_map = gl_GetUniformLocation(draw_program, "emissive_map");
    u_draw_emissive_on = gl_GetUniformLocation(draw_program, "emissive_on");
    gl_UseProgram(draw_program);
    gl_Uniform1i(u_draw_room_depth, 1); /* never unit 0 (the VRAM usampler) */
    gl_Uniform1i(u_draw_ui_atlas, 2);
    gl_Uniform1i(u_draw_emissive_map, 7);
    gl_UseProgram(0);
    u_upload_vram = gl_GetUniformLocation(upload_program, "vram");
    u_upload_rect = gl_GetUniformLocation(upload_program, "rect");
    u_upload_scale = gl_GetUniformLocation(upload_program, "scale");

    gl_GenTextures(1, &native_texture);
    gl_BindTexture(GL_TEXTURE_2D, native_texture);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl_TexImage2D(GL_TEXTURE_2D, 0, GL_R16UI, 1024, 512, 0, GL_RED_INTEGER, GL_UNSIGNED_SHORT, NULL);
    make_target(&target_texture, &target_fbo);
    make_depth(target_fbo, &depth_texture);
    make_gbuffer(target_fbo, &normal_texture, &albedo_texture, &shade_texture);
    if (gl_CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "[gpu] %dx render target unavailable; using native presentation\n",
            pc_hw_scale);
        gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
        return;
    }
    gl_ClearColor(0, 0, 0, 0);
    gl_ClearDepth(1.0);
    gl_Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    make_target(&copy_texture, &copy_fbo);
    make_replay_target();
    make_room_depth();
    make_object_fbos();
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
#ifdef ROOD_VULKAN
natives:
#endif
    {
        const char* rate = getenv("ROOD_PRESENT_RATE");
        if (rate) {
            pc_present_rate = atoi(rate) < 0 ? 0 : atoi(rate) > 8 ? 8 : atoi(rate); /* 0: match the display */
            if (pc_settings_env_override)
                pc_settings_env_override("present_rate");
        }
        const char* snap = getenv("ROOD_VERTEX_SNAP");
        if (snap) {
            pc_vertex_snap = atoi(snap) != 0;
            if (pc_settings_env_override)
                pc_settings_env_override("vertex_snap");
        }
        const char* native = getenv("ROOD_NATIVE_ROOM_ORDER");
        if (native) {
            pc_native_room_order = atoi(native) != 0;
            if (pc_settings_env_override)
                pc_settings_env_override("native_room_order");
        }
    }
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        pc_hw_active = 1;
        open_first_recording();
        fprintf(stderr, "[gpu] hardware rasterizer at %dx (%dx%d target: to the frames' far corner), Vulkan\n", pc_hw_scale,
            target_w * pc_hw_scale_x, target_h * pc_hw_scale);
        return;
    }
#endif

    gl_GenBuffers(1, &vertex_buffer);
    gl_GenVertexArrays(1, &vertex_array);
    gl_GenVertexArrays(1, &empty_array);
    gl_BindVertexArray(vertex_array);
    gl_BindBuffer(GL_ARRAY_BUFFER, vertex_buffer);
    gl_EnableVertexAttribArray(0);
    gl_VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(hw_vertex), (void*)offsetof(hw_vertex, x));
    gl_EnableVertexAttribArray(1);
    gl_VertexAttribIPointer(1, 4, GL_UNSIGNED_BYTE, sizeof(hw_vertex), (void*)offsetof(hw_vertex, r));
    gl_EnableVertexAttribArray(2);
    gl_VertexAttribIPointer(2, 2, GL_UNSIGNED_SHORT, sizeof(hw_vertex), (void*)offsetof(hw_vertex, u));
    gl_EnableVertexAttribArray(3);
    gl_VertexAttribIPointer(3, 2, GL_UNSIGNED_SHORT, sizeof(hw_vertex), (void*)offsetof(hw_vertex, tpage));
    gl_EnableVertexAttribArray(4);
    gl_VertexAttribIPointer(4, 1, GL_UNSIGNED_INT, sizeof(hw_vertex), (void*)offsetof(hw_vertex, window));
    gl_EnableVertexAttribArray(5);
    gl_VertexAttribPointer(5, 4, GL_BYTE, GL_TRUE, sizeof(hw_vertex), (void*)offsetof(hw_vertex, nx));
    gl_EnableVertexAttribArray(6);
    gl_VertexAttribIPointer(6, 4, GL_UNSIGNED_BYTE, sizeof(hw_vertex), (void*)offsetof(hw_vertex, uv_min));
    gl_EnableVertexAttribArray(7);
    gl_VertexAttribIPointer(7, 2, GL_SHORT, sizeof(hw_vertex), (void*)offsetof(hw_vertex, ui));
    gl_BindVertexArray(0);
    pc_hw_active = 1;
    open_first_recording();
    fprintf(stderr, "[gpu] hardware rasterizer at %dx (%dx%d VRAM target)\n", pc_hw_scale,
        1024 * pc_hw_scale_x, 512 * pc_hw_scale);
}

/* Replay statistics (RPC vram_stream "renderer"): frames drawn as interpolated, batches redrawn with undone writes, batches
 * that fell back to B's pixels, recordings finished valid / invalidated by writes. */
struct { unsigned long long replays, valid, invalid_overlap, invalid_count; } pc_hw_stats;
/* A draw record's drawing area is now the target's alone: game VRAM lacks what it drew until something reads it back (the stale
 * rectangles, below). The producer marked its own set when it recorded it (hw_cmd.c). */
static void mark_stale_kind(const int* clip, int kind);
void pc_hw_mark_drawn(const int* clip)
{ PC_HW_METER(mark_drawn);
    mark_stale_kind(clip, PC_STALE_DRAWN);
}
/* The primitive's own copies are done with: at the next primitive's sampling, a textured primitive drawn without one, an upload, and the
 * target's texture space restored (the texture memory under them changes). A native list, a translucent list or the rays' refresh does
 * not end them: they leave the texture memory as it is, and a primitive's triangles drawn after one still read its capture (as they did
 * when those ended them only to upload the OpenGL VRAM image's dirty bands, and only when there were some). */
static void own_fold(void)
{
    own_active = 0;
    capture_taken = 0;
}

/* ---- emissive texels ---- */

/* The slot map (emissive.h, emissive.glsl): matched and uploaded before a
 * game frame's first draw (replays draw with the newest). */
static GLuint emissive_texture;
static int emissive_shader_on;
static uint32_t emissive_frame = 0xffffffffu;
static void emissive_sync(void)
{
    uint32_t frame = render_frame_serial();
    /* Once per game frame, and at once on a setting or catalog change (a
     * paused game's redraws show it). */
    if (frame == emissive_frame && !pc_emissive_pending())
        return;
    emissive_frame = frame;
    int r0, r1;
    uint64_t cost = pc_cost_begin();
    emissive_shader_on = pc_emissive_sync(&r0, &r1);
    pc_cost_end(PC_COST_EMISSIVE, cost);
    const uint8_t* map = pc_emissive_map();
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        if (r1 > r0)
            pc_vk_hw_upload_emissive(map, r0, r1);
        const uint8_t* planes = NULL;
        int m0, m1;
        /* (the actors' images' key cells follow the planes: image_cells.h) */
        pc_image_cells_planes cells = { map, NULL, NULL, 1, r0, r1, 512, 0, 512, 0 };
        if (pc_material_rows(&planes, &m0, &m1)) {
            pc_vk_hw_upload_material(planes, m0, m1);
            cells.material_row0 = m0, cells.material_row1 = m1;
        }
        cells.material = planes;
        if (pc_tint_rows(&planes, &m0, &m1)) {
            pc_vk_hw_upload_tint(planes, m0, m1);
            cells.tint_row0 = m0, cells.tint_row1 = m1;
        }
        cells.tint = planes;
        pc_image_cells_sync(&cells);
        const uint8_t* variants = NULL;
        int variant_rows;
        if (pc_material_variants(&variants, &variant_rows))
            pc_vk_hw_upload_variants(variants, variant_rows);
        const uint8_t* detail_tiles = NULL;
        int detail_rows = 0;
        if (pc_material_detail_tiles && pc_material_detail_tiles(&detail_tiles, &detail_rows))
            pc_vk_hw_upload_detail_tiles(detail_tiles, detail_rows);
        return;
    }
#endif
    if (!emissive_texture) {
        gl_GenTextures(1, &emissive_texture);
        gl_BindTexture(GL_TEXTURE_2D, emissive_texture);
        gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        gl_TexImage2D(GL_TEXTURE_2D, 0, GL_R8UI, PC_EMISSIVE_MAP_W, PC_EMISSIVE_MAP_H, 0, GL_RED_INTEGER,
            GL_UNSIGNED_BYTE, NULL);
        r0 = 0, r1 = PC_EMISSIVE_MAP_H;
    }
    if (r1 > r0) {
        gl_BindTexture(GL_TEXTURE_2D, emissive_texture);
        gl_PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        gl_TexSubImage2D(GL_TEXTURE_2D, 0, 0, r0, PC_EMISSIVE_MAP_W, r1 - r0, GL_RED_INTEGER, GL_UNSIGNED_BYTE,
            map + (size_t)r0 * PC_EMISSIVE_MAP_W);
        gl_PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    }
}
/* For render.c's native lists: the map's texture (OpenGL) and whether the
 * shaders should read it. */
/* The frame's emissive state (T1 R1): the renderer brings the map up to date once where a game frame's draws begin (a batch, a
 * native list), and the draw code reads the value, never a hook. */
static void pc_hw_emissive_frame(void) { emissive_sync(); }
int pc_hw_emissive(unsigned* texture)
{
    if (texture)
        *texture = emissive_texture;
    return emissive_shader_on;
}

/* ---- batching ---- */

static void set_scissor(const int* clip)
{
    int r[4];
    frame_target_rect(-1, clip, r);
    gl_Enable(GL_SCISSOR_TEST);
    gl_Scissor(r[0], r[1], r[2], r[3]);
}
static void set_blend(int mode)
{
    gl_Enable(GL_BLEND);
    gl_BlendEquation(mode == 2 ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD);
    switch (mode) {
    case 0: /* B/2 + F/2 */
        gl_BlendColor(0, 0, 0, 0.5f);
        gl_BlendFunc(GL_CONSTANT_ALPHA, GL_CONSTANT_ALPHA);
        break;
    case 3: /* B + F/4 */
        gl_BlendColor(0, 0, 0, 0.25f);
        gl_BlendFunc(GL_CONSTANT_ALPHA, GL_ONE);
        break;
    default: /* B + F, B - F */
        gl_BlendFunc(GL_ONE, GL_ONE);
        break;
    }
}
static void issue_batch(void);
static void draw_batch(GLuint fbo, const hw_vertex* vertices, int count, int blend, const int* clip)
{
    /* Text drawn three ways (TEXT_TAG_*): the way the options choose now. */
    {
        uint32_t drop = !(pc_ui_text_layout_on(pc_hw_scale) && pc_ui_upscale_draw_factor())
                          ? TEXT_TAG_CELL | TEXT_TAG_LINE
                          : PC_UI_DRAW_SETTING(layout, pc_ui_text_layout) == PC_UI_TEXT_LAYOUT_LINE ? TEXT_TAG_GLYPH | TEXT_TAG_CELL
                                                                        : TEXT_TAG_GLYPH | TEXT_TAG_LINE;
        int i = 0;
        while (i < count && !(vertices[i].window & drop))
            i += 3;
        if (i < count) {
            static hw_vertex kept[MAX_VERTICES];
            int n = 0;
            for (i = 0; i + 2 < count; i += 3)
                if (!(vertices[i].window & drop)) {
                    memcpy(kept + n, vertices + i, 3 * sizeof *kept);
                    n += 3;
                }
            if (!n)
                return;
            vertices = kept, count = n;
        }
    }
    /* MSAA: inside the scope the twins take it (2D at the pixel centres). */
    int centre = 0;
    if (ms_holds(fbo, clip)) {
        fbo = ms_target(0);
        for (int i = 0; i < count && !centre; i++)
            centre = vertices[i].z <= 0.0f;
    } else if (ms_scope == fbo)
        ms_end();
    emissive_sync();
    unresolved_batch(vertices, count, blend >= BLEND_TEXT && blend < BLEND_TEXT_TARGET);
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        pc_vk_hw_draw_batch(fbo, vertices, count, blend, clip, occlusion_on, occlusion_rect);
        return;
    }
#endif
    gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl_Viewport(0, 0, 1024 * pc_hw_scale_x, 512 * pc_hw_scale);
    set_scissor(clip);
    gl_UseProgram(draw_program);
    gl_ActiveTexture(GL_TEXTURE0);
    gl_BindTexture(GL_TEXTURE_2D, native_texture);
    gl_Uniform1i(u_draw_vram, 0);
    gl_BindVertexArray(vertex_array);
    gl_BindBuffer(GL_ARRAY_BUFFER, vertex_buffer);
    gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(count * sizeof(hw_vertex)), vertices, GL_STREAM_DRAW);
    gl_Uniform1i(u_draw_perspective, pc_hw_draw_perspective);
    gl_Uniform1i(u_draw_filtering, pc_hw_draw_filter);
    {
        GLuint atlas = pc_ui_upscale_gl_texture();
        gl_Uniform1i(u_draw_ui_scale, atlas ? pc_ui_upscale_draw_factor() : 0);
        float darkening[3];
        pc_ui_text_darkening(darkening);
        gl_Uniform4f(u_draw_darkening, darkening[0], darkening[1], darkening[2],
            (float)pc_hw_scale * pc_hw_native_per_output_now());
        gl_ActiveTexture(GL_TEXTURE2);
        gl_BindTexture(GL_TEXTURE_2D, atlas ? atlas : native_texture);
        gl_ActiveTexture(GL_TEXTURE7);
        gl_BindTexture(GL_TEXTURE_2D, emissive_texture);
        gl_ActiveTexture(GL_TEXTURE0);
        gl_Uniform1i(u_draw_emissive_on, emissive_shader_on);
    }
    gl_Uniform1i(u_draw_occlusion, occlusion_on);
    if (occlusion_on) {
        gl_Uniform4f(u_draw_occlusion_rect, (float)(occlusion_rect[0] * pc_hw_scale_x), (float)(occlusion_rect[1] * pc_hw_scale),
            (float)((occlusion_rect[0] + occlusion_rect[2]) * pc_hw_scale_x), (float)((occlusion_rect[1] + occlusion_rect[3]) * pc_hw_scale));
        gl_ActiveTexture(GL_TEXTURE1);
        gl_BindTexture(GL_TEXTURE_2D, room_depth_texture);
        gl_ActiveTexture(GL_TEXTURE0);
    }
    gl_Disable(GL_BLEND);
    if (centre) /* every sample written as single-sampled (coverage at the pixel centre) */
        gl_Disable(GL_MULTISAMPLE);
    gl_Enable(GL_DEPTH_TEST); /* GL_ALWAYS: write depth in draw order, never reject */
    gl_DepthFunc(GL_ALWAYS);
    gl_DepthMask(GL_TRUE);
    if (blend < 0) {
        gl_Uniform1i(u_draw_pass, 0);
        gl_DrawArrays(GL_TRIANGLES, 0, count);
    } else if (blend >= BLEND_TEXT) {
        /* Text from distance texels: its solid pixels (opaque texels half
         * covered and more) mark the G-buffer and depth as UI, as 2D does;
         * then its colour over the target by coverage (the mask bit kept),
         * opaque texels "over", translucent ones by the PS1 mode. */
        int mode = (blend - BLEND_TEXT) & 7;
        gl_ColorMaski(0, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gl_Uniform1i(u_draw_pass, 3);
        gl_DrawArrays(GL_TRIANGLES, 0, count);
        gl_DepthMask(GL_FALSE);
        gl_ColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
        for (GLuint i = 1; i < 4; i++)
            gl_ColorMaski(i, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gl_Enable(GL_BLEND);
        gl_BlendEquation(GL_FUNC_ADD);
        gl_BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        gl_Uniform1i(u_draw_pass, 4);
        gl_DrawArrays(GL_TRIANGLES, 0, count);
        if (mode < 4) {
            gl_BlendEquation(mode == 2 ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD);
            gl_BlendFunc(GL_SRC_ALPHA, mode == 0 ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE);
            gl_Uniform1f(u_draw_text_factor, mode == 0 ? 0.5f : mode == 3 ? 0.25f : 1.0f);
            gl_Uniform1i(u_draw_pass, 5);
            gl_DrawArrays(GL_TRIANGLES, 0, count);
        }
        gl_Disable(GL_BLEND);
        for (GLuint i = 0; i < 4; i++)
            gl_ColorMaski(i, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    } else if (blend == BLEND_FADE || blend == BLEND_FADE_ADD) {
        /* A screen fade: subtracted (or added) from what is not 3D under it only
         * (depth 0, and far: drawn twice, pc_hw_triangle). */
        set_blend(blend == BLEND_FADE_ADD ? 1 : 2);
        gl_DepthFunc(GL_EQUAL);
        gl_DepthMask(GL_FALSE);
        for (GLuint i = 1; i < 4; i++)
            gl_ColorMaski(i, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gl_Uniform1i(u_draw_pass, 2);
        gl_DrawArrays(GL_TRIANGLES, 0, count);
        gl_Disable(GL_BLEND);
        for (GLuint i = 1; i < 4; i++)
            gl_ColorMaski(i, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    } else if (blend == BLEND_COVER) {
        /* Coverage over the target (anti-aliased 2D shapes): colour only,
         * the mask bit (alpha) and the surface behind kept, depth "UI". */
        gl_Enable(GL_BLEND);
        gl_BlendEquation(GL_FUNC_ADD);
        gl_BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        gl_ColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
        gl_ColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gl_ColorMaski(2, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gl_ColorMaski(3, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gl_Uniform1i(u_draw_pass, 2);
        gl_DrawArrays(GL_TRIANGLES, 0, count);
        gl_Disable(GL_BLEND);
        for (GLuint i = 0; i < 4; i++)
            gl_ColorMaski(i, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    } else {
        gl_Uniform1i(u_draw_pass, 1);
        gl_DrawArrays(GL_TRIANGLES, 0, count);
        set_blend(blend & 3);
        /* Translucent texels keep the depth behind them and the surface
         * behind them. 2D ones replace it with "UI" (unlit, no haze), except
         * additive ones: effect sprites only add light, and marked as UI
         * they cut dark holes in the haze in their own shapes. */
        int additive = (blend & 3) == 1 || (blend & 3) == 3;
        gl_DepthMask(blend >= 4 && !additive ? GL_TRUE : GL_FALSE);
        gl_ColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gl_ColorMaski(2, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gl_ColorMaski(3, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gl_Uniform1i(u_draw_pass, 2);
        gl_DrawArrays(GL_TRIANGLES, 0, count);
        gl_Disable(GL_BLEND);
        gl_ColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        gl_ColorMaski(2, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        gl_ColorMaski(3, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    gl_DepthMask(GL_TRUE);
    gl_Disable(GL_DEPTH_TEST);
    gl_Enable(GL_MULTISAMPLE);
    gl_BindVertexArray(0);
    gl_Disable(GL_SCISSOR_TEST);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}
/* Translucent markers reached in a row that continue each other's range of
 * one list (a model's buckets, far to near) draw as one range: pending
 * until anything else draws. */
static struct {
    uint32_t list;
    int first, count, clip[4], ox, oy, mask;
    unsigned window;
    size_t placement_first;
    int frame; /* (its drawing area's: primitive_frame) */
} pending_translucent;
static int has_pending_translucent;
static int draw_translucent(GLuint fbo, uint32_t list, int first, int count, const int* clip, int ox, int oy,
    unsigned window, int mask, const render_camera* camera, float t);
static void record_translucent(uint32_t list, int first, int count, const int* clip, int ox, int oy, unsigned window,
    int mask, size_t placement_first, int frame);
static size_t photo_place_translucent(uint32_t list, int first, int count);
static int overlay_on, overlay_count;
static void overlay_hold(void);
/* What the composed image's records drew into the replay so far (VRAM pixels x0, y0, x1, y1; empty: x1 <= x0): a screen copy that reads it
 * reads them (replay_frame). */
static int replay_records[4];
/* The game-frame pictures a copy of the other frame buffer reads (MENU5's afterimage: the Map's last frame, darkened under the new one). A
 * recording that makes such a copy is composed again at its own moment (t = 1, its records drawn in) when it is closed, and its buffer's area
 * kept (keep_frame), by its recording: a copy reads the recording just before its own, the same at every image of a game frame (an in-between,
 * the tick's image, the frame on screen composed again), at any display rate and whatever was presented. The last three are kept (the frame
 * on screen and the one before it, the newest): a slot a recording. Forgotten when the game's state is put back (a state load, rewind,
 * engine reload: resync_texture_memory), not with the recordings: they are the frames' own pictures, kept at any scale (read resampled after
 * a new one) and whatever the text atlas did; forgotten at a new scale, the afterimage read the live capture for a frame (the game's packets,
 * not the records: the Map's rooms) and the trail started again. Which one a copy reads: kept_frames.h. */
static struct {
    uint32_t seq;
    int valid;
    int frame, local[4];     /* the buffer's area kept: in that frame's units (-1: where it lay), */
    pc_frames_state frames; /* with the frames as they were when it was kept (placed with them: frame_rect_in) */
} kept_frames[3];
/* The recording forgotten mid-frame last (forget_recordings: a new scale, the text atlas starting afresh; kept_frames.h), if any. */
static uint32_t kept_cut;
static int kept_cut_valid;
/* The slot a copy in the recording after `seq` reads over texels r (x0, y0, x1, y1 where they lie) and the part of r it holds (out), and
 * where that slot's picture lies (`at`: x, y); -1: none. */
static int kept_part(uint32_t seq, const int* r, int* out, int at[2])
{
    pc_kept_frame placed[3];
    for (int i = 0; i < 3; ++i) {
        placed[i] = (pc_kept_frame){ kept_frames[i].seq, { 0, 0, 0, 0 }, kept_frames[i].valid };
        frame_rect_in(&kept_frames[i].frames, kept_frames[i].frame, kept_frames[i].local, placed[i].rect);
    }
    const int16_t texels[4] = { (int16_t)r[0], (int16_t)r[1], (int16_t)r[2], (int16_t)r[3] };
    const int slot = pc_kept_frame_pick(placed, 3, seq, kept_cut, kept_cut_valid, texels, out);
    if (slot >= 0)
        at[0] = placed[slot].rect[0], at[1] = placed[slot].rect[1];
    return slot;
}
static void replay_records_note(const hw_vertex* v, int count)
{
    for (int i = 0; i < count; ++i) {
        const int x = (int)floorf(v[i].x), y = (int)floorf(v[i].y);
        if (replay_records[2] <= replay_records[0])
            replay_records[0] = x, replay_records[1] = y, replay_records[2] = x + 1, replay_records[3] = y + 1;
        replay_records[0] = x < replay_records[0] ? x : replay_records[0], replay_records[1] = y < replay_records[1] ? y : replay_records[1];
        replay_records[2] = x + 1 > replay_records[2] ? x + 1 : replay_records[2], replay_records[3] = y + 1 > replay_records[3] ? y + 1 : replay_records[3];
    }
}
static void overlay_bake_under(const hw_vertex* v, int count, const int* clip);
static int overlay_bake_rect(int x0, int y0, int x1, int y1);
static void overlay_bake_all(void);
/* Held text being drawn by overlay_draw_picked, which flush() reaches before it draws what is batched: no flush then (it would draw the batch
 * before the text baked under it, and bake again); a palette fill for the text moves no table entry the batch reads (tex_table_may_move). */
static int tex_quiet;
static void restart_atlas(int whole);
static int asked_atlas_full(int kind);
static void flush(void)
{
    if (tex_quiet)
        return; /* (the bake's own flush draws the batch after it) */
    if (text_piece_count && !text_emitting)
        text_run_flush(); /* buffered text first: it was drawn before what follows */
    if (batch_count && !ui_pass_fbo && space_check_on()) { /* (what it draws: its vertices' box in its drawing area) */
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (int i = 0; i < batch_count; i++) {
            x0 = batch[i].x < x0 ? batch[i].x : x0, y0 = batch[i].y < y0 ? batch[i].y : y0;
            x1 = batch[i].x > x1 ? batch[i].x : x1, y1 = batch[i].y > y1 ? batch[i].y : y1;
        }
        int a0 = (int)floorf(x0), b0 = (int)floorf(y0), a1 = (int)ceilf(x1), b1 = (int)ceilf(y1);
        a0 = a0 > batch_clip[0] ? a0 : batch_clip[0], b0 = b0 > batch_clip[1] ? b0 : batch_clip[1];
        a1 = a1 < batch_clip[0] + batch_clip[2] ? a1 : batch_clip[0] + batch_clip[2];
        b1 = b1 < batch_clip[1] + batch_clip[3] ? b1 : batch_clip[1] + batch_clip[3];
        space_check("a draw", a0, b0, a1 - a0, b1 - b0);
    }
    if (batch_count) {
        pc_ui_upscale_prepare(); /* the magnified 2D regions it samples */
        if (overlay_on && batch_blend >= BLEND_TEXT && batch_blend < BLEND_TEXT_TARGET)
            overlay_hold();
        else if (ui_pass_fbo) {
            overlay_bake_under(batch, batch_count, batch_clip);
            if (ui_pass_fbo == replay.fbo)
                replay_records_note(batch, batch_count);
            draw_batch(ui_pass_fbo, batch, batch_count, batch_blend, batch_clip);
        } else {
            overlay_bake_under(batch, batch_count, batch_clip);
            issue_batch();
        }
        batch_count = 0;
    }
    if (has_pending_translucent) {
        has_pending_translucent = 0;
        const typeof(pending_translucent)* t = &pending_translucent;
        space_check("a translucent native list", t->clip[0], t->clip[1], t->clip[2], t->clip[3]);
        overlay_bake_rect(t->clip[0], t->clip[1], t->clip[0] + t->clip[2], t->clip[1] + t->clip[3]);
        if (draw_translucent(target_fbo, t->list, t->first, t->count, t->clip, t->ox, t->oy, t->window, t->mask, NULL,
                1.0f))
            record_translucent(t->list, t->first, t->count, t->clip, t->ox, t->oy, t->window, t->mask,
                t->placement_first, t->frame);
    }
    if (!tex_pass_open)
        ++tex_pass_serial; /* (all that was resolved is drawn) */
}
static void tex_pass_begin(void) { ++tex_pass_open; }
static void tex_pass_end(void)
{
    if (!--tex_pass_open && !batch_count)
        ++tex_pass_serial;
}
/* ---- text at the window's resolution (ui_text_overlay) ----
 *
 * Text and icons from distance texels (BLEND_TEXT) drawn into the target
 * are anti-aliased at the internal resolution; a window larger than that
 * scales them up again (4x internal in a window six times the PS1's: a
 * pixel and a half each, nearest), a smaller one resamples them (and FXAA
 * has softened their edges first). With the overlay on and the window not
 * exactly the target's resolution, such batches are held back instead (overlay[]) and drawn
 * by the presenters at the window's own resolution over the finished
 * picture (pc_hw_text_overlay). The order of drawing stays the game's: a
 * held-back triangle is drawn into the target ("baked", with its original
 * submission key) as soon as anything else would draw where it is
 * (a primitive, a fill, an upload or copy, a native list) or anything reads
 * that area (a copy's source, a readback to native VRAM); one nothing came
 * near is still on top of the picture at the end of the frame, so drawing
 * it last, finer, is the same picture. Redraws of a recorded frame (RPC
 * ui_upscale redraw) draw the held-back text into it, dumps of the target
 * bake it first. */
#define OVERLAY_MAX 16384 /* triangles, the most ever held: the arrays grow from 4,096 as text is held; the busiest menu holds 3,500 (score), the rest 1,500 or fewer */
typedef struct {
    hw_vertex v[3];
    int clip[4];      /* its drawing area */
    int blend;        /* BLEND_TEXT + mode */
    int box[4];       /* x0, y0, x1, y1 (exclusive): where it can draw, VRAM pixels, a pixel around */
    unsigned char photo_layer; /* batch_photo_layer: hidden with its layer in a held photo */
    uint32_t run;     /* batch_run */
    float run_left;   /* the leftmost glyph of its string baked while it stays held (its left edge, VRAM pixels; +inf: none): run_refs_make */
    glyph_id glyph;   /* batch_glyph */
    uint64_t order;
    int8_t frame; /* batch_frame: what it is filed under, as its clip */
} overlay_triangle;
static overlay_triangle* overlay; /* overlay_cap entries, grown by overlay_reserve */
static int overlay_cap;
static uint64_t overlay_cells[32]; /* 32 rows of 64 columns of 16 x 16 VRAM pixels: any held there */
static uint8_t* overlay_pick; /* overlay_cap entries */

/* The composed image has its own overlay. Baking or holding while drawing
 * that image must leave the game framebuffer's text and recording intact. */
static struct {
    overlay_triangle* triangles;
    uint8_t* pick;
    int count, capacity;
    uint64_t cells[32];
} ui_overlay;

/* The text the frames on the display held back when the overlay turned off with the game paused (hw_target), drawn into their composed image at the
 * target's resolution until the game draws a frame. */
static overlay_triangle* paused_text;
static int paused_text_count, paused_text_cap, ui_overlay_paused;
static void keep_paused_text(void)
{
    if (overlay_count > paused_text_cap) {
        overlay_triangle* grown = realloc(paused_text, (size_t)overlay_count * sizeof *paused_text);
        if (!grown) {
            paused_text_count = 0;
            return;
        }
        paused_text = grown, paused_text_cap = overlay_count;
    }
    memcpy(paused_text, overlay, (size_t)overlay_count * sizeof *paused_text);
    paused_text_count = overlay_count;
}

static void swap_ui_overlay(void)
{
    overlay_triangle* triangles = overlay;
    uint8_t* pick = overlay_pick;
    int count = overlay_count, capacity = overlay_cap;
    uint64_t cells[32];
    memcpy(cells, overlay_cells, sizeof cells);
    overlay = ui_overlay.triangles;
    overlay_pick = ui_overlay.pick;
    overlay_count = ui_overlay.count;
    overlay_cap = ui_overlay.capacity;
    memcpy(overlay_cells, ui_overlay.cells, sizeof overlay_cells);
    ui_overlay.triangles = triangles;
    ui_overlay.pick = pick;
    ui_overlay.count = count;
    ui_overlay.capacity = capacity;
    memcpy(ui_overlay.cells, cells, sizeof cells);
}
static long overlay_baked, overlay_presented; /* triangles (RPC ui_text: tests) */
static long overlay_baked_own; /* ... baked by a draw of their own line (its picture: text_emit): none should be */
typedef struct {
    uint64_t order;
} baked_glyph;
static int record_vertices(const hw_vertex* v, int count, int blend, const int* clip, int frame, const baked_glyph* glyphs);
static void issue_vertices(const hw_vertex* vertices, int count, int blend, const int* clip, int frame,
    const baked_glyph* glyphs);
static void unrecord_triangles(int count);

static void overlay_cells_set(const int* b)
{
    for (int r = b[1] >> 4; r <= (b[3] - 1) >> 4 && r < 32; r++)
        for (int c = b[0] >> 4; c <= (b[2] - 1) >> 4 && c < 64; c++)
            if (r >= 0 && c >= 0)
                overlay_cells[r] |= 1ull << c;
}
static int overlay_cells_hit(int x0, int y0, int x1, int y1)
{
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0, x1 = x1 > 1024 ? 1024 : x1, y1 = y1 > 512 ? 512 : y1;
    if (x1 <= x0 || y1 <= y0)
        return 0;
    uint64_t columns = 0;
    for (int c = x0 >> 4; c <= (x1 - 1) >> 4; c++)
        columns |= 1ull << c;
    for (int r = y0 >> 4; r <= (y1 - 1) >> 4; r++)
        if (overlay_cells[r] & columns)
            return 1;
    return 0;
}
/* Draw the picked triangles (overlay_pick) into `fbo`, in their order, a
 * batch per run of one blend and drawing area; `record`: as part of the
 * frame being recorded, retaining each glyph's submission key. */
static int tex_palette_ready(unsigned tpage, unsigned clut, unsigned window);
/* The handles the last resolve gave (hw_vertex res): the physical layer (tex_ensure) and the palette slot (tex_given), which the draw being made
 * carries; a recording keeps them for its replays (tex_use stamps them while it can be replayed). */
static uint16_t tex_hand[2];
static int tex_no_fill; /* drawing: a palette that is not current is not made so (tex_fill_palette answers -1); held_text_prepare made them */
/* A held triangle of distance texels (overlay[]) reads its CLUT from the palette resource when it is current (it was held unflagged: the
 * resources may have moved on since; held_text_prepare makes it current before the drawing starts), else it is counted (RPC render_stats
 * tex_unresolved text). `memo` (key, answer) spares the look-up along a run. Under tex_no_fill nothing is filled. */
static void held_text_resolve(hw_vertex* v, unsigned memo[2])
{
    unsigned key = (v[0].clut & 0x7fffu) | (unsigned)(pc_tex_depth(v[0].tpage) & 3) << 16;
    if (key != memo[0])
        memo[0] = key, memo[1] = tex_palette_ready(v[0].tpage, v[0].clut, 0) ? tex_hand[1] + 1u : 0;
    for (int k = 0; k < 3; k++) {
        v[k].window = memo[1] ? v[k].window | WINDOW_RESOURCE : v[k].window & ~WINDOW_RESOURCE;
        v[k].res[1] = memo[1] ? (uint16_t)(memo[1] - 1) : 0;
    }
}
/* Before held text is drawn: the palettes of its triangles (`picked`: only those picked, overlay_pick) made current and stamped in use, with
 * no flush (tex_quiet: this runs inside flush's bake, or before the presenter draws the text) and before any drawing, so the draws that follow
 * fill nothing (tex_no_fill). */
static void held_text_prepare(int picked)
{
    unsigned memo[2] = { ~0u, 0 };
    hw_vertex t[3];
    tex_pass_begin();
    ++tex_quiet;
    for (int i = 0; i < overlay_count; i++)
        if (!picked || overlay_pick[i]) {
            memcpy(t, overlay[i].v, sizeof t);
            held_text_resolve(t, memo);
        }
    --tex_quiet;
    tex_pass_end();
}
static void overlay_draw_picked(GLuint fbo, int record, const int* limit)
{
    unsigned memo[2] = { ~0u, 0 };
    held_text_prepare(1);
    ++tex_quiet, ++tex_no_fill;
    static hw_vertex v[MAX_VERTICES];
    static baked_glyph glyphs[MAX_VERTICES / 3];
    int n = 0, blend = 0, clip[4] = { 0, 0, 0, 0 }, frame = -1;
    for (int i = 0; i <= overlay_count; i++) {
        const overlay_triangle* o = i < overlay_count && overlay_pick[i] ? &overlay[i] : NULL;
        int oc[4];
        if (o) {
            memcpy(oc, o->clip, sizeof oc);
            if (limit) { /* (nothing outside `limit` is drawn: what is drawn is put back there only) */
                int x1 = oc[0] + oc[2] < limit[2] ? oc[0] + oc[2] : limit[2], y1 = oc[1] + oc[3] < limit[3] ? oc[1] + oc[3] : limit[3];
                oc[0] = oc[0] > limit[0] ? oc[0] : limit[0], oc[1] = oc[1] > limit[1] ? oc[1] : limit[1];
                oc[2] = x1 - oc[0], oc[3] = y1 - oc[1];
                if (oc[2] <= 0 || oc[3] <= 0)
                    continue;
            }
        }
        if (i < overlay_count && !o)
            continue;
        if (n && (!o || o->blend != blend || o->frame != frame || memcmp(oc, clip, sizeof clip) || n + 3 > MAX_VERTICES)) {
            pc_ui_upscale_prepare();
            if (record)
                issue_vertices(v, n, blend, clip, frame, glyphs);
            else
                draw_batch(fbo, v, n, blend, clip);
            n = 0;
        }
        if (!o)
            break;
        blend = o->blend, frame = o->frame;
        memcpy(clip, oc, sizeof clip);
        memcpy(v + n, o->v, sizeof o->v);
        held_text_resolve(v + n, memo);
        glyphs[n / 3] = (baked_glyph){ .order = o->order };
        n += 3;
    }
    --tex_quiet, --tex_no_fill;
}
/* Remove the picked triangles. */
typedef struct {
    uint32_t run;
    float left;
} baked_left;
static int baked_left_order(const void* a, const void* b)
{
    const uint32_t x = ((const baked_left*)a)->run, y = ((const baked_left*)b)->run;
    return (x > y) - (x < y);
}
/* A string's place on the window's pixels is its leftmost glyph's (run_refs_make), held or baked: a glyph baked under a later draw leaves its left
 * edge with the glyphs of its string that stay held (run_left), so the rest of the string does not move by a pixel. It lasts as they do. */
static void overlay_remove_picked(void)
{
    static baked_left* baked;
    static int baked_cap;
    int kept = 0, picked = 0;
    if (baked_cap < overlay_count) {
        baked_left* grown = realloc(baked, (size_t)overlay_count * sizeof *baked);
        if (grown)
            baked = grown, baked_cap = overlay_count;
    }
    memset(overlay_cells, 0, sizeof overlay_cells);
    for (int i = 0; i < overlay_count; i++) {
        if (overlay_pick[i]) {
            const overlay_triangle* o = &overlay[i];
            if (o->run && picked < baked_cap)
                baked[picked++] = (baked_left){ o->run, fminf(o->run_left, fminf(o->v[0].x, fminf(o->v[1].x, o->v[2].x))) };
            continue;
        }
        if (kept != i)
            overlay[kept] = overlay[i];
        overlay_cells_set(overlay[kept].box);
        ++kept;
    }
    overlay_count = kept;
    if (!picked || !kept)
        return;
    qsort(baked, (size_t)picked, sizeof *baked, baked_left_order);
    for (int i = 0; i < kept; i++) {
        overlay_triangle* o = &overlay[i];
        if (!o->run)
            continue;
        int lo = 0, hi = picked; /* (the first of its string's baked glyphs) */
        while (lo < hi) {
            const int mid = (lo + hi) / 2;
            if (baked[mid].run < o->run)
                lo = mid + 1;
            else
                hi = mid;
        }
        for (; lo < picked && baked[lo].run == o->run; lo++)
            o->run_left = fminf(o->run_left, baked[lo].left);
    }
}
/* Bake the held-back triangles that may draw inside (x0, y0)-(x1, y1); 0
 * when none. */
static int overlay_bake_rect(int x0, int y0, int x1, int y1)
{
    if (!overlay_count || !overlay_cells_hit(x0, y0, x1, y1))
        return 0;
    int any = 0;
    for (int i = 0; i < overlay_count; i++) {
        const int* b = overlay[i].box;
        overlay_pick[i] = b[0] < x1 && x0 < b[2] && b[1] < y1 && y0 < b[3];
        any |= overlay_pick[i];
    }
    if (any) {
        for (int i = 0; i < overlay_count; i++)
            overlay_baked += overlay_pick[i];
        overlay_draw_picked(ui_pass_fbo ? ui_pass_fbo : target_fbo, !ui_pass_fbo, NULL);
        overlay_remove_picked();
    }
    return any;
}
/* The held triangles that may draw inside (x0, y0)-(x1, y1) drawn into the target for a read of it, and left held: the caller takes the drawing out
 * again (pc_vk_hw_scratch) so the picture shown keeps its text live. 0 when none. */
static int overlay_draw_for_read(int x0, int y0, int x1, int y1)
{
    if (!overlay_count || !overlay_cells_hit(x0, y0, x1, y1))
        return 0;
    int any = 0;
    for (int i = 0; i < overlay_count; i++) {
        const int* b = overlay[i].box;
        overlay_pick[i] = b[0] < x1 && x0 < b[2] && b[1] < y1 && y0 < b[3];
        any |= overlay_pick[i];
    }
    if (any) {
#ifdef ROOD_VULKAN
        if (pc_vk_on())
            pc_vk_hw_text_colour_only(1); /* (colour only: the G-buffer and depth are not changed, and so need no putting back) */
#endif
        int limit[4] = { x0, y0, x1, y1 };
        overlay_draw_picked(target_fbo, 0, limit); /* (not recorded: it comes out again; drawn only inside the rectangle that is put back) */
#ifdef ROOD_VULKAN
        if (pc_vk_on())
            pc_vk_hw_text_colour_only(0);
#endif
    }
    return any;
}
static void overlay_bake_all(void)
{
    if (overlay_count)
        overlay_bake_rect(-4096, -4096, 4096, 4096);
}
/* Whether the texels triangle `t` being baked under samples are the current ones (a replayed recording's triangle draws through the handles it was
 * recorded with: tex_use keeps them). Below, with the resources. */
static int bake_texels_current(const hw_vertex* t, const pc_tex_sampling* sampling);
#ifdef ROOD_VULKAN
static int mark_held_ui(void);
#endif
/* The 2D atlas full mid-frame: what is drawn so far drawn, then the atlas started afresh and the recordings cut there (forget_recordings).
 * The images the text held over the frame (and kept for a paused game, and a held photo's draws) sample are kept where they are
 * (pc_ui_upscale_reset_keeping), so it draws later at the output's resolution as it would have; `whole`, or when they cannot be kept, that
 * text is drawn first, into the target (a held glyph drawn after the atlas started afresh showed whatever image took its place), and every
 * image goes. A caller whose image still does not fit once the held ones are kept starts it afresh whole. */
static void restart_atlas(int whole)
{
    flush();
#ifdef ROOD_VULKAN
    if (!whole && mark_held_ui() && pc_ui_upscale_reset_keeping() >= 0) {
        forget_recordings(FORGET_KEEP_RECORDS);
        return;
    }
#endif
    overlay_bake_all();
    pc_ui_upscale_reset();
    forget_recordings(FORGET_KEEP_RECORDS);
}
/* RPC ui_upscale {full: "sprite" | "glyph"}: the next sprite (1) or glyph image (2) found in the atlas mid-frame is taken as not fitting, so its
 * caller starts the atlas afresh there (restart_atlas, tested). */
static int atlas_full_asked;
void pc_hw_ask_atlas_full(int kind) { atlas_full_asked = kind; }
static int asked_atlas_full(int kind)
{
    if (atlas_full_asked != kind)
        return 0;
    atlas_full_asked = 0;
    return 1;
}
/* Where textured triangle `t` can draw within its box `b`: narrowed to its texels that draw (texel_cover.h), so a sprite's clear margin (an arrow
 * beside a heading) is not over the text it only touches there. 0 when none of its texels draws. Left as it is for what is not read by its texel
 * coordinates (a host picture, a capture, a texture window), and for a replayed draw whose texels are no longer the current ones (it covers its box,
 * as it is not known where its own texels draw). */
static int texels_drawn_box(const hw_vertex* t, int b[4])
{
    if (!(t[0].flags & FLAG_TEXTURED) || (t[0].window & (WINDOW_PICTURE | WINDOW_CAPTURE | PC_TEX_WINDOW_BITS)))
        return 1;
    const int box[4] = { t[0].uv_min[0], t[0].uv_min[1], t[0].uv_max[0], t[0].uv_max[1] };
    const unsigned page_word = t[0].tpage, palette_word = t[0].clut; /* (the words the triangle carries: to the provider and the resources) */
    const pc_tex_sampling sampling = pc_tex_describe(&texture_versions, page_word, palette_word, box);
    if (!bake_texels_current(t, &sampling))
        return 1;
    const pc_texel_corner corners[3] = { { t[0].x, t[0].y, t[0].u, t[0].v }, { t[1].x, t[1].y, t[1].u, t[1].v }, { t[2].x, t[2].y, t[2].u, t[2].v } };
    return pc_texel_cover_box(corners, renderer_view(), &sampling, b) && b[2] > b[0] && b[3] > b[1];
}
/* Before `count` vertices draw in drawing area `clip`: bake what they reach. */
static void overlay_bake_under(const hw_vertex* v, int count, const int* clip)
{
    if (!overlay_count)
        return;
    int cx0 = clip[0], cy0 = clip[1], cx1 = clip[0] + clip[2], cy1 = clip[1] + clip[3];
    if (!overlay_cells_hit(cx0, cy0, cx1, cy1))
        return;
    memset(overlay_pick, 0, (size_t)overlay_count);
    int any = 0;
    for (int t = 0; t + 2 < count; t += 3) {
        float x0 = fminf(v[t].x, fminf(v[t + 1].x, v[t + 2].x)), x1 = fmaxf(v[t].x, fmaxf(v[t + 1].x, v[t + 2].x));
        float y0 = fminf(v[t].y, fminf(v[t + 1].y, v[t + 2].y)), y1 = fmaxf(v[t].y, fmaxf(v[t + 1].y, v[t + 2].y));
        int b[4] = { (int)floorf(x0), (int)floorf(y0), (int)ceilf(x1) + 1, (int)ceilf(y1) + 1 };
        b[0] = b[0] > cx0 ? b[0] : cx0, b[1] = b[1] > cy0 ? b[1] : cy0;
        b[2] = b[2] < cx1 ? b[2] : cx1, b[3] = b[3] < cy1 ? b[3] : cy1;
        if (b[2] <= b[0] || b[3] <= b[1] || !overlay_cells_hit(b[0], b[1], b[2], b[3]) || !texels_drawn_box(v + t, b))
            continue;
        for (int i = 0; i < overlay_count; i++) {
            const int* o = overlay[i].box;
            if (!overlay_pick[i] && o[0] < b[2] && b[0] < o[2] && o[1] < b[3] && b[1] < o[3]) {
                overlay_pick[i] = 1, any = 1;
                overlay_baked_own += v == batch && batch_run[t / 3] && overlay[i].run == batch_run[t / 3];
            }
        }
    }
    if (any) {
        for (int i = 0; i < overlay_count; i++)
            overlay_baked += overlay_pick[i];
        overlay_draw_picked(ui_pass_fbo ? ui_pass_fbo : target_fbo, !ui_pass_fbo, NULL);
        overlay_remove_picked();
    }
}
/* Hold back the current batch (BLEND_TEXT) instead of drawing it. */
/* Room for `count` held triangles in all: the arrays double as text is held (whether text is held or baked must not depend on how its batches
 * fall: a fixed capacity made a batch that did not fit bake every held triangle). 0 when `count` is past OVERLAY_MAX or memory is gone. */
static int overlay_reserve(int count)
{
    if (count <= overlay_cap)
        return 1;
    if (count > OVERLAY_MAX)
        return 0;
    int cap = overlay_cap ? overlay_cap : 4096;
    while (cap < count)
        cap *= 2;
    if (cap > OVERLAY_MAX)
        cap = OVERLAY_MAX;
    overlay_triangle* grown = realloc(overlay, (size_t)cap * sizeof *overlay);
    if (!grown)
        return 0;
    overlay = grown;
    uint8_t* picks = realloc(overlay_pick, (size_t)cap);
    if (!picks)
        return 0;
    overlay_pick = picks;
    overlay_cap = cap;
    return 1;
}
static void overlay_hold(void)
{
    int triangles = batch_count / 3;
    if (!overlay_reserve(overlay_count + triangles))
        overlay_bake_all(); /* (past OVERLAY_MAX or out of memory: what is held is drawn) */
    if (!overlay_reserve(overlay_count + triangles)) {
        if (ui_pass_fbo)
            draw_batch(ui_pass_fbo, batch, batch_count, batch_blend, batch_clip);
        else
            issue_batch();
        return;
    }
    /* Not held: what no path would draw. A triangle whose box is empty lies outside its drawing area (drawn clipped away) and nothing ever picks it:
     * held, it stayed for good (97 % of a storage screen's 60,000 held triangles after a minute, growing without end). Text drawn three ways
     * (TEXT_TAG_*): the ways neither the presenter's rule nor draw_batch's keeps are not held either, which is two thirds of the rest. */
    const uint32_t drop_drawn = !(pc_ui_text_layout_on(pc_hw_scale) && pc_ui_upscale_draw_factor())
        ? TEXT_TAG_CELL | TEXT_TAG_LINE
        : PC_UI_DRAW_SETTING(layout, pc_ui_text_layout) == PC_UI_TEXT_LAYOUT_LINE ? TEXT_TAG_GLYPH | TEXT_TAG_CELL : TEXT_TAG_GLYPH | TEXT_TAG_LINE;
    const uint32_t drop_shown = PC_UI_DRAW_SETTING(text, pc_ui_text) == PC_UI_TEXT_FONT ? (PC_UI_DRAW_SETTING(layout, pc_ui_text_layout) == PC_UI_TEXT_LAYOUT_LINE ? TEXT_TAG_GLYPH | TEXT_TAG_CELL
                                                                                                         : TEXT_TAG_GLYPH | TEXT_TAG_LINE)
                                                              : TEXT_TAG_CELL | TEXT_TAG_LINE;
    for (int t = 0; t < triangles; t++) {
        if (batch[t * 3].window & drop_drawn & drop_shown)
            continue;
        {
            float bx0 = fminf(batch[t * 3].x, fminf(batch[t * 3 + 1].x, batch[t * 3 + 2].x)), bx1 = fmaxf(batch[t * 3].x, fmaxf(batch[t * 3 + 1].x, batch[t * 3 + 2].x));
            float by0 = fminf(batch[t * 3].y, fminf(batch[t * 3 + 1].y, batch[t * 3 + 2].y)), by1 = fmaxf(batch[t * 3].y, fmaxf(batch[t * 3 + 1].y, batch[t * 3 + 2].y));
            int x0 = (int)floorf(bx0) - 1, y0 = (int)floorf(by0) - 1, x1 = (int)ceilf(bx1) + 1, y1 = (int)ceilf(by1) + 1;
            x0 = x0 > batch_clip[0] ? x0 : batch_clip[0], y0 = y0 > batch_clip[1] ? y0 : batch_clip[1];
            x1 = x1 < batch_clip[0] + batch_clip[2] ? x1 : batch_clip[0] + batch_clip[2], y1 = y1 < batch_clip[1] + batch_clip[3] ? y1 : batch_clip[1] + batch_clip[3];
            if (x1 <= x0 || y1 <= y0)
                continue;
        }
        overlay_triangle* o = &overlay[overlay_count++];
        memcpy(o->v, batch + t * 3, sizeof o->v);
        for (int k = 0; k < 3; k++)
            o->v[k].window &= ~WINDOW_RESOURCE; /* (drawn later, once the resources may have moved on: resolved again then, held_text_resolve) */
        memcpy(o->clip, batch_clip, sizeof o->clip);
        o->photo_layer = batch_photo_layer[t];
        o->order = batch_order[t];
        o->run = batch_run[t];
        o->run_left = INFINITY;
        o->glyph = batch_glyph[t];
        o->blend = batch_blend;
        o->frame = (int8_t)batch_frame;
        float x0 = fminf(o->v[0].x, fminf(o->v[1].x, o->v[2].x)), x1 = fmaxf(o->v[0].x, fmaxf(o->v[1].x, o->v[2].x));
        float y0 = fminf(o->v[0].y, fminf(o->v[1].y, o->v[2].y)), y1 = fmaxf(o->v[0].y, fmaxf(o->v[1].y, o->v[2].y));
        o->box[0] = (int)floorf(x0) - 1, o->box[1] = (int)floorf(y0) - 1;
        o->box[2] = (int)ceilf(x1) + 1, o->box[3] = (int)ceilf(y1) + 1;
        /* (never past its drawing area) */
        o->box[0] = o->box[0] > batch_clip[0] ? o->box[0] : batch_clip[0];
        o->box[1] = o->box[1] > batch_clip[1] ? o->box[1] : batch_clip[1];
        o->box[2] = o->box[2] < batch_clip[0] + batch_clip[2] ? o->box[2] : batch_clip[0] + batch_clip[2];
        o->box[3] = o->box[3] < batch_clip[1] + batch_clip[3] ? o->box[3] : batch_clip[1] + batch_clip[3];
        overlay_cells_set(o->box);
    }
    if (!ui_pass_fbo)
        unrecord_triangles(triangles); /* (recorded where they are baked, if they are) */
}
/* Whether to hold text back (at each present, for the view presented): the
 * overlay on, text or icons from fonts, and the target not exactly the
 * window's resolution: finer (the post chain's FXAA and downsample would
 * soften the glyph edges, which the target keeps one internal pixel wide) or
 * coarser (the window magnifies them). Text drawn over the finished picture
 * is as sharp as the window can show. Turned off, what is held is drawn. */
static int overlay_wanted(void)
{
    float per_output = pc_hw_native_per_output();
    return PC_UI_DRAW_SETTING(overlay, pc_ui_text_overlay) && pc_hw_active && (PC_UI_DRAW_SETTING(text, pc_ui_text) || pc_button_prompts_active() || PC_UI_DRAW_SETTING(bubbles, pc_ui_bubbles))
          && per_output > 0
          && fabsf(1.0f / per_output - (float)pc_hw_scale) > (float)pc_hw_scale * 0.01f;
}
static void overlay_update(void)
{
    const int on = overlay_wanted();
    if (!on && overlay_on)
        overlay_bake_all();
    overlay_on = on;
}

/* The texels of its page a triangle with texel coordinates `uv` samples (its texels and a texel around them); through a texture window,
 * or reaching a page edge (it may wrap), its whole page. */
static void sample_box(unsigned window, const int* uv, int box[4])
{
    int u0 = 0, v0 = 0, u1 = 255, v1 = 255;
    if (!PC_TEX_WINDOW_WORD_ON(window)) {
        u0 = v0 = 255, u1 = v1 = 0;
        for (int i = 0; i < 3; i++) {
            u0 = uv[i * 2] < u0 ? uv[i * 2] : u0, u1 = uv[i * 2] > u1 ? uv[i * 2] : u1;
            v0 = uv[i * 2 + 1] < v0 ? uv[i * 2 + 1] : v0, v1 = uv[i * 2 + 1] > v1 ? uv[i * 2 + 1] : v1;
        }
        if (u0 <= 0 || u1 >= 255)
            u0 = 0, u1 = 255;
        else
            --u0, ++u1;
        if (v0 <= 0 || v1 >= 255)
            v0 = 0, v1 = 255;
        else
            --v0, ++v1;
    }
    box[0] = u0, box[1] = v0, box[2] = u1, box[3] = v1;
}
static unsigned long long replay_tri[6]; /* replayed world triangles: not keyed (no packet), keyed without a match in A, matched alone (one candidate of that surface), matched among several, jumped (>= 256), total */
#ifdef ROOD_VULKAN
/* ---- the texture resources (T5-7b slices 1 and 2; pc/docs/plans/2026-11-17-vram.md) ----
 * The pages and palettes a pure-upload draw samples, kept as resources in vk_hw.c (tex_pages, tex_palettes, tex_table) and refilled from the renderer's VRAM when their
 * handle's version has moved. A draw that samples the frame (own copies) reads a capture of it instead. ROOD_TEX_CHECK=1 fills them for every textured draw and
 * compares what the draw reaches with the texture memory's own words decoded here (tex_check_page, tex_check_palette): a texel that differs is counted and the first few
 * are printed. */
#include "../shaders/vulkan/tex_layout.glsl"
enum { TEX_LAYERS = VK_TEX_LOGICAL_PAGES, TEX_POOL = VK_TEX_LAYERS, TEX_SLOTS = VK_TEX_SLOTS }; /* logical pages; physical layers; palette slots (tex_layout.glsl) */
static int tex_check = -1;
/* Versions: a page or palette that changes is decoded into another physical layer or slot, and the table the shaders read is pointed at it; the old one stays until nothing refers to
 * it (K7b: a replay draws B's 2D ops with the versions they drew with). A layer or slot is free when it is not bound and the newest recording that drew with it (its stamp) is older than B. */
static uint32_t tex_layer_version[TEX_LAYERS];
static int tex_layer_filled[TEX_LAYERS];
static int16_t tex_layer_phys[TEX_LAYERS]; /* logical -> physical + 1: the current binding */
/* The host images' layers (the actors' twins, S2): by image id - 1, as the logical pages' (tex_ensure_image). */
_Static_assert(PC_TEX_IMAGES == VK_TEX_IMAGE_IDS, "the store's host images are the tables' (tex_layout.glsl)");
static uint32_t tex_image_version[VK_TEX_IMAGE_IDS];
static int16_t tex_image_phys[VK_TEX_IMAGE_IDS]; /* physical + 1: the current binding, 0 none */
static int16_t tex_slot_of[2 * 32768];     /* clut | wide << 15 -> slot + 1: the current binding */
static uint32_t tex_slot_version[TEX_SLOTS];
static unsigned tex_slot_key[TEX_SLOTS]; /* the palette key (clut, wide) a slot was filled with: a version alone is shared by the CLUTs of one cell */
static uint8_t tex_phys_bound[TEX_POOL], tex_phys_used[TEX_POOL], tex_slot_bound[TEX_SLOTS], tex_slot_used[TEX_SLOTS];
static uint32_t tex_phys_stamp[TEX_POOL], tex_slot_stamp[TEX_SLOTS];
static int tex_slot_count = TEX_SLOTS; /* the slots used (ROOD_TEX_SLOTS) */
static uint32_t tex_stamp_now, tex_keep; /* the recording being recorded; B's: what a replay may still draw with */
/* The recording a rewind restored its frames in (tex_rewound): those frames keep their recordings' numbers, from before the restore, but draw
 * only with what was resolved for them then, stamped with this one; what the abandoned timeline drew with after the mark is no frame's. */
static uint32_t tex_keep_floor;
static int tex_phys_cursor, tex_slot_cursor;
static unsigned long long tex_own_tri; /* of the unresolved ones, those that take an own copy or a capture of the frame (the others are pure-upload draws the resources could not serve) */
static unsigned long long tex_how[3]; /* textured vertices (3 a triangle) by what they sample: the resources, a capture of the frame, unresolved (tex_unresolved) */
static unsigned long long tex_why[4]; /* (why a draw was not resolved: the resources off or not ready, the renderer's image not the frame's, an own copy under it, no free layer or palette slot) */
static unsigned long long tex_stat_full; /* fills refused: every layer or slot kept by a recording (tex_alloc) */
static unsigned long long tex_stat_taken[2]; /* layers and slots taken from a key (tex_alloc): outside a pass, inside one (a list's walk, held text, the rays) */
static unsigned long long tex_stat_page_fills, tex_stat_palette_fills; /* the GPU's copies of a page or a palette made again (render_stats) */
static unsigned long long tex_stat_boxes, tex_stat_texels, tex_stat_bad, tex_stat_skipped, tex_stat_fills, tex_stat_draws, tex_stat_lists, tex_stat_unresolved, tex_stat_unresolved_lists;
static unsigned long long tex_stat_audited, tex_stat_audit_bad; /* ROOD_TEX_CHECK: pages a resource list can read (and their halved pages), those not current */
static unsigned long long tex_stat_tlists[2]; /* translucent native list draws that read the resources, that were not resolved */
#define tex_stat_overlay_at(res) tex_stat_overlay[(res) != 0]
static unsigned long long tex_stat_overlay[2]; /* held text triangles presented whose palette was not resolved, that read the palette resource */
static uint64_t tex_seen[8192]; /* (layer version, palette version, box) already compared */
static unsigned long long tex_stat_ray_tables, tex_stat_ray_bad; /* (ROOD_TEX_CHECK: tex_ray_table_audit) */
static void tex_report(void)
{
    if (replay_tri[5])
        fprintf(stderr, "[replay] world triangles %llu: %llu not keyed, %llu keyed with no match in the frame before, %llu matched to the only one of their surface, %llu matched to the nearest of several, %llu of those jumped 256 or more (left where they are)\n",
            replay_tri[5], replay_tri[0], replay_tri[1], replay_tri[2], replay_tri[3], replay_tri[4]);
    if (tex_check) {
        pc_tex_stats st;
        pc_tex_stats_get(&st);
        long resident_bad = pc_tex_resident_verify(renderer_view());
        int resident_layers, resident_palettes;
        pc_tex_resident_size(renderer_view(), &resident_layers, &resident_palettes);
        fprintf(stderr, "[tex] renderer store at exit: %ld resident bands or palettes differ from packed texture words; palettes made from the 16-bit layers: %llu; %d layers (%d KB) and %d palettes resident\n", resident_bad, st.palettes_from_layers, resident_layers, resident_layers * 128, resident_palettes);
        fprintf(stderr, "[tex] layers: %llu bands read from an image (%llu the first read of the band), %llu made from a write's pixels; palettes: %llu read (%llu the first), %llu made from pixels\n",
            st.bands_decoded, st.bands_first, st.bands_fed, st.palettes_read, st.palettes_first, st.palettes_fed);
        {
            pc_tex_stats ot;
            pc_tex_stats_get_others(&ot);
            fprintf(stderr, "[tex] other views (game side, emissive): bands read from an image %llu (%llu first), palettes read %llu (%llu first)\n", ot.bands_decoded, ot.bands_first, ot.palettes_read, ot.palettes_first);
        }
        fprintf(stderr, "[tex] read again, by what last wrote them (other / pixels not used / copy / resync / made from pixels but not resident or current): bands %llu / %llu / %llu / %llu / %llu, palettes %llu / %llu / %llu / %llu / %llu\n",
            st.bands_by[0], st.bands_by[1], st.bands_by[2], st.bands_by[3], st.bands_by[4], st.palettes_by[0], st.palettes_by[1], st.palettes_by[2], st.palettes_by[3], st.palettes_by[4]);
    }
    if (tex_stat_overlay[0] || tex_stat_overlay[1])
        fprintf(stderr, "[tex] held text overlay: %llu triangles with no palette resolved, %llu from the palette resource\n", tex_stat_overlay[0], tex_stat_overlay[1]);
    if (tex_stat_audited)
        fprintf(stderr, "[tex] list audit: %llu pages and their halved pages checked, %llu were not current resources\n", tex_stat_audited, tex_stat_audit_bad);
    {
        unsigned long long r[UNRESOLVED_READERS];
        pc_hw_tex_unresolved(r);
        fprintf(stderr, "[tex] unresolved: draws %llu, text %llu, lists %llu, atlas %llu, rays without a resource %llu; fills refused (pools full) %llu\n",
            r[UNRESOLVED_DRAWS], r[UNRESOLVED_TEXT], r[UNRESOLVED_LISTS], r[UNRESOLVED_ATLAS], r[UNRESOLVED_RAYS_FULL], tex_stat_full);
    }
    if (tex_capture_alarms)
        fprintf(stderr, "[tex] captured indexed draws whose palette could not be made current: %llu\n", tex_capture_alarms);
    if (tex_stat_ray_tables)
        fprintf(stderr, "[tex] rays: %llu tables checked, %llu entries differ\n", tex_stat_ray_tables, tex_stat_ray_bad);
    if (tex_stat_taken[0] || tex_stat_taken[1])
        fprintf(stderr, "[tex] pool: %llu layers and slots taken from a key, %llu of them while a pass was prepared\n", tex_stat_taken[0] + tex_stat_taken[1], tex_stat_taken[1]);
    if (tex_stat_tlists[0] || tex_stat_tlists[1])
        fprintf(stderr, "[tex] translucent native list draws: %llu read the resources, %llu unresolved\n", tex_stat_tlists[0], tex_stat_tlists[1]);
    if (tex_stat_boxes || tex_stat_bad || tex_stat_draws || tex_stat_lists || tex_stat_unresolved || tex_stat_unresolved_lists)
        fprintf(stderr, "[tex] check: %llu boxes compared (%llu texels), %llu texels differ, %llu boxes skipped, %llu fills, %llu draws read the resources, %llu native lists; %llu draws and %llu lists unresolved (not ready %llu, not the frame's image %llu, own copy %llu, no free layer or slot %llu); textured vertices: %llu from the resources, %llu from a capture, %llu unresolved (%llu triangles of them sample the frame: own copies, captures)\n", tex_stat_boxes,
            tex_stat_texels, tex_stat_bad, tex_stat_skipped, tex_stat_fills, tex_stat_draws, tex_stat_lists, tex_stat_unresolved, tex_stat_unresolved_lists, tex_why[0], tex_why[1], tex_why[2], tex_why[3], tex_how[0], tex_how[1], tex_how[2], tex_own_tri);
}
static int tex_pure; /* the textured draw being made reads the resources (tex_note; WINDOW_RESOURCE) */
/* The page a polygon's UVs halve to (native.geom: tpage - 1). */
static unsigned halved_page(unsigned tpage) { return (tpage - 1u) & 0xffffu; }
static int tex_layer_of(unsigned tpage)
{
    int depth = pc_tex_depth(tpage);
    return (depth > 2 ? 2 : depth) * 32 + (int)(tpage & 0x1f);
}
/* A physical layer or a palette slot no table entry names and no kept recording may still draw with (a recording keeps what it stamped, tex_use;
 * a fill stamps what it makes with the recording being recorded); else the bound one used longest ago that no kept recording uses, no
 * draw being prepared has resolved (`pass`: tex_pass_serial) and `unbind(i, 0)` allows, which `unbind(i, 1)` takes from its key (its next draw
 * fills it again). Recordings are never let go for room: -1 when every entry is kept (counted: RPC render_stats fills_refused). */
static int tex_alloc(uint8_t* bound, uint8_t* used, const uint32_t* stamp, const uint32_t* pass, int count, int* cursor, int (*unbind)(int, int))
{
    for (int n = 0; n < count; n++) {
        int i = (*cursor + n) % count;
        if (!bound[i] && (!used[i] || stamp[i] < tex_keep)) {
            *cursor = i + 1;
            return i;
        }
    }
    int lru = -1;
    for (int i = 0; i < count; i++)
        if (bound[i] && stamp[i] < tex_keep && pass[i] != tex_pass_serial && (lru < 0 || stamp[i] < stamp[lru]) && unbind(i, 0))
            lru = i;
    if (lru < 0) {
        ++tex_stat_full;
        return -1;
    }
    unbind(lru, 1);
    bound[lru] = 0;
    ++tex_stat_taken[tex_pass_open > 0];
    return lru;
}
/* (tex_alloc: physical layer `phys` taken from the logical page that reads it, its table entry cleared; a layer fill has drawn what is batched) */
static int tex_unbind_layer(int phys, int now)
{
    for (int l = 0; l < TEX_LAYERS && now; l++)
        if (tex_layer_phys[l] == phys + 1) {
            tex_layer_phys[l] = 0, tex_layer_filled[l] = 0;
        }
    for (int i = 0; i < VK_TEX_IMAGE_IDS && now; i++)
        if (tex_image_phys[i] == phys + 1)
            tex_image_phys[i] = 0;
    return 1;
}
/* (the pass a layer or slot was last resolved in: tex_pass_serial) */
static uint32_t tex_phys_pass[TEX_POOL], tex_slot_pass[TEX_SLOTS];
static int tex_slot_in_pass(int slot) { return slot >= 0 && tex_slot_pass[slot] == tex_pass_serial; }
/* A palette version a draw of the present pass reads in place of the current one (screen art: the CLUT its game frame drew with, which the game may
 * have replaced since: Game Over's words crossfade theirs a frame at a time): key, slot + 1 and the slot's version, or 0. */
static struct { unsigned key; int slot; uint32_t version; } tex_pin;
/* (tex_alloc: palette slot `slot` taken from the key it is current for, the table entry cleared. Not the slot of no key (a made palette, a
 * pin: tex_pin_made_palette).) */
static int tex_unbind_slot(int slot, int now)
{
    unsigned key = tex_slot_key[slot];
    if (tex_slot_of[key] != slot + 1 || tex_pin.slot == slot + 1)
        return 0;
    if (now)
        tex_slot_of[key] = 0;
    return 1;
}
/* The pool's use at its peak (RPC render_stats layers_peak): physical layers bound or kept by a recording, and of them the host images'
 * (the actors' twins), counted as a layer is filled: how far the 144 are from full (the A7 plan's storage step). */
static int tex_layers_peak, tex_image_layers_peak;
static void tex_note_layers(void)
{
    int n = 0, images = 0;
    for (int i = 0; i < TEX_POOL; i++)
        n += tex_phys_bound[i] || (tex_phys_used[i] && tex_phys_stamp[i] >= tex_keep);
    for (int i = 0; i < VK_TEX_IMAGE_IDS; i++)
        images += tex_image_phys[i] != 0;
    if (n > tex_layers_peak)
        tex_layers_peak = n;
    if (images > tex_image_layers_peak)
        tex_image_layers_peak = images;
}
void pc_hw_tex_layers_peak(int* layers, int* images, int* pool)
{
    *layers = tex_layers_peak, *images = tex_image_layers_peak, *pool = TEX_POOL;
}
static int tex_fill_page(unsigned tpage, int layer, uint32_t version)
{
    if (tex_quiet && tex_layer_phys[layer] && tex_phys_pass[tex_layer_phys[layer] - 1] == tex_pass_serial)
        return 0; /* (the batch reads the entry: it cannot move under the bake) */
    flush(); /* what is batched samples the table as it is: drawn before it moves on (as uploads are; none under tex_quiet) */
    int phys = tex_alloc(tex_phys_bound, tex_phys_used, tex_phys_stamp, tex_phys_pass, TEX_POOL, &tex_phys_cursor, tex_unbind_layer);
    if (phys < 0)
        return 0;
    pc_vk_hw_tex_page(phys, pc_tex_layer(renderer_view(), tpage)); /* (the CPU-side layer the readers share: decoded once, by band, as the versions move) */
    if (tex_layer_phys[layer])
        tex_phys_bound[tex_layer_phys[layer] - 1] = 0;
    tex_phys_bound[phys] = tex_phys_used[phys] = 1;
    tex_phys_stamp[phys] = tex_stamp_now; /* (kept for the recording being recorded: a draw of it may read it) */
    tex_layer_phys[layer] = (int16_t)(phys + 1);
    tex_layer_version[layer] = version, tex_layer_filled[layer] = 1;
    ++tex_stat_fills;
    ++tex_stat_page_fills;
    tex_note_layers();
    return 1;
}
/* Whether palette key `key` may be filled again now: what is batched drawn first, or, under tex_quiet, when nothing resolved in this pass reads its
 * current slot. */
static int tex_table_may_move(unsigned key)
{
    if (tex_quiet)
        return !tex_slot_in_pass(tex_slot_of[key] - 1);
    flush();
    return 1;
}
/* (the slot a draw is given, stamped as in use by the pass) */
static int tex_given(int slot)
{
    tex_slot_pass[slot] = tex_pass_serial;
    tex_hand[1] = (uint16_t)slot;
    return slot;
}
/* The slot of (tpage, clut)'s palette, brought up to date; -1 when none is free (or, under tex_quiet, when the batch reads its old entry). */
static int tex_fill_palette(unsigned tpage, unsigned clut, uint32_t version)
{
    int wide = pc_tex_depth(tpage) == 1;
    unsigned key = (clut & 0x7fff) | (unsigned)wide << 15;
    int slot = tex_slot_of[key] - 1;
    if (tex_pin.slot && tex_pin.key == key && tex_slot_key[tex_pin.slot - 1] == key
        && tex_slot_version[tex_pin.slot - 1] == tex_pin.version)
        return tex_given(tex_pin.slot - 1);
    if (slot >= 0 && tex_slot_version[slot] == version)
        return tex_given(slot);
    if (tex_no_fill || !tex_table_may_move(key)) /* (as for a page) */
        return -1;
    int fresh = tex_alloc(tex_slot_bound, tex_slot_used, tex_slot_stamp, tex_slot_pass, tex_slot_count, &tex_slot_cursor, tex_unbind_slot);
    if (fresh < 0)
        return -1;
    uint16_t colours[256] = { 0 };
    pc_tex_clut(renderer_view(), clut, wide, colours);
    pc_vk_hw_tex_palette(fresh, colours);
    if (slot >= 0)
        tex_slot_bound[slot] = 0;
    tex_slot_bound[fresh] = tex_slot_used[fresh] = 1;
    tex_slot_stamp[fresh] = tex_stamp_now; /* (as a page's layer) */
    tex_slot_of[key] = (int16_t)(fresh + 1);
    tex_slot_version[fresh] = version;
    tex_slot_key[fresh] = key;
    ++tex_stat_fills;
    ++tex_stat_palette_fills;
    return tex_given(fresh);
}
void pc_hw_tex_fills(unsigned long long* pages, unsigned long long* palettes, unsigned long long* refused, unsigned long long* forgotten)
{
    *pages = tex_stat_page_fills, *palettes = tex_stat_palette_fills, *refused = tex_stat_full, *forgotten = recordings_forgotten;
}
static void tex_init(void)
{
    if (tex_check >= 0)
        return;
    {
        const char* env = getenv("ROOD_TEX_CHECK");
        tex_check = env && *env && *env != '0';
        const char* slots = getenv("ROOD_TEX_SLOTS"); /* (tests: fewer palette slots, so a scene fills them all: tex_pool_smoke) */
        if (slots && atoi(slots) >= 8 && atoi(slots) < TEX_SLOTS)
            tex_slot_count = atoi(slots);
        atexit(tex_report);
    }
}
/* Whether the resources for (tpage, clut) over `box` can be read by a draw now (the page and palette current, nothing of them lying under an own copy of the frame), and
 * brought up to date if so. Fills `*sampling`, `*layer` and `*slot` (-1: no palette). */
static int tex_ensure(unsigned tpage, unsigned clut, unsigned window, const int box[4], pc_tex_sampling* sampling, int* layer, int* slot)
{
    tex_init();
    if (!pc_vk_hw_tex_ready())
        return ++tex_why[0], 0;
    *sampling = pc_tex_describe(&texture_versions, tpage, clut, box);
    *layer = tex_layer_of(tpage);
    if ((!tex_layer_filled[*layer] || tex_layer_version[*layer] != sampling->page.version) && !tex_fill_page(tpage, *layer, sampling->page.version))
        return ++tex_why[3], 0;
    tex_phys_pass[tex_layer_phys[*layer] - 1] = tex_pass_serial;
    tex_hand[0] = (uint16_t)(tex_layer_phys[*layer] - 1);
    *slot = -1;
    if (sampling->mode != PC_TEX_DIRECT16 && (*slot = tex_fill_palette(tpage, clut, sampling->palette.version)) < 0)
        return ++tex_why[3], 0;
    return 1;
}
/* An indexed page that lies over the frame is sampled from the capture (WINDOW_CAPTURE, hw_frag.glsl): its indices are the captured target's bits and only
 * its palette is a resource. Whether (tpage, clut)'s palette can be read by a draw now (current, a slot free),
 * and brought up to date if so. */
static int tex_palette_ready(unsigned tpage, unsigned clut, unsigned window)
{
    static const int whole[4] = { 0, 0, 255, 255 };
    tex_init();
    if (!pc_vk_hw_tex_ready())
        return 0;
    pc_tex_sampling sampling = pc_tex_describe(&texture_versions, tpage, clut, whole);
    if (sampling.mode == PC_TEX_DIRECT16)
        return 0;
    return tex_fill_palette(tpage, clut, sampling.palette.version) >= 0;
}
/* A native list is about to draw: whether every page and palette its polygons sample is a pure-upload resource (brought up to date), so the whole list may read
 * them (WINDOW_RESOURCE in its window word). One polygon that is not decides for the list. */
/* The list being walked's resolved table (native_frag.glsl tex_table): a logical page's physical layer, then the palette count and (key << 16 | slot)
 * by key. Built by tex_list_pure, handed to the draw with the list (render_target tex_table). */
enum { TEX_LIST_PALETTES = 1024 };
static uint32_t tex_list_table[TEX_LAYERS + 1 + TEX_LIST_PALETTES + 1 + VK_TEX_IMAGE_IDS]; /* (then the image count and (id << 16 | layer) pairs) */
static int tex_list_words = TEX_LAYERS + 1;
static int tex_list_add(int layer, int slot)
{
    tex_list_table[layer] = tex_hand[0];
    if (slot < 0)
        return 1;
    uint32_t entry = tex_slot_key[slot] << 16 | (uint32_t)slot; /* (the key the slot was filled for; a pinned slot's too) */
    uint32_t* palettes = tex_list_table + TEX_LAYERS + 1;
    uint32_t n = tex_list_table[TEX_LAYERS];
    for (uint32_t i = 0; i < n; i++)
        if (palettes[i] >> 16 == entry >> 16)
            return 1;
    if (n >= TEX_LIST_PALETTES)
        return 0;
    palettes[tex_list_table[TEX_LAYERS]++] = entry;
    return 1;
}
static int tex_list_visit(void* context, unsigned tpage, unsigned clut)
{
    static const int whole[4] = { 0, 0, 255, 255 };
    pc_tex_sampling s;
    int layer, slot;
    (void)context;
    if (!tex_ensure(tpage, clut, 0, whole, &s, &layer, &slot) || !tex_list_add(layer, slot))
        return 1; /* nonzero stops the walk */
    /* The geometry shader reads the page before this one for a polygon whose UVs it halves with distance (native.geom: tpage - 1, the same CLUT; the room's, and a translucent
     * marker's own decision): a page no polygon names, filled only when something else samples it. */
    return !tex_ensure(halved_page(tpage), clut, 0, whole, &s, &layer, &slot) || !tex_list_add(layer, slot);
}
static int tex_list_key_order(const void* a, const void* b)
{
    uint32_t x = *(const uint32_t*)a >> 16, y = *(const uint32_t*)b >> 16;
    return (x > y) - (x < y);
}
/* Whether every page and palette a list can read are current resources, with no fill (ROOD_TEX_CHECK: the audit of tex_list_pure's answer). */
static int tex_pair_current(unsigned tpage, unsigned clut)
{
    static const int whole[4] = { 0, 0, 255, 255 };
    pc_tex_sampling s = pc_tex_describe(&texture_versions, tpage, clut, whole);
    int layer = tex_layer_of(tpage);
    if (!tex_layer_filled[layer] || tex_layer_version[layer] != s.page.version)
        return 0;
    if (s.mode == PC_TEX_DIRECT16)
        return 1;
    int slot = tex_slot_of[(clut & 0x7fff) | (unsigned)(pc_tex_depth(tpage) == 1) << 15] - 1;
    return slot >= 0 && tex_slot_version[slot] == s.palette.version;
}
static int tex_audit_visit(void* context, unsigned tpage, unsigned clut)
{
    (void)context;
    for (int h = 0; h < 2; h++) {
        unsigned page = h ? halved_page(tpage) : tpage;
        ++tex_stat_audited;
        if (!tex_pair_current(page, clut) && ++tex_stat_audit_bad <= 8)
            fprintf(stderr, "[tex] a list reads page %x clut %x as a resource, which is not current%s\n", page, clut, h ? " (the halved page of a polygon)" : "");
    }
    return 0;
}
static void tex_list_audit(uint32_t list)
{
    if (tex_check)
        render_list_pages(list, tex_audit_visit, NULL);
}
/* The draw of the list tex_list_pure walked last reads its table (what was resolved before a walk stopped, where it stopped: counted). */
static void tex_list_hand(render_target* target)
{
    target->tex_table = tex_list_table, target->tex_table_words = tex_list_words;
}
/* Host image `id`'s layer (an actor's twin), brought up to date: its physical layer, -1 when no layer is free or there is no such image. */
static int tex_ensure_image(unsigned id)
{
    if (id < 1 || id > VK_TEX_IMAGE_IDS)
        return -1;
    pc_tex_handle h = pc_tex_image_handle(&texture_versions, id);
    if (!h.id)
        return -1;
    int phys = tex_image_phys[id - 1] - 1;
    if (phys < 0 || tex_image_version[id - 1] != h.version) {
        if (tex_quiet && phys >= 0 && tex_phys_pass[phys] == tex_pass_serial)
            return -1; /* (as a page's: the batch reads the entry) */
        flush();
        int fresh = tex_alloc(tex_phys_bound, tex_phys_used, tex_phys_stamp, tex_phys_pass, TEX_POOL, &tex_phys_cursor, tex_unbind_layer);
        if (fresh < 0)
            return -1;
        pc_vk_hw_tex_page(fresh, pc_tex_image_layer(renderer_view(), id));
        if (phys >= 0)
            tex_phys_bound[phys] = 0;
        tex_phys_bound[fresh] = tex_phys_used[fresh] = 1;
        tex_phys_stamp[fresh] = tex_stamp_now;
        tex_image_phys[id - 1] = (int16_t)(fresh + 1), tex_image_version[id - 1] = h.version;
        ++tex_stat_fills, ++tex_stat_page_fills;
        tex_note_layers();
        phys = fresh;
    }
    tex_phys_pass[phys] = tex_pass_serial;
    return phys;
}
static int tex_list_image_visit(void* context, unsigned id)
{
    uint32_t* images = context;
    int phys = tex_ensure_image(id);
    if (phys < 0)
        return 1;
    uint32_t entry = id << 16 | (uint32_t)phys;
    for (uint32_t i = 1; i <= images[0]; i++)
        if (images[i] >> 16 == id)
            return 0;
    if (images[0] >= VK_TEX_IMAGE_IDS)
        return 1;
    images[++images[0]] = entry;
    return 0;
}
static int tex_list_pure(uint32_t list)
{
    tex_pure = 0;
    tex_init();
    if (!pc_vk_hw_tex_ready())
        return 0;
    memset(tex_list_table, 0, sizeof(uint32_t) * (TEX_LAYERS + 1));
    tex_pass_begin(); /* (a later pair's fill takes no layer or slot an earlier pair of the list was given) */
    int stopped = render_list_pages(list, tex_list_visit, NULL);
    uint32_t* images = tex_list_table + TEX_LAYERS + 1 + tex_list_table[TEX_LAYERS]; /* (after the palettes: the twins its instances read) */
    images[0] = 0;
    if (!stopped)
        stopped = render_list_images(list, tex_list_image_visit, images) != 0;
    tex_pass_end();
    qsort(tex_list_table + TEX_LAYERS + 1, tex_list_table[TEX_LAYERS], sizeof(uint32_t), tex_list_key_order);
    qsort(images + 1, images[0], sizeof(uint32_t), tex_list_key_order);
    tex_list_words = TEX_LAYERS + 1 + (int)tex_list_table[TEX_LAYERS] + 1 + (int)images[0];
    if (!stopped)
        ++tex_stat_lists;
    else
        ++tex_stat_unresolved_lists;
    return !stopped;
}
/* The ray readers (rt_common.glsl, probe_bvh.glsl, rt_skin.comp): every ray triangle reads its page and palette from the resources (texel_page). The pairs its
 * triangles name are made resources as the scene is captured (ptgi.c rt_tpage, pc_tex_resource_for; past the gi_tex_pairs_max cap they are counted, not kept),
 * and the scene is cached across frames, so the pairs are kept (tex_rt_*) and brought up to date with the renderer's texture memory before every dispatch that
 * reads them (pc_tex_resources_refresh, from vrt_room). */
static void tex_note(unsigned tpage, unsigned clut, unsigned window, const int box[4]);
enum { TEX_RT_SLOTS = 8192 };
static uint32_t tex_rt_key[TEX_RT_SLOTS]; /* tpage << 16 | clut, | 1 << 31 (0: free) */
static uint32_t tex_rt_used[TEX_RT_SLOTS]; /* the room epoch each pair was last asked for in */
static uint32_t tex_rt_epoch = 1;
static int tex_rt_count, tex_rt_dropped, tex_rt_retire_due;
extern int pc_gi_tex_pairs_max; /* project_settings.cpp: gi_tex_pairs_max, the most pairs kept */
static void tex_rt_retire(void);
static int tex_rt_cap(void) { return pc_gi_tex_pairs_max < 16 ? 16 : pc_gi_tex_pairs_max > TEX_RT_SLOTS / 2 ? TEX_RT_SLOTS / 2 : pc_gi_tex_pairs_max; }
void pc_tex_resource_for(unsigned tpage, unsigned clut)
{
    static const int whole[4] = { 0, 0, 255, 255 };
    pc_tex_sampling s;
    int layer, slot;
    tex_init();
    if (!pc_vk_hw_tex_ready()) {
        ++tex_unresolved[UNRESOLVED_RAYS_FULL];
        return;
    }
    tpage &= 0x19f, clut &= 0xffff; /* (the page and the depth: the blend bits make no other page) */
    if (!tex_ensure(tpage, clut, 0, whole, &s, &layer, &slot)) {
        ++tex_unresolved[UNRESOLVED_RAYS_FULL];
        return;
    }
    uint32_t key = tpage << 16 | clut | 1u << 31;
    int cap = tex_rt_cap();
    for (uint32_t i = (key * 0x9e3779b1u) >> 19;; i = (i + 1) & (TEX_RT_SLOTS - 1)) {
        if (tex_rt_key[i] == key) {
            tex_rt_used[i] = tex_rt_epoch;
            break;
        }
        if (!tex_rt_key[i]) {
            if (tex_rt_count >= cap) {
                if (tex_rt_retire_due) { /* (the room changed: what its predecessors held makes room; the table moved, so look again) */
                    tex_rt_retire();
                    pc_tex_resource_for(tpage, clut);
                    return;
                }
                ++tex_rt_dropped, ++tex_unresolved[UNRESOLVED_RAYS_FULL]; /* (not kept current for the rays: counted as unresolved) */
                return;
            }
            tex_rt_key[i] = key, tex_rt_used[i] = tex_rt_epoch, ++tex_rt_count;
            break;
        }
    }
}
/* The host images the movers' triangles read (their twins: vk_render.inc pc_vk_movers), by id - 1: the refresh it was last asked for
 * before. Made current, with the pairs, by the refreshes up to two after (the probes' refresh between a frame's movers and its rays). */
static uint32_t tex_rt_image_asked[VK_TEX_IMAGE_IDS], tex_rt_refreshes = 1;
static int tex_rt_images; /* how many the last refresh made current (RPC render_stats gi_tex_images) */
int pc_tex_resource_images(void) { return tex_rt_images; }
void pc_tex_resource_image(unsigned id)
{
    if (id >= 1 && id <= VK_TEX_IMAGE_IDS)
        tex_rt_image_asked[id - 1] = tex_rt_refreshes;
}
/* Open addressing, so the survivors are put in again: the pairs not asked for in the current room epoch are let go. */
static void tex_rt_retire(void)
{
    static uint32_t keep[TEX_RT_SLOTS];
    int n = 0;
    for (int i = 0; i < TEX_RT_SLOTS; i++)
        if (tex_rt_key[i] && tex_rt_used[i] == tex_rt_epoch)
            keep[n++] = tex_rt_key[i];
    tex_rt_retire_due = 0;
    if (n == tex_rt_count)
        return;
    memset(tex_rt_key, 0, sizeof tex_rt_key);
    memset(tex_rt_used, 0, sizeof tex_rt_used);
    tex_rt_count = 0;
    for (int k = 0; k < n; k++)
        for (uint32_t i = (keep[k] * 0x9e3779b1u) >> 19;; i = (i + 1) & (TEX_RT_SLOTS - 1))
            if (!tex_rt_key[i]) {
                tex_rt_key[i] = keep[k], tex_rt_used[i] = tex_rt_epoch, ++tex_rt_count;
                break;
            }
}
/* A new room's triangles (scene capture `serial`) are about to be captured (vk_rt.inc vrt_room, vk_probes.inc probe_vk_bvh): the pairs asked for from here on are the
 * room's, the movers' and the casters' of this room, and the previous rooms' are let go (when the next refresh has seen what asked again, or at once when the table is full):
 * the table would otherwise only grow, and the refresh walks all of it every image. The same capture asked again (the room's second look, the probes' own list) is the same room. */
void pc_tex_resources_room_begin(int serial)
{
    static int begun = -1;
    if (serial == begun)
        return;
    begun = serial;
    ++tex_rt_epoch;
    tex_rt_retire_due = 1;
    if (tex_rt_count > tex_rt_cap()) { /* (the cap was lowered below what is held: what the new room asks for is all there is to keep) */
        memset(tex_rt_key, 0, sizeof tex_rt_key);
        memset(tex_rt_used, 0, sizeof tex_rt_used);
        tex_rt_count = 0;
    }
}
/* How many (page, palette) pairs the rays' triangles keep as resources (refreshed before every dispatch that reads them: RPC render_stats gi_tex_pairs). */
int pc_tex_resource_pairs(void) { return tex_rt_count; }
/* (RPC render_stats gi_tex_pairs_dropped: pairs past the gi_tex_pairs_max cap, not kept current for the rays) */
int pc_tex_resource_dropped(void) { return tex_rt_dropped; }
/* ROOD_TEX_CHECK: the rays' table as the GPU holds it after a refresh, against what the pairs resolve to now (every kept pair's page names its current
 * layer, every palette key its current slot): counted, and reported at exit. */
static void tex_ray_table_audit(const uint16_t* head, const uint16_t* pairs, int count)
{
    static uint16_t got_head[TEX_LAYERS + 1], got_pairs[2 * TEX_RT_SLOTS];
    ++tex_stat_ray_tables;
    if (!pc_vk_hw_tex_read_ray_table(got_head, got_pairs, count)) {
        ++tex_stat_ray_bad;
        return;
    }
    int bad = memcmp(got_head, head, sizeof got_head) != 0 || memcmp(got_pairs, pairs, (size_t)count * 4) != 0;
    for (int l = 0; l < TEX_LAYERS; l++)
        bad += head[l] && head[l] != tex_layer_phys[l];
    for (int i = 0; i < count; i++)
        bad += tex_slot_of[pairs[2 * i]] != pairs[2 * i + 1] + 1;
    tex_stat_ray_bad += (unsigned long long)bad;
    if (bad && tex_stat_ray_bad <= 8)
        fprintf(stderr, "[tex] the rays' table differs from their pairs' resources (%d entries)\n", bad);
}
void pc_tex_resources_refresh(void)
{
    static const int whole[4] = { 0, 0, 255, 255 };
    pc_tex_sampling s;
    int layer, slot;
    if (!pc_vk_hw_tex_ready())
        return;
    /* The rays read the renderer's copy as it is now: what is batched is drawn first (it reads the resources as they are). */
    flush();
    if (tex_rt_retire_due)
        tex_rt_retire();
    ++tex_rt_refreshes;
    if (!tex_rt_count)
        return;
    /* The rays' resolved table (vk_hw.h VK_TEX_RAYS_X; tex_pages.glsl ray_res), written whole after every pair is current: each logical page's physical
     * layer + 1, the palette count, and (key, slot) by key. What it names is stamped as a kept recording's is, so no fill takes it before the next
     * refresh rewrites the table (the rays dispatched in between read it). */
    static uint16_t head[TEX_LAYERS + 1], pairs[2 * TEX_RT_SLOTS];
    static uint32_t entries[TEX_RT_SLOTS];
    int count = 0;
    memset(head, 0, sizeof head);
    tex_pass_begin(); /* (every pair the rays read, made current together: none takes another's layer or slot) */
    for (int i = 0; i < TEX_RT_SLOTS; i++)
        if (tex_rt_key[i]) {
            unsigned tpage = tex_rt_key[i] >> 16 & 0x19f;
            if (!tex_ensure(tpage, tex_rt_key[i] & 0xffff, 0, whole, &s, &layer, &slot)) {
                ++tex_unresolved[UNRESOLVED_RAYS_FULL]; /* (the rays read no layer for it) */
                continue;
            }
            head[layer] = (uint16_t)(tex_hand[0] + 1);
            tex_phys_stamp[tex_hand[0]] = tex_stamp_now;
            if (slot >= 0) {
                tex_slot_stamp[slot] = tex_stamp_now;
                entries[count++] = tex_slot_key[slot] << 16 | (uint32_t)slot;
            }
            if (tex_check)
                tex_note(tpage, tex_rt_key[i] & 0xffff, 0, whole); /* (compares the layer and palette with the sampled copy) */
        }
    tex_pass_end();
    qsort(entries, (size_t)count, sizeof *entries, tex_list_key_order);
    int n = 0;
    for (int i = 0; i < count; i++)
        if (!n || entries[i] >> 16 != pairs[2 * n - 2]) /* (one slot a key: the pairs of a CLUT's pages share it) */
            pairs[2 * n] = (uint16_t)(entries[i] >> 16), pairs[2 * n + 1] = (uint16_t)(entries[i] & 0xffff), ++n;
    head[TEX_LAYERS] = (uint16_t)n;
    /* The twins' layers (tex_pages.glsl ray_image_layer): made current in a pass of their own, after the pages and palettes, stamped as they
     * are. One the pool refuses reads none (its rays read layer 0 there): counted as unresolved. */
    static uint16_t images[VK_TEX_IMAGE_IDS];
    memset(images, 0, sizeof images);
    tex_rt_images = 0;
    tex_pass_begin();
    for (int i = 0; i < VK_TEX_IMAGE_IDS; i++)
        if (tex_rt_image_asked[i] && tex_rt_refreshes - tex_rt_image_asked[i] <= 3) {
            int phys = tex_ensure_image((unsigned)i + 1);
            if (phys < 0) {
                ++tex_unresolved[UNRESOLVED_RAYS_FULL];
                continue;
            }
            tex_phys_stamp[phys] = tex_stamp_now;
            images[i] = (uint16_t)(phys + 1), ++tex_rt_images;
        }
    tex_pass_end();
    pc_vk_hw_tex_ray_table(head, pairs, n);
    pc_vk_hw_tex_ray_images(images);
    if (tex_check)
        tex_ray_table_audit(head, pairs, n);
}
/* A textured draw is about to sample (tpage, clut) over `box`, after its uploads: bring the resources up to date and, in check mode, compare. */
static void tex_note(unsigned tpage, unsigned clut, unsigned window, const int box[4])
{
    tex_pure = 0;
    pc_tex_sampling s;
    int layer, slot;
    if (!tex_ensure(tpage, clut, window, box, &s, &layer, &slot)) {
        ++tex_stat_unresolved;
        return;
    }
    tex_pure = 1; /* (the page and its palette are current: the draw may read them) */
    ++tex_stat_draws;
    if (!tex_check)
        return;
    uint64_t seen = ((uint64_t)layer << 56 ^ (uint64_t)s.page.version << 32 ^ (uint64_t)s.palette.version << 8 ^ (uint64_t)(box[0] | box[1] << 8 | box[2] << 16 | box[3] << 24)) * 0x9e3779b97f4a7c15ull | 1;
    uint64_t* at = &tex_seen[seen >> 51 & 8191];
    if (*at == seen)
        return;
    *at = seen;
    /* The layer and palette the draw reads, against the texture memory's own words decoded on their own (tex_oracle.h). */
    static uint16_t layer_box[256 * 256], colours[256], want_colours[256], page[256 * 256];
    int u0 = box[0] & 255, v0 = box[1] & 255, u1 = box[2] & 255, v1 = box[3] & 255;
    if (u1 < u0 || v1 < v0 || !pc_vk_hw_tex_read_page(tex_layer_phys[layer] - 1, u0, v0, u1, v1, layer_box)) {
        ++tex_stat_skipped;
        return;
    }
    pc_tex_oracle_page(renderer_view(), tpage, page);
    int bad = 0;
    ++tex_stat_boxes;
    for (int v = v0; v <= v1; v++)
        for (int u = u0; u <= u1; u++) {
            unsigned want = page[v * 256 + u], got = layer_box[(size_t)(v - v0) * (size_t)(u1 - u0 + 1) + (size_t)(u - u0)];
            ++tex_stat_texels;
            if (want != got && ++bad <= 4 && tex_stat_bad + (unsigned long long)bad <= 16)
                fprintf(stderr, "[tex] logical page %d (u %d v %d): the texture memory has %x, the layer %x\n", layer, u, v, want, got);
        }
    tex_stat_bad += (unsigned long long)bad;
    if (s.mode != PC_TEX_DIRECT16 && slot >= 0 && slot + 1 != tex_pin.slot /* (a pinned palette is an older version on purpose) */
        && pc_vk_hw_tex_read_palette(slot, colours)) {
        const int wide = s.mode == PC_TEX_INDEXED8;
        pc_tex_oracle_palette(renderer_view(), clut, wide, want_colours);
        for (int i = 0; i < (wide ? 256 : 16); i++)
            if (want_colours[i] != colours[i] && ++tex_stat_bad <= 16)
                fprintf(stderr, "[tex] palette slot %d entry %d: the texture memory has %x, the resource %x\n", slot, i, want_colours[i], colours[i]);
    }
    if (tex_stat_boxes % 500 == 0)
        tex_report();
}
/* A recorded triangle reads the resources its handles name (hw_vertex res): stamp them with the recording being recorded, so they stay as they are
 * while a recording that drew with them is B or newer (a replay draws through the same handles). `page`: it reads its layer too (not a capture). */
static void tex_use(const hw_vertex* t, int page)
{
    if (page)
        tex_phys_stamp[t->res[0]] = tex_stamp_now;
    if (pc_tex_depth(t->tpage) < 2)
        tex_slot_stamp[t->res[1]] = tex_stamp_now;
}
/* The palette slot (+ 1) and its version (tpage, clut) reads now, stamped with the recording being recorded (kept while it is B or newer, as a batch's);
 * 0 without a current resource. */
static int tex_palette_now(unsigned tpage, unsigned clut, uint32_t* version)
{
    if (!tex_palette_ready(tpage, clut, 0))
        return 0;
    const unsigned key = (clut & 0x7fff) | (unsigned)(pc_tex_depth(tpage) == 1) << 15;
    const int slot = tex_slot_of[key] - 1;
    tex_slot_stamp[slot] = tex_stamp_now;
    *version = tex_slot_version[slot];
    return slot + 1;
}
static void tex_pin_palette(unsigned tpage, unsigned clut, int slot, uint32_t version)
{
    tex_pin.key = (clut & 0x7fff) | (unsigned)(pc_tex_depth(tpage) == 1) << 15, tex_pin.slot = slot, tex_pin.version = version;
}
/* A palette the present pass makes for (tpage, clut)'s next draws (the title's labels: each colour on the line between two game frames' CLUTs), in a
 * slot of its own, pinned until tex_pin_palette(0, ..). 0 when the draws do not read the palette resources (they read the CLUT as it is). */
static int tex_pin_made_palette(unsigned tpage, unsigned clut, const uint16_t* colours, int count)
{
    static int made = -1;
    static uint32_t version;
    tex_init();
    if (!pc_vk_hw_tex_ready())
        return 0;
    if (made < 0) {
        flush(); /* (what is batched draws before any slot is taken from its key) */
        made = tex_alloc(tex_slot_bound, tex_slot_used, tex_slot_stamp, tex_slot_pass, tex_slot_count, &tex_slot_cursor, tex_unbind_slot);
        if (made < 0)
            return 0;
        tex_slot_bound[made] = tex_slot_used[made] = 1; /* (bound for good, to no key: nothing else fills it) */
    }
    uint16_t full[256] = { 0 };
    memcpy(full, colours, (size_t)count * sizeof *colours);
    flush(); /* (what is batched drew with the slot as it was) */
    pc_vk_hw_tex_palette(made, full);
    tex_slot_key[made] = (clut & 0x7fff) | (unsigned)(pc_tex_depth(tpage) == 1) << 15;
    tex_slot_version[made] = ++version;
    tex_pin_palette(tpage, clut, made + 1, version);
    return 1;
}
/* The page and palette textured triangle `t` samples, made current for it when its recorded versions are gone (a photo mark restored) and kept
 * as a kept recording's are (stamped with the recording being recorded: tex_keep stays below it while the restored frames are the ones shown);
 * 0 when it cannot read them (not ready; every entry kept), and the triangle then draws unflagged (counted: tex_unresolved draws). The caller
 * resolves a whole restore inside one pass (tex_pass_begin), so no triangle's fill takes another's entry. */
static int tex_resolve(hw_vertex* t)
{
    static const int whole[4] = { 0, 0, 255, 255 };
    pc_tex_sampling s;
    int layer, slot;
    if (t->window & WINDOW_CAPTURE) { /* (a capture's indices: only an indexed page's palette is a resource) */
        if (((t->tpage >> 7) & 3) == 2)
            return 1;
        if (!tex_palette_ready(t->tpage, t->clut, 0)) {
            for (int k = 0; k < 3; k++)
                t[k].res[1] = 0; /* (not the abandoned timeline's slot, which another palette may hold now) */
            ++tex_unresolved[UNRESOLVED_DRAWS]; /* (it keeps its capture flag, which unresolved_batch passes over: counted here) */
            return 0;
        }
        tex_slot_stamp[tex_hand[1]] = tex_stamp_now;
        for (int k = 0; k < 3; k++)
            t[k].res[1] = tex_hand[1];
        return 1;
    }
    if (!tex_ensure(t->tpage, t->clut, 0, whole, &s, &layer, &slot))
        return 0;
    tex_phys_stamp[tex_hand[0]] = tex_stamp_now;
    if (slot >= 0)
        tex_slot_stamp[slot] = tex_stamp_now;
    for (int k = 0; k < 3; k++)
        t[k].res[0] = tex_hand[0], t[k].res[1] = slot >= 0 ? (uint16_t)slot : 0;
    return 1;
}
/* Recording N starts: its batches stamp what they draw with N; B's stamp is what must stay (none older than a rewind's: tex_keep_floor). */
static void tex_frame(uint32_t recording_seq, uint32_t newest_seq)
{
    tex_stamp_now = recording_seq, tex_keep = newest_seq > tex_keep_floor ? newest_seq : tex_keep_floor;
}
/* A rewind put back its mark's frames, their draws resolved again in the recording being recorded (pc_hw_photo_rewind_restore_now). */
static void tex_rewound(void) { tex_keep_floor = tex_keep = tex_stamp_now; }
#else
static int tex_pure;
static int tex_palette_ready(unsigned tpage, unsigned clut, unsigned window) { (void)tpage, (void)clut, (void)window; return 0; }
static unsigned long long tex_stat_overlay_dummy[2];
#define tex_stat_overlay_at(res) tex_stat_overlay_dummy[(res) != 0]
static void tex_note(unsigned tpage, unsigned clut, unsigned window, const int box[4]) { (void)tpage, (void)clut, (void)window, (void)box; }
static void tex_use(const hw_vertex* t, int page) { (void)t, (void)page; }
static int tex_resolve(hw_vertex* t) { (void)t; return 0; }
static int tex_palette_now(unsigned tpage, unsigned clut, uint32_t* version) { (void)tpage, (void)clut, (void)version; return 0; }
static void tex_pin_palette(unsigned tpage, unsigned clut, int slot, uint32_t version) { (void)tpage, (void)clut, (void)slot, (void)version; }
static int tex_pin_made_palette(unsigned tpage, unsigned clut, const uint16_t* colours, int count) { (void)tpage, (void)clut, (void)colours, (void)count; return 0; }
static void tex_frame(uint32_t recording_seq, uint32_t newest_seq) { (void)recording_seq, (void)newest_seq; }
static void tex_rewound(void) { }
static int tex_list_pure(uint32_t list) { (void)list; return 0; }
static void tex_list_hand(render_target* target) { (void)target; }
static void tex_list_audit(uint32_t list) { (void)list; }
void pc_tex_resource_for(unsigned tpage, unsigned clut) { (void)tpage, (void)clut; }
void pc_tex_resource_image(unsigned id) { (void)id; }
void pc_tex_resources_refresh(void) { }
void pc_tex_resources_room_begin(int serial) { (void)serial; }
int pc_tex_resource_pairs(void) { return 0; }
int pc_tex_resource_dropped(void) { return 0; }
int pc_tex_resource_images(void) { return 0; }
#endif
static int report_mask_check;
/* Depth (GTE SZ) for the next pc_hw_triangle only; primitives without it are 2D. */
void pc_hw_set_depth(const int* depth)
{ PC_HW_METER(set_depth);
    memcpy(pending_depth, depth, sizeof pending_depth);
    has_pending_depth = 1;
}
void pc_hw_set_packet(const void* packet);
static void record_triangle(const float* world, unsigned code, unsigned tpage, unsigned clut, const int* uv, const short* delta, float xscale);
/* Queue one triangle; state is the CPU rasterizer's at the time of drawing.
 * Returns 1 when a native draw covers it and the CPU's reference VRAM is
 * not kept for its kind: the CPU
 * rasterizer may skip it (its area is then drawn only in the target). */
static void mark_stale(const int* clip);
enum { STALE_MISSING = PC_STALE_MISSING, STALE_PLACED = PC_STALE_PLACED, STALE_DRAWN = PC_STALE_DRAWN }; /* (the stale lists, below) */
static void mark_stale_kind(const int* clip, int kind);
int pc_hw_suppress; /* the packet being drawn is left out of the hardware picture (a draw item it hides): the game side's flag; the renderer has its own copy, below */
static int rsuppress;
void pc_hw_set_suppress(int v) { rsuppress = v; }
/* 2D polygon edges drawn in this ordering table (whole VRAM pixels): a
 * joined line along one reaches it (pc_hw_line). Open addressing, cleared
 * by generation at each table. */
#define EDGE_SLOTS 8192
static uint64_t edge_keys[EDGE_SLOTS];
static uint32_t edge_generations[EDGE_SLOTS], edge_generation = 1;
static uint64_t edge_key(int x0, int y0, int x1, int y1)
{
    uint32_t a = (uint32_t)(x0 & 0xFFFF) | (uint32_t)(y0 & 0xFFFF) << 16;
    uint32_t b = (uint32_t)(x1 & 0xFFFF) | (uint32_t)(y1 & 0xFFFF) << 16;
    return a < b ? (uint64_t)a << 32 | b : (uint64_t)b << 32 | a;
}
static int edge_find(uint64_t key, int add)
{
    uint32_t h = (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> 40) & (EDGE_SLOTS - 1);
    for (int probe = 0; probe < 32; probe++, h = (h + 1) & (EDGE_SLOTS - 1)) {
        if (edge_generations[h] != edge_generation) {
            if (add) {
                edge_generations[h] = edge_generation;
                edge_keys[h] = key;
            }
            return 0;
        }
        if (edge_keys[h] == key)
            return 1;
    }
    return 0;
}
static void edge_note(int x0, int y0, int x1, int y1)
{
    if (PC_UI_DRAW_SETTING(lines, pc_ui_lines) == PC_UI_LINES_JOINED && pc_hw_scale > 1 && (x0 != x1 || y0 != y1))
        edge_find(edge_key(x0, y0, x1, y1), 1);
}
/* A triangle of a full-screen fade: one flat grey over the whole drawing area. */
/* One flat colour over the three corners, not black: what a screen fade is. */
static int screen_flat(const int* rgb)
{
    for (int k = 1; k < 9; k++)
        if (rgb[k] != rgb[0])
            return 0;
    return rgb[0] > 0;
}
static int screen_fade(const int* xy, const int* rgb, const int* clip)
{
    for (int k = 1; k < 9; k++)
        if (rgb[k] != rgb[0])
            return 0;
    int x0 = xy[0], x1 = xy[0], y0 = xy[1], y1 = xy[1];
    for (int k = 1; k < 3; k++) {
        x0 = xy[k * 2] < x0 ? xy[k * 2] : x0, x1 = xy[k * 2] > x1 ? xy[k * 2] : x1;
        y0 = xy[k * 2 + 1] < y0 ? xy[k * 2 + 1] : y0, y1 = xy[k * 2 + 1] > y1 ? xy[k * 2 + 1] : y1;
    }
    return rgb[0] > 0 && x0 <= clip[0] && y0 <= clip[1] && x1 >= clip[0] + clip[2] - 1 && y1 >= clip[1] + clip[3] - 1;
}
/* The game's afterimage: a 2D sprite that draws the other frame buffer (the
 * picture shown last: the game camera's previous frame) over this frame,
 * semi-transparent. A moved view leaves out samples of the other buffer. */
extern int pc_live_camera_active(void) __attribute__((weak));
long pc_hw_afterimages_skipped;
static int other_frame_sample(const int* uv, unsigned code, unsigned tpage, const int* clip, int is_2d)
{
    if (!(code & 4) || !is_2d || ((tpage >> 7) & 3) != 2 || !clip || clip[2] <= 0 || clip[3] <= 0)
        return 0;
    int u0 = uv[0], u1 = uv[0], v0 = uv[1], v1 = uv[1];
    for (int i = 1; i < 3; i++) {
        u0 = uv[i * 2] < u0 ? uv[i * 2] : u0, u1 = uv[i * 2] > u1 ? uv[i * 2] : u1;
        v0 = uv[i * 2 + 1] < v0 ? uv[i * 2 + 1] : v0, v1 = uv[i * 2 + 1] > v1 ? uv[i * 2 + 1] : v1;
    }
    int x0 = (tpage & 15) * 64 + u0, x1 = (tpage & 15) * 64 + u1;
    int y0 = ((tpage >> 4) & 1) * 256 + v0, y1 = ((tpage >> 4) & 1) * 256 + v1;
    /* The other buffer: the drawing area's neighbour (side by side). */
    int other = clip[0] >= clip[2] ? clip[0] - clip[2] : clip[0] + clip[2];
    if (x0 >= other + clip[2] || x1 < other || y0 >= clip[1] + clip[3] || y1 < clip[1])
        return 0;
    return 1;
}
static int free_camera_afterimage(const int* uv, unsigned code, unsigned tpage, const int* clip, int is_2d)
{
    if (!pc_live_camera_active || !pc_live_camera_active() || !other_frame_sample(uv, code, tpage, clip, is_2d))
        return 0;
    ++pc_hw_afterimages_skipped;
    return 1;
}
/* PRODUCER SIDE (T1 R1): whether a native list covers this triangle (a drop shadow or effect the list drew), so the CPU rasterizer
 * may leave it out, and how the renderer is to treat it. Reads only the frame's coverage table (the effect ranges and which lists
 * drew), the settings and the game-side suppress flag, never the GPU; the primitive state it needs (2D or not) comes in as an
 * argument, as the walk set it. It marks stale areas (the tables the CPU rasterizer's skip and the read-backs go by) and counts.
 * The renderer's part is pc_hw_triangle_apply. */
/* The area a drawn primitive leaves stale: its bounds `b` (x0, y0, x1, y1, exclusive), widened by 2 (a scaled glyph, a precise corner, a line's end
 * pixel), inside the drawing area `clip`; no bounds: the whole drawing area. */
void pc_hw_drawn_area(const int* clip, const int* b, int* area)
{
    if (!b) {
        memcpy(area, clip, 4 * sizeof *area);
        return;
    }
    int x0 = b[0] - 2 > clip[0] ? b[0] - 2 : clip[0], y0 = b[1] - 2 > clip[1] ? b[1] - 2 : clip[1];
    int x1 = b[2] + 2 < clip[0] + clip[2] ? b[2] + 2 : clip[0] + clip[2], y1 = b[3] + 2 < clip[1] + clip[3] ? b[3] + 2 : clip[1] + clip[3];
    area[0] = x0, area[1] = y0, area[2] = x1 > x0 ? x1 - x0 : 0, area[3] = y1 > y0 ? y1 - y0 : 0;
}
void pc_hw_triangle_decide(const int* uv, unsigned code, unsigned tpage, const int* clip, int is_2d, int effect, int mark,
    int suppress, const int* bounds, pc_hw_tri_decision* out)
{
    memcpy(out->area, clip, sizeof out->area);
    out->skip = 0, out->action = PC_HW_TRI_IGNORE, out->ui = 0, out->other = 0, out->stats = 0, out->mark = 0;
    out->suppress = suppress; /* (the digest takes it, whether the renderer is on or not: left unset when it was off, a triangle's note carried stack garbage and the stream digest was not the same from build to build) */
    if (!pc_hw_active) {
        pc_hw_meter_result(PC_HW_triangle, PC_HW_WHY_TRI_INACTIVE, 0);
        return;
    }
    if (suppress || free_camera_afterimage(uv, code, tpage, clip, is_2d)) {
        out->action = PC_HW_TRI_RESET;
        pc_hw_meter_result(PC_HW_triangle, PC_HW_WHY_TRI_SUPPRESSED, 0);
        return;
    }
    const effect_range* range = pc_hwr_effect(effect);
    if (range && range->covered) {
        out->stats |= 1u << 0;
        out->action = PC_HW_TRI_RESET;
        out->mark = 1; /* (the renderer marks its set when it applies the decision) */
        pc_hw_meter_result(PC_HW_triangle, PC_HW_WHY_TRI_EFFECT_STALE, 1);
        out->skip = 1;
        return;
    }
    if (range)
        out->stats |= 1u << 1;
    /* ui: screen furniture, its texture may be magnified (pc_ui_upscale); not an effect's items (world geometry). */
    out->action = PC_HW_TRI_DRAW, out->ui = is_2d && !range, out->other = !is_2d;
    if (mark) { /* what it draws is the target's alone: game VRAM lacks it (the renderer marks its set when it applies the decision) */
        pc_hw_drawn_area(clip, bounds, out->area);
        out->mark = 1;
    }
}
/* The renderer's part: queue the triangle (or, for a left-out one, drop the pending depth and precise positions). */
/* A laid-out string (ui_text.h pc_ui_text_quad.run) drawn into the target: its glyphs are placed on the internal resolution's pixels as one string, the first glyph
 * at its own place rounded and each other at its distance from that, rounded (the same whole pixels wherever the string is), so the gaps inside a word
 * do not change as the string moves by a fraction of a pixel (a slide's images: each glyph rounding by itself shifted the gaps by a pixel). */
static void text_run_snap(hw_vertex* t)
{
    static struct {
        uint32_t run;
        float at, snapped;
    } ref[256];
    static uint32_t calls_seen;
    if (calls_seen != text_emit_calls)
        calls_seen = text_emit_calls, memset(ref, 0, sizeof ref);
    float scale = (float)pc_hw_scale_x, x0 = fminf(t[0].x, fminf(t[1].x, t[2].x)), at = x0 * scale;
    int s = (int)(triangle_run * 2654435761u >> 24);
    for (int probe = 0; probe < 8 && ref[s].run && ref[s].run != triangle_run; probe++)
        s = (s + 1) & 255;
    float snapped;
    if (ref[s].run == triangle_run)
        snapped = ref[s].snapped + floorf(at - ref[s].at + 0.5f + RUN_TIE);
    else {
        snapped = roundf(at);
        if (!ref[s].run)
            ref[s].run = triangle_run, ref[s].at = at, ref[s].snapped = snapped;
    }
    float delta = snapped / scale - x0;
    for (int k = 0; k < 3; k++)
        t[k].x += delta;
}
static void triangle_apply_body(const int* xy, const int* uv, const int* rgb, unsigned code, unsigned tpage, unsigned clut,
    unsigned window, const int* clip, int mask_set, int mask_check, const pc_hw_tri_decision* decision)
{
    short screen_delta[6];
    int screen_effect = has_screen_delta;
    if (screen_effect)
        memcpy(screen_delta, pending_screen_delta, sizeof screen_delta);
    has_screen_delta = 0;
    if (text_piece_count && !text_emitting)
        text_run_flush(); /* buffered text was drawn before this */
    if (decision->action == PC_HW_TRI_IGNORE)
        return;
    if (decision->action == PC_HW_TRI_RESET) {
        has_pending_depth = has_pending_precise = 0;
        return;
    }
    if (mask_check && !report_mask_check++)
        fprintf(stderr, "[gpu] mask-bit test is not mirrored by the hardware path yet\n");
    int ui = decision->ui, other = decision->other;
    int textured_early = (code & 4) != 0;
    /* A host picture is a 15-bit sprite's texels: its CLUT word has bit 15 set (a CLUT's y is at most 511, so a real one never does) and its
     * low bits name the picture (pc_hw_picture_set). The picture is all it shows (it has no texels in the texture space: the save list's
     * rows, save_picture.h): one not held here draws nothing. */
    const int picture_layer = textured_early && ((tpage >> 7) & 3) == 2 && (clut & 0x8000)
        && (int)(clut & 0x7fff) < PICTURE_LAYERS && picture_held[clut & 0x7fff] ? (int)(clut & 0x7fff) : -1;
    if (textured_early && (clut & 0x8000) && ((tpage >> 7) & 3) == 2) {
        if (picture_layer < 0)
            return;
        clut = 0;
    }
    if (picture_layer >= 0)
        ui = 0, window |= WINDOW_PICTURE;
    if (has_pending_translucent)
        flush();
    if (side_paint_count && !primitive_2d)
        side_paint_forget(clip[0], clip[1], clip[2], clip[3]); /* 3D (Hor+) spans the view */
    /* Widescreen: what the target holds where this draws is not what the
     * CPU rasterizer draws there (2D placed for the view, Hor+ 3D), so a
     * texture sampling it (a screen copy of rows of the frame being drawn,
     * as the memory-card screens' text box does) reads it back first, as
     * it does for displayed frames (pc_hw_set_display). */
    if (!ui_pass_fbo && hw_n && layout_enabled())
        mark_stale_kind(clip, STALE_PLACED);
    int textured = (code & 4) != 0, semi = (code & 2) != 0;
    /* Widescreen: an anchored primitive (HUD at a screen edge; its GTE
     * projections were not narrowed) scales about that edge, its drawing
     * area with it; other 2D compresses about the drawing area's centre,
     * except screen-covering 2D (pc_hw_set_bounds), which spans the view. */
    int fill = hw_n && primitive_anchor == PC_VIEW_FILL && !primitive_cover && layout_enabled();
    int anchored = edge_anchored() && !primitive_cover;
    int extend = hw_n && primitive_2d && !anchored && !fill && !primitive_cover ? primitive_extend : 0;
    int compress = hw_n && primitive_2d && !anchored && !fill && !primitive_cover && !extend
        && !primitive_narrowed;
    float middle = clip[1] + clip[3] * 0.5f; /* PC_VIEW_FILL magnifies Y about it */
    float centre = clip[0] + clip[2] * 0.5f;
    int area[4];
    if (anchored) {
        float left = anchor_x((float)clip[0]), right = anchor_x((float)(clip[0] + clip[2]));
        area[0] = (int)floorf(left);
        area[1] = clip[1];
        area[2] = (int)ceilf(right) - area[0];
        area[3] = clip[3];
    } else if ((compress || extend) && layout_enabled() && primitive_anchor != PC_VIEW_WORLD && primitive_anchor != PC_VIEW_SLIDE) {
        /* The drawing area compressed like its contents (an extended side
         * reaches the view's edge). */
        float left = extend < 0 ? (float)clip[0] : centre + (clip[0] - centre) * hw_k;
        float right = extend > 0 ? (float)(clip[0] + clip[2]) : centre + (clip[0] + clip[2] - centre) * hw_k;
        area[0] = (int)floorf(left + 0.001f);
        area[1] = clip[1];
        area[2] = (int)ceilf(right - 0.001f) - area[0];
        area[3] = clip[3];
    } else
        memcpy(area, clip, sizeof area);
    /* Extended: the far end compressed, the near edge of the screen at the
     * view's edge, linearly in between. */
    float extend_from = 0.0f, extend_scale = 1.0f;
    if (extend > 0) {
        float right = (float)(clip[0] + clip[2]);
        extend_from = centre + (primitive_span[0] - centre) * hw_k;
        extend_scale = (right - extend_from) / (right - primitive_span[0]);
    } else if (extend < 0) {
        float left = (float)clip[0];
        extend_from = centre + (primitive_span[1] - centre) * hw_k;
        extend_scale = (extend_from - left) / (primitive_span[1] - left);
    }
    int depth[3] = { 0, 0, 0 };
    if (has_pending_depth && !primitive_2d)
        memcpy(depth, pending_depth, sizeof depth);
    if (!ui_pass_fbo && primitive_2d && primitive_narrowed && hw_n)
        ++packet_stats.narrowed_triangles;
    has_pending_depth = 0;
    if (other && (depth[0] | depth[1] | depth[2])) {
        ++packet_stats.legacy_other_triangles;
    }
    /* 2D: a flipped sprite's coordinates (pc_hw_set_flipped_uv), and texels
     * kept inside the primitive (FLAG_CLAMP). */
    int texcoord[6], ui_flags = 0;
    for (int i = 0; i < 6; i++)
        texcoord[i] = uv[i] + (textured ? primitive_uv_shift[i & 1] : 0);
    if (textured && !(depth[0] | depth[1] | depth[2]))
        ui_flags |= FLAG_CLAMP;
    int bounds[4] = { 255, 255, 0, 0 };
    /* (the far edge is exclusive, up to 256: a sprite to the page's edge samples its last texel, 255; clamped to 255 here, the shader's
     * [min, max - 1] left it out and drew 254 twice: a seam down every 256-texel tile of a picture, the title backdrop's at its centre) */
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 2; k++) {
            int c = texcoord[i * 2 + k] < 0 ? 0 : texcoord[i * 2 + k] > 256 ? 256 : texcoord[i * 2 + k];
            bounds[k] = c < bounds[k] ? c : bounds[k];
            bounds[k + 2] = c > bounds[k + 2] ? c : bounds[k + 2];
        }
    bounds[0] = bounds[0] > 255 ? 255 : bounds[0], bounds[1] = bounds[1] > 255 ? 255 : bounds[1];
    /* 2D: the texels it samples, magnified (MMPX) or, for text and icons,
     * drawn from a font (ui_text, button_prompts: distance texels, drawn
     * anti-aliased in batches of their own, BLEND_TEXT). The far bound is an
     * edge the rasterizer never reaches: [min, max - 1], as the shader clamps. */
    int16_t ui_offset[2] = { 0, 0 };
    int distance = 0;
    if (PC_UI_DRAW_SETTING(upscale, pc_ui_upscale) || PC_UI_DRAW_SETTING(text, pc_ui_text) || pc_button_prompts_active() || PC_UI_DRAW_SETTING(bubbles, pc_ui_bubbles)) {
        pc_ui_upscale_draw_area(area);
        if (has_text_xy && text_use_image && textured) {
            /* A laid-out glyph: its image, looked up by text_run_flush. */
            ui_offset[0] = text_offset[0], ui_offset[1] = text_offset[1];
            memcpy(bounds, text_bounds, sizeof bounds); /* (the whole image: its strips sample across rows) */
            ui_flags |= FLAG_UI;
            distance = 1;
        } else if (ui && textured && !(depth[0] | depth[1] | depth[2])) {
            int u1 =bounds[2] > bounds[0] ? bounds[2] - 1 : bounds[0], v1 = bounds[3] > bounds[1] ? bounds[3] - 1 : bounds[1];
            pc_ui_upscale_draw_picture(cur_attr.picture); /* (the end screen's picture its draw item named, ui_traced.c) */
            int found = pc_ui_upscale_lookup(renderer_view(), tpage, clut, pc_tex_window_of_word(window), bounds[0], bounds[1], u1, v1, pc_hw_scale,
                ui_offset);
            if (found > 0 && asked_atlas_full(1))
                found = -1;
            if (found < 0 && !ui_pass_fbo) {
                /* The atlas is full: draw what uses it, then start it afresh
                 * (recorded frames sample it: no replays of them). */
                for (int whole = 0; whole < 2 && found < 0; whole++) {
                    restart_atlas(whole);
                    found = pc_ui_upscale_lookup(renderer_view(), tpage, clut, pc_tex_window_of_word(window), bounds[0], bounds[1], u1, v1,
                        pc_hw_scale, ui_offset);
                }
            }
            if (found > 0)
                ui_flags |= FLAG_UI;
            distance = found == 2;
        }
    }
    /* Blend mode, + 4 for translucent screen furniture (no depth): that
     * replaces the depth and surface behind it, so post effects and lights
     * treat it as UI. */
    int blend = semi ? (int)((tpage >> 5) & 3) + (depth[0] | depth[1] | depth[2] ? 0 : 4) : -1;
    if (exact_cover)
        blend = BLEND_COVER;
    else if (blend == 2 + 4 && !textured && (primitive_screen ? screen_flat(rgb) : screen_fade(xy, rgb, clip)))
        blend = BLEND_FADE; /* recorded with where it lands (below) */
    else if (blend == 1 + 4 && !textured && primitive_screen && screen_flat(rgb))
        blend = BLEND_FADE_ADD; /* a typed screen quad that adds */
    if (distance)
        blend = BLEND_TEXT + (semi ? (int)((tpage >> 5) & 3) : 4);
    /* 2D at an opacity (pc_hw_opacity_packets): over what is drawn by it, in
     * the text passes (the target's: not text from distance texels). */
    int fade = (primitive_opacity < 256 || primitive_edge_fade)
        && primitive_2d && !(depth[0] | depth[1] | depth[2]) && !exact_cover;
    if (fade && !distance)
        blend = BLEND_TEXT_TARGET + (semi ? (int)((tpage >> 5) & 3) : 4);
    if (blend >= 4 && blend < 8 && (weather_primitive || cur_attr.effect >= 0))
        blend += BLEND_WORLD_SCREEN - 4;
    if (blend != batch_blend || primitive_frame != batch_frame || memcmp(area, batch_clip, sizeof batch_clip)
        || batch_count + (blend == BLEND_FADE || blend == BLEND_FADE_ADD ? 6 : 3) > MAX_VERTICES) {
        flush();
        batch_blend = blend, batch_frame = primitive_frame;
        memcpy(batch_clip, area, sizeof batch_clip);
    }
    tex_pure = 0;
    if (textured && picture_layer < 0) { /* (a host picture reads no texels: nothing of the texture space or the frame to note) */
        if (!ui_pass_fbo && !own_active)
            own_fold(); /* (a textured primitive drawn without pc_hw_sample_texture) */
        if (ui_pass_fbo) {
            int box[4];
            sample_box(window, uv, box);
            tex_note(tpage, clut, window, box);
        } else if (own_count) {
            ++tex_own_tri;
            own_apply();
#ifdef ROOD_VULKAN
            if (pc_vk_on() && !capture_taken) { /* (the copies went into the texture memory: the resources made from it) */
                int box[4];
                sample_box(window, uv, box);
                tex_note(tpage, clut, window, box);
            }
#endif
        } else {
            int box[4];
            sample_box(window, uv, box);
            if (batch_count) {
                int reach[2][4];
                pc_tex_sampling sampling = pc_tex_describe(NULL, tpage, clut, box);
                pc_tex_reach(&sampling, reach);
                if (rec_drawn(reach[0][0], reach[0][1], reach[0][2] + 1, reach[0][3] + 1))
                    flush(); /* (a replay reads what the frame drew before a sampler of it: its own op) */
            }
            tex_note(tpage, clut, window, box); /* (a draw that samples the frame reads its capture) */
        }
        /* A glyph or icon drawn from distance texels samples the atlas, not the page: all it reads of VRAM is its CLUT (the shader's text_colour), so it is a resource
         * draw when the palette is a current resource, whatever lies under the page (an own copy, a page not ready). */
        if (distance && pc_tex_depth(tpage) < 2)
            tex_pure = tex_palette_ready(tpage, clut, window);
    }
    const int captured_indexed = textured && !ui_pass_fbo && capture_taken && pc_tex_depth(tpage) < 2 && tpage == capture_tpage && clut == capture_clut;
    if (captured_indexed && !tex_palette_ready(tpage, clut, window)) /* (its indices from the capture, its palette's slot a handle as a resource draw's) */
        tex_hand[1] = 0, capture_unresolved();
    const uint16_t hand[2] = { tex_pure ? tex_hand[0] : 0, tex_pure || captured_indexed ? tex_hand[1] : 0 };
    uint8_t flags = (uint8_t)((textured ? FLAG_TEXTURED : 0) | ((textured ? code & 1 : primitive_direct) ? FLAG_RAW : 0)
        | (semi || exact_cover ? FLAG_SEMI : 0) | (mask_set ? FLAG_MASK : 0) | (exact_cover ? FLAG_COVER : 0)
        | (fade ? FLAG_FADE : 0) | ui_flags);
    /* Positions: unrounded for projected 3D vertices, else the packet's. */
    float pos[6];
    for (int i = 0; i < 6; i++)
        pos[i] = (float)xy[i];
    /* 2D packets carry whole pixels unless the game placed them finer
     * (sub-pixel text, pc_ui_subpixel). */
    if (has_pending_precise && (!primitive_2d || PC_UI_DRAW_SETTING(subpixel, pc_ui_subpixel)) && r_subpixel)
        memcpy(pos, pending_precise, sizeof pos);
    has_pending_precise = 0;
    /* Shapes the port builds itself (joined lines, vector bubbles): their
     * own unrounded positions (pc_hw_shape_triangle). */
    if (has_exact)
        memcpy(pos, exact_xy, sizeof pos);
    if (has_text_xy)
        memcpy(pos, text_xy, sizeof pos);
    if (cur_attr.has_sub) { /* an item finer than the whole pixels of its corners: the top's corners by the top's offset, the bottom's by the bottom's */
        float mid = (fminf(pos[1], fminf(pos[3], pos[5])) + fmaxf(pos[1], fmaxf(pos[3], pos[5]))) * 0.5f;
        for (int i = 0; i < 3; i++) {
            pos[i * 2] += cur_attr.sub[0];
            pos[i * 2 + 1] += pos[i * 2 + 1] <= mid ? cur_attr.sub[1] : cur_attr.sub[2];
        }
    }
    /* View-space face normal from the projected vertices: invert the GTE
     * projection (sx = ofx + H x / z, X narrowed by 3/4 in widescreen). The
     * drawing area's origin is the framebuffer's screen origin. */
    int8_t normal[4] = { 0, 0, 0, 0 };
    float r[3][3], t[3], h, ofx, ofy, world[9];
    int has_world = 0;
    if (depth[0] > 0 && depth[1] > 0 && depth[2] > 0 && pc_hwc_scene_camera(r, t, &h, &ofx, &ofy) && h > 0) {
        float view[3][3], hx = h * (hw_k);
        for (int i = 0; i < 3; i++) {
            view[i][2] = (float)depth[i];
            view[i][0] = (pos[i * 2] - clip[0] - ofx) * view[i][2] / hx;
            view[i][1] = (pos[i * 2 + 1] - clip[1] - ofy) * view[i][2] / h;
        }
        float a[3], b[3], n[3];
        for (int k = 0; k < 3; k++)
            a[k] = view[1][k] - view[0][k], b[k] = view[2][k] - view[0][k];
        n[0] = a[1] * b[2] - a[2] * b[1];
        n[1] = a[2] * b[0] - a[0] * b[2];
        n[2] = a[0] * b[1] - a[1] * b[0];
        float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        /* World space (view -> world through the camera), for frame
         * interpolation and for the shadow casters below. */
        float inverse[3][3];
        if (pc_scene_invert_camera(r, inverse)) {
            has_world = 1;
            for (int i = 0; i < 3; i++) {
                float d[3] = { view[i][0] - t[0], view[i][1] - t[1], view[i][2] - t[2] };
                for (int k = 0; k < 3; k++)
                    world[i * 3 + k] = inverse[k][0] * d[0] + inverse[k][1] * d[1] + inverse[k][2] * d[2];
            }
        }
        /* Additive (B + F, B + F/4) non-room triangles glow. */
        int additive = (code & 2) && (((tpage >> 5) & 3) == 1 || ((tpage >> 5) & 3) == 3);
        if (has_world && additive && emissive_count < MAX_EMISSIVE_TRIANGLES) {
            emissive_source_collect[emissive_count] = PC_GLOW_ORIGIN_PACKET << 28 | texture_tag(tpage, clut);
            memcpy(emissive_collect + emissive_count * 9, world, sizeof world);
            pc_hw_surface* sf = &emissive_surface_collect[emissive_count++];
            for (int i = 0; i < 9; i++)
                sf->rgb[i] = (uint8_t)rgb[i];
            for (int i = 0; i < 6; i++)
                sf->uv[i] = textured ? (uint8_t)uv[i] : 0;
            sf->code = (uint8_t)code;
            sf->tpage = (uint16_t)tpage;
            sf->clut = (uint16_t)clut;
        }
        /* Characters and props cast shadows: opaque non-room 3D triangles. */
        if (has_world && !(code & 2) && collect_count < MAX_CASTER_TRIANGLES) {
            memcpy(caster_collect + collect_count * 9, world, sizeof world);
            pc_hw_surface* sf = &surface_collect[collect_count];
            for (int i = 0; i < 9; i++)
                sf->rgb[i] = (uint8_t)rgb[i];
            for (int i = 0; i < 6; i++)
                sf->uv[i] = textured ? (uint8_t)uv[i] : 0;
            sf->code = (uint8_t)code;
            sf->tpage = (uint16_t)tpage;
            sf->clut = (uint16_t)clut;
            ++collect_count;
        }
        if (length > 1e-6f) {
            if (n[0] * view[0][0] + n[1] * view[0][1] + n[2] * view[0][2] > 0)
                length = -length; /* face the camera */
            for (int k = 0; k < 3; k++)
                normal[k] = (int8_t)(n[k] / length * 127.0f);
            normal[3] = 100; /* lit, moving (G-buffer alpha) */
        }
    }
    if (fade)
        normal[0] = (int8_t)((primitive_opacity * 127 + 128) >> 8);
    if (primitive_rgb_fraction && primitive_2d && !(depth[0] | depth[1] | depth[2]))
        normal[1] = primitive_rgb_fraction; /* (screen vertices have no normal: its y is the colour's fraction) */
    if (!ui_pass_fbo)
        record_triangle(has_world ? world : NULL, code, tpage, clut, uv,
            screen_effect ? screen_delta : NULL, anchored || compress ? hw_k : extend ? extend_scale : 1.0f);
    if (primitive_2d && !has_exact && !has_text_xy && !(depth[0] | depth[1] | depth[2]))
        for (int i = 0; i < 3; i++)
            edge_note(xy[i * 2], xy[i * 2 + 1], xy[(i + 1) % 3 * 2], xy[(i + 1) % 3 * 2 + 1]);
    uv = texcoord;
    for (int i = 0; i < 3; i++) {
        hw_vertex* v = &batch[batch_count++];
        v->x = anchored ? (has_line_x ? line_x[i] : anchor_x(pos[i * 2]))
            : compress   ? centre + (pos[i * 2] - centre) * hw_k
            : extend > 0 ? extend_from + (pos[i * 2] - primitive_span[0]) * extend_scale
            : extend < 0 ? extend_from - (primitive_span[1] - pos[i * 2]) * extend_scale
                         : pos[i * 2];
        v->y = fill ? middle + (pos[i * 2 + 1] - middle) * (1.0f / hw_k) : pos[i * 2 + 1];
        v->z = (float)depth[i];
        v->r = (uint8_t)rgb[i * 3];
        v->g = (uint8_t)rgb[i * 3 + 1];
        v->b = (uint8_t)rgb[i * 3 + 2];
        v->flags = flags;
        v->u = (uint16_t)uv[i * 2];
        v->v = (uint16_t)uv[i * 2 + 1];
        v->tpage = (uint16_t)tpage;
        if (fade && primitive_edge_fade) { /* (an opacity of this vertex's own line) */
            /* (z: an opacity that runs across the primitive (its two lines' differ) marks it a ramp, UI only where it is whole: see the
             * draw shader's pass 3) */
            int8_t own[4] = { edge_fade_at(v->y), normal[1], (int8_t)(edge_fade_a[0] != edge_fade_a[1] ? 127 : normal[2]), normal[3] };
            memcpy(&v->nx, own, 4);
        } else
            memcpy(&v->nx, normal, 4);
        v->clut = (uint16_t)(picture_layer >= 0 ? picture_layer : clut);
        int captured = !ui_pass_fbo && capture_taken && (((tpage >> 7) & 3) == 2 || (tpage == capture_tpage && clut == capture_clut)); /* (an indexed page: the one the capture was taken for) */
        if (!ui_pass_fbo && textured)
            ++tex_how[tex_pure ? 0 : captured ? 1 : 2];
        v->window = window | (!ui_pass_fbo || distance ? triangle_tag : 0) | (tex_pure ? WINDOW_RESOURCE : 0) | (captured ? WINDOW_CAPTURE : 0);
        v->res[0] = hand[0], v->res[1] = hand[1];
        if (captured) {
            if (capture_log < 0)
                capture_log = getenv("ROOD_CAPTURE_LOG") != NULL;
            if (capture_log)
                fprintf(stderr, "[capture] v%u %g,%g\n", pc_vsync_count(), (double)pos[i * 2], (double)pos[i * 2 + 1]);
        }
        v->uv_min[0] = (uint8_t)bounds[0], v->uv_min[1] = (uint8_t)bounds[1];
        for (int k = 0; k < 2; k++) /* (inclusive: the last texel, [min, max - 1] of the exclusive edge) */
            v->uv_max[k] = (uint8_t)(bounds[k + 2] - 1 > bounds[k] ? (bounds[k + 2] - 1 > 255 ? 255 : bounds[k + 2] - 1) : bounds[k]);
        v->ui[0] = ui_offset[0], v->ui[1] = ui_offset[1];
    }
    batch_photo_layer[(batch_count - 3) / 3] = (unsigned char)photo_open_layer;
    batch_run[(batch_count - 3) / 3] = triangle_run;
    batch_order[(batch_count - 3) / 3] = primitive_order;
    batch_glyph[(batch_count - 3) / 3] = (glyph_id){ glyph_calls, glyph_piece, glyph_image };
    if ((!ui_pass_fbo || distance) && triangle_run && (triangle_tag & TEXT_TAG_LINE) && !(overlay_on && blend >= BLEND_TEXT && blend < BLEND_TEXT_TARGET)) /* (held for the window: its pixels are the grid) */
        text_run_snap(&batch[batch_count - 3]);
    if ((!ui_pass_fbo || distance) && glyph_log_on && glyph_piece >= 0 && !(overlay_on && blend >= BLEND_TEXT && blend < BLEND_TEXT_TARGET)
        && (triangle_tag & (PC_UI_DRAW_SETTING(text, pc_ui_text) == PC_UI_TEXT_FONT ? (PC_UI_DRAW_SETTING(layout, pc_ui_text_layout) == PC_UI_TEXT_LAYOUT_LINE ? TEXT_TAG_LINE : TEXT_TAG_CELL) : TEXT_TAG_GLYPH))) {
        const hw_vertex* t = &batch[batch_count - 3];
        uint32_t n = __atomic_load_n(&glyph_log_count, __ATOMIC_RELAXED);
        if (n < GLYPH_LOG_MAX) {
            glyph_record* r = &glyph_log[n];
            r->path = 0, r->id = glyph_calls, r->call = glyph_calls, r->vsync = pc_vsync_count(), r->tag = triangle_tag;
            r->piece = glyph_piece, r->image = glyph_image; /* (the glyph texels in the font page) */
            r->x = fminf(t[0].x, fminf(t[1].x, t[2].x)) * (float)pc_hw_scale_x, r->y = fminf(t[0].y, fminf(t[1].y, t[2].y)) * (float)pc_hw_scale;
            __atomic_store_n(&glyph_log_count, n + 1, __ATOMIC_RELEASE);
        } else
            ++glyph_log_dropped;
    }
    if (blend == BLEND_FADE || blend == BLEND_FADE_ADD) { /* (the fade's level is the game's published record, not read from this quad: pc_hw_frame_ui) */
        /* Again at far depth (z 65536: depth 1, what fills and uploads
         * leave): a backdrop the game filled or uploaded (ClearImage,
         * LoadImage) is no 3D either. Subtracted at depth 0 alone, the 2D
         * drawn over it darkened while it kept its brightness. */
        if (blend == BLEND_FADE) { /* (an adding fade is added to what fills and uploads left by the presenter's own, once) */
            memcpy(&batch[batch_count], &batch[batch_count - 3], 3 * sizeof *batch);
            for (int i = 0; i < 3; i++)
                batch[batch_count + i].z = 65536.0f;
            batch_photo_layer[batch_count / 3] = 0;
            batch_order[batch_count / 3] = primitive_order;
            batch_run[batch_count / 3] = 0;
            batch_glyph[batch_count / 3].piece = -1;
            batch_count += 3;
            if (!ui_pass_fbo)
                record_triangle(NULL, code, tpage, clut, uv, NULL, 1.0f);
        }
    }
    if (flags & FLAG_UI) {
        const hw_vertex* t = &batch[batch_count - 3];
        pc_ui_upscale_note(fminf(t[0].x, fminf(t[1].x, t[2].x)), fminf(t[0].y, fminf(t[1].y, t[2].y)),
            fmaxf(t[0].x, fmaxf(t[1].x, t[2].x)), fmaxf(t[0].y, fmaxf(t[1].y, t[2].y)));
    }
    has_line_x = 0;
    pc_hw_meter_result(PC_HW_triangle, PC_HW_WHY_TRI_DRAWN, 0);
}
/* The hook as the renderer's own drawing calls it (text pieces, shapes): decide and apply at once, on the renderer's own
 * primitive state. Returns 1 when a native draw covers it. */
/* The renderer's part of a triangle, with what the digest (boot_runtime.c) takes of it: the counters its decision names, then the
 * result, the anchor and opacity it drew with, and the packet counters as they stand. */
void pc_hw_triangle_apply(const int* xy, const int* uv, const int* rgb, unsigned code, unsigned tpage, unsigned clut,
    pc_tex_window box, const int* clip, int mask_set, int mask_check, const pc_hw_tri_decision* decision)
{ PC_HW_METER(triangle);
    const unsigned window = pc_tex_window_word(box); /* (the box in the vertices' window word, below their flags) */
    if (ui_pass_fbo) {
        triangle_apply_body(xy, uv, rgb, code, tpage, clut, window, clip, mask_set, mask_check, decision);
        return;
    }
    if (decision->stats & 1)
        ++packet_stats.skipped_effect_triangles;
    if (decision->stats & 2)
        ++packet_stats.legacy_effect_triangles;
    if (decision->mark)
        mark_stale_kind(decision->area, decision->action == PC_HW_TRI_DRAW ? STALE_DRAWN : STALE_MISSING);
    triangle_apply_body(xy, uv, rgb, code, tpage, clut, window, clip, mask_set, mask_check, decision);
    int v[4] = { decision->skip, primitive_anchor | primitive_exact << 8, primitive_opacity, decision->suppress };
    pc_stream_note(1, v, 4);
    pc_stream_note(2, (const int*)&packet_stats, (int)(sizeof packet_stats / sizeof(int)));
}
int pc_hw_triangle(const int* xy, const int* uv, const int* rgb, unsigned code, unsigned tpage, unsigned clut, pc_tex_window window,
    const int* clip, int mask_set, int mask_check)
{ PC_HW_METER(triangle);
    pc_hw_tri_decision decision;
    pc_hw_triangle_decide(uv, code, tpage, clip, primitive_2d, poly_effect, 0, rsuppress, NULL, &decision);
    pc_hw_triangle_apply(xy, uv, rgb, code, tpage, clut, window, clip, mask_set, mask_check, &decision);
    return decision.skip;
}
/* Rectangle (sprite or tile) as two triangles; uv spans the rectangle 1:1. */
static void rect_triangles(int x, int y, int w, int h, int u, int v, unsigned rgb, unsigned code,
    unsigned tpage, unsigned clut, unsigned window, const int* clip, int mask_set, int mask_check);

/* ---- ui_text_layout line: runs of glyph sprites laid out as lines ----
 *
 * While line layout is on (ui_text.h), a 2D sprite that is (a strip of) a
 * dialogue or menu glyph is drawn as itself, tagged TEXT_TAG_GLYPH (drawn
 * only while the layout is off: redraws of the same frame compare), and
 * buffered with the drawing state it was drawn in. The next primitive of
 * any other kind (or the end of the batch) ends the run: ui_text.c lays its
 * glyphs out as lines and each piece is drawn again as its laid-out quad,
 * tagged TEXT_TAG_LINE, in its order and state, before that primitive. */
#define TEXT_PIECES 4096
typedef struct {
    pc_ui_text_piece_info info;
    uint64_t order;
    unsigned rgb, code, window;
    int mask_set, mask_check;
    int is_2d, cover, extend, narrowed, anchor, opacity, uv_shift[2];
    float span[2];
    int edge_fade; /* the packet's edge fade (primitive_edge_fade, edge_fade_*) */
    float edge_y[2], edge_a[2];
    int sprite; /* a sprite (else a scaled quad) */
    uint8_t has_sub;
    float sub[3]; /* its sprite's sub-pixel place (pc_hw_attr) */
    int8_t frame; /* what it is filed under (primitive_frame), as its clip */
} text_piece;
static text_piece text_pieces[TEXT_PIECES];

/* A quad's two triangles at unrounded corners (x0, y0)-(x1, y1) over texels
 * (u0, v0)-(u1, v1) (exclusive ends), in the current state; `image`: from
 * the laid-out glyph image at text_offset, else as any 2D region. */
static void text_quad(float x0, float y0, float x1, float y1, int u0, int v0, int u1, int v1, int image,
    const text_piece* p)
{
    float corners[4][2] = { { x0, y0 }, { x1, y0 }, { x0, y1 }, { x1, y1 } };
    int texels[4][2] = { { u0, v0 }, { u1, v0 }, { u0, v1 }, { u1, v1 } };
    static const int order[2][3] = { { 0, 1, 2 }, { 1, 3, 2 } };
    int colors[9];
    for (int k = 0; k < 9; k++)
        colors[k] = (p->rgb >> ((k % 3) * 8)) & 255;
    pc_hw_set_packet(NULL);
    for (int t = 0; t < 2; t++) {
        int xy[6], uv[6];
        for (int k = 0; k < 3; k++) {
            int c = order[t][k];
            text_xy[k * 2] = corners[c][0], text_xy[k * 2 + 1] = corners[c][1];
            xy[k * 2] = (int)floorf(corners[c][0] + 0.5f), xy[k * 2 + 1] = (int)floorf(corners[c][1] + 0.5f);
            uv[k * 2] = texels[c][0], uv[k * 2 + 1] = texels[c][1];
        }
        has_text_xy = 1;
        text_use_image = image;
        pc_hw_triangle(xy, uv, colors, p->code, p->info.tpage, p->info.clut, pc_tex_window_of_word(p->window), p->info.clip, p->mask_set,
            p->mask_check);
        has_text_xy = text_use_image = 0;
    }
}

/* A laid-out picture of its line (ui_text.h pc_ui_text_quad: image -1, moved): the original drawn where the line set it. */
static int text_moved_picture(const pc_ui_text_quad* q, const pc_ui_text_piece_info* in)
{
    return q->image < 0 && (q->x != in->x || q->y != in->y);
}

/* Each buffered piece drawn as its laid-out quad (or, not laid out, as the
 * original), in its order and drawing state; a line's pictures first, at its first piece. A picture is the game's texels, drawn into
 * the target, while the letters of its line may be held for the overlay (pc_hw_text_overlay): drawn after them, a picture baked the
 * held letters whose quads it touches (their margins reach it: the "b" after "□", the comma after "○") into the target at the internal
 * resolution, their edges the internal resolution's. The line's glyphs never overlap (ui_text.c places each clear of its
 * neighbours), so which of them draws first is not seen: its pictures draw before its letters are held. */
static void text_emit(int count, const pc_ui_text_quad* quads)
{
    ++glyph_calls;
    uint32_t mix = ++text_emit_calls * 2654435761u; /* (each call's runs are its own: a run's number is only the layout call's) */
    /* Each line's pictures listed at its first piece (picture_next: the next picture of the list, -1 the end), the pictures left out
     * where they are. */
    static int picture_head[TEXT_PIECES], picture_next[TEXT_PIECES];
    static struct {
        uint32_t run;
        int first;
    } firsts[2 * TEXT_PIECES];
    static int firsts_used[2 * TEXT_PIECES], firsts_count;
    for (int k = 0; k < firsts_count; k++)
        firsts[firsts_used[k]].run = 0;
    firsts_count = 0;
    for (int j = 0; j < count; j++) {
        picture_head[j] = picture_next[j] = -1;
        if (!quads[j].run)
            continue;
        unsigned h = (quads[j].run * 2654435761u) % (2 * TEXT_PIECES);
        while (firsts[h].run && firsts[h].run != quads[j].run)
            h = (h + 1) % (2 * TEXT_PIECES);
        if (!firsts[h].run)
            firsts[h].run = quads[j].run, firsts[h].first = j, firsts_used[firsts_count++] = (int)h;
        int f = firsts[h].first;
        if (text_moved_picture(&quads[j], &text_pieces[j].info)) { /* (appended to its line's list, in its order) */
            int* link = &picture_head[f];
            while (*link >= 0)
                link = &picture_next[*link];
            *link = j;
        }
    }
    for (int at = 0, pending = -1; at < count || pending >= 0;) {
        int i;
        if (pending >= 0) /* (the pictures of the line whose first piece is next) */
            i = pending, pending = picture_next[pending];
        else if (picture_head[at] >= 0) {
            pending = picture_head[at], picture_head[at] = -1;
            continue;
        } else {
            i = at++;
            if (quads[i].run && text_moved_picture(&quads[i], &text_pieces[i].info))
                continue; /* (drawn with its line's first piece) */
        }
        const text_piece* p = &text_pieces[i];
        const pc_ui_text_quad* q = &quads[i];
        triangle_run = q->run ? (q->run ^ mix) | 1u : 0;
        glyph_piece = i, glyph_image = p->info.u | p->info.v << 8; /* (the glyph's texels in the game's font page: which letter) */
        primitive_2d = p->is_2d, primitive_cover = p->cover;
        primitive_order = p->order, primitive_frame = p->frame;
        primitive_extend = p->extend, primitive_narrowed = p->narrowed, primitive_anchor = p->anchor;
        primitive_opacity = p->opacity;
        cur_attr.has_sub = p->has_sub, memcpy(cur_attr.sub, p->sub, sizeof p->sub);
        primitive_edge_fade = p->edge_fade;
        memcpy(edge_fade_y, p->edge_y, sizeof p->edge_y), memcpy(edge_fade_a, p->edge_a, sizeof p->edge_a);
        primitive_uv_shift[0] = p->uv_shift[0], primitive_uv_shift[1] = p->uv_shift[1];
        primitive_span[0] = p->span[0], primitive_span[1] = p->span[1];
        has_line_x = has_exact = exact_cover = has_pending_depth = has_pending_precise = 0;
        const pc_ui_text_piece_info* in = &p->info;
        int found = 0;
        if (q->image >= 0) {
            found = pc_ui_upscale_lookup_image(q->image, pc_hw_scale, text_offset);
            if (found > 0 && asked_atlas_full(2))
                found = -1;
            if (found < 0 && !ui_pass_fbo) { /* the atlas is full: as pc_hw_triangle does */
                for (int whole = 0; whole < 2 && found < 0; whole++) {
                    restart_atlas(whole);
                    found = pc_ui_upscale_lookup_image(q->image, pc_hw_scale, text_offset);
                }
            }
        }
        if (found > 0) {
            text_bounds[0] = text_bounds[1] = 0, text_bounds[2] = q->w, text_bounds[3] = q->h;
            text_quad(q->x, q->y, q->x + q->w * q->k, q->y + (q->row1 - q->row0) * q->k, 0, q->row0, q->w, q->row1, 1,
                p);
        }
        else if (text_moved_picture(q, in)) /* the original, where its line set it (a picture of the line) */
            text_quad(q->x, q->y, q->x + 12 * in->k, q->y + in->h * in->k, in->u, in->v, in->u + 12, in->v + in->h, 0, p);
        else if (p->sprite) /* not laid out: the original */
            rect_triangles((int)in->x, (int)in->y, 12, in->h, in->u, in->v, p->rgb, p->code, in->tpage, in->clut,
                p->window, in->clip, p->mask_set, p->mask_check);
        else
            text_quad(in->x, in->y, in->x + 12 * in->k, in->y + in->h * in->k, in->u, in->v, in->u + 12,
                in->v + in->h, 0, p);
    }
    glyph_piece = -1;
    triangle_run = 0;
}

static void text_run_flush(void)
{
    if (!text_piece_count || text_emitting)
        return;
    int count = text_piece_count;
    text_piece_count = 0;
    text_emitting = 1;
    /* The state of whatever is being drawn now, restored after. */
    const uint64_t was_order = primitive_order;
    const int was_frame = primitive_frame;
    int was_2d = primitive_2d, was_cover = primitive_cover, was_extend = primitive_extend;
    int was_narrowed = primitive_narrowed, was_anchor = primitive_anchor, was_suppress = rsuppress;
    int was_opacity = primitive_opacity, was_edge_fade = primitive_edge_fade;
    float was_edge_y[2] = { edge_fade_y[0], edge_fade_y[1] }, was_edge_a[2] = { edge_fade_a[0], edge_fade_a[1] };
    int was_shift[2] = { primitive_uv_shift[0], primitive_uv_shift[1] };
    float was_span[2] = { primitive_span[0], primitive_span[1] };
    uintptr_t was_packet = current_packet;
    pc_hw_attr was_cur = cur_attr;
    int was_poly_effect = poly_effect;
    int was_line_x = has_line_x, was_exact = has_exact, was_cover_exact = exact_cover;
    int was_depth = has_pending_depth, was_precise = has_pending_precise;
    float saved_line_x[3], saved_exact[6], saved_precise[6];
    int saved_depth[3];
    memcpy(saved_line_x, line_x, sizeof saved_line_x);
    memcpy(saved_exact, exact_xy, sizeof saved_exact);
    memcpy(saved_precise, pending_precise, sizeof saved_precise);
    memcpy(saved_depth, pending_depth, sizeof saved_depth);

    static pc_ui_text_piece_info infos[TEXT_PIECES];
    static pc_ui_text_quad quads[TEXT_PIECES];
    for (int i = 0; i < count; i++)
        infos[i] = text_pieces[i].info;
    rsuppress = 0;
    /* Each glyph in its cell (ui_text_layout glyph), then as lines (line). */
    for (int mode = PC_UI_TEXT_LAYOUT_GLYPH; mode <= PC_UI_TEXT_LAYOUT_LINE; mode++) {
        pc_ui_text_layout_run(renderer_view(), infos, count, pc_hw_scale, mode, quads);
        triangle_tag = mode == PC_UI_TEXT_LAYOUT_LINE ? TEXT_TAG_LINE : TEXT_TAG_CELL;
        text_emit(count, quads);
    }
    triangle_tag = 0;
    primitive_order = was_order, primitive_frame = was_frame;
    primitive_2d = was_2d, primitive_cover = was_cover, primitive_extend = was_extend;
    primitive_narrowed = was_narrowed, primitive_anchor = was_anchor, rsuppress = was_suppress;
    primitive_opacity = was_opacity, primitive_edge_fade = was_edge_fade;
    memcpy(edge_fade_y, was_edge_y, sizeof was_edge_y), memcpy(edge_fade_a, was_edge_a, sizeof was_edge_a);
    primitive_uv_shift[0] = was_shift[0], primitive_uv_shift[1] = was_shift[1];
    primitive_span[0] = was_span[0], primitive_span[1] = was_span[1];
    current_packet = was_packet;
    cur_attr = was_cur, poly_effect = was_poly_effect;
    has_line_x = was_line_x, has_exact = was_exact, exact_cover = was_cover_exact;
    has_pending_depth = was_depth, has_pending_precise = was_precise;
    memcpy(line_x, saved_line_x, sizeof saved_line_x);
    memcpy(exact_xy, saved_exact, sizeof saved_exact);
    memcpy(pending_precise, saved_precise, sizeof saved_precise);
    memcpy(pending_depth, saved_depth, sizeof saved_depth);
    text_emitting = 0;
}

/* Buffer a piece (the drawing state now is its own) and start drawing its
 * original tagged TEXT_TAG_GLYPH (pc_hw_text_piece_done ends that). */
/* The command word of the sprite or polygon being drawn (boot_runtime.c):
 * which printer string a glyph piece belongs to (ui_text.c). */
extern const void* pc_gpu_command __attribute__((weak));
/* The printer string of the piece being applied, as the producer read it (hw_cmd.c): advance < 0, none given (read it now). */
static unsigned call_string;
static float call_advance = -1.0f;
static int call_align, call_list;
void pc_hw_set_call(unsigned string, float advance, int align, int list)
{
    call_string = string, call_advance = advance, call_align = align, call_list = list;
}
static void text_piece_add(const pc_ui_text_piece_info* info, int sprite, unsigned rgb, unsigned code,
    unsigned window, int mask_set, int mask_check)
{
    if (text_piece_count == TEXT_PIECES)
        text_run_flush();
    text_piece* p = &text_pieces[text_piece_count++];
    p->info = *info;
    p->order = primitive_order;
    if (call_advance >= 0.0f)
        p->info.string = call_string, p->info.advance = call_advance, p->info.align = call_align, p->info.list = call_list;
    else
        pc_ui_text_piece_call(&pc_gpu_command ? pc_gpu_command : NULL, &p->info);
    p->sprite = sprite;
    p->frame = (int8_t)primitive_frame;
    p->has_sub = cur_attr.has_sub, memcpy(p->sub, cur_attr.sub, sizeof p->sub);
    p->rgb = rgb, p->code = code, p->window = window, p->mask_set = mask_set, p->mask_check = mask_check;
    p->is_2d = primitive_2d, p->cover = primitive_cover, p->extend = primitive_extend;
    p->narrowed = primitive_narrowed, p->anchor = primitive_anchor, p->opacity = primitive_opacity;
    p->edge_fade = primitive_edge_fade;
    memcpy(p->edge_y, edge_fade_y, sizeof p->edge_y), memcpy(p->edge_a, edge_fade_a, sizeof p->edge_a);
    p->uv_shift[0] = primitive_uv_shift[0], p->uv_shift[1] = primitive_uv_shift[1];
    p->span[0] = primitive_span[0], p->span[1] = primitive_span[1];
    text_emitting = 1; /* (the original does not end the run) */
    triangle_tag = TEXT_TAG_GLYPH;
}
static void text_piece_end(void)
{
    triangle_tag = 0;
    text_emitting = 0;
}
/* A 2D textured quad (boot_polygons.inc), corners in order 0 1 / 2 3 at unrounded screen positions: whether it is a scaled
 * glyph cell the layout takes (its triangles, drawn next, are the original). Decided by the producer (hw_cmd.c): the answer is
 * the settings, the primitive and the font's glyph tables, not renderer state; `emitting` is the producer's own knowledge that
 * a piece's triangles are being drawn. */
int pc_hw_text_quad_decide(int emitting, const float* xy, const int* uv, unsigned code, unsigned tpage, unsigned clut,
    const int* clip, pc_ui_text_piece_info* info)
{
    if (emitting || !pc_hw_active || pc_hw_suppress || !(code & 4) || !pc_ui_text_layout_on(pc_hw_scale))
        return 0;
    float x0 = xy[0], y0 = xy[1], x1 = xy[6], y1 = xy[7];
    if (xy[2] != x1 || xy[3] != y0 || xy[4] != x0 || xy[5] != y1 || x1 <= x0 || y1 <= y0)
        return 0; /* not an axis-aligned rectangle */
    int u0 = uv[0], v0 = uv[1];
    if (uv[2] != u0 + 12 || uv[3] != v0 || uv[4] != u0 || uv[5] != v0 + 12 || uv[6] != u0 + 12 || uv[7] != v0 + 12)
        return 0; /* not a whole cell, upright */
    float k = (x1 - x0) / 12.0f;
    if (fabsf((y1 - y0) / 12.0f - k) > 0.01f * k || !pc_ui_text_piece(renderer_view(), tpage, clut, u0, v0, 12, 12))
        return 0;
    *info = (pc_ui_text_piece_info){ x0, y0, k, u0, v0, 12, tpage, clut, { clip[0], clip[1], clip[2], clip[3] } };
    return 1;
}
/* The renderer's part: buffer the piece, start drawing its original tagged as glyph. */
void pc_hw_text_piece_apply(const pc_ui_text_piece_info* info, unsigned rgb, unsigned code, pc_tex_window box, int mask_set,
    int mask_check, const void* command)
{
    const unsigned window = pc_tex_window_word(box);
    const void* was = pc_gpu_command;
    pc_gpu_command = command;
    pc_hw_set_call(info->string, info->advance, info->align, info->list);
    text_piece_add(info, 0, rgb, code, window, mask_set, mask_check);
    pc_hw_set_call(0, -1.0f, 0, 0);
    pc_gpu_command = was;
}
void pc_hw_text_piece_end(void) { text_piece_end(); }

/* A battle status word's glyph sprite (ui_text.c pc_text_status: SLOW!,
 * 3 CHAINS), or a small-capital word's (pc_ui_text_word_quad: a menu's
 * WEAPON, UNDEAD): drawn as itself tagged TEXT_TAG_GLYPH, then as its glyph's
 * image where the word is set, tagged for both layouts (the word is set the
 * same either way); 1 when it was one. */
static int status_rect(int x, int y, int w, int h, int u, int v, unsigned rgb, unsigned code, unsigned tpage,
    unsigned clut, unsigned window, const int* clip, int mask_set, int mask_check)
{
    pc_ui_text_quad q;
    const void* command = &pc_gpu_command ? pc_gpu_command : NULL;
    if (!pc_ui_text_status_quad(renderer_view(), command, u, v, w, h, tpage, clut, &q)
        && !pc_ui_text_word_quad(renderer_view(), command, u, v, w, h, tpage, clut, &q))
        return 0;
    triangle_tag = TEXT_TAG_GLYPH;
    rect_triangles(x, y, w, h, u, v, rgb, code, tpage, clut, window, clip, mask_set, mask_check);
    triangle_tag = 0;
    int found = pc_ui_upscale_lookup_image(q.image, pc_hw_scale, text_offset);
    if (found > 0 && asked_atlas_full(2))
        found = -1;
    if (found < 0) { /* the atlas is full: as pc_hw_triangle does */
        for (int whole = 0; whole < 2 && found < 0; whole++) {
            restart_atlas(whole);
            found = pc_ui_upscale_lookup_image(q.image, pc_hw_scale, text_offset);
        }
    }
    if (found > 0) {
        text_piece p;
        memset(&p, 0, sizeof p);
        p.info = (pc_ui_text_piece_info){ (float)x, (float)y, 1.0f, u, v, h, tpage, clut,
            { clip[0], clip[1], clip[2], clip[3] } };
        p.rgb = rgb, p.code = code, p.window = window, p.mask_set = mask_set, p.mask_check = mask_check;
        text_bounds[0] = text_bounds[1] = 0, text_bounds[2] = q.w, text_bounds[3] = q.h;
        float x0 = (float)x + q.x, y0 = (float)y + q.y;
        for (int tag = 0; tag < 2; tag++) {
            triangle_tag = tag ? TEXT_TAG_LINE : TEXT_TAG_CELL;
            text_quad(x0, y0, x0 + q.w * q.k, y0 + q.h * q.k, 0, 0, q.w, q.h, 1, &p);
        }
        triangle_tag = 0;
    }
    return 1;
}

/* A carrier sprite of a picture of text (ui_text.h: the picture's drawer made it where the picture is drawn): its line's glyph image, drawn as the
 * status words' images are (both layouts), the part the carrier asks for, at the carrier's place and colour (its brightness), in the order the game drew it. */
static int gim_words_rect(int x, int y, int w, int h, int u, int v, unsigned rgb, unsigned code, unsigned tpage, unsigned clut,
    unsigned window, const int* clip, int mask_set, int mask_check)
{
    pc_ui_picture_quad q;
    const void* command = &pc_gpu_command ? pc_gpu_command : NULL;
    if (!pc_ui_text_picture_quad(command, u, v, w, h, clut, &q))
        return 0;
    int found = pc_ui_upscale_lookup_image(q.image, pc_hw_scale, text_offset);
    if (found > 0 && asked_atlas_full(2))
        found = -1;
    if (found < 0) { /* the atlas is full: as pc_hw_triangle does */
        for (int whole = 0; whole < 2 && found < 0; whole++) {
            restart_atlas(whole);
            found = pc_ui_upscale_lookup_image(q.image, pc_hw_scale, text_offset);
        }
    }
    if (found > 0) {
        text_piece p;
        memset(&p, 0, sizeof p);
        p.info = (pc_ui_text_piece_info){ (float)x, (float)y, 1.0f, u, v, h, tpage, clut, { clip[0], clip[1], clip[2], clip[3] } };
        p.rgb = rgb, p.code = code, p.window = window, p.mask_set = mask_set, p.mask_check = mask_check;
        p.is_2d = primitive_2d, p.cover = primitive_cover, p.extend = primitive_extend;
        p.narrowed = primitive_narrowed, p.anchor = primitive_anchor, p.opacity = primitive_opacity;
        text_bounds[0] = text_bounds[1] = 0, text_bounds[2] = q.w, text_bounds[3] = q.h;
        for (int tag = 0; tag < 2; tag++) {
            triangle_tag = tag ? TEXT_TAG_LINE : TEXT_TAG_CELL;
            text_quad((float)x + (float)q.col0, (float)y + (float)q.row0, (float)x + (float)q.col1, (float)y + (float)q.row1, q.col0, q.row0,
                q.col1, q.row1, 1, &p);
        }
        triangle_tag = 0;
    }
    return 1;
}

void pc_hw_rect(int x, int y, int w, int h, int u, int v, unsigned rgb, unsigned code,
    unsigned tpage, unsigned clut, pc_tex_window box, const int* clip, int mask_set, int mask_check)
{ PC_HW_METER(rect);
    const unsigned window = pc_tex_window_word(box);
    if (!text_emitting && pc_hw_active && !rsuppress && (code & 4) && pc_ui_text_layout_on(pc_hw_scale)
        && gim_words_rect(x, y, w, h, u, v, rgb, code, tpage, clut, window, clip, mask_set, mask_check))
        return;
    if (!text_emitting && pc_hw_active && !rsuppress && (code & 4) && pc_ui_text_layout_on(pc_hw_scale)
        && status_rect(x, y, w, h, u, v, rgb, code, tpage, clut, window, clip, mask_set, mask_check))
        return;
    if (!text_emitting && pc_hw_active && !rsuppress && (code & 4) && pc_ui_text_layout_on(pc_hw_scale)
        && pc_ui_text_piece(renderer_view(), tpage, clut, u, v, w, h)) {
        pc_ui_text_piece_info info = { (float)x, (float)y, 1.0f, u, v, h, tpage, clut,
            { clip[0], clip[1], clip[2], clip[3] } };
        text_piece_add(&info, 1, rgb, code, window, mask_set, mask_check);
        rect_triangles(x, y, w, h, u, v, rgb, code, tpage, clut, window, clip, mask_set, mask_check);
        text_piece_end();
        return;
    }
    rect_triangles(x, y, w, h, u, v, rgb, code, tpage, clut, window, clip, mask_set, mask_check);
}

static void rect_triangles(int x, int y, int w, int h, int u, int v, unsigned rgb, unsigned code,
    unsigned tpage, unsigned clut, unsigned window, const int* clip, int mask_set, int mask_check)
{
    int xy[6], uvs[6], colors[9];
    pc_hw_set_packet(NULL); /* not matched between frames */
    for (int i = 0; i < 9; i++)
        colors[i] = (rgb >> ((i % 3) * 8)) & 255;
    int corners[4][2] = { { 0, 0 }, { w, 0 }, { 0, h }, { w, h } };
    static const int order[2][3] = { { 0, 1, 2 }, { 1, 3, 2 } };
    for (int t = 0; t < 2; t++) {
        for (int i = 0; i < 3; i++) {
            const int* c = corners[order[t][i]];
            xy[i * 2] = x + c[0];
            xy[i * 2 + 1] = y + c[1];
            uvs[i * 2] = u + c[0];
            uvs[i * 2 + 1] = v + c[1];
            for (int k = 0; k < 3; k++)
                colors[i * 3 + k] = (rgb >> (k * 8)) & 255;
        }
        pc_hw_triangle(xy, uvs, colors, code, tpage, clut, pc_tex_window_of_word(window), clip, mask_set, mask_check);
    }
}
/* ui_lines legacy: one-pixel-wide line segment as a quad (lines are never
 * textured): span the major axis end to end, including the end pixel, one
 * pixel thick (upscaled, its slanted ends leave gaps at polyline joins and
 * miss the edges of polygons drawn along it). */
static void line_legacy(int x0, int y0, int x1, int y1, unsigned c0, unsigned c1, int semi, unsigned tpage,
    const int* clip, int mask_set)
{
    int dx = x1 - x0, dy = y1 - y0;
    int p[4][2];
    pc_hw_set_packet(NULL);
    if ((dx < 0 ? -dx : dx) >= (dy < 0 ? -dy : dy)) {
        int a = x0 + (dx < 0), b = x1 + (dx >= 0);
        int q[4][2] = { { a, y0 }, { b, y1 }, { a, y0 + 1 }, { b, y1 + 1 } };
        memcpy(p, q, sizeof p);
    } else {
        int a = y0 + (dy < 0), b = y1 + (dy >= 0);
        int q[4][2] = { { x0, a }, { x1, b }, { x0 + 1, a }, { x1 + 1, b } };
        memcpy(p, q, sizeof p);
    }
    /* Anchored in widescreen: move each end pixel's centre to its anchored
     * position and keep the line one pixel thick (scaling the quad would
     * thin vertical lines below a pixel). */
    float shift[4] = { 0, 0, 0, 0 };
    int anchored = edge_anchored();
    if (anchored) {
        float s0 = anchor_x(x0 + 0.5f) - 0.5f - (float)x0, s1 = anchor_x(x1 + 0.5f) - 0.5f - (float)x1;
        shift[0] = shift[2] = s0;
        shift[1] = shift[3] = s1;
    }
    int colors[4][3];
    for (int ch = 0; ch < 3; ch++) {
        colors[0][ch] = colors[2][ch] = (c0 >> (ch * 8)) & 255;
        colors[1][ch] = colors[3][ch] = (c1 >> (ch * 8)) & 255;
    }
    static const int order[2][3] = { { 0, 1, 2 }, { 1, 3, 2 } };
    int uv[6] = { 0 };
    for (int t = 0; t < 2; t++) {
        int xy[6], rgb[9];
        for (int i = 0; i < 3; i++) {
            xy[i * 2] = p[order[t][i]][0];
            xy[i * 2 + 1] = p[order[t][i]][1];
            memcpy(rgb + i * 3, colors[order[t][i]], sizeof colors[0]);
            line_x[i] = (float)xy[i * 2] + shift[order[t][i]];
        }
        has_line_x = anchored && pc_hw_active;
        pc_hw_triangle(xy, uv, rgb, semi ? 2 : 0, tpage, 0, pc_tex_window_none(), clip, mask_set, 0);
    }
}

/* A 2D triangle the port builds (joined lines, vector bubbles): unrounded
 * positions (VRAM pixels, drawing offset applied), drawn through the
 * packet path (widescreen placement, batching, recording). cover: coverage
 * blending (FLAG_COVER), uv[0], uv[2], uv[4] each vertex's coverage 0..256;
 * anchored_x: final X of each vertex for widescreen-anchored 2D (NULL:
 * placed like the packet's other 2D). */
static void shape_triangle(const float* xy, const int* uv, const int* rgb, unsigned code, unsigned tpage,
    unsigned clut, unsigned window, const int* clip, int mask_set, int cover, const float* anchored_x)
{
    int ixy[6];
    for (int i = 0; i < 6; i++)
        ixy[i] = (int)floorf(xy[i] + 0.5f);
    memcpy(exact_xy, xy, sizeof exact_xy);
    has_exact = 1;
    exact_cover = cover;
    if (anchored_x) {
        memcpy(line_x, anchored_x, sizeof line_x);
        has_line_x = pc_hw_active;
    }
    pc_hw_triangle(ixy, uv, rgb, code, tpage, clut, pc_tex_window_of_word(window), clip, mask_set, 0);
    has_exact = exact_cover = has_line_x = 0;
}
int pc_ui_lines = 1;         /* PC_UI_LINES_*: joined (default) or legacy */
const char* const pc_ui_lines_names[2] = { "legacy", "joined" };
int pc_ui_outline_boost = 0; /* 2D lines this many output pixels thicker (0-3) */
float pc_ui_wire_width = 1.5f; /* a 3D wire's (the targeting sphere's) lines, output pixels across, drawn from their unrounded ends; 0: one native pixel as the game's */
/* Projected effect lines publish their prior endpoints alongside the line command. */
static short screen_line_delta[4];
static uint16_t screen_line_triangle;
void pc_hw_screen_line_delta(const short* delta)
{
    memcpy(screen_line_delta, delta, sizeof screen_line_delta);
}
static uint16_t record_screen_line(const float* ends, const short* delta, float boost, float hair, int edge);

long pc_hw_lines_drawn;      /* line segments drawn here (RPC ui_bubbles: tests) */
/* The triangle the sphere's wire is drawing now (pc_hw_line): which end each corner sits at and how far from the line, for record_triangle. */
static struct {
    int on;
    float p[4]; /* the line's ends as drawn (x0, y0, x1, y1) */
    uint8_t end[3];
    float off[3];
} wire_now;
extern int pc_gl_view[4] __attribute__((weak)); /* the presented view (gl_present.c / vk_present.c) */
static int display_rect[4];                     /* (below) */
/* Native (VRAM) pixels per output pixel: the display area's height over the
 * presented view's. */
float pc_hw_native_per_output_now(void)
{ PC_HW_METER(native_per_output);
    int view_h = &pc_gl_view ? pc_gl_view[3] : 0, display_h = display_rect[3] > 0 ? display_rect[3] : 240;
    return view_h > 0 ? (float)display_h / (float)view_h : 1.0f / (float)pc_hw_scale;
}
/* An axis-aligned quad (x0, y0)-(x1, y1) in one colour, or a general one
 * (q: 4 corners, order 0 1 / 2 3) with per-corner colours. */
static const int line_corner[2][3] = { { 0, 1, 2 }, { 1, 3, 2 } };
static void line_quad(const float q[4][2], const int colors[4][3], int semi, unsigned tpage, const int* clip,
    int mask_set, const float* anchor_shift, float ax0, float ax1, uint16_t screen_line)
{
    int uv[6] = { 0 };
    for (int t = 0; t < 2; t++) {
        float xy[6], ax[3];
        int rgb[9];
        for (int i = 0; i < 3; i++) {
            const float* c = q[line_corner[t][i]];
            xy[i * 2] = c[0];
            xy[i * 2 + 1] = c[1];
            memcpy(rgb + i * 3, colors[line_corner[t][i]], sizeof colors[0]);
            if (anchor_shift) {
                /* Widescreen-anchored HUD lines: each end's shift (one pixel
                 * thick, as legacy), linearly in between. */
                float f = ax1 != ax0 ? (c[0] - ax0) / (ax1 - ax0) : 0.0f;
                f = f < 0 ? 0 : f > 1 ? 1 : f;
                ax[i] = c[0] + anchor_shift[0] + (anchor_shift[1] - anchor_shift[0]) * f;
            }
        }
        screen_line_triangle = screen_line ? screen_line + t : 0;
        shape_triangle(xy, uv, rgb, semi ? 2 : 0, tpage, 0, 0, clip, mask_set, 0, anchor_shift ? ax : NULL);
    }
    screen_line_triangle = 0;
}
/* Construct joined-line coverage from the endpoints at the image's time. */
static int joined_line_band(const float p[4], float boost, float hair, int edge, float q[4][2])
{
    int xmajor = fabsf(p[2] - p[0]) >= fabsf(p[3] - p[1]);
    float a0 = p[xmajor ? 0 : 1], b0 = p[xmajor ? 1 : 0];
    float a1 = p[xmajor ? 2 : 3], b1 = p[xmajor ? 3 : 2];
    float da = a1 - a0, db = b1 - b0, slope = da != 0.0f ? db / da : 0.0f;
    /* Rounded halves go away from the start. */
    float steps = fmaxf(fabsf(da), 1.0f);
    float tie = db > 0 ? 0.5f / steps : db < 0 ? -0.5f / steps : 0.0f;
    float up = 0.5f + boost + hair + (edge && slope < 0 ? -0.5f * slope + fabsf(tie) : 0.0f);
    float down = 0.5f + boost + hair;
    int forward = a0 <= a1;
    float ends[2] = { forward ? a0 : a1, (forward ? a1 : a0) + 1.0f };
    for (int e = 0; e < 2; e++) {
        float a = ends[e];
        float centre = b0 + 0.5f + slope * (a - a0 - 0.5f) + tie;
        q[e][0] = xmajor ? a : centre - up;
        q[e][1] = xmajor ? centre - up : a;
        q[e + 2][0] = xmajor ? a : centre + down;
        q[e + 2][1] = xmajor ? centre + down : a;
    }
    return forward;
}

/* A line segment (GP0 0x40-0x5F) at the internal resolution (ui_lines
 * joined): what it covers at 1x, crisp at any scale and closed at joins.
 *
 * - The band: the pixel-centre line (end pixel included) one native pixel
 *   across its minor axis, so 1x samples the CPU rasterizer's pixels (ties
 *   round away from the start as it does) and 4x is the same line, scale
 *   pixels thick.
 * - Upscaled, a line along the edge of a 2D polygon drawn before it in
 *   the same ordering table (the game outlines its talk bubbles' fill this
 *   way) also reaches that edge, which runs through the pixels' corners: at
 *   1x the edge's pixels are the line's, upscaled the fill's sliver showed
 *   outside the line (light dots along the outline). Other lines keep one
 *   pixel across.
 * - Upscaled, each end pixel is drawn whole (what the PS1 covers there), so
 *   segments meeting at a pixel join without notches whatever their angles.
 *   Not for semi-transparent lines (the overlap would blend twice).
 * - ui_outline_boost: every edge moved out by half the boost (output pixels). */
void pc_hw_line(int x0, int y0, int x1, int y1, unsigned c0, unsigned c1, int semi, unsigned tpage,
    const int* clip, int mask_set)
{ PC_HW_METER(line);
    short delta[4];
    memcpy(delta, screen_line_delta, sizeof delta);
    memset(screen_line_delta, 0, sizeof screen_line_delta);
    if (rsuppress || !pc_hw_active)
        return;
    ++pc_hw_lines_drawn;
    if (PC_UI_DRAW_SETTING(lines, pc_ui_lines) == PC_UI_LINES_LEGACY) {
        line_legacy(x0, y0, x1, y1, c0, c1, semi, tpage, clip, mask_set);
        return;
    }
    /* A wire the game projects (the targeting sphere): from its unrounded ends, a thin line at the output's own pixels, its edges
     * feathered by a pixel (coverage), not a band a native pixel across between whole-pixel ends. */
    if (cur_attr.has_wire && PC_UI_DRAW_SETTING(wire_width, pc_ui_wire_width) > 0.0f && pc_hw_scale > 1) {
        float ox = (float)(x1 - (int)floorf(cur_attr.wire[2])), oy = (float)(y1 - (int)floorf(cur_attr.wire[3]));
        float p0[2] = { cur_attr.wire[0] + ox, cur_attr.wire[1] + oy }, p1[2] = { cur_attr.wire[2] + ox, cur_attr.wire[3] + oy };
        float ex = p1[0] - p0[0], ey = p1[1] - p0[1], length = sqrtf(ex * ex + ey * ey);
        /* (the start the game nudges by a pixel: the ends are the ones that agree with the packet's) */
        if (length > 0.001f && fabsf(p0[0] - (float)x0) <= 2.0f && fabsf(p0[1] - (float)y0) <= 2.0f) {
            pc_hw_set_packet(NULL);
            float per = pc_hw_native_per_output_now();
            float half = PC_UI_DRAW_SETTING(wire_width, pc_ui_wire_width) * 0.5f * per, feather = per;
            /* A segment of the targeting sphere (draw_items.h): its triangles keep the ends and offsets, so a replay can draw them again from the world. */
            memset(&wire_now, 0, sizeof wire_now);
            if (cur_attr.sphere && has_sphere_seg && pc_native_sphere && pc_hw_draw_interpolate) {
                wire_now.on = 1;
                memcpy(wire_now.p, (float[4]) { p0[0], p0[1], p1[0], p1[1] }, sizeof wire_now.p);
            }
            float nx = -ey / length, ny = ex / length;
            float offset[4] = { -half - feather, -half, half, half + feather };
            int cover[4] = { 0, 256, 256, 0 };
            int rgb0[3], rgb1[3];
            for (int ch = 0; ch < 3; ch++)
                rgb0[ch] = (int)((c0 >> (ch * 8)) & 255), rgb1[ch] = (int)((c1 >> (ch * 8)) & 255);
            for (int strip = 0; strip < 3; strip++) {
                /* corners: start side a, start side b, end side a, end side b */
                float q[4][2] = { { p0[0] + nx * offset[strip], p0[1] + ny * offset[strip] },
                    { p0[0] + nx * offset[strip + 1], p0[1] + ny * offset[strip + 1] },
                    { p1[0] + nx * offset[strip], p1[1] + ny * offset[strip] },
                    { p1[0] + nx * offset[strip + 1], p1[1] + ny * offset[strip + 1] } };
                int qc[4] = { cover[strip], cover[strip + 1], cover[strip], cover[strip + 1] };
                static const int order[2][3] = { { 0, 1, 2 }, { 1, 3, 2 } };
                for (int t = 0; t < 2; t++) {
                    float xy[6];
                    int rgb[9], uv[6] = { 0 };
                    for (int i = 0; i < 3; i++) {
                        int c = order[t][i];
                        xy[i * 2] = q[c][0], xy[i * 2 + 1] = q[c][1];
                        uv[i * 2] = qc[c];
                        memcpy(rgb + i * 3, c < 2 ? rgb0 : rgb1, sizeof rgb0);
                        wire_now.end[i] = (uint8_t)(c >> 1), wire_now.off[i] = offset[strip + (c & 1)];
                    }
                    shape_triangle(xy, uv, rgb, semi ? 2 : 0, tpage, 0, 0, clip, mask_set, 1, NULL);
                }
            }
            wire_now.on = 0;
            return;
        }
    }
    /* A scanline fill's row (pc_hw_span_shape). */
    span_shape item_shape;
    const span_shape* shape = NULL;
    if (pc_hw_scale > 1 && y0 == y1) {
        if (cur_attr.has_span) { /* a draw item's own shape */
            item_shape.packet = 0, item_shape.length = (int)cur_attr.span_shape[0];
            item_shape.top[0] = cur_attr.span_shape[1], item_shape.top[1] = cur_attr.span_shape[2];
            item_shape.bottom[0] = cur_attr.span_shape[3], item_shape.bottom[1] = cur_attr.span_shape[4];
            shape = &item_shape;
        }
    }
    if (shape && shape->length == (x1 > x0 ? x1 - x0 : x0 - x1)) {
        pc_hw_set_packet(NULL);
        float left = (float)(x0 < x1 ? x0 : x1), right = (float)(x0 > x1 ? x0 : x1) + 1.0f, y = (float)y0;
        int rgb[9];
        for (int ch = 0; ch < 3; ch++)
            rgb[ch] = rgb[3 + ch] = rgb[6 + ch] = (int)((c0 >> (ch * 8)) & 255);
        int uv[6] = { 0 };
        /* Corners: the top edge, the middle (the line's ends), the bottom edge. */
        const float row[3][2] = { { left + shape->top[0], right + shape->top[1] }, { left, right },
            { left + shape->bottom[0], right + shape->bottom[1] } };
        for (int half = 0; half < 2; half++) {
            float ya = y + half * 0.5f, yb = ya + 0.5f;
            const float *a = row[half], *b = row[half + 1];
            const float tris[2][6] = { { a[0], ya, a[1], ya, b[0], yb }, { a[1], ya, b[1], yb, b[0], yb } };
            for (int t = 0; t < 2; t++)
                shape_triangle(tris[t], uv, rgb, semi ? 2 : 0, tpage, 0, 0, clip, mask_set, 0, NULL);
        }
        return;
    }
    pc_hw_set_packet(NULL);
    int dx = x1 - x0, dy = y1 - y0;
    int upscaled = pc_hw_scale > 1;
    const int outline_boost = PC_UI_DRAW_SETTING(outline_boost, pc_ui_outline_boost);
    float boost = outline_boost > 0 ? (float)outline_boost * pc_hw_native_per_output() * 0.5f : 0.0f;
    const float p[4] = { (float)x0, (float)y0, (float)x1, (float)y1 };
    /* Upscaled, reach an adjoining polygon edge and round coverage at the tie. */
    float hair = upscaled ? 1.0f / 256.0f : 0.0f;
    int edge = upscaled && (dx < 0) != (dy < 0) && dx && dy && edge_find(edge_key(x0, y0, x1, y1), 0);
    int colors[2][3];
    for (int ch = 0; ch < 3; ch++) {
        colors[0][ch] = (c0 >> (ch * 8)) & 255;
        colors[1][ch] = (c1 >> (ch * 8)) & 255;
    }
    float q[4][2];
    int qc[4][3];
    int forward = joined_line_band(p, boost, hair, edge, q);
    for (int i = 0; i < 4; i++)
        memcpy(qc[i], colors[forward == ((i & 1) == 0) ? 0 : 1], sizeof qc[i]);
    int anchored = edge_anchored();
    float shift[2] = { 0, 0 };
    if (anchored) {
        shift[0] = anchor_x(x0 + 0.5f) - 0.5f - (float)x0;
        shift[1] = anchor_x(x1 + 0.5f) - 0.5f - (float)x1;
    }
    float sx0 = (float)x0 + 0.5f, sx1 = (float)x1 + 0.5f;
    uint16_t screen_line = 0;
    if (pc_hw_draw_interpolate && !anchored && semi && ((c0 ^ c1) & 0xffffff) == 0
        && (delta[0] || delta[1] || delta[2] || delta[3]))
        screen_line = record_screen_line(p, delta, boost, hair, edge);
    line_quad(q, qc, semi, tpage, clip, mask_set, anchored ? shift : NULL, sx0, sx1, screen_line);
    if ((upscaled || boost > 0) && !semi) {
        const int ends_xy[2][2] = { { x0, y0 }, { x1, y1 } };
        for (int e = 0; e < (dx || dy ? 2 : 1); e++) {
            float x = (float)ends_xy[e][0], y = (float)ends_xy[e][1];
            float sq[4][2] = { { x - boost, y - boost }, { x + 1 + boost, y - boost }, { x - boost, y + 1 + boost },
                { x + 1 + boost, y + 1 + boost } };
            int sc[4][3];
            for (int i = 0; i < 4; i++)
                memcpy(sc[i], colors[e], sizeof sc[0]);
            line_quad(sq, sc, 0, tpage, clip, mask_set, anchored ? shift : NULL, sx0, sx1, 0);
        }
    }
}

/* ---- VRAM operations ---- */

/* Fill (GP0 0x02 / ClearImage) with hardware wrapping already resolved by
 * the caller into an in-range rectangle. */
static void record_fill(int x, int y, int w, int h, int r, int g, int b, int frame, uint64_t order);
/* The frame a fill of the renderer's own lies in (x, y, w, h where it lies): the drawing area's first, as the producer decides the game's. */
static int own_fill_frame(int x, int y, int w, int h)
{
    int place[4];
    return pc_frames_holding_in(&hw_frames, (const int[4]) { x, y, w, h }, primitive_frame, place);
}
static void record_write(int x, int y, int w, int h);
static void fill_target(GLuint fbo, int x, int y, int w, int h, int r, int g, int b);
void pc_hw_fill(int x, int y, int w, int h, int r, int g, int b, int frame, const uint16_t* pixels, uint64_t order)
{ PC_HW_METER(fill);
    if (!pc_hw_active && pc_hw_store && w > 0 && h > 0) {
        texture_put(x, y, w, h, pixels);
        return;
    }
    if (!pc_hw_active || w <= 0 || h <= 0)
        return;
    texture_put(x, y, w, h, pixels); /* the stream's fill event */
    ++pc_hw_space.fill[in_frame(x, y, w, h)];
    if (!pixels)
        space_check("a fill without pixels", x, y, w, h); /* (the texture memory would never have it) */
    int parts[SPACE_PARTS][4], n = live_parts(x, y, w, h, parts); /* (none: in texture space, the texture memory's alone) */
    flush();
    if (n)
        overlay_bake_rect(x, y, x + w, y + h);
    record_fill(x, y, w, h, r, g, b, frame, order);
    screen_copy_write(0, 0, x, y, w, h, 0);
    side_paint_forget(x, y, w, h);
    if (!n)
        return;
    fill_target(target_fbo, x, y, w, h, r, g, b);
    if (pixels) {
        pc_stale_clear_covered(&cstale, x, y, w, h);
    } else {
        /* The frame background and diagnostic clears change only the target (where frames are in use). */
        for (int i = 0; i < n; i++)
            mark_stale_kind(parts[i], STALE_PLACED);
    }
}
/* A scene layer supplies a side matte explicitly. The centred source
 * picture draws over the held image between these bands. */
void pc_hw_frame_background(pc_view_background background, const int area[4])
{
    const int x = area[0], y = area[1], w = area[2], h = area[3];
    if (background == PC_VIEW_BACKGROUND_SKY) {
        pc_hw_fill(x, y, w, h, 0, 0, 0, primitive_frame, NULL, 0);
    } else if (background == PC_VIEW_BACKGROUND_SIDE_MATTE && pc_hw_active && hw_n
        && layout_enabled() && pc_screen_owner_on() && w > 0 && h > 0) {
        const int r = pc_screen_owner_fill[0], g = pc_screen_owner_fill[1], b = pc_screen_owner_fill[2];
        const float centre = x + w * 0.5f;
        const int left_end = (int)ceilf(centre + (x - centre) * hw_k - 0.001f);
        const int right_start = (int)floorf(centre + (x + w - centre) * hw_k + 0.001f);
        pc_hw_fill(x, y, left_end - x, h, r, g, b, primitive_frame, NULL, 0);
        pc_hw_fill(right_start, y, x + w - right_start, h, r, g, b, primitive_frame, NULL, 0);
    }
}
static void fill_target_part(GLuint fbo, int x, int y, int w, int h, int r, int g, int b);
/* A fill of the target (the live target: where frames are in use, live_parts) or the replay target. */
static void fill_target(GLuint fbo, int x, int y, int w, int h, int r, int g, int b)
{
    if (fbo != target_fbo) {
        fill_target_part(fbo, x, y, w, h, r, g, b);
        return;
    }
    int parts[SPACE_PARTS][4];
    for (int i = 0, n = live_parts(x, y, w, h, parts); i < n; i++)
        fill_target_part(fbo, parts[i][0], parts[i][1], parts[i][2], parts[i][3], r, g, b);
}
static void fill_target_part(GLuint fbo, int x, int y, int w, int h, int r, int g, int b)
{
    /* A fill over a native list's area clears what hid packets there. */
    if (occlusion_on && x < occlusion_rect[0] + occlusion_rect[2] && occlusion_rect[0] < x + w
        && y < occlusion_rect[1] + occlusion_rect[3] && occlusion_rect[1] < y + h)
        occlusion_on = 0;
    room_surfaces.kept = 0;
    if (ms_scope == fbo) { /* MSAA: a fill inside the scope clears the twins there */
        int area[4] = { x, y, w, h };
        if (ms_holds(fbo, area))
            fbo = ms_target(0);
        else
            ms_end_over(x, y, w, h);
    }
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        pc_vk_hw_fill(fbo, x, y, w, h, r, g, b);
        return;
    }
#endif
    gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
    set_scissor((const int[4]) { x, y, w, h });
    /* Fills store 5-bit colours, clear the G-buffer (unlit) and reset depth. */
    const float fill[4] = { (r >> 3) / 31.0f, (g >> 3) / 31.0f, (b >> 3) / 31.0f, 0 };
    static const float zero[4] = { 0, 0, 0, 0 }, far_depth = 1.0f;
    gl_ClearBufferfv(GL_COLOR, 0, fill);
    gl_ClearBufferfv(GL_COLOR, 1, zero);
    gl_ClearBufferfv(GL_COLOR, 2, zero);
    gl_ClearBufferfv(GL_COLOR, 3, zero);
    gl_ClearBufferfv(GL_DEPTH, 0, &far_depth);
    gl_Disable(GL_SCISSOR_TEST);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}
/* ---- widescreen: the view's sides beside extended 2D ----
 *
 * Compressed 2D leaves the sides of the 16:9 view (beyond the drawing
 * area's compressed edges) to what covers the view: the 3D, full-view 2D,
 * fills. Untextured 2D reaching the screen's edge extends into them
 * (primitive_extend: menu bars). On the PS1 a screen whose background is 2D
 * (the title's memory card screen) erases its bars by drawing that
 * background again over the whole 4:3 screen; compressed, it never reaches
 * the sides, so what bars had painted there stayed in the frame buffers for
 * good (each buffer its own: after the card screen closed, the right ends
 * of its three save bars; above the first save, the end of the "MEMORY CARD
 * slot 2" bar it slid away from, different in each buffer, so it flickered
 * at 30 Hz; GitHub issue #14).
 *
 * So the sides an extension painted are remembered (side_paint: VRAM
 * rectangles, x1/y1 exclusive), and opaque compressed 2D rectangles that
 * reach the screen's edge (they cover the very pixels the extension
 * continues) clear the remembered side beside their rows to black, as it
 * is beside compressed 2D: the extension goes with the bar it continued.
 * Whatever else draws over a remembered side (3D, full-view and anchored
 * 2D, fills, uploads, copies) makes it theirs: forgotten, never cleared. */
#define MAX_SIDE_PAINT 32
static int side_paint[MAX_SIDE_PAINT][4], side_paint_count;
static void side_paint_add(int x0, int y0, int x1, int y1)
{
    if (x1 <= x0 || y1 <= y0)
        return;
    for (int i = 0; i < side_paint_count; i++) {
        int* r = side_paint[i];
        if (x0 >= r[0] && y0 >= r[1] && x1 <= r[2] && y1 <= r[3])
            return; /* already there */
        if (r[0] >= x0 && r[1] >= y0 && r[2] <= x1 && r[3] <= y1) {
            r[0] = x0, r[1] = y0, r[2] = x1, r[3] = y1; /* grows */
            return;
        }
    }
    if (side_paint_count == MAX_SIDE_PAINT) { /* full: the oldest goes (never cleared) */
        memmove(side_paint, side_paint + 1, sizeof side_paint[0] * (MAX_SIDE_PAINT - 1));
        --side_paint_count;
    }
    int* r = side_paint[side_paint_count++];
    r[0] = x0, r[1] = y0, r[2] = x1, r[3] = y1;
}
/* Something else drew over VRAM rectangle (x, y, w, h). */
static void side_paint_forget(int x, int y, int w, int h)
{
    for (int i = 0; i < side_paint_count;) {
        const int* r = side_paint[i];
        if (x < r[2] && r[0] < x + w && y < r[3] && r[1] < y + h) {
            memmove(side_paint[i], side_paint[i + 1], sizeof side_paint[0] * (size_t)(side_paint_count - i - 1));
            --side_paint_count;
        } else
            ++i;
    }
}
/* Clear what is remembered inside (x0, y0)-(x1, y1) to black (in the
 * frame's draw order: recorded, so the in-between images clear it too). */
static void side_paint_clear(int x0, int y0, int x1, int y1)
{
    for (int i = 0; i < side_paint_count;) {
        int r[4];
        memcpy(r, side_paint[i], sizeof r);
        int a0 = r[0] > x0 ? r[0] : x0, b0 = r[1] > y0 ? r[1] : y0;
        int a1 = r[2] < x1 ? r[2] : x1, b1 = r[3] < y1 ? r[3] : y1;
        if (a1 <= a0 || b1 <= b0) {
            ++i;
            continue;
        }
        flush();
        overlay_bake_rect(a0, b0, a1, b1);
        record_fill(a0, b0, a1 - a0, b1 - b0, 0, 0, 0, own_fill_frame(a0, b0, a1 - a0, b1 - b0), 0);
        fill_target(target_fbo, a0, b0, a1 - a0, b1 - b0, 0, 0, 0);
        int stale[4] = { a0, b0, a1 - a0, b1 - b0 };
        mark_stale_kind(stale, STALE_PLACED);
        /* What is left of it: above, below, left and right of the cleared part. */
        memmove(side_paint[i], side_paint[i + 1], sizeof side_paint[0] * (size_t)(side_paint_count - i - 1));
        --side_paint_count;
        int left_over[4][4] = { { r[0], r[1], r[2], b0 }, { r[0], b1, r[2], r[3] }, { r[0], b0, a0, b1 },
            { a1, b0, r[2], b1 } };
        for (int k = 0; k < 4; k++)
            side_paint_add(left_over[k][0], left_over[k][1], left_over[k][2], left_over[k][3]);
        i = 0; /* (the list changed) */
    }
}
/* A 2D primitive's bounds (pc_hw_set_bounds, its placement decided). */
static void side_paint_primitive(int x0, int y0, int x1, int y1, unsigned code, const int* clip)
{
    if (!pc_hw_active || rsuppress)
        return;
    if (!hw_n || !layout_enabled()) {
        side_paint_count = 0;
        return;
    }
    int left = clip[0], right = clip[0] + clip[2], top = clip[1], bottom = clip[1] + clip[3];
    y0 = y0 > top ? y0 : top, y1 = y1 < bottom ? y1 : bottom;
    if (y1 <= y0)
        return;
    float centre = clip[0] + clip[2] * 0.5f;
    int inner_left = (int)ceilf(centre + (left - centre) * hw_k - 0.001f);
    int inner_right = (int)floorf(centre + (right - centre) * hw_k + 0.001f);
    int anchored = edge_anchored() && !primitive_cover;
    if (primitive_cover || primitive_narrowed || primitive_anchor == PC_VIEW_WORLD || primitive_anchor == PC_VIEW_SLIDE
        || (primitive_anchor == PC_VIEW_FILL && !primitive_cover)) {
        /* Full-view, projected or view-wide 2D: it may draw anywhere in the area. */
        if (side_paint_count)
            side_paint_forget(primitive_cover ? x0 : left, y0, primitive_cover ? x1 - x0 : right - left, y1 - y0);
        return;
    }
    if (anchored) {
        if (side_paint_count) {
            int a = (int)floorf(anchor_x((float)x0)), b = (int)ceilf(anchor_x((float)x1));
            side_paint_forget(a, y0, b - a, y1 - y0);
        }
        return;
    }
    if (primitive_exact)
        return; /* placed by data: neither paints nor clears the sides */
    if (primitive_extend > 0)
        side_paint_add(inner_right, y0, right, y1);
    else if (primitive_extend < 0)
        side_paint_add(left, y0, inner_left, y1);
    else if (side_paint_count && (code & 0xe0) == 0x60 && !(code & 2) && x1 - x0 >= clip[2] / 10) {
        /* An opaque rectangle (sprite, tile) over the screen's edge column, as
         * wide as what extends (a tenth of the screen: a background, a
         * picture); not a small sprite that only touches the edge (the
         * cursor hand left of the save screen's YES / NO rows cleared their
         * extensions in its rows: the bars came apart). */
        if (x1 >= right - 1 && x0 < right)
            side_paint_clear(inner_right, y0, right, y1);
        if (x0 <= left + 1 && x1 > left)
            side_paint_clear(left, y0, inner_left, y1);
    }
}
static int widescreen_screen_upload(int x, int y, int w, int h, pc_upload_role role);
static int screen_upload_compressed(int x, int y, int w, int h, pc_upload_role role);
typedef enum {
    IMAGE_UPLOAD, IMAGE_COPY, IMAGE_CAPTURE, IMAGE_OPENING,
} recorded_image_kind;
static void record_image_upload(int x, int y, int w, int h, const uint16_t* pixels, int compressed, uint64_t order);
static void record_image_colour(recorded_image_kind kind, int sx, int sy, int x, int y, int w, int h,
    uint64_t order);
static void drop_recorded_images(void);
#ifdef ROOD_VULKAN
static int rescale_recorded_images(void);
static int refactor_atlas(int scale);
#endif
static void copy_target_gl(GLuint from, GLuint to, int x0, int y0, int x1, int y1);

static void upload_target_gl(GLuint fbo, int x, int y, int w, int h)
{
    gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl_Viewport(0, 0, 1024 * pc_hw_scale_x, 512 * pc_hw_scale);
    gl_UseProgram(upload_program);
    gl_ActiveTexture(GL_TEXTURE0);
    gl_BindTexture(GL_TEXTURE_2D, native_texture);
    gl_Uniform1i(u_upload_vram, 0);
    gl_Uniform4i(u_upload_rect, x, y, w, h);
    gl_Uniform2f(u_upload_scale, (float)pc_hw_scale_x, (float)pc_hw_scale);
    gl_BindVertexArray(empty_array);
    gl_DrawBuffers(1, all_buffers); /* the image itself; then mark it unlit */
    gl_DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    gl_BindVertexArray(0);
    gl_DrawBuffers(4, all_buffers);
    {
        static const float zero[4] = { 0, 0, 0, 0 };
        gl_Enable(GL_SCISSOR_TEST);
        gl_Scissor(x * pc_hw_scale_x, y * pc_hw_scale, w * pc_hw_scale_x, h * pc_hw_scale);
        gl_ClearBufferfv(GL_COLOR, 1, zero);
        gl_ClearBufferfv(GL_COLOR, 2, zero);
        gl_ClearBufferfv(GL_COLOR, 3, zero);
        gl_Disable(GL_SCISSOR_TEST);
    }
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* Native VRAM rectangle (already written by the CPU) into the scaled target. */
/* apply_scale's whole-image upload: the new targets get the picture memory; the textures are as they were (not fed to the store again). */
void pc_hw_upload(int x, int y, int w, int h, const uint16_t* pixels, pc_upload_role role, uint64_t order)
{ PC_HW_METER(upload);
    if (!pc_hw_active && pc_hw_store && w > 0 && h > 0) {
        texture_put(x, y, w, h, pixels); /* (the null renderer: the texture memory alone) */
        return;
    }
    if (!pc_hw_active || w <= 0 || h <= 0)
        return;
    texture_put(x, y, w, h, pixels); /* the stream's upload event */
    ++pc_hw_space.upload[in_frame(x, y, w, h)];
    palette_measure(x, y, w, h);
    if (role == PC_UPLOAD_ROOM_DIM)
        room_dim_upload = 1;
    int parts[SPACE_PARTS][4], n = live_parts(x, y, w, h, parts); /* (none: a texture's upload, the texture memory's alone) */
    flush();
    if (n) {
        overlay_bake_rect(x, y, x + w, y + h);
        if (ms_scope == target_fbo)
            ms_end_over(x, y, w, h);
    }
    record_write(x, y, w, h);
    screen_copy_write(0, 0, x, y, w, h, 0);
    side_paint_forget(x, y, w, h);
    own_fold();
    record_image_upload(x, y, w, h, pixels, screen_upload_compressed(x, y, w, h, role), order);
    if (widescreen_screen_upload(x, y, w, h, role) || !n)
        return;
    pc_stale_clear_covered(&cstale, x, y, w, h); /* (the texture memory and the target are equal there now) */
    for (int i = 0; i < n; i++)
        upload_target_part(parts[i][0], parts[i][1], parts[i][2], parts[i][3]);
}
/* The texture memory's picture of (x, y, w, h) into the target. */
static void upload_target_part(int x, int y, int w, int h)
{
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        static uint16_t words[1024 * 512];
        if (w > 0 && h > 0 && w <= 1024 && h <= 512) {
            pc_tex_read(renderer_view(), x, y, w, h, words);
            pc_vk_hw_upload_rect(x, y, w, h, words);
        }
        return;
    }
#endif
    upload_target_gl(target_fbo, x, y, w, h);
}
/* A palette object's colours (tex_provider.h): written through to its row of the texture memory, where the readers of those rows still find them (until
 * the space goes); the provider moves the object's version only if its colours changed. */
void pc_hw_palette_set(int slot, int first, int count, const uint16_t* colours, pc_upload_role role, uint64_t order)
{
    pc_hw_upload(PC_TEX_PALETTE_X + first, PC_TEX_PALETTE_Y + slot, count, 1, colours, role, order);
}
/* VRAM-to-VRAM copy (GP0 0x80) in the scaled target, through a scratch copy
 * so overlapping rectangles read the source before it is overwritten. */
void pc_hw_copy(int sx, int sy, int dx, int dy, int w, int h, int mask_set, int mask_check, uint64_t order)
{ PC_HW_METER(copy);
    /* A VRAM copy: a stale source makes the destination stale (copied back when something reads it), rather than reading the target back
     * for every copy (the game copies two pixels from the screen's corner every frame). The target makes it only from frames in use into
     * frames in use; otherwise the destination's live parts take the texture memory's result, so what only the target holds of the
     * source is read back first. */
    const int on_target = pc_hw_active && w > 0 && h > 0 && sx + w <= 1024 && sy + h <= 512 && dx + w <= 1024 && dy + h <= 512
        && wholly_live(sx, sy, w, h) && wholly_live(dx, dy, w, h);
    if (pc_hw_active && w > 0 && h > 0 && !on_target)
        read_back_stale(sx, sy, w, h);
    pc_stale_copy(&cstale, sx, sy, dx, dy, w, h);
    if (!pc_hw_active && pc_hw_store && w > 0 && h > 0) {
        texture_copy(sx, sy, dx, dy, w, h, mask_set, mask_check);
        return;
    }
    if (!pc_hw_active || w <= 0 || h <= 0)
        return;
    texture_copy(sx, sy, dx, dy, w, h, mask_set, mask_check); /* the stream's copy event */
    {
        int from = in_frame(sx, sy, w, h), to = in_frame(dx, dy, w, h);
        ++pc_hw_space.copy[from == to ? from : 2];
    }
    flush();
    overlay_bake_rect(sx, sy, sx + w, sy + h); /* what it reads */
    overlay_bake_rect(dx, dy, dx + w, dy + h);
    if (ms_scope == target_fbo && (ms_touches(sx, sy, w, h) || ms_touches(dx, dy, w, h)))
        ms_end();
    record_write(dx, dy, w, h);
    screen_copy_write(sx, sy, dx, dy, w, h, 1);
    side_paint_forget(dx, dy, w, h);
    if (sx + w > 1024 || sy + h > 512 || dx + w > 1024 || dy + h > 512) {
        /* Wrapping copies are rare; take them from the exact native result. */
        pc_hw_upload(dx, dy, dx + w > 1024 ? 1024 - dx : w, dy + h > 512 ? 512 - dy : h, NULL, PC_UPLOAD_TEXTURE, order);
        return;
    }
    if (!on_target) {
        target_from_texture(dx, dy, w, h, order);
        return;
    }
    record_image_colour(IMAGE_COPY, sx, sy, dx, dy, w, h, order);
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        pc_vk_hw_copy(sx, sy, dx, dy, w, h);
        return;
    }
#endif
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, target_fbo);
    gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, copy_fbo);
    int sw = w * pc_hw_scale_x, sh = h * pc_hw_scale;
    gl_BlitFramebuffer(sx * pc_hw_scale_x, sy * pc_hw_scale, (sx + w) * pc_hw_scale_x, (sy + h) * pc_hw_scale,
        0, 0, sw, sh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, copy_fbo);
    gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, target_fbo);
    gl_DrawBuffers(1, all_buffers); /* a blit writes every draw buffer: colour only */
    gl_BlitFramebuffer(0, 0, sw, sh, dx * pc_hw_scale_x, dy * pc_hw_scale,
        (dx + w) * pc_hw_scale_x, (dy + h) * pc_hw_scale, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    gl_DrawBuffers(4, all_buffers);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* The internal resolution chosen (settings internal_resolution, the
 * overlay, RPC scale); supersampling (antialias.h) may run pc_hw_scale
 * above it, by the scale it last asked for. While auto is on it keeps the
 * last fixed choice (auto does not write it), which turning auto off
 * returns to. */
int pc_hw_scale_setting = 4;
int pc_hw_scale_hold = 240; /* presents a lower need of the internal resolution must hold before the targets shrink (settings internal_resolution_hold; 0: at once) */
/* internal_resolution auto ("Match window", pc_hw_set_scale(0)): the
 * setting follows the window, one internal pixel per window pixel or finer
 * (up to 8x), at the view size the presenters last gave. */
int pc_hw_scale_auto;
static int apply_scale(int scale_x, int scale_y);
static void widescreen_picture_again(void);
/* The studio can request more lines for a view of a small subject. */
static int detail_view;
static pc_view_sampling last_sampling;
static int detail_min_lines;
static int scale_limit; /* maximum axis scale after an allocation failure, 0 until a failure */

static int window_scale(pc_sampling_axis axis)
{
    int s = axis.output > 0 && axis.source > 0 ? (int)ceilf((float)axis.output / (float)axis.source - 0.01f)
                                             : pc_hw_scale_setting;
    return s < 1 ? 1 : s > 8 ? 8 : s;
}

static int sampling_scale(pc_sampling_axis axis, float ssaa_factor)
{
    int want = pc_hw_scale_auto ? window_scale(axis) : pc_hw_scale_setting;
    int ssaa = pc_aa_ssaa_scale(ssaa_factor, axis.output, axis.source);
    if (detail_view) {
        int detail = window_scale(axis);
        if (detail > want)
            want = detail;
    }
    return want > ssaa ? want : ssaa;
}

static void wanted_scales(float ssaa_factor, int* x, int* y)
{
    pc_view_sampling sampling = last_sampling;
    int detail_h = detail_view && sampling.view_h > 0 ? detail_min_lines : 0;
    /* An explicit detail height raises the vertical floor only. */
    pc_sampling_axis vertical = { sampling.view_h, sampling.source_h };
    *y = sampling_scale(vertical, ssaa_factor);
    if (detail_h > vertical.output) {
        int detail = window_scale((pc_sampling_axis){ detail_h, vertical.source });
        if (detail > *y)
            *y = detail;
    }
    *x = *y;
    if (sampling.match_width && sampling.view_w > 0 && sampling.source_w > 0) {
        int horizontal = sampling_scale((pc_sampling_axis){ sampling.view_w, sampling.source_w }, ssaa_factor);
        if (horizontal > *x)
            *x = horizontal;
    }
    if (scale_limit) {
        if (*x > scale_limit)
            *x = scale_limit;
        if (*y > scale_limit)
            *y = scale_limit;
    }
}
typedef struct { int waited, peak; } scale_hold;
static scale_hold width_hold, height_hold;

int pc_hw_set_scale_now(int scale)
{ PC_HW_METER(set_scale);
    if (!pc_hw_active || scale < 0 || scale > 8)
        return pc_hw_scale;
    pc_hw_scale_auto = scale == 0;
    if (!pc_hw_scale_auto)
        pc_hw_scale_setting = scale;
    int x, y;
    wanted_scales(pc_hwc_native_draw_settings()->ssaa, &x, &y);
    width_hold = height_hold = (scale_hold){ 0 };
    return apply_scale(x, y);
}

/* Grow immediately. Shrink an axis to the largest need seen during its wait. */
static int hold_scale(int want, int current, scale_hold* hold)
{
    int hold_presents = pc_hwc_native_draw_settings()->scale_hold;
    if (want < current && hold_presents > 0) {
        if (want > hold->peak)
            hold->peak = want;
        if (++hold->waited < hold_presents)
            return current;
        want = hold->peak;
    }
    *hold = (scale_hold){ 0 };
    return want;
}

void pc_hw_supersample_now(pc_view_sampling sampling)
{ PC_HW_METER(supersample);
    if (!pc_hw_active)
        return;
    last_sampling = sampling; /* (auto reads it for the wanted scales; the fixed setting stays the user's, for when auto is off again) */
    int x, y;
    wanted_scales(sampling.ssaa, &x, &y);
    x = hold_scale(x, pc_hw_scale_x, &width_hold);
    y = hold_scale(y, pc_hw_scale, &height_hold);
    apply_scale(x, y);
}
/* A view that magnifies a small 3D subject (the modern menu's Ashley model
 * fills a column of the screen; the field shows him a few dozen lines
 * tall): while on, the internal resolution is at least the window's (up
 * to 8x), so the model is drawn at the view's own resolution instead of
 * being stretched from the setting's (a 4x target on a 2160-line window:
 * 2.25 window pixels per internal pixel, soft texels and edges). The
 * setting (and supersampling) come back when it is off. Applied at once,
 * not at the next present: the frame drawn after the call is drawn at the
 * new scale (a change refills the target from native VRAM). */
void pc_hw_detail_view_now(int on)
{ PC_HW_METER(detail_view);
    /* `on`: 0 off, 1 on (the window's height), above 1 on with that many lines at least (the studio's 1080) */
    if (!pc_hw_active || (detail_view == !!on && detail_min_lines == (on > 1 ? on : 0)))
        return;
    detail_view = !!on;
    detail_min_lines = on > 1 ? on : 0;
    if (last_sampling.view_h > 0 && last_sampling.source_h > 0) {
        /* (an asked-for change, not a lower need of the presenters': no shrink hold, as pc_hw_set_scale_now) */
        int x, y;
        last_sampling.ssaa = pc_hwc_native_draw_settings()->ssaa;
        wanted_scales(last_sampling.ssaa, &x, &y);
        width_hold = height_hold = (scale_hold){ 0 };
        apply_scale(x, y);
    }
}
/* A save state was resumed (snapshot.c): native VRAM is the saved game's.
 * Refill the target from it (what was drawn at the internal resolution
 * shows at native resolution until the game draws it again) and forget
 * what was recorded for the previous frame (interpolation). */
/* The ranges the game registered while building a frame wait in the pending tables for that frame's DrawOTag. A restored
 * state (a rewind, a photo render's return) does not own what the abandoned timeline registered: a game resumed in a new
 * process starts with none, and a rewind in this one must too, or a range of a frame that is gone can match a packet of the
 * replayed one (which of them is still there depends on timing: story_evt-0001 differed run to run from vsync 3085). */
extern void pc_ui_bubbles_forget_pending(void) __attribute__((weak));
static void forget_pending(void)
{
    pc_hwr_forget_pending();
    if (pc_ui_bubbles_forget_pending)
        pc_ui_bubbles_forget_pending();
}
/* A load or rewind discards the renderer's held-back text from the old
 * timeline. Photo mode redraws its own retained frame. */
void pc_hw_forget_timeline_now(void)
{
    text_piece_count = 0; /* (the last table's held-back text: it would draw into the replayed frame) */
}
/* The renderer's texture memory rebuilt from an image (its layers and VRAM, the cells of the image fed), nothing else: the target, the recordings and the stale areas are not touched;
 * the sampled copy is marked for upload. 0 with no renderer. */
static int pc_hw_texmem_feed(const uint16_t* image)
{
    if (!pc_hw_active && !pc_hw_store)
        return 0;
    pc_tex_feed_cells_over(&texture_versions, image);
    return 1;
}
/* A rectangle of the renderer's texture memory read from the provider's 16-bit layers into `out` (w * h halfwords, wrapping); 0 with no renderer. */
int pc_hw_texmem_read(int x, int y, int w, int h, uint16_t* out)
{
    if (!pc_hw_active && !pc_hw_store)
        return 0;
    pc_tex_read(renderer_view(), x, y, w, h, out);
    return 1;
}
/* Host images (hw_cmd.h pc_hwc_image_*): kept by the renderer's store beside its pages (the null renderer's too). `make` 1 makes image `id`,
 * -1 gives it up, 0 writes the rectangle's words. A refusal (an id, size or rectangle out of range) is the game side's fault, named there
 * (boot_sdk.c checks before it sends): here it is counted and logged once. */
void pc_hw_image(unsigned id, int make, int iw, int ih, int depth, int x, int y, int w, int h, const uint16_t* words)
{
    static int said;
    int ok = 1;
    if (!pc_hw_active && !pc_hw_store)
        return;
    if (make == 2) { /* (from the space at (iw, ih): its words as the records so far left them) */
        static uint16_t from[PC_TEX_IMAGE_WORDS * PC_TEX_IMAGE_H];
        ok = w > 0 && h > 0 && w <= PC_TEX_IMAGE_WORDS && h <= PC_TEX_IMAGE_H;
        if (ok) {
            pc_tex_read(renderer_view(), iw, ih, w, h, from);
            ok = pc_tex_image_write(&texture_versions, id, x, y, w, h, from);
        }
    } else if (make > 0)
        ok = pc_tex_image_set(&texture_versions, id, iw, ih, depth);
    else if (make < 0)
        pc_tex_image_drop(&texture_versions, id);
    else
        ok = pc_tex_image_write(&texture_versions, id, x, y, w, h, words);
    if (!ok && !said++)
        fprintf(stderr, "[gpu] a host image's record refused: image %u, make %d, %dx%d at %d,%d\n", id, make, w, h, x, y);
}
int pc_hw_image_read(unsigned id, int x, int y, int w, int h, uint16_t* out)
{
    if (!pc_hw_active && !pc_hw_store)
        return 0;
    return pc_tex_image_read(renderer_view(), id, x, y, w, h, out);
}
/* The renderer's texture memory for a save state or a rewind mark, read from the provider's 16-bit layers (1024 x 512 halfwords into `out`); 0 with no renderer. */
int pc_hw_texmem_view(uint16_t* out)
{
    if (!pc_hw_active && !pc_hw_store)
        return 0;
    if (photo_studio_game_textures)
        memcpy(out, photo_studio_game_textures, 1024 * 512 * sizeof *out);
    else
        pc_tex_read(renderer_view(), 0, 0, 1024, 512, out);
    return 1;
}
/* The renderer's state rebuilt from the texture memory image `vram` (a state's or a mark's cells, the engine carry's: valid until it returns), or from its own
 * VRAM when there is none: the sampled copy, the stale set and the recordings start again, and the target is the texture memory. */
static void resync_texture_memory(const uint16_t* vram)
{
    flush();
    ms_end();
    sync_blend_format(); /* (the target the settings want, as the run that saved it drew in) */
    forget_recordings(FORGET_ALL); /* (the frame in progress is of another time: its records too) */
    memset(kept_frames, 0, sizeof kept_frames); /* (another time's frames) */
    kept_cut_valid = 0;
    primitive_frame = -1; /* (the restored drawing area is sent again before its first draw: hw_cmd.c area_sync) */
    /* The target is now the texture memory exactly (where frames are in use; texture space is the texture memory's alone): nothing is stale (a stale cell is where the target holds more than the texture memory), whatever it was
     * before the restore, restart or rewind, so the set starts empty and no read-back or own copy is hidden by it. */
    memset(&cstale, 0, sizeof cstale);
    memset(rec_cells, 0, sizeof rec_cells);
    if (vram)
        pc_tex_feed_cells_over(&texture_versions, vram);
    pc_hw_upload(0, 0, 1024, 512, NULL, PC_UPLOAD_TEXTURE, 0);
}
/* After a restore (a save state, a rewind, an engine reload): a state keeps no picture of the target. The target is the texture memory the
 * state holds (resync_texture_memory): what the game uploaded or filled, the screens' backdrops and pictures among it, is there; what a
 * primitive drew is the game's next frames' to draw again, and nothing new is presented until it has (pc_hw_restore_held): the window keeps
 * the last image it presented. pc/docs/plans/2026-12-22-no-saved-picture.md lists what reads an earlier picture. */
static int restore_hold;
void pc_hw_resync(const uint16_t* vram)
{ PC_HW_METER(resync);
    if (!pc_hw_active) {
        if (pc_hw_store && vram)
            pc_tex_feed_cells_over(&texture_versions, vram);
        return;
    }
    resync_texture_memory(vram);
    restore_hold = 1;
    restore_begun = restore_stale = 0;
    restore_whole = restore_partial = restore_frames = 0;
    pc_ui_text_untaught = 1; /* (until a frame begun after the restore, or the hold's end: the tick images in between are of the frame of before) */
    pc_ui_text_restored();
}
/* RPC render_stats restore_partial, restore_frames (renderer_rq.c PC_RQ_STATS): the frames finished since the last restore that were begun
 * before it, and all the frames finished since it. */
void pc_hw_restore_counts(unsigned* partial, unsigned* frames) { *partial = restore_partial, *frames = restore_frames; }
/* The first game frame begun after the restore starts its table (hw_cmd.c pc_hwc_begin_ot): it and the tables after it are whole. */
void pc_hw_restore_begun(void)
{
    restore_begun = restore_hold;
    pc_ui_text_untaught = 0;
}
/* A table drawn after a restore, of a frame begun before it (pc_hw_begin_ot): its recording is not whole. */
static void restore_table(void)
{
    if (restore_hold && !restore_begun)
        restore_stale = 1, pc_ui_text_untaught = 1;
}
/* Whether the presenter keeps the image it presented last (asked after the present's frame is finished: gl_present.c, vk_present.c): after a
 * restore, until the image is drawn from game frames begun after it, or the presenters show the movie (its picture is theirs, not the
 * target's), or a photo session holds the game (it draws its own picture, and the game finishes no frame while held). An image is drawn
 * between the newest frame and the one before it (the display's rate: the UI's slides and fades, the dialogue's reveal), so that is two
 * frames in a row begun after the restore. A restore lands at a vsync the game waits at: a game that draws a table a frame (the field, the
 * menus) has built the frame it draws next, which comes back with the state's draw book but without the classic UI's records of it
 * (draw_items.c pc_frame_restored: Status' text drawn as loose glyphs, in another order), and the typography learns nothing from it
 * (ui_text.c pc_ui_text_untaught); one that draws as it builds (the title, the logos) has drawn its frame into the recording the restore
 * dropped (forget_recordings), and draws its next whole. A paused game finishes no frame: the picture of before is kept until it runs
 * (a redraw has no recording to draw). */
extern int pc_display_movie;
extern int pc_photo_holding(void) __attribute__((weak));
int pc_hw_restore_held(void)
{
    if (restore_hold && (!pc_hw_active || pc_display_movie || restore_whole == 2 || (pc_photo_holding && pc_photo_holding())))
        restore_hold = 0, pc_ui_text_untaught = 0;
    return restore_hold;
}
/* RPC render_stats restore_held: whether the presenters are still keeping the image of before a restore, read only (a test's lane
 * waits on it before its burst: present_steps.both_rates). The presenter's own call above is what clears the flag. */
int pc_hw_restore_holding(void)
{
    return restore_hold && !(!pc_hw_active || pc_display_movie || restore_whole == 2 || (pc_photo_holding && pc_photo_holding()));
}
/* Every drawing the renderer has been given is done (the records are applied before this runs): the batch drawn, the GPU idle.
 * The snapshot, rewind and photo fences. */
void pc_hw_drain(void)
{ PC_HW_METER(drain);
    if (!pc_hw_active)
        return;
    flush();
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        pc_vk_hw_idle();
#endif
}
/* Change the internal resolution at runtime: rebuild the targets and refill
 * them from native VRAM (one frame shows native-resolution content). */
static int apply_scale(int scale_x, int scale_y)
{
    if (!pc_hw_active || (scale_x == pc_hw_scale_x && scale_y == pc_hw_scale))
        return pc_hw_scale;
    flush();
    ms_end();
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        occlusion_on = surface_valid = 0;
        uint32_t epoch_before = texture_versions.epoch;
        int requested_max = scale_x > scale_y ? scale_x : scale_y;
        int made = pc_vk_hw_resize(&scale_x, &scale_y);
        if (made < requested_max)
            scale_limit = made ? made : 1;
        pc_hw_scale_x = scale_x, pc_hw_scale = scale_y;
        /* The frames are kept: their draws are in VRAM units and replay at any scale, and the target (pc_vk_hw_resize) and their pages
         * are scaled to the new one, so the picture on the display and the frames after it compose as before the change. The text held
         * back stays held, in VRAM units too, and is drawn at the new resolution: drawn into the target here it was a draw of no frame,
         * and the presents took it for one, a frame without the menu's records (the list of saves showed only the hand and the game's
         * rows until the game drew again). A 2D atlas that takes another factor at the new scale is made again with its images, and what
         * samples it moved with them (refactor_atlas). The frames are let go when a page cannot be made, or the atlas's images cannot all
         * be made again: the target takes the texture memory's picture (an older one: the game's draws live only in the target) with the
         * held text drawn into it (from the atlas as it is: the next image makes it afresh). */
        if (!made || !rescale_recorded_images() || (pc_ui_upscale_factor_moves(scale_y) && !refactor_atlas(scale_y))) {
            drop_recorded_images();
            pc_hw_upload(0, 0, 1024, 512, NULL, PC_UPLOAD_TEXTURE, 0);
            overlay_bake_all();
            forget_recordings(FORGET_KEEP_RECORDS); /* (after the refill: the frame's opening holds it, under the records it keeps) */
        } else
            cut_presented();
        widescreen_picture_again();
        /* (the texture store's versions moved by the change: 0, or every page and palette in use is read and filled again at once: 35 fills in the
         * next picture, after which a save point's column blinked out for seconds; resolution_switch_smoke.py) */
        fprintf(stderr, "[gpu] internal resolution %dx%d (texture versions moved: %u)\n", scale_x, scale_y, (unsigned)(texture_versions.epoch - epoch_before));
        return scale_y;
    }
#endif
    overlay_bake_all(); /* (into the old target: the game draws its text again) */
    drop_recorded_images();
    gl_DeleteFramebuffers(1, &target_fbo);
    gl_DeleteTextures(1, &target_texture);
    gl_DeleteFramebuffers(1, &copy_fbo);
    gl_DeleteTextures(1, &copy_texture);
    gl_DeleteTextures(1, &depth_texture);
    gl_DeleteTextures(1, &normal_texture);
    gl_DeleteTextures(1, &albedo_texture);
    gl_DeleteTextures(1, &shade_texture);
    drop_ui_target();
    gl_DeleteFramebuffers(1, &replay.fbo);
    GLuint replay_textures[5] = { replay.color, replay.normal, replay.albedo, replay.shade, replay.depth };
    gl_DeleteTextures(5, replay_textures);
    gl_DeleteFramebuffers(1, &room_depth_fbo);
    gl_DeleteTextures(1, &room_depth_texture);
    gl_DeleteFramebuffers(1, &room_key_fbo);
    gl_DeleteTextures(1, &room_key_texture);
    gl_DeleteFramebuffers(1, &room_only_fbo);
    gl_DeleteTextures(1, &room_only_texture);
    if (object_fbo)
        gl_DeleteFramebuffers(1, &object_fbo);
    if (object_replay_fbo)
        gl_DeleteFramebuffers(1, &object_replay_fbo);
    object_fbo = object_replay_fbo = 0;
    gl_DeleteFramebuffers(1, &before_fbo);
    gl_DeleteTextures(1, &before_texture);
    occlusion_on = surface_valid = 0;
    pc_hw_scale_x = scale_x, pc_hw_scale = scale_y;
    make_target(&target_texture, &target_fbo);
    make_depth(target_fbo, &depth_texture);
    make_gbuffer(target_fbo, &normal_texture, &albedo_texture, &shade_texture);
    gl_ClearDepth(1.0);
    gl_Clear(GL_DEPTH_BUFFER_BIT);
    make_target(&copy_texture, &copy_fbo);
    make_replay_target();
    make_room_depth();
    make_object_fbos();
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    pc_hw_upload(0, 0, 1024, 512, NULL, PC_UPLOAD_TEXTURE, 0);
    forget_recordings(FORGET_KEEP_RECORDS); /* (after the refill: the frame's opening holds it, under the records it keeps) */
    widescreen_picture_again();
    fprintf(stderr, "[gpu] internal resolution %dx%d\n", scale_x, scale_y);
    return scale_y;
}

/* ---- MSAA (antialias.h) ----
 *
 * The 3D is drawn into multisampled twins of the target (colours, G-buffer,
 * depth, and the native surfaces' depth) over one drawing area at a time,
 * "the scope": the first native list drawn in an area loads the target
 * there into every sample; native lists, their translucent markers, and the
 * fills and packets inside the area then draw into the twins (2D with every
 * sample at the pixel centre: exactly as single-sampled); anything else
 * that touches the area (VRAM copies and uploads, readers, the replay copy,
 * a dump, presenting) first resolves it back (pc/shaders/vulkan/
 * ms_resolve.glsl: averaged colour, one representative surface for the
 * lighting). The fragment shaders run once per pixel (no sample shading),
 * so textures stay one texel per pixel; only coverage is multisampled.
 * Native surfaces' depth read as a texture (occlusion, an object list's
 * second pass, translucent markers) stays single-sampled: kept in step
 * (sample 0) whenever its twin changes. */
int pc_hw_surface_copies = -1;
static int surface_copies(void)
{
    if (pc_hw_surface_copies < 0) {
        const char* e = getenv("ROOD_SURFACE_COPIES");
        pc_hw_surface_copies = e && !strcmp(e, "1");
    }
    return pc_hw_surface_copies;
}
static int room_surfaces_hold(const int* area)
{
    const int* c = room_surfaces.clip;
    if (surface_copies() || !room_surfaces.kept || area[0] < c[0] || area[1] < c[1] || area[0] + area[2] > c[0] + c[2]
        || area[1] + area[3] > c[1] + c[3])
        return 0;
    for (int i = 0; i < room_surfaces.count; i++) {
        const int* d = room_surfaces.drawn[i];
        if (area[0] < d[0] + d[2] && d[0] < area[0] + area[2] && area[1] < d[1] + d[3] && d[1] < area[1] + area[3])
            return 0;
    }
    return 1;
}
static void room_surfaces_drawn(const int* area)
{
    if (!room_surfaces.kept || area[2] <= 0 || area[3] <= 0)
        return;
    if (room_surfaces.count == (int)(sizeof room_surfaces.drawn / sizeof room_surfaces.drawn[0])) {
        room_surfaces.kept = 0;
        return;
    }
    memcpy(room_surfaces.drawn[room_surfaces.count++], area, 4 * sizeof *area);
}
static int ms_sync_clip[4]; /* the drawing area of the object list being drawn (surface_sync) */
/* OpenGL's twins: textures, framebuffers and programs. */
static GLuint ms_fbo, ms_object_fbo, ms_room_fbo, ms_textures[6], ms_load_program, ms_resolve_program;
static GLint u_ms_load_textures[5], u_ms_resolve_textures[5], u_ms_resolve_samples;
static int ms_gl_samples, ms_gl_width, ms_gl_height;
static const char* ms_vertex_source =
    "#version 330 core\n"
    "void main() {\n"
    "    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
    "    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";
static const char* ms_load_source = /* pc/shaders/vulkan/ms_load.frag */
    "#version 330 core\n"
    "layout(location = 0) out vec4 color;\n"
    "layout(location = 1) out vec4 normal_out;\n"
    "layout(location = 2) out vec4 albedo_out;\n"
    "layout(location = 3) out vec4 shade_out;\n"
    "uniform sampler2D color_tex, normal_tex, albedo_tex, shade_tex, depth_tex;\n"
    "void main() {\n"
    "    ivec2 p = ivec2(gl_FragCoord.xy);\n"
    "    color = texelFetch(color_tex, p, 0);\n"
    "    normal_out = texelFetch(normal_tex, p, 0);\n"
    "    albedo_out = texelFetch(albedo_tex, p, 0);\n"
    "    shade_out = texelFetch(shade_tex, p, 0);\n"
    "    gl_FragDepth = texelFetch(depth_tex, p, 0).r;\n"
    "}\n";
static const char* ms_resolve_source = /* pc/shaders/vulkan/ms_resolve.frag */
    "#version 330 core\n"
    "layout(location = 0) out vec4 color;\n"
    "layout(location = 1) out vec4 normal_out;\n"
    "layout(location = 2) out vec4 albedo_out;\n"
    "layout(location = 3) out vec4 shade_out;\n"
    "uniform sampler2DMS color_ms, normal_ms, albedo_ms, shade_ms, depth_ms;\n"
    "uniform int samples;\n" PC_GLSL_MS_RESOLVE
    "void main() {\n"
    "    float depth;\n"
    "    ms_resolve(ivec2(gl_FragCoord.xy), samples, color, normal_out, albedo_out, shade_out, depth);\n"
    "    gl_FragDepth = depth;\n"
    "}\n";
static int gl_ms_max(void)
{
    static int max = -1;
    if (max < 0) {
        GLint color = 0, depth = 0;
        gl_GetIntegerv(GL_MAX_COLOR_TEXTURE_SAMPLES, &color);
        gl_GetIntegerv(GL_MAX_DEPTH_TEXTURE_SAMPLES, &depth);
        int most = color < depth ? color : depth;
        max = most >= 8 ? 8 : most >= 4 ? 4 : most >= 2 ? 2 : 0;
    }
    return max;
}
int pc_aa_msaa_max(void)
{
    if (!pc_hw_active)
        return 0;
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        return pc_vk_hw_ms_max();
#endif
    return gl_ms_max();
}
/* The twins' memory budget (four colour images, two depths, six more at 24 bytes a sample; Vulkan's effects record more): fewer samples past it
 * (0: none fits). Decided over the WHOLE target, not the area (a count that followed the area re-made the twins and their pipelines several times a frame). */
static int ms_samples_in_budget(int samples)
{
    double budget = 1073741824.0, bytes = 24;
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        budget = pc_vk_hw_ms_budget(), bytes = pc_vk_hw_ms_bytes();
#endif
    double full = (double)(1024 * pc_hw_scale_x) * (512 * pc_hw_scale) * bytes;
    while (samples > 2 && full * samples > budget)
        samples /= 2;
    return full * samples > budget ? 0 : samples;
}
/* The samples MSAA runs with now: the setting, halved until it runs here. */
static int msaa_samples(void)
{
    int want = pc_hwc_native_draw_settings()->msaa, max = pc_aa_msaa_max();
    while (want > max && want > 1)
        want /= 2;
    return want >= 2 ? want : 0;
}
/* RPC graphics msaa_active: the samples the 3D was last drawn with (0: off). */
static int ms_drawn_samples;
int pc_aa_msaa_active(void) { return msaa_samples() ? ms_drawn_samples : 0; }
static int gl_ms_make(int samples, int width, int height)
{
    if (ms_gl_samples == samples && ms_gl_width >= width && ms_gl_height >= height)
        return 1;
    if (!ms_load_program) {
        ms_load_program = pc_gl_program(ms_vertex_source, ms_load_source);
        ms_resolve_program = pc_gl_program(ms_vertex_source, ms_resolve_source);
        if (!ms_load_program || !ms_resolve_program)
            return 0;
        static const char* const loads[5] = { "color_tex", "normal_tex", "albedo_tex", "shade_tex", "depth_tex" };
        static const char* const resolves[5] = { "color_ms", "normal_ms", "albedo_ms", "shade_ms", "depth_ms" };
        for (int i = 0; i < 5; i++) {
            u_ms_load_textures[i] = gl_GetUniformLocation(ms_load_program, loads[i]);
            u_ms_resolve_textures[i] = gl_GetUniformLocation(ms_resolve_program, resolves[i]);
        }
        u_ms_resolve_samples = gl_GetUniformLocation(ms_resolve_program, "samples");
    }
    if (ms_fbo) {
        gl_DeleteFramebuffers(1, &ms_fbo);
        gl_DeleteFramebuffers(1, &ms_object_fbo);
        gl_DeleteFramebuffers(1, &ms_room_fbo);
        gl_DeleteTextures(6, ms_textures);
        ms_fbo = ms_object_fbo = ms_room_fbo = 0;
        ms_gl_samples = 0;
    }
    gl_GenTextures(6, ms_textures);
    for (int i = 0; i < 6; i++) {
        gl_BindTexture(GL_TEXTURE_2D_MULTISAMPLE, ms_textures[i]);
        gl_TexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, samples, i < 4 ? GL_RGBA8 : GL_DEPTH_COMPONENT24, width,
            height, GL_TRUE);
    }
    gl_BindTexture(GL_TEXTURE_2D_MULTISAMPLE, 0);
    GLuint fbos[3];
    gl_GenFramebuffers(3, fbos);
    ms_fbo = fbos[0], ms_object_fbo = fbos[1], ms_room_fbo = fbos[2];
    int ok = 1;
    for (int f = 0; f < 3; f++) {
        gl_BindFramebuffer(GL_FRAMEBUFFER, fbos[f]);
        if (f < 2) {
            for (int i = 0; i < 4; i++)
                gl_FramebufferTexture2D(GL_FRAMEBUFFER, all_buffers[i], GL_TEXTURE_2D_MULTISAMPLE, ms_textures[i], 0);
            gl_DrawBuffers(4, all_buffers);
        } else {
            gl_DrawBuffer(GL_NONE);
            gl_ReadBuffer(GL_NONE);
        }
        gl_FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D_MULTISAMPLE,
            ms_textures[f == 0 ? 4 : 5], 0);
        ok = ok && gl_CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) {
        fprintf(stderr, "[gpu] %dx MSAA targets incomplete: MSAA off\n", samples);
        return 0;
    }
    ms_gl_samples = samples, ms_gl_width = width, ms_gl_height = height;
    return 1;
}
/* A fullscreen pass of `program` over scaled rectangle r into `fbo`. */
static void gl_ms_pass(GLuint fbo, GLuint program, const int* r, int colours)
{
    gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl_Viewport(r[0], r[1], r[2] - r[0], r[3] - r[1]);
    gl_Enable(GL_SCISSOR_TEST);
    gl_Scissor(r[0], r[1], r[2] - r[0], r[3] - r[1]);
    gl_Enable(GL_DEPTH_TEST);
    gl_DepthFunc(GL_ALWAYS);
    gl_DepthMask(GL_TRUE);
    gl_Disable(GL_BLEND);
    gl_ColorMask(colours, colours, colours, colours);
    gl_UseProgram(program);
    gl_BindVertexArray(empty_array);
    gl_DrawArrays(GL_TRIANGLES, 0, 3);
    gl_BindVertexArray(0);
    gl_ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl_Disable(GL_DEPTH_TEST);
    gl_Disable(GL_SCISSOR_TEST);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}
static void gl_ms_load(GLuint fbo, const int* r, int room)
{
    int is_replay = fbo == replay.fbo;
    GLuint from[5] = { is_replay ? replay.color : target_texture, is_replay ? replay.normal : normal_texture,
        is_replay ? replay.albedo : albedo_texture, is_replay ? replay.shade : shade_texture,
        is_replay ? replay.depth : depth_texture };
    gl_UseProgram(ms_load_program);
    for (int i = 0; i < 5; i++) {
        gl_ActiveTexture(GL_TEXTURE0 + i);
        gl_BindTexture(GL_TEXTURE_2D, from[i]);
        gl_Uniform1i(u_ms_load_textures[i], i);
    }
    gl_ms_pass(ms_fbo, ms_load_program, r, 1);
    if (room) { /* the native surfaces' depth into its twin (only the depth is written) */
        for (int i = 0; i < 5; i++) {
            gl_ActiveTexture(GL_TEXTURE0 + i);
            gl_BindTexture(GL_TEXTURE_2D, room_depth_texture);
        }
        gl_ms_pass(ms_room_fbo, ms_load_program, r, 0);
    }
    gl_ActiveTexture(GL_TEXTURE0);
}
static void gl_ms_resolve(GLuint fbo, const int* r)
{
    gl_UseProgram(ms_resolve_program);
    for (int i = 0; i < 5; i++) {
        gl_ActiveTexture(GL_TEXTURE0 + i);
        gl_BindTexture(GL_TEXTURE_2D_MULTISAMPLE, ms_textures[i]);
        gl_Uniform1i(u_ms_resolve_textures[i], i);
    }
    gl_Uniform1i(u_ms_resolve_samples, ms_gl_samples);
    gl_ms_pass(fbo, ms_resolve_program, r, 1);
    for (int i = 0; i < 5; i++) {
        gl_ActiveTexture(GL_TEXTURE0 + i);
        gl_BindTexture(GL_TEXTURE_2D_MULTISAMPLE, 0);
    }
    gl_ActiveTexture(GL_TEXTURE0);
}
/* Depth between framebuffers over scaled rectangle r (same sample counts:
 * a copy; multisampled into single: a resolve). */
static void gl_depth_blit(GLuint from, GLuint to, const int* r)
{
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, from);
    gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
    gl_BlitFramebuffer(r[0], r[1], r[2], r[3], r[0], r[1], r[2], r[3], GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}
/* The scope's area (x0, y0, x1, y1 in the target's units) in its pixels. */
static void ms_scaled(const int* r, int* out)
{
    frame_target_rect(-1, (const int[4]) { r[0], r[1], r[2] - r[0], r[3] - r[1] }, out);
    out[2] += out[0], out[3] += out[1];
}
/* Resolve the scope back into its target (nothing open: nothing to do). */
static void ms_end(void)
{
    if (!ms_scope)
        return;
    room_surfaces.kept = 0;
    int r[4];
    ms_scaled(ms_rect, r);
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        if (surface_valid) /* the surfaces' twin into the single-sampled surfaces, once */
            pc_vk_hw_ms_sync_room(r[0], r[1], r[2], r[3]);
        pc_vk_hw_ms_resolve(ms_scope, r[0], r[1], r[2], r[3]);
    } else
#endif
        gl_ms_resolve(ms_scope, r);
    ms_scope = 0;
}
/* Whether native rectangle x, y, w, h touches the scope's area. */
static int ms_touches(int x, int y, int w, int h)
{
    return ms_scope && x < ms_rect[2] && ms_rect[0] < x + w && y < ms_rect[3] && ms_rect[1] < y + h;
}
/* Resolve when native rectangle x, y, w, h touches the scope's area. */
static void ms_end_over(int x, int y, int w, int h)
{
    if (ms_touches(x, y, w, h))
        ms_end();
}
/* Draws into `fbo` over drawing area `clip`: whether they go into the
 * twins (the scope is fbo's and holds clip). */
static int ms_holds(GLuint fbo, const int* clip)
{
    return ms_scope && ms_scope == fbo && clip[0] >= ms_rect[0] && clip[1] >= ms_rect[1]
        && clip[0] + clip[2] <= ms_rect[2] && clip[1] + clip[3] <= ms_rect[3];
}
/* No samples to draw with (AA off, or none fits the budget): the twins are not kept for it. */
static int ms_none(void)
{
    ms_end();
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        pc_vk_hw_ms_fit(0);
#endif
    return 0;
}
/* 3D for `fbo` over `clip`: open (or keep) the scope there. Returns whether
 * the draw goes into the twins. */
static int ms_begin(GLuint fbo, const int* clip)
{
    int samples = msaa_samples();
    if (!samples)
        return ms_none();
    int x0 = clip[0] < 0 ? 0 : clip[0], y0 = clip[1] < 0 ? 0 : clip[1];
    int x1 = clip[0] + clip[2] > target_w ? target_w : clip[0] + clip[2], y1 = clip[1] + clip[3] > target_h ? target_h : clip[1] + clip[3];
    if (x1 <= x0 || y1 <= y0)
        return 0;
    int area[4] = { x0, y0, x1 - x0, y1 - y0 };
    if (ms_holds(fbo, area))
        return 1;
    ms_end();
    /* The twins' memory budget (four colour images, two depths, six more at 24 bytes a sample; Vulkan's effects record more): fewer samples past it. It is
     * decided over the WHOLE target, not the area: the area changes within a frame (the field, a menu's panel, the replay),
     * and a count that followed it re-made the twins and their pipelines several times a frame (a pipeline destroyed under
     * the commands that bound it was the device loss of `aa msaa8` flipping). One count for the frame, and the same one
     * msaa_active reports. */
    samples = ms_samples_in_budget(samples);
    if (!samples)
        return ms_none();
    int made;
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        made = pc_vk_hw_ms_make(samples); /* (the whole target: made for the first area they were made again for the next, both sets alive) */
    else
#endif
    { /* GL's cover the target from (0, 0) to past the area (64-pixel steps) */
        int w = ((x1 + 63) & ~63) * pc_hw_scale_x, h = ((y1 + 63) & ~63) * pc_hw_scale;
        w = w > target_w * pc_hw_scale_x ? target_w * pc_hw_scale_x : w, h = h > target_h * pc_hw_scale ? target_h * pc_hw_scale : h;
        made = gl_ms_make(samples, w, h);
    }
    if (!made)
        return 0;
    ms_rect[0] = x0, ms_rect[1] = y0, ms_rect[2] = x1, ms_rect[3] = y1;
    int r[4];
    ms_scaled(ms_rect, r);
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        pc_vk_hw_ms_load(fbo, r[0], r[1], r[2], r[3], surface_valid);
    else
#endif
        gl_ms_load(fbo, r, surface_valid);
    ms_scope = fbo;
    ms_drawn_samples = samples;
    return 1;
}
/* The twins' framebuffers (Vulkan tokens or GL names). */
static GLuint ms_target(int object)
{
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        return object ? VK_TOKEN_MS_OBJECT : VK_TOKEN_MS;
#endif
    return object ? ms_object_fbo : ms_fbo;
}
/* The native surfaces' depth twin into the single-sampled one (sample 0),
 * over native rectangle clip. */
static void ms_sync_room(const int* clip)
{
    int r[4] = { clip[0], clip[1], clip[0] + clip[2], clip[1] + clip[3] };
    ms_scaled(r, r);
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        pc_vk_hw_ms_sync_room(r[0], r[1], r[2], r[3]);
        return;
    }
#endif
    r[2] = r[2] > ms_gl_width ? ms_gl_width : r[2], r[3] = r[3] > ms_gl_height ? ms_gl_height : r[3];
    if (r[2] > r[0] && r[3] > r[1])
        gl_depth_blit(ms_room_fbo, room_depth_fbo, r);
}
static void ms_surface_sync(void) { ms_sync_room(ms_sync_clip); }

/* ---- native draw lists (render.c) ---- */

static void record_native(uint32_t list, const int* clip, int ox, int oy, unsigned window, int mask);
/* An object list reached before any room list of its ordering table (a
 * world-frozen menu draws its model over 2D only: MENU4's Status, the
 * modern menu's Ashley tab): nothing 3D was drawn before it, so the native
 * surfaces are empty (far) over its drawing area, as a room list would
 * leave them before its first polygon. The model then draws natively (at
 * the internal resolution, anti-aliased, interpolated) instead of as 2D
 * packets. A room list after it in the same table paints over it, as on the
 * PS1. */
static void empty_surfaces(const int* clip)
{
    int r[4];
    frame_target_rect(-1, clip, r);
    const int x0 = r[0], y0 = r[1], x1 = r[0] + r[2], y1 = r[1] + r[3];
    ms_end(); /* MSAA: the next scope loads the cleared surfaces into its twin */
    room_surfaces.kept = 0;
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        pc_vk_hw_clear_depth(room_depth_fbo, x0, y0, x1, y1);
    else
#endif
    {
        static const float far_depth = 1.0f;
        gl_BindFramebuffer(GL_FRAMEBUFFER, room_depth_fbo);
        gl_Enable(GL_SCISSOR_TEST);
        gl_Scissor(x0, y0, x1 - x0, y1 - y0);
        gl_ClearBufferfv(GL_DEPTH, 0, &far_depth);
        gl_Disable(GL_SCISSOR_TEST);
        gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    surface_valid = 1;
}
/* Whether translucent entries of `list` can draw: there are native surfaces to test against. An effects list (particles, drop
 * shadows) reached before any room list of its ordering table, as the opening's rain over its card (fixed-layer particle nodes,
 * effect_native.c) with no room at all, finds them empty, as an object list does (empty_surfaces): nothing hides it. */
static int translucent_surfaces(uint32_t list, const int* clip)
{
    if (!surface_valid && render_list_objects(list) == 3)
        empty_surfaces(clip);
    return surface_valid;
}
/* Draw list `list` into `fbo` (the live or the replay target), then keep a
 * room list's depth as the native surfaces (occlusion, object lists). An
 * object list tests against those surfaces from earlier in the same
 * ordering table (none yet: empty_surfaces). `t` blends palettes (replays).
 * Returns whether the list drew. */
static int draw_native(GLuint fbo, uint32_t list, const int* clip, int ox, int oy, unsigned window, int mask,
    const render_camera* camera, float t)
{
    int objects = render_list_objects(list); /* 1 objects, 2 another room block (layered) */
    if (objects == 1 && !surface_valid)
        empty_surfaces(clip);
    if (objects < 0 || (objects && !surface_valid))
        return 0;
    if (fbo == target_fbo)
        space_check("a native list", clip[0], clip[1], clip[2], clip[3]);
    int ms = ms_begin(fbo, clip); /* MSAA: into the multisampled twins */
    render_target target;
    memset(&target, 0, sizeof target);
    target.scale_x = pc_hw_scale_x, target.scale_y = pc_hw_scale;
    memcpy(target.clip, clip, sizeof target.clip);
    target.ox = ox, target.oy = oy;
    target.window = window;
    if (tex_list_pure(list)) {
        tex_list_audit(list);
        target.window |= WINDOW_RESOURCE; /* every page the list samples is a current pure-upload resource (a replay's lists too: they have no history) */
    } else
        ++tex_unresolved[UNRESOLVED_LISTS];
    tex_list_hand(&target);
    target.mask_set = mask;
    target.vram = native_texture;
    target.perspective = pc_hw_draw_perspective;
    target.filtering = pc_hw_draw_filter;
    target.fbo = ms ? ms_target(0) : fbo;
    target.object_fbo = ms ? ms_target(1) : fbo == replay.fbo ? object_replay_fbo : object_fbo;
    target.surface_depth = room_depth_texture;
    target.surface_before = 0;
    /* (OpenGL; under MSAA the multisampled depth resolves into them, as the surfaces are read single-sampled.) */
    target.room_key_fbo = room_key_fbo, target.room_key = room_key_texture;
    target.room_only_fbo = room_only_fbo, target.room_only = room_only_texture;
    target.camera = camera;
    target.t = t;
    target.interp_effects = camera != NULL;
    /* An object list's depth copies cover only where it draws. */
    int area[4];
    memcpy(area, clip, sizeof area);
    if (objects && (ms || !surface_copies()))
        render_list_screen_bounds(list, &target, area);
    /* MSAA: Vulkan's shaders read the surfaces' twins (sample 0); OpenGL's
     * read the single-sampled surfaces, kept in step between an object
     * list's passes. */
    int ms_twins = 0;
    if (ms) {
#ifdef ROOD_VULKAN
        if (pc_vk_on()) {
            ms_twins = 1;
            target.surface_depth = VK_TOKEN_MS_ROOM_DEPTH;
        } else
#endif
        {
            memcpy(ms_sync_clip, area, sizeof ms_sync_clip);
            target.surface_sync = ms_surface_sync;
        }
    }
    if (objects == 1 && pc_hwc_native_draw_settings()->actor_order) {
        /* The surfaces before this list, for its PS1-ordered instances. */
        int in_room = 0; /* the room's own depth holds them (room_surfaces) */
        int x0 = area[0] * pc_hw_scale_x, y0 = area[1] * pc_hw_scale, x1 = (area[0] + area[2]) * pc_hw_scale_x,
            y1 = (area[1] + area[3]) * pc_hw_scale;
#ifdef ROOD_VULKAN
        if (pc_vk_on()) {
            in_room = room_surfaces_hold(area);
            if (!in_room)
                pc_vk_hw_copy_depth(ms_twins ? VK_TOKEN_MS_ROOM_DEPTH : room_depth_fbo,
                    ms_twins ? VK_TOKEN_MS_BEFORE : before_fbo, x0, y0, x1, y1);
        } else
#endif
        {
            gl_BindFramebuffer(GL_READ_FRAMEBUFFER, room_depth_fbo);
            gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, before_fbo);
            gl_BlitFramebuffer(x0, y0, x1, y1, x0, y0, x1, y1, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
            gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
        }
        target.surface_before = before_texture;
#ifdef ROOD_VULKAN
        if (in_room)
            target.surface_before = ms_twins ? VK_TOKEN_MS_ROOM_ONLY : VK_TOKEN_ROOM_ONLY;
        else if (ms_twins)
            target.surface_before = VK_TOKEN_MS_BEFORE;
#endif
    }
    target.count_stats = camera == NULL;
    pc_hw_emissive_frame();
    int drawn = render_draw_list(list, &target);
    if (drawn < 0) {
        room_surfaces.kept = 0;
        return 0;
    }
    if (objects) {
        room_surfaces_drawn(area);
        return 1;
    }
    room_surfaces.kept = 0;
    if (drawn > 0) {
        int scaled[4];
        frame_target_rect(-1, clip, scaled);
        const int x0 = scaled[0], y0 = scaled[1], x1 = scaled[0] + scaled[2], y1 = scaled[1] + scaled[3];
        if (ms) { /* the twins' depth into the surfaces' twin (OpenGL: and sample 0 into the surfaces) */
#ifdef ROOD_VULKAN
            if (pc_vk_on())
                pc_vk_hw_copy_depth(VK_TOKEN_MS, VK_TOKEN_MS_ROOM_DEPTH, x0, y0, x1, y1);
            else
#endif
            {
                int r[4] = { x0 < 0 ? 0 : x0, y0 < 0 ? 0 : y0, x1 > ms_gl_width ? ms_gl_width : x1,
                    y1 > ms_gl_height ? ms_gl_height : y1 };
                if (r[2] > r[0] && r[3] > r[1])
                    gl_depth_blit(ms_fbo, ms_room_fbo, r);
                ms_sync_room(clip);
            }
        } else
#ifdef ROOD_VULKAN
            if (pc_vk_on())
            pc_vk_hw_copy_depth(fbo, room_depth_fbo, x0, y0, x1, y1);
        else
#endif
        {
            gl_BindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
            gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, room_depth_fbo);
            gl_BlitFramebuffer(x0, y0, x1, y1, x0, y0, x1, y1, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
            gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
        }
        surface_valid = 1;
#ifdef ROOD_VULKAN
        if (pc_vk_on() && pc_vk_room_depth_kept()) {
            room_surfaces.kept = 1, room_surfaces.count = 0;
            memcpy(room_surfaces.clip, clip, sizeof room_surfaces.clip);
        }
#endif
        occlusion_on = pc_native_occlusion != 0;
        memcpy(occlusion_rect, clip, sizeof occlusion_rect);
    }
    return 1;
}
/* An object list's polygons become this frame's shadow casters (world
 * space, both faces): real geometry instead of the packets' projections. */
static void collect_caster(void* context, const float world[9], const uint8_t rgb[9], const uint8_t uv[6],
    unsigned code, unsigned tpage, unsigned clut)
{
    int* count = context ? &studio_caster_count : &collect_count;
    float* positions = context ? studio_casters : caster_collect;
    pc_hw_surface* surfaces = context ? studio_surfaces : surface_collect;
    if (*count >= MAX_CASTER_TRIANGLES)
        return;
    memcpy(positions + *count * 9, world, 9 * sizeof(float));
    pc_hw_surface* sf = &surfaces[(*count)++];
    memcpy(sf->rgb, rgb, sizeof sf->rgb);
    memcpy(sf->uv, uv, sizeof sf->uv);
    sf->code = (uint8_t)code;
    sf->tpage = (uint16_t)tpage;
    sf->clut = (uint16_t)clut;
}
/* Additive semi-transparent polygons of a native object list glow, as the
 * packet path's additive non-room triangles do. */
static void collect_emissive(void* context, const float world[9], const uint8_t rgb[9], const uint8_t uv[6],
    unsigned code, unsigned tpage, unsigned clut)
{
    int effects = context != NULL; /* an effects list (particles) */
    int mode = (int)(tpage >> 5) & 3;
    if (!(code & 2) || (mode != 1 && mode != 3) || emissive_count >= MAX_EMISSIVE_TRIANGLES)
        return;
    /* Its source: a particle system's tag, else the object's mesh (meshes
     * of effects lists live one frame: their texture instead). */
    uint32_t source, mesh;
    render_emit_tag(&source, &mesh);
    emissive_source_collect[emissive_count] = effects
        ? PC_GLOW_ORIGIN_PARTICLES << 28
              | (source ? ((source * 0x9e3779b1u) & 0x07ffffffu) | (source & PC_GLOW_ATTACHED) : texture_tag(tpage, clut) & 0x07ffffffu)
        : PC_GLOW_ORIGIN_OBJECT << 28 | ((mesh * 0x9e3779b1u) & 0x0fffffffu & ~PC_GLOW_EMISSIVE); /* not an emissive texel glow */
    memcpy(emissive_collect + emissive_count * 9, world, 9 * sizeof(float));
    pc_hw_surface* sf = &emissive_surface_collect[emissive_count++];
    memcpy(sf->rgb, rgb, sizeof sf->rgb);
    memcpy(sf->uv, uv, sizeof sf->uv);
    sf->code = (uint8_t)code;
    sf->tpage = (uint16_t)tpage;
    sf->clut = (uint16_t)clut;
}
/* The GPU packet walker reached a native list's marker (render_list_link),
 * drawing with this drawing area, offset, texture window and mask state. */
void pc_hw_native_marker(uint32_t list, int ox, int oy, const int* clip, pc_tex_window box, int mask)
{ PC_HW_METER(native_marker);
    const unsigned window = pc_tex_window_word(box);
    if (!pc_hw_active)
        return;
    /* A list several draws joined has a marker per draw: the first one
     * reached draws it. */
    for (int i = 0; i < drawn_list_count; i++)
        if (drawn_lists[i] == list)
            return;
    flush();
    overlay_bake_rect(clip[0], clip[1], clip[0] + clip[2], clip[1] + clip[3]);
    if (!draw_native(target_fbo, list, clip, ox, oy, window, mask, NULL, 1.0f)) {
        return; /* (nothing else draws its polygons: there are no packets) */
    }
    record_native(list, clip, ox, oy, window, mask);
    side_paint_forget(clip[0], clip[1], clip[2], clip[3]); /* (the 3D spans the view) */
    if (drawn_list_count < MAX_DRAWN_LISTS)
        drawn_lists[drawn_list_count++] = list;
    mark_stale(clip); /* drawn here only: native VRAM lacks it */
    int translucent = render_list_translucent_count(list) > 0;
    if (render_list_objects(list) == 1) {
        render_list_triangles(list, collect_caster, NULL);
        if (translucent)
            render_list_translucent_triangles(list, collect_emissive, NULL);
    }
}
/* A translucent marker (render_list_link_translucent): entries of a list
 * drawn earlier in this ordering table. */
static int draw_translucent(GLuint fbo, uint32_t list, int first, int count, const int* clip, int ox, int oy,
    unsigned window, int mask, const render_camera* camera, float t)
{
    render_target target;
    memset(&target, 0, sizeof target);
    target.scale_x = pc_hw_scale_x, target.scale_y = pc_hw_scale;
    memcpy(target.clip, clip, sizeof target.clip);
    target.ox = ox, target.oy = oy;
    target.window = window;
    if (tex_list_pure(list)) { /* (as draw_native: its translucent polygons read the resources too, a replay's as well) */
        target.window |= WINDOW_RESOURCE, ++tex_stat_tlists[0];
        tex_list_audit(list);
    } else
        ++tex_stat_tlists[1], ++tex_unresolved[UNRESOLVED_LISTS];
    tex_list_hand(&target);
    target.mask_set = mask;
    target.vram = native_texture;
    target.perspective = pc_hw_draw_perspective;
    target.filtering = pc_hw_draw_filter;
    target.fbo = ms_begin(fbo, clip) ? ms_target(0) : fbo; /* MSAA: into the twins */
    target.surface_depth = room_depth_texture;
#ifdef ROOD_VULKAN
    if (target.fbo != fbo && pc_vk_on())
        target.surface_depth = VK_TOKEN_MS_ROOM_DEPTH; /* read multisampled (sample 0) */
#endif
    target.camera = camera;
    target.t = t;
    target.interp_effects = camera != NULL;
    target.count_stats = camera == NULL;
    pc_hw_emissive_frame();
    return render_draw_translucent(list, first, count, &target) >= 0;
}
void pc_hw_native_translucent(uint32_t list, int first, int count, int ox, int oy, const int* clip, pc_tex_window box,
    int mask)
{ PC_HW_METER(native_translucent);
    const unsigned window = pc_tex_window_word(box);
    if (!pc_hw_active || !translucent_surfaces(list, clip))
        return;
    int drawn = 0;
    for (int i = 0; i < drawn_list_count && !drawn; i++)
        drawn = drawn_lists[i] == list;
    if (!drawn && render_list_objects(list) == 3) {
        /* An effects list (drop shadows, particles): no list marker; its
         * first translucent marker drawn in this ordering table covers its
         * packets, and its additive polygons glow. */
        if (drawn_list_count < MAX_DRAWN_LISTS)
            drawn_lists[drawn_list_count++] = list;
        static int effects_context;
        render_list_translucent_triangles(list, collect_emissive, &effects_context);
        drawn = 1;
    }
    if (!drawn)
        return; /* its list did not draw: the packets do */
    typeof(pending_translucent)* t = &pending_translucent;
    if (has_pending_translucent && t->list == list && t->first + t->count == first && t->ox == ox && t->oy == oy
        && !memcmp(t->clip, clip, sizeof t->clip) && t->frame == primitive_frame && t->window == window && t->mask == mask) {
        photo_place_translucent(list, first, count);
        t->count += count;
        return;
    }
    flush();
    t->placement_first = photo_place_translucent(list, first, count);
    t->list = list, t->first = first, t->count = count;
    memcpy(t->clip, clip, sizeof t->clip);
    t->ox = ox, t->oy = oy, t->window = window, t->mask = mask;
    t->frame = primitive_frame;
    has_pending_translucent = 1;
}

/* ---- keeping native VRAM current ----
 *
 * The renderer's VRAM lacks what the target drew. Every drawing area is
 * remembered (the drawn areas); a draw that samples one takes own copies of
 * it (own_apply), and the game's frame reads, screenshots and checkpoints are
 * captures of exactly the rectangle they name (pc_hw_capture_target). */
/* Why each is stale: STALE_MISSING, native VRAM lacks what native draws
 * drew; STALE_PLACED, widescreen placed what is drawn there differently
 * (2D compressed or spread over the view, Hor+ 3D). StoreImage reads back
 * only the first: the CPU then reads 4:3 2D as the game drew it, so what it
 * loads back after changing it (the title's copyright fading in over its
 * background, its menu over its background) matches the 2D drawn by the
 * game, compressed. */
static GLuint sync_fbo, sample_texture;
static void mark_stale(const int* clip) { mark_stale_kind(clip, STALE_MISSING); }
static void mark_stale_kind(const int* clip, int kind) { pc_stale_mark(&cstale, clip, kind); }
/* The colour of `fbo` (the live target, or the replay's) over the native
 * rectangle (x0, y0)-(x1, y1), exclusive, scaled down to native pixels
 * (nearest, as GL's blit) into `pixels` (RGBA8 rows of x1 - x0). Past the target's corner (Vulkan) the pixels are not the target's: the
 * callers take the texture memory's there. 0: nothing read. */
static int read_native_pixels_gl(GLuint fbo, int x0, int y0, int x1, int y1, unsigned char* pixels);
static int read_native_pixels(GLuint fbo, int x0, int y0, int x1, int y1, unsigned char* pixels)
{
    uint64_t cost = pc_cost_begin();
    pc_cost_count(PC_COUNT_READBACKS, 1);
    const int read = read_native_pixels_gl(fbo, x0, y0, x1, y1, pixels);
    pc_cost_end(PC_COST_READBACK, cost);
    return read;
}
static int read_native_pixels_gl(GLuint fbo, int x0, int y0, int x1, int y1, unsigned char* pixels)
{
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        return pc_vk_hw_sync_read(fbo == replay.fbo, x0, y0, x1, y1, pixels);
#endif
    if (!sync_fbo) {
        gl_GenTextures(1, &sample_texture);
        gl_BindTexture(GL_TEXTURE_2D, sample_texture);
        gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        gl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1024, 512, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        gl_GenFramebuffers(1, &sync_fbo);
        gl_BindFramebuffer(GL_FRAMEBUFFER, sync_fbo);
        gl_FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sample_texture, 0);
    }
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    gl_ReadBuffer(GL_COLOR_ATTACHMENT0);
    gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, sync_fbo);
    gl_BlitFramebuffer(x0 * pc_hw_scale_x, y0 * pc_hw_scale, x1 * pc_hw_scale_x, y1 * pc_hw_scale, x0, y0, x1, y1, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, sync_fbo);
    gl_PixelStorei(GL_PACK_ALIGNMENT, 1);
    gl_ReadPixels(x0, y0, x1 - x0, y1 - y0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    return 1;
}
/* RGBA8 rows (read_native_pixels) into 1024-wide 16-bit VRAM rows: 5 bits per
 * channel as the CPU rasterizer quantizes, the mask bit from alpha. */
static void pixels_to_vram(const unsigned char* pixels, int x0, int y0, int x1, int y1, uint16_t* vram)
{
    for (int row = 0; row < y1 - y0; row++) {
        const unsigned char* src = pixels + (size_t)row * (x1 - x0) * 4;
        uint16_t* dst = vram + (size_t)(y0 + row) * 1024 + x0;
        for (int col = 0; col < x1 - x0; col++, src += 4)
            dst[col] = (uint16_t)((src[0] >> 3) | ((src[1] >> 3) << 5) | ((src[2] >> 3) << 10)
                | (src[3] >= 128 ? 0x8000 : 0));
    }
}
/* The texels of `parts` (rectangles inside (x, y, w, h)) from `packed` (w x h) into the texture memory. */
static void texture_put_parts(int x, int y, int w, int h, const uint16_t* packed, int (*parts)[4], int n)
{
    if (n == 1 && parts[0][0] == x && parts[0][1] == y && parts[0][2] == w && parts[0][3] == h) {
        texture_put(x, y, w, h, packed);
        return;
    }
    for (int i = 0; i < n; i++) {
        const int* p = parts[i];
        uint16_t* rows = malloc((size_t)p[2] * (size_t)p[3] * sizeof *rows);
        if (!rows)
            return;
        for (int j = 0; j < p[3]; j++)
            memcpy(rows + (size_t)j * p[2], packed + (size_t)(p[1] - y + j) * w + (p[0] - x), (size_t)p[2] * sizeof *rows);
        texture_put(p[0], p[1], p[2], p[3], rows);
        free(rows);
    }
}
/* An own copy where no capture serves the draw (an indexed page over the frame whose palette is not ready, or OpenGL): the target's pixels
 * of the rectangle where frames are in use, read back into the renderer's VRAM (texture space is the texture memory's already). A frame
 * sample is a capture (own_apply). */
static int capture_into_renderer(int x0, int y0, int x1, int y1)
{
    if (!pc_hw_active || x1 <= x0 || y1 <= y0)
        return 1;
    int parts[SPACE_PARTS][4], n = live_parts(x0, y0, x1 - x0, y1 - y0, parts);
    if (!n)
        return 1;
    flush();
    overlay_bake_rect(x0, y0, x1, y1);
    if (ms_scope == target_fbo)
        ms_end_over(x0, y0, x1 - x0, y1 - y0);
    static unsigned char pixels[1024 * 512 * 4];
    if (!read_native_pixels(target_fbo, x0, y0, x1, y1, pixels))
        return 0;
    int w = x1 - x0, h = y1 - y0;
    uint16_t* packed = malloc((size_t)w * (size_t)h * sizeof *packed);
    if (!packed)
        return 0;
    const unsigned char* src = pixels;
    for (int i = 0; i < w * h; i++, src += 4)
        packed[i] = (uint16_t)((src[0] >> 3) | ((src[1] >> 3) << 5) | ((src[2] >> 3) << 10) | (src[3] >= 128 ? 0x8000 : 0));
    texture_put_parts(x0, y0, w, h, packed, parts, n); /* (one read of the whole extent, as a capture: pc_hw_capture_target) */
    free(packed);
    return 1;
}
/* A capture: the target's picture of the rectangle (x, y, w, h) as it is, read in one blit of exactly that extent. The extent is the
 * request's, never a stale rectangle's: the driver's nearest blit places its samples by the extent it is given (measured with a probe:
 * the same pixels read as 64 x 224 and as 320 x 224 differ in 1,903 channel values), so a read whose extent followed the stale areas
 * gave a picture that depended on how the frame happened to be drawn. The pixels go to the reply and, for a game frame read, also to the texture provider. */
void pc_hw_capture_target(int x, int y, int w, int h, pc_target_capture mode, pc_rq_readback* reply)
{ PC_HW_METER(capture_read);
    if (!pc_hw_active || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > 1024 || y + h > 512 || !reply)
        return;
    int x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    flush();
    /* (no overlay_bake_rect: the held text overlay is drawn over the picture at presentation, and baking it into the target would change what
     * is shown from here on; the capture is the game's own pixels, as the reference's mirror was) */
    if (ms_scope == target_fbo)
        ms_end_over(x0, y0, x1 - x0, y1 - y0);
    static unsigned char pixels[1024 * 512 * 4];
    if (!read_native_pixels(target_fbo, x0, y0, x1, y1, pixels))
        return;
    uint16_t* packed = reply->count < 8 ? malloc((size_t)w * (size_t)h * sizeof *packed) : NULL;
    if (!packed)
        return;
    const unsigned char* src = pixels;
    for (int i = 0; i < w * h; i++, src += 4)
        packed[i] = (uint16_t)((src[0] >> 3) | ((src[1] >> 3) << 5) | ((src[2] >> 3) << 10) | (src[3] >= 128 ? 0x8000 : 0));
    {
        int parts[SPACE_PARTS][4]; /* (texture space: the texture memory's picture, not the target's unused texels) */
        for (int i = 0, n = space_parts(&hw_frames, 0, x0, y0, w, h, parts, SPACE_PARTS); i < n; i++)
            for (int j = 0; j < parts[i][3]; j++)
                pc_tex_read(renderer_view(), parts[i][0], parts[i][1] + j, parts[i][2], 1,
                    packed + (size_t)(parts[i][1] - y0 + j) * w + (parts[i][0] - x0));
    }
    int k = reply->count++;
    reply->rect[k].x = x0, reply->rect[k].y = y0, reply->rect[k].w = w, reply->rect[k].h = h;
    reply->rect[k].pixels = packed;
    if (mode == PC_CAPTURE_DISPLAY)
        return; /* a view: the picture is the reply's alone, nothing in the renderer changes */
    texture_put(x0, y0, w, h, packed);
}
/* Whether what the CPU rasterizer draws inside drawing area `clip` lands
 * where native VRAM is stale anyway: in a drawing area a native draw of
 * this ordering table left missing (read back from the target before
 * anything reads it there; cstale.ot). */
/* boot_runtime.c: the ordering table being drawn holds native draws (they
 * leave its drawing area stale, mark_stale) and starts in drawing area
 * `clip`. The target's picture is what native VRAM lacks there from the
 * table's start: the CPU rasterizer leaves out the 2D drawn there before
 * the native draws too (the backdrop: the whole screen each frame). */
void pc_hw_ot_native_area(const int* clip)
{ PC_HW_METER(ot_native_area);
    if (pc_hw_active && cstale.in_ot)
        mark_stale(clip);
}
/* The stale parts of rectangle (x, y, w, h) become own copies. */
static void own_add(int x, int y, int w, int h)
{
    for (int list = 0; list < 2; list++) {
        int box[4];
        if (!pc_stale_bbox_rows(&cstale, list, x, y, w, h, box))
            continue;
        int x0 = x > box[0] ? x : box[0], y0 = y > box[1] ? y : box[1];
        int x1 = x + w < box[2] ? x + w : box[2], y1 = y + h < box[3] ? y + h : box[3];
        if (x1 <= x0 || y1 <= y0)
            continue;
        if (own_count == 4) { /* (more than the texels and the CLUT met: one box) */
            int* b = own_rects[3];
            int a0 = b[0] < x0 ? b[0] : x0, a1 = b[1] < y0 ? b[1] : y0;
            int c0 = b[0] + b[2] > x1 ? b[0] + b[2] : x1, c1 = b[1] + b[3] > y1 ? b[1] + b[3] : y1;
            b[0] = a0, b[1] = a1, b[2] = c0 - a0, b[3] = c1 - a1;
            continue;
        }
        int* b = own_rects[own_count++];
        b[0] = x0, b[1] = y0, b[2] = x1 - x0, b[3] = y1 - y0;
    }
}
/* At the primitive's first triangle: its own copies, from the target as
 * drawn so far (or, where the GPU cannot, read back as before). */
static void own_apply(void)
{
    flush();
    capture_taken = 0;
    /* The held text the reads below need in the picture (the copied rows hold the text drawn into them) is drawn into the target for them and
     * taken out again (Vulkan: pc_vk_hw_scratch), so the picture shown keeps its text live, at the window's resolution; elsewhere it is baked. */
    int scratch = 0, u[4] = { 1 << 20, 1 << 20, -(1 << 20), -(1 << 20) };
#ifdef ROOD_VULKAN
    if (pc_vk_on() && overlay_count) {
        for (int i = 0; i < own_count; i++) {
            const int* r = own_rects[i];
            u[0] = r[0] < u[0] ? r[0] : u[0], u[1] = r[1] < u[1] ? r[1] : u[1];
            u[2] = r[0] + r[2] > u[2] ? r[0] + r[2] : u[2], u[3] = r[1] + r[3] > u[3] ? r[1] + r[3] : u[3];
        }
        if (own_want_valid) {
            u[0] = own_want[0] < u[0] ? own_want[0] : u[0], u[1] = own_want[1] < u[1] ? own_want[1] : u[1];
            u[2] = own_want[2] > u[2] ? own_want[2] : u[2], u[3] = own_want[3] > u[3] ? own_want[3] : u[3];
        }
        if (u[2] > u[0] && overlay_cells_hit(u[0], u[1], u[2], u[3])) {
            if (ms_scope == target_fbo)
                ms_end_over(u[0], u[1], u[2] - u[0], u[3] - u[1]);
            pc_vk_hw_scratch(0, u[0], u[1], u[2], u[3]);
            scratch = 1;
            if (!overlay_draw_for_read(u[0], u[1], u[2], u[3]))
                scratch = 0;
        }
    }
#endif
    /* A frame sample (15-bit texels of a frame) is sampled from the render-target capture of that frame: the target over the texels the
     * primitive samples, at its own resolution (the held text drawn in, the multisampled scope resolved). The shader reads nothing else for
     * it, so the read-backs of its rows into the sampled VRAM below are left out when the capture is taken. */
#ifdef ROOD_VULKAN
    if (own_want_valid && pc_vk_on() && (((own_tpage >> 7) & 3) == 2 || tex_palette_ready(own_tpage, own_clut, own_window))) {
        const int* w = own_want;
        if (ms_scope == target_fbo && ms_touches(w[0], w[1], w[2] - w[0], w[3] - w[1])) {
            /* The copy reads resolved pixels, but subsequent draws still
             * need the target's individual samples. Resolve just the part
             * the copy reads and keep the multisample scope open. */
            int intersection[4] = { w[0] > ms_rect[0] ? w[0] : ms_rect[0],
                w[1] > ms_rect[1] ? w[1] : ms_rect[1], w[2] < ms_rect[2] ? w[2] : ms_rect[2],
                w[3] < ms_rect[3] ? w[3] : ms_rect[3] };
            int scaled[4];
            ms_scaled(intersection, scaled);
            pc_vk_hw_ms_resolve(ms_scope, scaled[0], scaled[1], scaled[2], scaled[3]);
        }
        capture_taken = pc_vk_hw_capture(0, w[0], w[1], w[2], w[3]);
        if (capture_taken)
            record_image_colour(IMAGE_CAPTURE, w[0], w[1], w[0], w[1], w[2] - w[0], w[3] - w[1], primitive_order);
        capture_tpage = own_tpage, capture_clut = own_clut;
    }
#endif
    for (int i = 0; i < own_count && !capture_taken; i++) {
        const int* r = own_rects[i];
        if (!scratch && !pc_vk_on())
            overlay_bake_rect(r[0], r[1], r[0] + r[2], r[1] + r[3]);
        if (ms_scope == target_fbo)
            ms_end_over(r[0], r[1], r[2], r[3]);
        capture_into_renderer(r[0], r[1], r[0] + r[2], r[1] + r[3]);
    }
    own_count = 0;
#ifdef ROOD_VULKAN
    if (scratch)
        pc_vk_hw_scratch(1, u[0], u[1], u[2], u[3]); /* the picture shown: its text live again */
#endif
}
/* A primitive drawing in drawing area `clip` (x, y, w, h) is about to
 * sample texels [u0, u1] x [v0, v1] of texture page `tpage` through texture
 * window `window` (and CLUT `clut`). Where they are stale (the target drew
 * there, native VRAM lacks it) they are read back into native VRAM, so the
 * CPU rasterizer and the GPU sample what the window shows. When what the
 * CPU rasterizer draws lands in stale VRAM too (a menu or sphere sampling
 * rows of the picture it draws over), only the GPU needs them: they are
 * copied on the GPU (own copies) and nothing waits for the GPU's frame. */
static int sync_debug = -1;
void pc_hw_sample_texture(unsigned tpage, unsigned clut, pc_tex_window window_box, int u0, int v0, int u1, int v1, const int* clip)
{ PC_HW_METER(sample_texture);
    const unsigned window = pc_tex_window_word(window_box);
    own_fold();
    own_count = 0, own_want_valid = 0;
    if (!pc_stale_any(&cstale))
        return;
    int depth = (tpage >> 7) & 3;
    if (PC_TEX_WINDOW_WORD_ON(window) || u0 < 0 || v0 < 0 || u1 > 255 || v1 > 255 || u1 < u0 || v1 < v0)
        u0 = v0 = 0, u1 = v1 = 255; /* windowed or wrapping: the whole page */
    int box[4] = { u0, v0, u1, v1 }, reach[2][4];
    pc_tex_sampling sampling = pc_tex_describe(NULL, tpage, clut, box);
    pc_tex_reach(&sampling, reach);
    int x0 = reach[0][0], x1 = reach[0][2], ty0 = reach[0][1];
    if (sync_debug < 0)
        sync_debug = getenv("ROOD_SYNC_DEBUG") != NULL;
    /* The sampled copy takes its texels on the GPU (own copies): a read-back per sampling draw stalled the renderer and baked the held
     * text. (own_apply reads back only where the GPU cannot copy.) */
    own_want[0] = x0, own_want[1] = ty0, own_want[2] = (x1 > 1023 ? 1023 : x1) + 1, own_want[3] = reach[0][3] + 1;
    own_want_valid = depth == 2;
    /* The frame the texels lie in (frames.h, the inverse of its one mapping): the capture is of that frame, at its own size and the target's
     * resolution, never past it into texture memory or another frame. */
    int place[4];
    const int wanted[4] = { own_want[0], own_want[1], own_want[2] - own_want[0], own_want[3] - own_want[1] };
    own_frame = pc_frames_holding_in(&hw_frames, wanted, primitive_frame, place); /* (the drawing area's frame first; else the one their corner is in, the capture clipped there) */
    if (own_frame < 0)
        own_frame = pc_frames_at_in(&hw_frames, own_want[0], own_want[1], place);
    if (own_frame >= 0) {
        own_want[2] = own_want[2] < place[0] + place[2] ? own_want[2] : place[0] + place[2];
        own_want[3] = own_want[3] < place[1] + place[3] ? own_want[3] : place[1] + place[3];
    } else
        own_want_valid = 0; /* (in texture space: the texture memory's, sampled as it is) */
    own_tpage = tpage, own_clut = clut, own_window = window;
    own_add(x0, ty0, (x1 > 1023 ? 1023 : x1) - x0 + 1, v1 - v0 + 1);
    if (depth < 2) {
        /* An indexed page that lies over the frame is sampled from the capture too (the indices are the target's bits; hw_frag.glsl), through a palette
         * resource, so the CLUT must not lie under the frame itself. */
        int texel_rects = own_count;
        own_add(reach[1][0], reach[1][1], reach[1][2] - reach[1][0] + 1, 1);
        own_want_valid = own_frame >= 0 && texel_rects > 0 && own_count == texel_rects;
    }
    own_active = own_count > 0;
    if (sync_debug && own_count)
        fprintf(stderr, "[sync] own copy: texture page %x clut %x uv %d,%d..%d,%d into %d,%d %dx%d\n", tpage, clut,
            u0, v0, u1, v1, clip[0], clip[1], clip[2], clip[3]);
}

/* ---- frame interpolation ----
 *
 * The game draws 30 frames a second on a 60 Hz display. Each frame's draw
 * stream is recorded as it is mirrored here (batches with their state, fills,
 * and per triangle its world-space position and surface). When a new frame B
 * is presented after frame A, a frame halfway between them is replayed into a
 * second target and shown first; B itself follows on the next vsync. The
 * camera is interpolated, so every 3D triangle moves smoothly; triangles of
 * moving things (characters) are matched to A's nearest triangle with the
 * same surface (code, texture page, CLUT, UVs) and interpolated in world
 * space. Frames that write the display some other way
 * (uploads, copies: movies, screen effects) are shown as they are. */
/* Always on for a player. Off is a test's reference (RPC graphics interpolate, ROOD_TEST_INTERPOLATE=0 from the start on). */
int pc_hw_interpolate = 1;
/* Images presented per vsync (1-8; ROOD_PRESENT_RATE, RPC graphics
 * present_rate): with more than one, boot_runtime.c presents again at even
 * fractions of the vsync (pc_present_phase), each an in-between at its own
 * time: groundwork for frame rates above 60 (the game still runs at its
 * own rate). */
int pc_present_rate = 1;
float pc_present_phase;
#define MAX_SCREEN_EFFECTS 8192
#define MAX_SCREEN_LINES 1024
typedef struct {
    float ends[4], boost, hair;
    short delta[4];
    uint8_t edge;
} recorded_screen_line;
typedef struct {
    float world[9];
    uint64_t order;
    uint32_t surface;  /* hash of code, tpage, clut and UVs */
    uint8_t has_world, keyed;
    uint16_t wire; /* a corner of a segment of the targeting sphere (draw_items.h): its entry in the recording's wire table + 1, 0 none */
    uint16_t screen_effect, screen_line;
    float screen_line_xscale;
} recorded_triangle;
/* A triangle of the sphere's wire (pc_hw_line): the segment, the line's ends as drawn and where each corner is (the end it hangs from, its offset). */
typedef struct {
    uint16_t segment; /* its entry in the recording's segment table + 1 */
    uint8_t end[3];
    float p[4], off[3];
} recorded_wire;
#define MAX_RECORDED_WIRE 4096
#define MAX_RECORDED_SEGMENTS 768
enum { RECORDED_UI = 4 };
typedef struct {
    /* 1: fill (rect, rgb in vertex fields); 2: native list (first = id,
     * count/blend = offset); 3: translucent entries (as 2, range in
     * range_first/range_count) */
    int fill; /* RECORDED_UI names a typed sample by order. */
    uint64_t order; /* a batch has one key per triangle */
    /* Where it draws, by frame (frames.h): `area` (the drawing area, a fill's rectangle: x, y, w, h), `drawn` and a native list's draw
     * offset (count, blend) are in `frame`'s units, `sampled` in `sampled_frame`'s (-1: the target's units: texture space, or across
     * frames), with the frames as they were when it was recorded (op_area, op_drawn, op_sampled, op_origin: where they lie). */
    int blend, area[4], first, count;
    unsigned window, mask;
    int range_first, range_count;
    /* Batches (fill 0): the native VRAM they sample (texels, CLUTs; x0, y0,
     * x1, y1 exclusive, empty when x1 <= x0), where they drew, and whether
     * any triangle is 3D (has a world position). */
    int16_t sampled[4], drawn[4];
    int8_t frame, sampled_frame;
    uint8_t has_world;
    pc_frames_state frames;
} recorded_op;
/* Where the op's drawing area (x, y, w, h), what it drew and what it samples (x0, y0, x1, y1 exclusive) and a native list's draw offset lie in the
 * target. */
static void op_area(const recorded_op* op, int out[4]) { frame_rect_in(&op->frames, op->frame, op->area, out); }
static void op_corners(const pc_frames_state* s, int frame, const int16_t* r, int out[4])
{
    const int local[4] = { r[0], r[1], r[2] - r[0], r[3] - r[1] };
    int at[4];
    frame_rect_in(s, frame, local, at);
    out[0] = at[0], out[1] = at[1], out[2] = at[0] + local[2], out[3] = at[1] + local[3];
}
static void op_drawn(const recorded_op* op, int out[4]) { op_corners(&op->frames, op->frame, op->drawn, out); }
static void op_sampled(const recorded_op* op, int out[4]) { op_corners(&op->frames, op->sampled_frame, op->sampled, out); }
static void op_origin(const recorded_op* op, int out[2])
{
    const int local[4] = { op->count, op->blend, 0, 0 };
    int at[4];
    frame_rect_in(&op->frames, op->frame, local, at);
    out[0] = at[0], out[1] = at[1];
}
/* An op's drawing area (x, y, w, h where it lies; a fill's rectangle) kept in `frame`, the frame the stream gave it (the drawing area's, a
 * fill's own), when that frame holds it whole, else where it lies (op->frame -1, op->area, op->frames); out: where that frame lies (0, 0
 * for none), which the op's other places drop. */
static void op_set_area(recorded_op* op, const int* clip, int frame, int place[2])
{
    int whole[4];
    op->frames = hw_frames;
    op->frame = (int8_t)(frame_whole(frame, clip, whole) ? frame : -1);
    place[0] = op->frame < 0 ? 0 : whole[0], place[1] = op->frame < 0 ? 0 : whole[1];
    op->area[0] = clip[0] - place[0], op->area[1] = clip[1] - place[1], op->area[2] = clip[2], op->area[3] = clip[3];
}
/* Content at a stream position. Uploads refer to native words, and the other
 * entries to subrectangles of the recording's scaled colour pages. */
typedef struct {
    uint64_t order;
    int op, rect[4];
    recorded_image_kind kind;
    union {
        struct { size_t first; int compressed; } upload;
        struct { int page, x, y; } colour;
    };
} recorded_image;
typedef struct {
    GLuint fbo, texture, normal, albedo, shade, depth;
#ifdef ROOD_VULKAN
    struct pc_vk_recorded_colour* vk;
#endif
    int height;
} recorded_colour_page;
typedef struct {
    recorded_image* images;
    size_t image_count, image_capacity;
    int image_incomplete;
    uint16_t* image_words;
    size_t image_word_count, image_word_capacity;
    recorded_colour_page* image_pages;
    size_t image_page_count, image_page_capacity;
    int image_x, image_y, image_row;
} recorded_image_store;
typedef struct { int slot; uint32_t version; } hud_cell_palette; /* a palette slot (+ 1) and its version (tex_palette_now) */
typedef struct {
    /* A frame's draws, in arrays that grow while it is filled and are fitted to the need measured over the frames before at each opening
     * (recording_room, fit_recording): no frame loses its draws (and its opening) to a fixed size. by_surface and slot_used have
     * triangle_capacity entries, slots (a hash: surface -> start of its run in by_surface + 1) slot_capacity, a power of two. */
    hw_vertex* vertices;
    recorded_triangle* triangles;
    recorded_op* ops;
    int (*write_rect)[5]; /* a frame's VRAM writes of 64 halfwords or more: x, y, w, h, ops the recording had drawn before it (finish_recording: a write onto what the frame drew makes it unusable) */
    int* groups; /* group_capacity entries of by_surface then as many of slot_used */
    int* by_surface; /* keyed triangles sorted by surface */
    int* slot_used; /* the slots set, in order (the next frame clears those, not the whole table) */
    uint32_t* slots;
    int vertex_capacity, triangle_capacity, op_capacity, write_capacity, group_capacity, slot_capacity;
    unsigned char* photo_effects;
    size_t photo_effect_bytes, photo_effect_capacity, photo_effect_open;
    int photo_effect_incomplete;
    recorded_image_store observed;
    photo_scene_placement* photo_placements;
    size_t photo_placement_count, photo_placement_capacity, photo_placement_open;
    int photo_placement_incomplete;
    int vertex_count, triangle_count, op_count, overflow, writes;
    int wire_count, segment_count;
    recorded_wire wire[MAX_RECORDED_WIRE];
    pc_hw_sphere_seg segments[MAX_RECORDED_SEGMENTS]; /* the sphere's segments of the frame (each once), recorded_wire.segment */
    uint16_t segment_of[1024]; /* by tag: its entry + 1 */
    float screen_delta[MAX_SCREEN_EFFECTS][6];
    int screen_effect_count, screen_line_count;
    recorded_screen_line screen_lines[MAX_SCREEN_LINES];
    int display[2]; /* where the display was (x, y) when the recording was closed */
    uint32_t seq; /* which recording it is (tex_frame: a layer or slot is kept while a recording from B on drew with it) */
    float r[3][3], t[3], h, ofx, ofy;
    int narrowing, valid;
    float palette[3]; /* palette_sum when it was recorded */
    int room_dim; /* the game advanced its room palette transform */
    float step_fade; /* a published step (PC_UI_SCREEN_FADE .step) the game subtracts from the picture it keeps this frame (0..1); the layer shows the fraction an image has passed, and the quads' own recording is left out */
    float fade, fade_rect[4]; /* a screen fade's amount (0..1; record_fade) and where it covers */
    uint64_t fade_order; /* the submission order of its last quad: text submitted before it is under the fade */
    int ui_count;
    pc_ui_record ui[PC_UI_RECORDS];
    int shape_count;
    pc_ui_shape shapes[PC_UI_SHAPES_MAX]; /* the shapes its pc_ui_shapes records index */
    struct { int slot; uint32_t version; } art_palette[PC_UI_RECORDS][PC_UI_ART_CELLS]; /* screen art's (tex_palette_now): the CLUTs its cells read when the frame drew them */
    hud_cell_palette hud_palette[PC_UI_RECORDS][PC_UI_HUD_CELLS]; /* a pinned pc_ui_hud's (hud.pin): the CLUTs its textured cells read when the record came */
    int menu_model; /* the modern menu's Ashley model view (pc_hw_frame_menu_model) */
    int prompts_family; /* the button prompts' family the frame was drawn with (0: the PS1 glyphs; a redraw adds no icons to such a frame) */
    int world; /* the frame drew 3D: a native list or a triangle with a world position (finish_recording; 2D, text and fades are none) */
    int slot_used_count, grouped;
} recording;
/* Three slots: the frame being recorded, the newest finished frame (B)
 * and the one before it (A). */
static recording recordings[3];
/* The recordings' need of each array (render_list_need.h, a frame being a list of one kind): the most the frames closed lately used. */
enum { NEED_VERTICES, NEED_TRIANGLES, NEED_OPS, NEED_WRITES, NEED_GROUPS, RECORDING_NEEDS };
static long long recording_need[RECORDING_NEEDS];
static int recording_unused[RECORDING_NEEDS];
static unsigned long long recording_array_events, recording_overflows, derived_openings; /* RPC render_stats (pc_hw_recording_counts) */
/* The array whose pointer is at `at` (of `*capacity` entries of `size` bytes) made `want` entries (0: freed), what it held kept as far as
 * both reach. 0: not made (the array as it was). */
static int resize_array(void* at, int* capacity, int want, size_t size)
{
    if (want == *capacity)
        return 1;
    void* array;
    memcpy(&array, at, sizeof array);
    if (!want) {
        free(array);
        array = NULL;
    } else {
        void* made = (size_t)want <= SIZE_MAX / size ? realloc(array, (size_t)want * size) : NULL;
        if (!made)
            return 0;
        array = made;
    }
    memcpy(at, &array, sizeof array);
    *capacity = want;
    ++recording_array_events;
    return 1;
}
/* Room in `rec` for `vertices` more vertices and `triangles` more triangles: its arrays grown (render_list_need.h list_grow_capacity) as
 * far as needed. 0 (the frame marked as overflowed) when one cannot grow: only when memory runs out. */
static int recording_room(recording* rec, int vertices, int triangles)
{
    const int v = rec->vertex_count + vertices, t = rec->triangle_count + triangles;
    if ((v > rec->vertex_capacity
            && !resize_array(&rec->vertices, &rec->vertex_capacity, list_grow_capacity(rec->vertex_capacity, v), sizeof *rec->vertices))
        || (t > rec->triangle_capacity
            && !resize_array(&rec->triangles, &rec->triangle_capacity, list_grow_capacity(rec->triangle_capacity, t),
                sizeof *rec->triangles))) {
        rec->overflow = 1;
        return 0;
    }
    return 1;
}
/* The surface groups' arrays of `rec` made `want` entries (`slots` a power of two at least twice that): what they held is not kept (each
 * frame groups its own). 0: not made (the frame cannot be matched). */
static int resize_groups(recording* rec, int want)
{
    if (!resize_array(&rec->groups, &rec->group_capacity, want, 2 * sizeof *rec->groups))
        return 0;
    rec->by_surface = rec->groups, rec->slot_used = rec->groups ? rec->groups + rec->group_capacity : NULL;
    int slots = 16;
    while (slots < 2 * want)
        slots *= 2;
    if (slots != rec->slot_capacity) {
        free(rec->slots);
        rec->slots = calloc((size_t)slots, sizeof *rec->slots);
        rec->slot_capacity = rec->slots ? slots : 0;
        ++recording_array_events;
    }
    return rec->slots != NULL;
}
/* `rec`'s arrays fitted to what the frames closed lately needed (render_list_need.h list_fit_capacity), as it opens. Its surface groups
 * are let go first (they were the frame it held). */
static void fit_recording(recording* rec)
{
    for (int k = 0; k < rec->slot_used_count; k++)
        rec->slots[rec->slot_used[k]] = 0;
    rec->slot_used_count = rec->grouped = 0;
#define FIT(array, capacity, need) \
    resize_array(&rec->array, &rec->capacity, list_fit_capacity(rec->capacity, list_need_entries(recording_need[need])), sizeof *rec->array)
    FIT(vertices, vertex_capacity, NEED_VERTICES);
    FIT(triangles, triangle_capacity, NEED_TRIANGLES);
    FIT(ops, op_capacity, NEED_OPS);
    FIT(write_rect, write_capacity, NEED_WRITES);
#undef FIT
    const int groups = list_fit_capacity(rec->group_capacity, list_need_entries(recording_need[NEED_GROUPS]));
    if (groups != rec->group_capacity)
        resize_groups(rec, groups);
}
/* RPC render_stats: the bytes the recordings' arrays hold, their allocations, reallocations and frees since start (none a frame in
 * steady play), the frames closed that lost draws (overflowed: only when memory ran out), and the frames drawn again from the frame
 * before's opening (recording_derived_opening). */
void pc_hw_recording_counts(long long* bytes, unsigned long long* events, unsigned long long* overflows, unsigned long long* derived)
{
    long long held = 0;
    for (int i = 0; i < 3; i++) {
        const recording* rec = &recordings[i];
        held += (long long)rec->vertex_capacity * (long long)sizeof *rec->vertices
            + (long long)rec->triangle_capacity * (long long)sizeof *rec->triangles
            + (long long)rec->op_capacity * (long long)sizeof *rec->ops + (long long)rec->write_capacity * (long long)sizeof *rec->write_rect
            + (long long)rec->group_capacity * 2 * (long long)sizeof *rec->groups + (long long)rec->slot_capacity * (long long)sizeof *rec->slots;
    }
    *bytes = held, *events = recording_array_events, *overflows = recording_overflows, *derived = derived_openings;
}
/* A closed frame's use of each array, into the needs. */
static void recording_used(const recording* rec, int grouped)
{
    const int used[RECORDING_NEEDS] = { rec->vertex_count, rec->triangle_count, rec->op_count, rec->writes, grouped };
    for (int i = 0; i < RECORDING_NEEDS; i++)
        list_need_update(&recording_need[i], &recording_unused[i], used[i]);
}
static int recording_index, newest = 1, previous = 2;
static uint32_t recording_serial;
static unsigned arrival[3]; /* vsync each finished frame was presented at */
/* RPC graphics arrivals: the vsyncs the two newest game frames arrived at (tests: where a burst's first image falls in its frame). */
void pc_hw_arrivals_now(unsigned* out)
{ PC_HW_METER(arrivals);
    out[0] = arrival[previous], out[1] = arrival[newest];
}
static int display_rect[4]; /* the display area (pc_hw_set_display) */
static int shown_rect[4];   /* the area presented: the display area, or B's area for its replay */
/* Widescreen: a picture the game loads straight into a frame buffer (the
 * title screen's background, loaded before the title's display is set;
 * PC_UPLOAD_SCREEN_PICTURE) is copied 1:1 and would spread over the 16:9 view.
 * At the first present that shows it, the display area is drawn again from
 * native VRAM compressed about its centre like other 2D (the 2D the game
 * drew over it since is compressed there too), the sides black, so it keeps
 * its proportions. */
static int picture_rect[4], picture_pending;
/* The targets were rebuilt (widescreen_picture_again): the picture is compressed again at the next display the game sets, if it still shows it. */
static int picture_redo;
/* Draw native VRAM rectangle (x, y, w, h) into the target compressed about
 * the centre of screen area `screen` (as 2D; 15-bit texture pages are 256
 * texels square from multiples of 64; black texels stay transparent). */
static void draw_compressed_rect(int x, int y, int w, int h, const int* screen)
{
    int anchor = primitive_anchor;
    primitive_anchor = PC_VIEW_CENTER;
    for (int ty = y; ty < y + h;) {
        int py = ty & ~255, rows = (py + 256 < y + h ? py + 256 : y + h) - ty;
        for (int tx = x; tx < x + w;) {
            int px = tx & ~63, cols = x + w - tx;
            cols = cols > 256 - (tx - px) ? 256 - (tx - px) : cols;
            unsigned tpage = (unsigned)(px >> 6) | (unsigned)((py >> 8) << 4) | (2u << 7);
            pc_hw_set_2d(1);
            pc_hw_rect(tx, ty, cols, rows, tx - px, ty - py, 0x808080, 0x65, tpage, 0, pc_tex_window_none(), screen, 0, 0);
            tx += cols;
        }
        ty += rows;
    }
    pc_hw_set_2d(0);
    primitive_anchor = anchor;
    flush();
}
static int screen_upload_compressed(int x, int y, int w, int h, pc_upload_role role)
{
    const int* d = display_rect;
    return role == PC_UPLOAD_SCREEN_IMAGE && hw_n && layout_enabled() && x >= d[0] && y >= d[1]
        && x + w <= d[0] + d[2] && y + h <= d[1] + d[3];
}
static int widescreen_screen_upload(int x, int y, int w, int h, pc_upload_role role)
{
    const int compressed = screen_upload_compressed(x, y, w, h, role);
    if (role == PC_UPLOAD_SCREEN_PICTURE) {
        picture_rect[0] = x, picture_rect[1] = y, picture_rect[2] = w, picture_rect[3] = h;
        picture_pending = hw_n && layout_enabled();
        return 0; /* (1:1 until it is shown) */
    }
    const int* d = display_rect;
    if (!compressed)
        return 0;
    static int logged;
    if (getenv("ROOD_WIDESCREEN_DEBUG") && logged++ < 40)
        fprintf(stderr, "[widescreen] image loaded into the screen %d,%d %dx%d: drawn compressed\n", x, y, w, h);
    int rect[4] = { x, y, w, h };
    mark_stale_kind(rect, STALE_PLACED);
    draw_compressed_rect(x, y, w, h, d);
    return 1;
}
static void widescreen_picture(const int* d)
{
    const int* p = picture_rect;
    /* Widescreen switched while the picture shows: drawn again (from native
     * VRAM: the picture and the 2D the game drew over it) 1:1 or compressed. */
    static int compressed;
    int wanted = hw_n && layout_enabled();
    if (d[2] <= 0 || d[3] <= 0 || p[2] <= 0)
        return;
    if (p[0] > d[0] || p[0] + p[2] < d[0] + d[2] || p[1] > d[1] + d[3] / 4 || p[1] + p[3] < d[1] + d[3] * 3 / 4) {
        if (!picture_pending)
            picture_rect[2] = 0, picture_redo = 0; /* shown and left: forgotten */
        return; /* not shown (yet) */
    }
    if (!picture_pending && !picture_redo && wanted == compressed)
        return;
    picture_pending = picture_redo = 0;
    compressed = wanted;
    if (!wanted) {
        flush();
        pc_hw_upload(d[0], d[1], d[2], d[3], NULL, PC_UPLOAD_TEXTURE, 0); /* (the picture compressing off: the renderer's VRAM again: a resync path) */
        return;
    }
    int y0 = p[1] > d[1] ? p[1] : d[1], y1 = p[1] + p[3] < d[1] + d[3] ? p[1] + p[3] : d[1] + d[3];
    static int logged;
    if (getenv("ROOD_WIDESCREEN_DEBUG") && logged++ < 20)
        fprintf(stderr, "[widescreen] picture loaded into the display %d,%d %dx%d: drawn compressed\n", p[0], p[1],
            p[2], p[3]);
    flush();
    record_fill(d[0], y0, d[2], y1 - y0, 0, 0, 0, own_fill_frame(d[0], y0, d[2], y1 - y0), 0);
    fill_target(target_fbo, d[0], y0, d[2], y1 - y0, 0, 0, 0);
    int clip[4] = { d[0], y0, d[2], y1 - y0 };
    draw_compressed_rect(d[0], y0, d[2], y1 - y0, clip);
}
/* The targets were rebuilt from native VRAM (a new internal resolution): the picture shown is the game's 1:1 one again, spread over the view.
 * It is compressed again, as it was when it was first shown, at the next display the game sets (pc_hw_set_display) and only if that display
 * still shows it. Not here: the change comes as the game leaves the title for its Load screen, before the new display is set, and the title's
 * display area by then holds the Load screen's texture pages and palettes, which a redraw squeezed into themselves (stray texels at the
 * screen's sides, a red box under the hand). A display that no longer shows the picture forgets it. */
static void widescreen_picture_again(void)
{
    if (picture_rect[2] > 0)
        picture_redo = 1;
}
static int presenting_replay;
static unsigned vector_image, vector_image_whole; /* presented images (hw_target): the one being drawn, the one before (note_vector_bubble) */
static float present_blend = 1.0f; /* the replay's t while presenting_replay */
/* The next triangles come from this GPU packet (boot_polygons.inc). */
void pc_hw_set_packet(const void* packet)
{ PC_HW_METER(set_packet);
    current_packet = (uintptr_t)packet;
    poly_effect = cur_attr.effect;
}
static recording* recording_now(void) { return &recordings[recording_index]; }
/* The recording in progress (its seq; RPC uv_effects "drawn": the frame a draw belongs to). */
unsigned pc_hw_recording_seq(void) { return recording_now()->seq; }

static void reset_recorded_images(recorded_image_store* store)
{
    store->image_count = store->image_word_count = store->image_page_count = 0;
    store->image_x = store->image_y = store->image_row = store->image_incomplete = 0;
}

static void release_recorded_images(recorded_image_store* store)
{
    for (size_t i = 0; i < store->image_page_capacity; ++i) {
        recorded_colour_page* page = &store->image_pages[i];
#ifdef ROOD_VULKAN
        pc_vk_hw_drop_recorded_colour(page->vk);
#endif
        if (page->fbo)
            gl_DeleteFramebuffers(1, &page->fbo);
        if (page->texture) {
            const GLuint textures[] = { page->texture, page->normal, page->albedo, page->shade, page->depth };
            gl_DeleteTextures(5, textures);
        }
    }
    free(store->images);
    free(store->image_words);
    free(store->image_pages);
    *store = (recorded_image_store){ 0 };
}

#ifdef ROOD_VULKAN
/* A resolution change (apply_scale): every recording's pages scaled to the new one (pc_vk_hw_rescale_recorded_colour). 0: one could
 * not be made. */
static int rescale_recorded_images(void)
{
    for (int i = 0; i < 3; ++i) {
        const recorded_image_store* store = &recordings[i].observed;
        for (size_t p = 0; p < store->image_page_count; ++p)
            if (!pc_vk_hw_rescale_recorded_colour(store->image_pages[p].vk))
                return 0;
    }
    return 1;
}
/* The draws that sample the 2D atlas: each names the atlas texel at its uv_min (remap_ui_marking, pc_ui_upscale_used), or its atlas origin
 * moves with its image (pc_ui_upscale_moved). */
static int remap_ui_marking;
static void remap_ui_vertices(hw_vertex* v, int count)
{
    for (int i = 0; i < count; i++) {
        int16_t d[2];
        if (!(v[i].flags & FLAG_UI))
            continue;
        const int x = v[i].uv_min[0] + v[i].ui[0], y = v[i].uv_min[1] + v[i].ui[1];
        if (remap_ui_marking)
            pc_ui_upscale_used(x, y);
        else if (pc_ui_upscale_moved(x, y, d))
            v[i].ui[0] = (int16_t)(v[i].ui[0] + d[0]), v[i].ui[1] = (int16_t)(v[i].ui[1] + d[1]);
    }
}
static void remap_ui_recording(recording* rec)
{
    for (int o = 0; o < rec->op_count; o++)
        if (rec->ops[o].fill == 0 && rec->vertices)
            remap_ui_vertices(rec->vertices + rec->ops[o].first, rec->ops[o].count);
}
static void remap_ui_text(overlay_triangle* t, int count)
{
    for (int i = 0; t && i < count; i++)
        remap_ui_vertices(t[i].v, 3);
}
static void remap_ui_photo(void);
/* A resolution change that moves the 2D atlas's factor (apply_scale): the atlas made again at the new one with every image it holds
 * that one of them samples (pc_ui_upscale_refactor), and what samples it moved with them: the frames' recorded 2D draws, the text held
 * over them (and kept for a paused game), a held photo's. Else (0) the frames sample an atlas whose images are gone: nothing changed, they are let go. */
static void remap_ui_all(int marking)
{
    remap_ui_marking = marking;
    for (int i = 0; i < 3; i++)
        remap_ui_recording(&recordings[i]);
    remap_ui_text(overlay, overlay_count);
    remap_ui_text(paused_text, paused_text_count);
    remap_ui_photo();
    remap_ui_marking = 0;
}
/* restart_atlas: the atlas texels the draws held past it sample named (pc_ui_upscale_keep_begin); 0 when they cannot be. The frames'
 * recordings are not: they are cut there. */
static int mark_held_ui(void)
{
    if (!pc_ui_upscale_keep_begin())
        return 0;
    remap_ui_marking = 1;
    remap_ui_text(overlay, overlay_count);
    remap_ui_text(paused_text, paused_text_count);
    remap_ui_photo();
    remap_ui_marking = 0;
    return 1;
}
static int refactor_atlas(int scale)
{
    if (!pc_ui_upscale_refactor_begin(scale))
        return 0;
    remap_ui_all(1);
    if (!pc_ui_upscale_refactor(renderer_view(), scale))
        return 0;
    remap_ui_all(0);
    pc_ui_upscale_refactor_end();
    return 1;
}
#endif
static void drop_recorded_images(void)
{
    for (int i = 0; i < 3; ++i)
        release_recorded_images(&recordings[i].observed);
}

static recorded_image* record_image_slot(recorded_image_store* store)
{
    if (store->image_incomplete)
        return NULL;
    if (store->image_count == store->image_capacity) {
        const size_t cap = store->image_capacity ? 2 * store->image_capacity : 64;
        recorded_image* entries = cap <= SIZE_MAX / sizeof *entries ? realloc(store->images, cap * sizeof *entries) : NULL;
        if (!entries) {
            store->image_incomplete = 1;
            return NULL;
        }
        store->images = entries;
        store->image_capacity = cap;
    }
    return &store->images[store->image_count];
}

static void record_image_upload(int x, int y, int w, int h, const uint16_t* pixels, int compressed, uint64_t order)
{
    recording* rec = recording_now();
    recorded_image_store* store = &rec->observed;
    recorded_image* entry = record_image_slot(store);
    if (!entry)
        return;
    if (w > 1024 || h > 512) {
        store->image_incomplete = 1;
        return;
    }
    const size_t first = store->image_word_count;
    const size_t end = first + (size_t)w * h;
    if (end > SIZE_MAX / sizeof *store->image_words / 2) {
        store->image_incomplete = 1;
        return;
    }
    if (end > store->image_word_capacity) {
        const size_t doubled = 2 * store->image_word_capacity;
        const size_t cap = end > doubled ? end : doubled;
        uint16_t* words = realloc(store->image_words, cap * sizeof *words);
        if (!words) {
            store->image_incomplete = 1;
            return;
        }
        store->image_words = words;
        store->image_word_capacity = cap;
    }
    if (pixels)
        memcpy(store->image_words + first, pixels, (end - first) * sizeof *pixels);
    else
        pc_tex_read(renderer_view(), x, y, w, h, store->image_words + first);
    *entry = (recorded_image){ .kind = IMAGE_UPLOAD, .order = order, .op = rec->op_count,
        .rect = { x, y, w, h }, .upload = { first, compressed } };
    store->image_word_count = end;
    ++store->image_count;
}

static recorded_colour_page* next_recorded_colour_page(recorded_image_store* store, int height)
{
    const size_t index = store->image_page_count;
    if (index == store->image_page_capacity) {
        const size_t cap = index ? 2 * index : 1;
        recorded_colour_page* pages = realloc(store->image_pages, cap * sizeof *pages);
        if (!pages)
            return NULL;
        memset(pages + index, 0, (cap - index) * sizeof *pages);
        store->image_pages = pages;
        store->image_page_capacity = cap;
    }
    recorded_colour_page* page = &store->image_pages[index];
    if (page->height < height
#ifdef ROOD_VULKAN
        || (pc_vk_on() && !pc_vk_hw_recorded_colour_matches(page->vk))
#endif
    ) {
        /* A whole VRAM high: a page that began at 64 rows and doubled as the images grew (a spell's copies of the picture) freed and
         * made its images again, each time a stall of tens of milliseconds in the middle of the cast. */
        const int rows = 512;
        (void)height;
        const int s = pc_hw_scale_x, t = pc_hw_scale;
#ifdef ROOD_VULKAN
        if (pc_vk_on()) {
            struct pc_vk_recorded_colour* image = pc_vk_hw_make_recorded_colour(1024 * s, rows * t);
            if (!image)
                return NULL;
            pc_vk_hw_drop_recorded_colour(page->vk);
            page->vk = image;
        } else
#endif
        {
            GLuint texture;
            gl_GenTextures(1, &texture);
            if (!page->fbo)
                gl_GenFramebuffers(1, &page->fbo);
            gl_BindTexture(GL_TEXTURE_2D, texture);
            gl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1024 * s, rows * t, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            gl_BindFramebuffer(GL_FRAMEBUFFER, page->fbo);
            gl_FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
            const int ready = gl_CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
            gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
            if (page->texture)
                gl_DeleteTextures(1, &page->texture);
            page->texture = texture;
            if (!ready) {
                page->height = 0;
                return NULL;
            }
        }
        page->height = rows;
    }
    store->image_x = store->image_y = store->image_row = 0;
    ++store->image_page_count;
    return page;
}

static void record_image_colour(recorded_image_kind kind, int sx, int sy, int x, int y, int w, int h,
    uint64_t order)
{
    /* The transfer is queued between the draw that produced these pixels
     * and the next write, including the scratch restore after a text read. */
    w = w > 1024 - sx ? 1024 - sx : w;
    h = h > 512 - sy ? 512 - sy : h;
    if (sx < 0 || sy < 0 || w <= 0 || h <= 0)
        return;
    recording* rec = recording_now();
    recorded_image_store* store = &rec->observed;
    recorded_image* entry = record_image_slot(store);
    if (!entry)
        return;
    static int drop = -1; /* (ROOD_TEST_DROP_OPENING: every other frame's opening is not kept, as when its page cannot be made: tested) */
    static unsigned openings;
    if (drop < 0)
        drop = getenv("ROOD_TEST_DROP_OPENING") && getenv("ROOD_TEST_DROP_OPENING")[0] == '1';
    if (kind == IMAGE_OPENING && drop && (++openings & 1))
        return;
    if (store->image_x + w > 1024) {
        store->image_x = 0;
        store->image_y += store->image_row;
        store->image_row = 0;
    }
    recorded_colour_page* page = store->image_page_count ? &store->image_pages[store->image_page_count - 1] : NULL;
    if (!page || store->image_y + h > page->height
#ifdef ROOD_VULKAN
        || (pc_vk_on() && !pc_vk_hw_recorded_colour_matches(page->vk))
#endif
    )
        page = next_recorded_colour_page(store, h);
    /* (an opening that cannot be kept is the frame's alone to lose: its later images are kept, and it composes from the frame before it,
     * recording_derived_opening) */
    if (!page) {
        store->image_incomplete |= kind != IMAGE_OPENING;
        return;
    }
    const int px = store->image_x, py = store->image_y, s = pc_hw_scale_x, t = pc_hw_scale;
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        if (kind == IMAGE_OPENING) {
            if (!pc_vk_hw_keep_recorded_opening(page->vk, 0))
                return; /* (the opening alone lost, as above) */
        } else {
            pc_vk_hw_keep_recorded_colour(page->vk, sx * s, sy * t, px * s, py * t, w * s, h * t);
        }
    } else
#endif
    if (kind == IMAGE_OPENING) {
        gl_Disable(GL_SCISSOR_TEST);
        if (!page->depth) {
            make_depth(page->fbo, &page->depth);
            make_gbuffer(page->fbo, &page->normal, &page->albedo, &page->shade);
        }
        gl_BindFramebuffer(GL_FRAMEBUFFER, page->fbo);
        const int ready = gl_CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
        if (!ready)
            return; /* (the opening alone lost, as above) */
        copy_target_gl(target_fbo, page->fbo, 0, 0, 1024, 512);
    } else {
        gl_Disable(GL_SCISSOR_TEST);
        gl_BindFramebuffer(GL_READ_FRAMEBUFFER, target_fbo);
        gl_ReadBuffer(GL_COLOR_ATTACHMENT0);
        gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, page->fbo);
        gl_BlitFramebuffer(sx * s, sy * t, (sx + w) * s, (sy + h) * t,
            px * s, py * t, (px + w) * s, (py + h) * t, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    *entry = (recorded_image){ .kind = kind, .order = order, .op = rec->op_count,
        .rect = { x, y, w, h }, .colour = { (int)store->image_page_count - 1, px, py } };
    store->image_x += w;
    if (h > store->image_row)
        store->image_row = h;
    ++store->image_count;
}

/* Room for one more op in `rec`: its array grown when full. 0 (and the frame marked as overflowed) when it cannot grow. */
static int recording_op_room(recording* rec)
{
    if (rec->op_count < rec->op_capacity)
        return 1;
    if (!resize_array(&rec->ops, &rec->op_capacity, list_grow_capacity(rec->op_capacity, rec->op_count + 1), sizeof *rec->ops)) {
        rec->overflow = 1;
        return 0;
    }
    return 1;
}
/* The cells (64 x 16) any recorded op has drawn in since the renderer's VRAM was last put right (batches, fills, native lists): a replay (an interpolated frame)
 * draws each recorded op on the replay target in order and reads the frame back for an op that samples what an earlier op drew (op_feedback), so a
 * sampler of such a cell must not share an op with what it samples: the batch ends before it (the old own_flush, which kept this on the marks
 * nothing cleared). Measured with build_compare --interp 4: the interpolated fight differs in 19 of 120 frames without it, in 8 when the cells
 * are those of the frame being recorded, in none with all that were drawn. Only with interpolation on: without it no replay reads the recording, and the
 * extra batch breaks changed a held glyph's edge pixels in one Status/storage frame. */
static void rec_note(int x0, int y0, int x1, int y1)
{
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0, x1 = x1 > 1024 ? 1024 : x1, y1 = y1 > 512 ? 512 : y1;
    if (x1 <= x0 || y1 <= y0)
        return;
    for (int c = x0 >> 6; c <= (x1 - 1) >> 6; c++)
        for (int b = y0 >> 4; b <= (y1 - 1) >> 4; b++)
            rec_cells[c] |= 1u << b;
}
static int rec_drawn(int x0, int y0, int x1, int y1)
{
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0, x1 = x1 > 1024 ? 1024 : x1, y1 = y1 > 512 ? 512 : y1;
    if (x1 <= x0 || y1 <= y0)
        return 0;
    for (int c = x0 >> 6; c <= (x1 - 1) >> 6; c++)
        for (int b = y0 >> 4; b <= (y1 - 1) >> 4; b++)
            if (rec_cells[c] >> b & 1)
                return 1;
    return 0;
}
/* The frame being drawn has a screen fade of this amount: the largest in size; positive subtracts from the picture, negative adds to it (B + F). */
static void record_fade(float amount, const float rect[4])
{
    recording* rec = recording_now();
    if (rec->fade == 0)
        memcpy(rec->fade_rect, rect, sizeof rec->fade_rect);
    for (int k = 0; k < 2; k++) {
        rec->fade_rect[k] = fminf(rec->fade_rect[k], fmaxf(rect[k], 0.0f));
        rec->fade_rect[k + 2] = fmaxf(rec->fade_rect[k + 2], fminf(rect[k + 2], 1.0f));
    }
    rec->fade = fabsf(amount) > fabsf(rec->fade) ? amount : rec->fade;
    if (primitive_order > rec->fade_order)
        rec->fade_order = primitive_order;
}
static float present_fade, present_fade_rect[4]; /* the shown picture's (hw_target) */
static uint64_t present_fade_order;
static float fade_image; /* the fade of the image being presented where it is not present_fade (the RPC and the header read present_fade: the game frame's) */
static int fade_image_on;
/* The level presented is the older frame's held across a change of sign (a black that turns to white: screen_fade.h): it covers the whole
 * frame, its UI and held text too, as the older frame's black did; the newer frame's place for its fade does not apply to that level. */
static int fade_held;
static float image_fade_time = -1.0f; /* where the image being presented lies between the game frames (screen_fade.h), for the published fade layer (PC_UI_SCREEN_FADE); -1: at the frame */
/* The modern menu's Ashley model view (ui/ashley_bridge.c): the frame just
 * drawn (its ordering table) is the menu's model alone over a flat 2D tile,
 * the world frozen and not drawn. Tagged per frame, so what a present shows
 * decides: the post stack runs neutral on it (post_profile.cpp) and the
 * presenters put the held picture of the world behind the model (gl_present.c
 * / vk_present.c backdrop) on exactly the presents that show such a frame. */
static int present_menu_model;
/* The shown frame drew 3D (recording.world: a native list, or a triangle with a
 * world position; its 2D, text and fades are no 3D). The
 * loading screen, the title's and other 2D-only screens draw none: the post
 * stack keeps the lens blur off them (post_profile.cpp lens_blur_gate), as
 * an uploaded backdrop at far depth would otherwise be blurred whole. */
static int present_world;
int pc_hw_present_world_now(void) { PC_HW_METER(present_world); return pc_hw_active && present_world; }

/* Keep the submission position with the draws. The tick sample itself
 * arrives with the rest of the frame's published UI. */
void pc_hw_ui_position(uint64_t order)
{
    if (!pc_hw_active)
        return;
    flush();
    recording* rec = recording_now();
    if (recording_op_room(rec))
        rec->ops[rec->op_count++] = (recorded_op){ .fill = RECORDED_UI, .order = order, .frame = -1, .sampled_frame = -1 };
}

/* The shapes the records sent after them index (hw_cmd.c C_UI_SHAPES): `start` the first piece of a frame's, whose records count from it. */
static int shapes_base;
void pc_hw_frame_shapes(const pc_ui_shape* shapes, int count, int start)
{
    recording* rec = recording_now();
    if (!pc_hw_active)
        return;
    if (start)
        shapes_base = rec->shape_count;
    if (count > PC_UI_SHAPES_MAX - rec->shape_count)
        count = PC_UI_SHAPES_MAX - rec->shape_count;
    memcpy(rec->shapes + rec->shape_count, shapes, (size_t)count * sizeof *shapes);
    rec->shape_count += count;
}

void pc_hw_frame_ui(const pc_ui_record* ui, int count)
{
    recording* rec = recording_now();
    if (!pc_hw_active)
        return;
    if (count > PC_UI_RECORDS - rec->ui_count)
        count = PC_UI_RECORDS - rec->ui_count;
    memcpy(rec->ui + rec->ui_count, ui, (size_t)count * sizeof *ui);
    for (int i = 0; i < count; ++i) {
        pc_ui_shapes* r = &rec->ui[rec->ui_count + i].shapes;
        if (ui[i].kind != PC_UI_SHAPES)
            continue;
        r->first += shapes_base; /* (a piece cut short by a full list draws what came) */
        if (r->first > rec->shape_count)
            r->first = rec->shape_count;
        if (r->count > rec->shape_count - r->first)
            r->count = rec->shape_count - r->first;
    }
    for (int i = 0; i < count; ++i)
        for (int c = 0; ui[i].kind == PC_UI_SCREEN_ART && c < ui[i].art.count; ++c)
            rec->art_palette[rec->ui_count + i][c].slot = tex_palette_now(ui[i].art.cell[c].tpage, ui[i].art.cell[c].clut,
                &rec->art_palette[rec->ui_count + i][c].version);
    for (int i = 0; i < count; ++i)
        for (int c = 0; pc_ui_record_hud(ui[i].kind) && ui[i].hud.pin && c < ui[i].hud.count; ++c)
            rec->hud_palette[rec->ui_count + i][c].slot = ui[i].hud.cell[c].untextured || ui[i].hud.cell[c].glyph ? 0
                : tex_palette_now(ui[i].hud.cell[c].tpage, ui[i].hud.cell[c].clut, &rec->hud_palette[rec->ui_count + i][c].version);
    rec->ui_count += count;
    for (int i = 0; i < count; ++i) {
        if (ui[i].kind != PC_UI_SCREEN_FADE)
            continue;
        if (ui[i].dialogue.fade.step) { /* the quad the game drew is the same step: this is its number, and the layer's (the quads' record is not the grade pass's) */
            rec->step_fade = ui[i].dialogue.fade.level / 255.0f * (ui[i].dialogue.fade.white ? -1 : 1);
            rec->fade = 0, rec->fade_order = 0;
            continue;
        }
        if (ui[i].dialogue.fade.flat) /* (a flat fade is the layer alone: the grade pass is not given its level) */
            continue;
        /* (the whole view, or with widescreen_cover 0 the 4:3 screen's place in it) */
        const float margin = cover_enabled() ? 0.0f : (1.0f - pc_view_k(hw_n)) * 0.5f;
        const float rect[4] = { margin, 0, 1.0f - margin, 1 };
        record_fade(ui[i].dialogue.fade.level / 255.0f * (ui[i].dialogue.fade.white ? -1 : 1), rect);
    }
}
void pc_hw_frame_menu_model(int on)
{ PC_HW_METER(frame_menu_model);
    if (pc_hw_active)
        recording_now()->menu_model = on != 0;
}
void pc_hw_frame_state(pc_renderer_frame_state* out)
{ /* (renderer side of PC_RQ_FRAME_STATE: no PC_HW_METER: the request already applied the records) */
    out->world = pc_hw_active && present_world;
    out->menu_model = pc_hw_active && present_menu_model;
    out->fade = present_fade;
    memcpy(out->fade_rect, present_fade_rect, sizeof out->fade_rect);
    out->emissive_count = emissive_ready_count;
    memcpy(out->emissives, emissive_ready, (size_t)emissive_ready_count * 9 * sizeof(float));
    _Static_assert(sizeof(pc_frame_surface) == sizeof(pc_hw_surface), "the frame state's surface is the renderer's");
    memcpy(out->surfaces, emissive_surface_ready, (size_t)emissive_ready_count * sizeof *out->surfaces);
    memcpy(out->sources, emissive_source_ready, (size_t)emissive_ready_count * sizeof *out->sources);
}
int pc_hw_present_menu_model_now(void) { PC_HW_METER(present_menu_model); return pc_hw_active && present_menu_model; }
/* The model view's lighting (menu_studio.glsl): 1 (default) its own studio
 * light in place of the room's and of the game's colours for the model (the
 * vertex colours; ashley_bridge.c leaves out the offset copy the game draws
 * as a rim); 0 the game's, lit by the room (RPC graphics menu_studio). */
int pc_hw_menu_studio = 1;
int pc_hw_present_menu_studio(void) { PC_HW_METER(present_menu_studio); return r_menu_studio && pc_hw_present_menu_model(); }
/* The fade of the image being presented, at its own moment (the renderer's call, after pc_hw_target): the header's `post.fade` was
 * filled once per game frame, so every image of it would show the same. 1 and the fade and where it lands, or 0 (the header's stands). */
int pc_hw_present_fade_now(float* fade, float rect[4])
{ PC_HW_METER(present_fade_now);
    if (!pc_hw_active)
        return 0;
    *fade = fade_image_on ? fade_image : present_fade;
    memcpy(rect, present_fade_rect, sizeof present_fade_rect);
    return 1;
}
/* The level the 2D pixels of the image take in the grade pass: the older frame's held across a change of sign (fade_held) covers what the
 * newer frame drew after its own fade (its HUD over the white), as the older frame's black covered it; else 0 (the game's own order stands). */
float pc_hw_present_fade_2d(void)
{
    if (!pc_hw_active || !fade_held)
        return 0.0f;
    return fade_image_on ? fade_image : present_fade;
}
/* The shown picture's screen fade (0: none) and where it lands (u0, v0, u1, v1 of the display area). */
float pc_hw_present_fade(float rect[4])
{ PC_HW_METER(present_fade);
    if (rect)
        memcpy(rect, present_fade_rect, sizeof present_fade_rect);
    return present_fade;
}
static uint16_t record_screen_line(const float* ends, const short* delta, float boost, float hair, int edge)
{
    recording* rec = recording_now();
    if (rec->screen_line_count >= MAX_SCREEN_LINES)
        return 0;
    int id = rec->screen_line_count++;
    recorded_screen_line* line = &rec->screen_lines[id];
    memcpy(line->ends, ends, sizeof line->ends);
    memcpy(line->delta, delta, sizeof line->delta);
    line->boost = boost, line->hair = hair, line->edge = (uint8_t)edge;
    return (uint16_t)(id * 2 + 1);
}

static void record_triangle(const float* world, unsigned code, unsigned tpage, unsigned clut, const int* uv, const short* delta, float xscale)
{
    recording* rec = recording_now();
    if (!recording_room(rec, 0, 1))
        return;
    recorded_triangle* t = &rec->triangles[rec->triangle_count++];
    t->has_world = world != NULL;
    t->order = primitive_order;
    if (world)
        memcpy(t->world, world, sizeof t->world);
    t->screen_effect = 0;
    t->screen_line = screen_line_triangle;
    t->screen_line_xscale = xscale;
    if (delta && rec->screen_effect_count < MAX_SCREEN_EFFECTS) {
        float* sh = rec->screen_delta[rec->screen_effect_count++];
        for (int i = 0; i < 6; i++)
            sh[i] = delta[i] * ((i & 1) ? 1.0f : xscale);
        t->screen_effect = (uint16_t)rec->screen_effect_count;
    }
    uint32_t h = 2166136261u;
    uint32_t parts[9] = { code & 0xfd, tpage & 0x1ff, clut, (uint32_t)uv[0], (uint32_t)uv[1], (uint32_t)uv[2],
        (uint32_t)uv[3], (uint32_t)uv[4], (uint32_t)uv[5] };
    for (int i = 0; i < 9; i++)
        h = (h ^ parts[i]) * 16777619u;
    t->surface = h;
    t->keyed = current_packet != 0;
    t->wire = 0;
    if (wire_now.on && rec->wire_count < MAX_RECORDED_WIRE) {
        int k = rec->segment_of[sphere_seg.tag & 1023];
        if (!k && rec->segment_count < MAX_RECORDED_SEGMENTS) {
            rec->segments[rec->segment_count++] = sphere_seg;
            k = rec->segment_of[sphere_seg.tag & 1023] = (uint16_t)rec->segment_count;
        }
        if (k) {
            recorded_wire* w = &rec->wire[rec->wire_count++];
            w->segment = (uint16_t)k;
            memcpy(w->end, wire_now.end, sizeof w->end), memcpy(w->p, wire_now.p, sizeof w->p), memcpy(w->off, wire_now.off, sizeof w->off);
            t->wire = (uint16_t)rec->wire_count;
        }
    }
}
/* Held-back text leaves the frame's triangle records (the current batch's,
 * the last ones recorded). */
static void unrecord_triangles(int count)
{
    recording* rec = recording_now();
    rec->triangle_count = rec->triangle_count >= count ? rec->triangle_count - count : 0;
}
/* A batch drawn now. Baked glyphs bring their original submission metadata
 * because the corresponding triangle records were removed when held. Insert
 * them ahead of any triangle records belonging to the batch being gathered. */
static int record_vertices(const hw_vertex* batch, int batch_count, int batch_blend, const int* batch_clip, int frame,
    const baked_glyph* glyphs)
{
    recording* rec = recording_now();
    if (!recording_room(rec, batch_count, glyphs ? batch_count / 3 : 0) || !recording_op_room(rec))
        return 0;
    if (glyphs) {
        int at = rec->vertex_count / 3, n = batch_count / 3, ahead = rec->triangle_count - at;
        if (ahead < 0)
            ahead = 0, at = rec->triangle_count;
        memmove(&rec->triangles[at + n], &rec->triangles[at], (size_t)ahead * sizeof *rec->triangles);
        for (int i = 0; i < n; i++) {
            recorded_triangle* t = &rec->triangles[at + i];
            memset(t, 0, sizeof *t);
            t->order = glyphs[i].order;
            t->surface = 0x7e47u; /* (2D: never matched between frames) */
        }
        rec->triangle_count += n;
    }
    recorded_op* op = &rec->ops[rec->op_count++];
    op->fill = 0;
    op->order = 0;
    op->blend = batch_blend;
    int place[2];
    op_set_area(op, batch_clip, frame, place);
    op->first = rec->vertex_count;
    op->count = batch_count;
    memcpy(rec->vertices + rec->vertex_count, batch, (size_t)batch_count * sizeof *batch);
    /* What it samples and covers (op_feedback: whether it samples what an earlier op drew). */
    int texels[4] = { 1024, 512, 0, 0 }, bounds[4] = { 1024, 512, 0, 0 }, sampled_frame = -2;
    op->has_world = 0;
    for (int v = 0; v < batch_count; v++) {
        const hw_vertex* p = &batch[v];
        int x = (int)floorf(p->x), y = (int)floorf(p->y), x1 = (int)ceilf(p->x) + 1, y1 = (int)ceilf(p->y) + 1;
        bounds[0] = x < bounds[0] ? x : bounds[0], bounds[1] = y < bounds[1] ? y : bounds[1];
        bounds[2] = x1 > bounds[2] ? x1 : bounds[2], bounds[3] = y1 > bounds[3] ? y1 : bounds[3];
        if (v % 3 == 0 && (rec->vertex_count + v) / 3 < rec->triangle_count && rec->triangles[(rec->vertex_count + v) / 3].has_world)
            op->has_world = 1;
        if (v % 3 || !(p->flags & FLAG_TEXTURED))
            continue;
        if ((p->window & WINDOW_RESOURCE) || ((p->window & WINDOW_CAPTURE) && ((p->tpage >> 7) & 3) < 2))
            tex_use(p, !(p->window & WINDOW_CAPTURE));
        int tx = (p->tpage & 15) * 64, ty = ((p->tpage >> 4) & 1) * 256, depth = (p->tpage >> 7) & 3;
        int shift = depth == 0 ? 2 : depth == 1 ? 1 : 0;
        int u0 = p->uv_min[0], v0 = p->uv_min[1], u1 = p->uv_max[0], v1 = p->uv_max[1];
        if (PC_TEX_WINDOW_WORD_ON(p->window))
            u0 = v0 = 0, u1 = v1 = 255; /* windowed: the whole page */
        int r[4] = { tx + (u0 >> shift), ty + v0, tx + (u1 >> shift) + 1, ty + v1 + 1 };
        /* (each triangle's texels in the frame that holds them, the drawing area's first: the op's when they all agree, else it spans frames) */
        int at[4];
        const int t_frame = pc_frames_holding_in(&hw_frames, (const int[4]) { r[0], r[1], r[2] - r[0], r[3] - r[1] }, frame, at);
        sampled_frame = sampled_frame == -2 || sampled_frame == t_frame ? t_frame : -1;
        texels[0] = r[0] < texels[0] ? r[0] : texels[0], texels[1] = r[1] < texels[1] ? r[1] : texels[1];
        texels[2] = r[2] > texels[2] ? r[2] : texels[2], texels[3] = r[3] > texels[3] ? r[3] : texels[3];
    }
    rec_note(bounds[0], bounds[1], bounds[2], bounds[3]);
    /* (kept in the frames' units: what it samples in the frame that holds it, where it drew in its drawing area's) */
    const int sampled[4] = { texels[0], texels[1], texels[2] - texels[0], texels[3] - texels[1] };
    int whole[4];
    op->sampled_frame = (int8_t)(frame_whole(sampled_frame, sampled, whole) ? sampled_frame : -1);
    for (int i = 0; i < 4; i++) {
        op->sampled[i] = (int16_t)(texels[i] - (op->sampled_frame < 0 ? 0 : whole[i & 1]));
        op->drawn[i] = (int16_t)((bounds[i] < -4096 ? -4096 : bounds[i] > 4096 ? 4096 : bounds[i]) - place[i & 1]);
    }
    rec->vertex_count += batch_count;
    return 1;
}
/* Issue the authored triangles at their stream position. A following copy
 * or texture sample sees the records consumed up to that point. */
static void issue_vertices(const hw_vertex* vertices, int count, int blend, const int* clip, int frame,
    const baked_glyph* glyphs)
{
    recording* rec = recording_now();
    if (record_vertices(vertices, count, blend, clip, frame, glyphs)) {
        const recorded_op* op = &rec->ops[rec->op_count - 1];
        vertices = rec->vertices + op->first;
        blend = op->blend;
        count = op->count;
    }
    draw_batch(target_fbo, vertices, count, blend, clip);
}

static void issue_batch(void)
{
    issue_vertices(batch, batch_count, batch_blend, batch_clip, batch_frame, NULL);
}
static void record_fill(int x, int y, int w, int h, int r, int g, int b, int frame, uint64_t order)
{
    photo_restored = 0;
    recording* rec = recording_now();
    if (!recording_op_room(rec))
        return;
    rec_note(x, y, x + w, y + h);
    recorded_op* op = &rec->ops[rec->op_count++];
    op->fill = 1;
    op->order = order;
    int place[2];
    op_set_area(op, (const int[4]) { x, y, w, h }, frame, place);
    op->sampled_frame = -1;
    op->first = r, op->count = g, op->blend = b;
}
static void photo_place_opaque(recording* rec, uint32_t list);
static void record_native(uint32_t list, const int* clip, int ox, int oy, unsigned window, int mask)
{
    recording* rec = recording_now();
    if (!recording_op_room(rec))
        return;
    photo_place_opaque(rec, list);
    rec_note(clip[0], clip[1], clip[0] + clip[2], clip[1] + clip[3]);
    recorded_op* op = &rec->ops[rec->op_count++];
    op->fill = 2;
    op->order = 0;
    int place[2];
    op_set_area(op, clip, primitive_frame, place);
    op->sampled_frame = -1;
    op->first = (int)list, op->count = ox - place[0], op->blend = oy - place[1];
    op->window = window, op->mask = (unsigned)mask;
}
static void record_translucent(uint32_t list, int first, int count, const int* clip, int ox, int oy, unsigned window,
    int mask, size_t placement_first, int frame)
{
    recording* rec = recording_now();
    if (!recording_op_room(rec))
        return;
    /* Native draws can coalesce independently of the source walk. Bind
     * their individual placements to the operation that was actually kept. */
    for (size_t i = placement_first; i < rec->photo_placement_count; ++i) {
        photo_scene_placement* p = &rec->photo_placements[i];
        if (p->native_op < 0 && p->list == list && p->first >= first && p->first - first <= count - p->count)
            p->native_op = rec->op_count;
    }
    rec_note(clip[0], clip[1], clip[0] + clip[2], clip[1] + clip[3]);
    recorded_op* op = &rec->ops[rec->op_count++];
    op->fill = 3;
    op->order = 0;
    int place[2];
    op_set_area(op, clip, frame, place);
    op->sampled_frame = -1;
    op->first = (int)list, op->count = ox - place[0], op->blend = oy - place[1];
    op->window = window, op->mask = (unsigned)mask;
    op->range_first = first, op->range_count = count;
}
/* A VRAM write (LoadImage, a VRAM copy) of the frame being recorded. */
static void record_write(int x, int y, int w, int h)
{
    photo_restored = 0;
    if (w * h < 64) /* (tiny ones, sync pixels, never matter) */
        return;
    recording* rec = recording_now();
    if (rec->writes == rec->write_capacity
        && !resize_array(&rec->write_rect, &rec->write_capacity, list_grow_capacity(rec->write_capacity, rec->writes + 1),
            sizeof *rec->write_rect)) {
        rec->overflow = 1;
        ++pc_hw_stats.invalid_count;
        return;
    }
    int* r = rec->write_rect[rec->writes++];
    r[0] = x, r[1] = y, r[2] = w, r[3] = h, r[4] = rec->op_count;
}
static const recorded_triangle* sort_base;
static int compare_surface(const void* a, const void* b)
{
    const recorded_triangle *p = &sort_base[*(const int*)a], *q = &sort_base[*(const int*)b];
    return p->surface < q->surface ? -1 : p->surface > q->surface;
}
/* The draw of `rec` (with `rooms` 1, its native room list draws only; 2,
 * its native object lists only) with the most area inside rect (x, y, w,
 * h), or NULL. */
static const recorded_op* recording_op(const recording* rec, const int* rect, int rooms, int* overlap)
{
    const recorded_op* best = NULL;
    *overlap = 0;
    for (int o = 0; o < rec->op_count; o++) {
        const recorded_op* op = &rec->ops[o];
        if (op->fill == RECORDED_UI)
            continue;
        if (rooms && (op->fill != 2 || render_list_objects((uint32_t)op->first) != (rooms == 2)))
            continue;
        int c[4];
        op_area(op, c);
        int w = (c[0] + c[2] < rect[0] + rect[2] ? c[0] + c[2] : rect[0] + rect[2]) - (c[0] > rect[0] ? c[0] : rect[0]);
        int h = (c[1] + c[3] < rect[1] + rect[3] ? c[1] + c[3] : rect[1] + rect[3]) - (c[1] > rect[1] ? c[1] : rect[1]);
        if (w > 0 && h > 0 && w * h > *overlap)
            *overlap = w * h, best = op;
    }
    return best;
}
static uint32_t recording_room_list(const recording* rec, const int* rect, int* overlap)
{
    const recorded_op* op = recording_op(rec, rect, 1, overlap);
    return op ? (uint32_t)op->first : 0;
}
/* The camera `rec` was drawn with: its room list's (the game builds a
 * frame's ordering table with the camera of that frame, while the GTE
 * camera captured for the scene already belongs to the frame after it),
 * else the scene camera (packet path). */
static int recording_camera(const recording* rec, float r[3][3], float t[3], float* h, float* ofx, float* ofy)
{
    static const int everywhere[4] = { -4096, -4096, 8192, 8192 };
    int overlap;
    render_camera camera;
    uint32_t list = recording_room_list(rec, everywhere, &overlap);
    /* No room (a world-frozen menu's model over 2D): its object lists'
     * camera, which the replay draws them with; lists drawn with different
     * cameras are not interpolated (shown as drawn). */
    if (!list) {
        render_camera other;
        for (int o = 0; o < rec->op_count; o++) {
            uint32_t id = (uint32_t)rec->ops[o].first;
            if (rec->ops[o].fill != 2 || render_list_objects(id) != 1)
                continue;
            if (!list) {
                list = id;
                if (!render_list_camera(list, &camera))
                    return 0;
            } else if (id != list && (!render_list_camera(id, &other)
                                         || memcmp(&other, &camera, sizeof camera)))
                return 0;
        }
    }
    if (list && render_list_camera(list, &camera)) {
        memcpy(r, camera.rotation, sizeof camera.rotation);
        memcpy(t, camera.translation, sizeof camera.translation);
        *h = camera.h, *ofx = camera.ofx, *ofy = camera.ofy;
        return 1;
    }
    return pc_hwc_scene_camera(r, t, h, ofx, ofy);
}

/* Close the recording: drawing that rewrote the display area by other means
 * (uploads, copies) makes it unusable; group keyed triangles by surface. */
static void finish_recording(recording* rec)
{
    memcpy(rec->palette, palette_sum, sizeof rec->palette);
    rec->display[0] = display_rect[0], rec->display[1] = display_rect[1];
    rec->room_dim = room_dim_upload;
    room_dim_upload = 0;
    rec->valid = !rec->overflow && rec->op_count > 0;
    rec->world = 0;
    for (int i = 0; i < rec->op_count && !rec->world; i++)
        rec->world = rec->ops[i].fill == 2 || rec->ops[i].fill == 3; /* (native lists: the room's and the models' meshes) */
    for (int i = 0; i < rec->triangle_count && !rec->world; i++)
        rec->world = rec->triangles[i].has_world;
    /* A write matters when it lands on what this frame already drew (it is
     * then part of the picture the replay cannot redraw); tiny ones (sync
     * pixels) never matter. */
    for (int i = 0; i < rec->writes && rec->valid; i++) {
        const int* w = rec->write_rect[i];
        for (int k = 0; k < w[4]; k++) {
            int c[4];
            op_area(&rec->ops[k], c);
            if (w[0] < c[0] + c[2] && c[0] < w[0] + w[2] && w[1] < c[1] + c[3] && c[1] < w[1] + w[3]) {
                rec->valid = 0;
                ++pc_hw_stats.invalid_overlap;
                break;
            }
        }
    }
    pc_hw_stats.valid += rec->valid;
    if (!recording_camera(rec, rec->r, rec->t, &rec->h, &rec->ofx, &rec->ofy)) {
        rec->valid = 0;
    }
    rec->narrowing = hw_n;
    for (int k = 0; k < rec->slot_used_count; k++)
        rec->slots[rec->slot_used[k]] = 0;
    rec->slot_used_count = 0;
    rec->grouped = 0;
    int keyed = 0;
    for (int i = 0; i < rec->triangle_count && rec->valid; i++)
        keyed += rec->triangles[i].keyed && rec->triangles[i].has_world;
    recording_used(rec, keyed);
    if ((keyed > rec->group_capacity || (keyed && !rec->slots))
        && !resize_groups(rec, keyed > rec->group_capacity ? list_grow_capacity(rec->group_capacity, keyed) : rec->group_capacity))
        rec->valid = 0; /* (no memory for its groups: it cannot be matched) */
    if (!rec->valid)
        return;
    for (int i = 0; i < rec->triangle_count; i++)
        if (rec->triangles[i].keyed && rec->triangles[i].has_world)
            rec->by_surface[rec->grouped++] = i;
    sort_base = rec->triangles;
    qsort(rec->by_surface, (size_t)rec->grouped, sizeof *rec->by_surface, compare_surface);
    /* One slot per surface: where its run starts in by_surface. */
    for (int i = 0; i < rec->grouped; i++) {
        uint32_t surface = rec->triangles[rec->by_surface[i]].surface;
        if (i && rec->triangles[rec->by_surface[i - 1]].surface == surface)
            continue;
        const uint32_t mask = (uint32_t)rec->slot_capacity - 1;
        for (uint32_t slot = (surface * 2654435761u) & mask;; slot = (slot + 1) & mask)
            if (!rec->slots[slot]) {
                rec->slots[slot] = (uint32_t)i + 1;
                rec->slot_used[rec->slot_used_count++] = (int)slot;
                break;
            }
    }
}
/* The triangle of `rec` with the same surface as `tri` that is nearest to it
 * (identical surfaces abound: barrel lids, a character's mirrored limbs, and
 * the set drawn changes as things come into view, so order cannot match). */
static int find_match_candidates; /* (how many of the surface the last find_match looked at) */
static const recorded_triangle* find_match(const recording* rec, const recorded_triangle* tri)
{
    find_match_candidates = 0;
    if (!rec->slot_capacity)
        return NULL;
    const uint32_t mask = (uint32_t)rec->slot_capacity - 1;
    for (uint32_t slot = (tri->surface * 2654435761u) & mask;; slot = (slot + 1) & mask) {
        uint32_t v = rec->slots[slot];
        if (!v)
            return NULL;
        if (rec->triangles[rec->by_surface[v - 1]].surface != tri->surface)
            continue;
        const recorded_triangle* best = NULL;
        float best_distance = 1e30f;
        for (int i = (int)v - 1, n = 0; i < rec->grouped && n < 256; i++, n++) {
            const recorded_triangle* c = &rec->triangles[rec->by_surface[i]];
            if (c->surface != tri->surface)
                break;
            float distance = 0;
            for (int k = 0; k < 9; k++)
                distance = fmaxf(distance, fabsf(c->world[k] - tri->world[k]));
            if (distance < best_distance)
                best_distance = distance, best = c;
            ++find_match_candidates;
        }
        return best;
    }
}
/* Camera halfway (t) between two recordings, for the present pass too. */
static float replay_r[3][3], replay_t[3], replay_h, replay_ofx, replay_ofy;
int pc_hw_replay_camera_now(float r[3][3], float t[3])
{ PC_HW_METER(replay_camera);
    if (!presenting_replay)
        return 0;
    memcpy(r, replay_r, sizeof replay_r);
    memcpy(t, replay_t, sizeof replay_t);
    return 1;
}
int pc_hw_replay_projection_now(float* h, float* ofx, float* ofy)
{ PC_HW_METER(replay_projection);
    if (!presenting_replay)
        return 0;
    *h = replay_h, *ofx = replay_ofx, *ofy = replay_ofy;
    return 1;
}
/* The finished recording whose drawing is in the area being presented. The
 * game draws each frame into the buffer that is not on screen and shows it
 * a frame later, so this is the one before the newest (A) on the vsync B
 * arrives, whose ordering table was built a frame before that: the scene's
 * current GTE camera is ahead of the picture by up to two game frames while
 * the camera moves. Interpolated frames present B's area (B, replayed).
 * *replayed: the replay redrew that area, else it is the live picture. */
static const recording* shown_recording(int* replayed, uint32_t* room)
{
    const recording *a = &recordings[previous], *b = &recordings[newest];
    int overlap_a = 0, overlap_b = 0;
    uint32_t room_b = recording_room_list(b, shown_rect, &overlap_b);
    uint32_t room_a = recording_room_list(a, shown_rect, &overlap_a);
    /* No room in either (a world-frozen menu's model over 2D: the modern
     * menu's Ashley tab, MENU4's Status): the object lists, drawn with the
     * camera recording_camera gives the frame and its replay. Without
     * this, live images were lit through the scene's GTE camera and
     * interpolated ones through the replay's (the menu's): the lighting,
     * haze and path tracing reconstructed the model at other places on
     * every other image (the model flickered). */
    if (!room_a && !room_b) {
        const recorded_op* op_b = recording_op(b, shown_rect, 2, &overlap_b);
        const recorded_op* op_a = recording_op(a, shown_rect, 2, &overlap_a);
        room_b = op_b ? (uint32_t)op_b->first : 0;
        room_a = op_a ? (uint32_t)op_a->first : 0;
    }
    *replayed = 0;
    if (room_b && overlap_b >= overlap_a) {
        *replayed = presenting_replay;
        *room = room_b;
        return b;
    }
    if (room_a) {
        *room = room_a;
        return a;
    }
    return NULL;
}
/* The camera the presented picture's surfaces were drawn with (scene
 * capture's camera queries take it first): what reconstructs world
 * positions from its depth (lighting, path tracing, picking) must use it,
 * or surfaces move along the view rays and lateral to them while the camera
 * moves. 0 when no native room list (nor, without one, object list) drew
 * the display area. */
int pc_hw_view_camera_now(float r[3][3], float t[3], float* h, float* ofx, float* ofy)
{ PC_HW_METER(view_camera);
    int replayed;
    uint32_t room;
    render_camera camera;
    /* The saved attachments can come from the packet path, with no native
     * room list. Their effective camera must not fall back to the borrowed
     * render's later scene-capture matrix. This is the restored image's view. */
    if ((photo_restored || photo_preparing) && photo_restored_camera_valid) {
        memcpy(r, photo_restored_camera.rotation, sizeof photo_restored_camera.rotation);
        memcpy(t, photo_restored_camera.translation, sizeof photo_restored_camera.translation);
        *h = photo_restored_camera.h, *ofx = photo_restored_camera.ofx, *ofy = photo_restored_camera.ofy;
        return 1;
    }
    if (!shown_recording(&replayed, &room))
        return 0;
    if (replayed) {
        memcpy(r, replay_r, sizeof replay_r);
        memcpy(t, replay_t, sizeof replay_t);
        *h = replay_h, *ofx = replay_ofx, *ofy = replay_ofy;
        return 1;
    }
    if (!render_list_camera(room, &camera))
        return 0;
    memcpy(r, camera.rotation, sizeof camera.rotation);
    memcpy(t, camera.translation, sizeof camera.translation);
    *h = camera.h, *ofx = camera.ofx, *ofy = camera.ofy;
    return 1;
}
static void project(const float r[3][3], const float t[3], const float* w, float h, float hx, float ofx, float ofy,
    float out[3])
{
    float v[3];
    for (int i = 0; i < 3; i++)
        v[i] = r[i][0] * w[0] + r[i][1] * w[1] + r[i][2] * w[2] + t[i];
    out[2] = v[2];
    out[0] = v[2] > 1 ? ofx + hx * v[0] / v[2] : 0;
    out[1] = v[2] > 1 ? ofy + h * v[1] / v[2] : 0;
}
/* The live target's rectangle (VRAM pixels, x1/y1 exclusive) into the replay
 * target: picture, G-buffer and depth, as B drew them. */
static void copy_target_gl(GLuint from, GLuint to, int x0, int y0, int x1, int y1)
{
    x0 *= pc_hw_scale_x, x1 *= pc_hw_scale_x;
    y0 *= pc_hw_scale, y1 *= pc_hw_scale;
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, from);
    gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
    for (int i = 0; i < 4; i++) {
        gl_ReadBuffer(all_buffers[i]);
        gl_DrawBuffers(1, &all_buffers[i]);
        gl_BlitFramebuffer(x0, y0, x1, y1, x0, y0, x1, y1, GL_COLOR_BUFFER_BIT,
            GL_NEAREST);
    }
    gl_BlitFramebuffer(x0, y0, x1, y1, x0, y0, x1, y1, GL_DEPTH_BUFFER_BIT,
        GL_NEAREST);
    gl_ReadBuffer(GL_COLOR_ATTACHMENT0);
    gl_BindFramebuffer(GL_FRAMEBUFFER, to);
    gl_DrawBuffers(4, all_buffers);
    gl_BindFramebuffer(GL_FRAMEBUFFER, from);
    gl_DrawBuffers(4, all_buffers);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}
/* A 2D batch of `b` that samples what `b` drew before it (its texels inside
 * an earlier draw's area): the game copies parts of its own picture (the
 * original Status screen redraws the rows under its information line from
 * the frame buffer each frame). Drawn live, it sampled the target as drawn
 * so far (own copies), widescreen's compressed 2D included. */
static int op_feedback(const recording* b, int o)
{
    const recorded_op* op = &b->ops[o];
    int r[4];
    op_sampled(op, r);
    if (op->fill || op->has_world || r[2] <= r[0] || r[3] <= r[1])
        return 0;
    for (int k = 0; k < o; k++) {
        const recorded_op* p = &b->ops[k];
        if (p->fill == RECORDED_UI)
            continue;
        int a[4], d[4];
        op_area(p, a);
        int c[4] = { a[0], a[1], a[0] + a[2], a[1] + a[3] };
        if (!p->fill) { /* (a batch: where it drew, inside its drawing area) */
            op_drawn(p, d);
            for (int i = 0; i < 2; i++) {
                c[i] = d[i] > c[i] ? d[i] : c[i];
                c[i + 2] = d[i + 2] < c[i + 2] ? d[i + 2] : c[i + 2];
            }
        }
        if (c[0] < r[2] && r[0] < c[2] && c[1] < r[3] && r[1] < c[3])
            return 1;
    }
    return 0;
}
/* A screen copy of `b` that reads the other frame buffer (texels wholly outside its drawing area, nothing of `b` drawn there): MENU5's
 * afterimage. */
static int op_reads_other_frame(const recording* b, int o)
{
    const recorded_op* op = &b->ops[o];
    int r[4], c[4];
    if (op->fill || op->count <= 0 || !(b->vertices[op->first].window & WINDOW_CAPTURE))
        return 0;
    op_sampled(op, r), op_area(op, c);
    if (r[2] <= r[0] || r[3] <= r[1])
        return 0;
    return (r[2] <= c[0] || r[0] >= c[0] + c[2] || r[3] <= c[1] || r[1] >= c[1] + c[3]) && !op_feedback(b, o);
}
/* A label over an actor at the image's place t between the previous game frame and this one (b's), the point it is over at each (world_prev,
 * world_now): how far from where b placed it it moves, x and y in VRAM pixels: the point lerped by t and projected by the replay's camera, less
 * world_now projected by b's. */
static void present_shift(const short world_prev[3], const short world_now[3], const recording* b, float t, float shift[2])
{
    shift[0] = shift[1] = 0;
    float hx = b->h * (pc_view_k(b->narrowing)), replay_hx = replay_h * (pc_view_k(b->narrowing));
    float w[3], was[3], now[3];
    for (int k = 0; k < 3; k++)
        w[k] = world_prev[k] + (world_now[k] - world_prev[k]) * t;
    float here[3] = { (float)world_now[0], (float)world_now[1], (float)world_now[2] };
    project(b->r, b->t, here, b->h, hx, b->ofx, b->ofy, was);
    project(replay_r, replay_t, w, replay_h, replay_hx, replay_ofx, replay_ofy, now);
    if (was[2] > 1 && now[2] > 1)
        shift[0] = now[0] - was[0], shift[1] = now[1] - was[1];
}
/* The segment `s` (a shape's point and the one before it) of the frame `a` is the same sphere as `b`'s when it kept its kind and size and stayed near (a target
 * change or a new sphere jumps: it then follows the camera only). */
static int sphere_continues(const pc_hw_sphere_seg* x, const pc_hw_sphere_seg* y)
{
    if (!x || x->type != y->type || x->count != y->count)
        return 0;
    for (int k = 0; k < 3; k++)
        if (fabsf(x->origin[k] - y->origin[k]) >= 256.0f)
            return 0;
    return 1;
}
/* The world point (end 0: the point the segment ends at, end 1: the one before it) of segment `y` at fraction t of the way from `x` (or none) to it. */
static void sphere_point(const pc_hw_sphere_seg* x, const pc_hw_sphere_seg* y, int end, float t, float out[3])
{
    float m[9], o[3], v[3];
    for (int i = 0; i < 9; i++)
        m[i] = x ? x->m[i] + (y->m[i] - x->m[i]) * t : y->m[i];
    for (int i = 0; i < 3; i++) {
        o[i] = x ? x->origin[i] + (y->origin[i] - x->origin[i]) * t : y->origin[i];
        v[i] = x ? (float)x->pts[end][i] + ((float)y->pts[end][i] - (float)x->pts[end][i]) * t : (float)y->pts[end][i];
    }
    for (int r = 0; r < 3; r++)
        out[r] = o[r] + m[r * 3] * v[0] + m[r * 3 + 1] * v[1] + m[r * 3 + 2] * v[2];
}
/* A triangle of the targeting sphere's wire (draw_items.h) at fraction `t` of the way from `a`'s game frame to `b`'s, in `v` (3 vertices, drawn as `b` had them): the segment's
 * ends are the shape's points (lerped between the two ticks' records, the same segment of the frame before) turned by the matrix and placed, projected by the image's camera;
 * the corners hang off them by the offsets they had, the brightness follows the depths as the game's rule does. At t = 1 the triangle is `b`'s. */
static void sphere_wire(const recording* a, const recording* b, const recorded_wire* w, float t, hw_vertex* v)
{
    const pc_hw_sphere_seg* y = &b->segments[w->segment - 1];
    const pc_hw_sphere_seg* x = NULL;
    int k = a->segment_of[y->tag & 1023];
    if (k && sphere_continues(&a->segments[k - 1], y))
        x = &a->segments[k - 1];
    float hx = b->h * (pc_view_k(b->narrowing)), replay_hx = replay_h * (pc_view_k(b->narrowing));
    float was[2][3], now[2][3];
    for (int e = 0; e < 2; e++) { /* end 0: the point the segment ends at, end 1: the one before it */
        float one[3], at[3];
        sphere_point(NULL, y, e, 1.0f, one);
        sphere_point(x, y, e, t, at);
        project(b->r, b->t, one, b->h, hx, b->ofx, b->ofy, was[e]);
        project(replay_r, replay_t, at, replay_h, replay_hx, replay_ofx, replay_ofy, now[e]);
        if (was[e][2] <= 1 || now[e][2] <= 1)
            return;
    }
    float p[4], d[4];
    for (int e = 0; e < 2; e++)
        for (int k2 = 0; k2 < 2; k2++)
            d[e * 2 + k2] = now[e][k2] - was[e][k2], p[e * 2 + k2] = w->p[e * 2 + k2] + d[e * 2 + k2];
    float old_n[2] = { 0, 0 }, new_n[2] = { 0, 0 };
    float ex = w->p[2] - w->p[0], ey = w->p[3] - w->p[1], length = sqrtf(ex * ex + ey * ey);
    if (length > 0.001f)
        old_n[0] = -ey / length, old_n[1] = ex / length;
    ex = p[2] - p[0], ey = p[3] - p[1], length = sqrtf(ex * ex + ey * ey);
    if (length > 0.001f)
        new_n[0] = -ey / length, new_n[1] = ex / length;
    else
        new_n[0] = old_n[0], new_n[1] = old_n[1];
    /* The game's brightness is 32 less the depth term; it moves with the term, and at t = 1 it is the game's own. */
    float term_was = 0, term_now = 0;
    if (y->divisor)
        term_was = ((was[0][2] + was[1][2]) * 0.25f - (float)y->bias) / (float)y->divisor, term_now = ((now[0][2] + now[1][2]) * 0.25f - (float)y->bias) / (float)y->divisor;
    float brightness = (float)y->intensity + term_was - term_now;
    brightness = brightness < 0 ? 0 : brightness > 63 ? 63 : brightness;
    for (int i = 0; i < 3; i++) {
        int e = w->end[i];
        v[i].x += d[e * 2] + (new_n[0] - old_n[0]) * w->off[i];
        v[i].y += d[e * 2 + 1] + (new_n[1] - old_n[1]) * w->off[i];
        if (brightness != (float)y->intensity) {
            v[i].r = (uint8_t)fminf(255.0f, (float)(y->colour & 255) * brightness + 0.5f);
            v[i].g = (uint8_t)fminf(255.0f, (float)(y->colour >> 8 & 255) * brightness + 0.5f);
            v[i].b = (uint8_t)fminf(255.0f, (float)(y->colour >> 16 & 255) * brightness + 0.5f);
        }
    }
}
/* An image in the last 32nd of the way to the game tick shows the authored pose (the tick's). The continuous evaluator uses the same
 * game-tick boundary. */
static int dialogue_tick_pose(float time)
{
    return time >= 31.0f / 32.0f;
}

/* Apply the image operation at its recorded position in the draw stream. */
static void apply_image_observation(const recorded_image_store* store, const recorded_image* image,
    int* captured)
{
    const int* r = image->rect;
    if (r[0] < 0 || r[1] < 0 || r[2] > 1024 - r[0] || r[3] > 512 - r[1])
        return;
    if (image->kind == IMAGE_UPLOAD) {
        /* A compressed upload already contributed its draw records. */
        if (image->upload.compressed)
            return;
        if (ms_scope == replay.fbo)
            ms_end_over(r[0], r[1], r[2], r[3]);
        const uint16_t* words = store->image_words + image->upload.first;
#ifdef ROOD_VULKAN
        if (pc_vk_on())
            pc_vk_hw_observed_upload(r[0], r[1], r[2], r[3], words);
        else
#endif
        {
            gl_BindTexture(GL_TEXTURE_2D, native_texture);
            gl_PixelStorei(GL_UNPACK_ALIGNMENT, 2);
            gl_PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            gl_TexSubImage2D(GL_TEXTURE_2D, 0, r[0], r[1], r[2], r[3], GL_RED_INTEGER, GL_UNSIGNED_SHORT, words);
            upload_target_gl(replay.fbo, r[0], r[1], r[2], r[3]);
        }
        return;
    }
    const recorded_colour_page* page = &store->image_pages[image->colour.page];
    const int sx = image->colour.x, sy = image->colour.y;
    const int reads = image->kind == IMAGE_CAPTURE;
    if (image->kind == IMAGE_COPY && ms_scope == replay.fbo)
        ms_end_over(r[0], r[1], r[2], r[3]);
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        if (image->kind == IMAGE_OPENING) {
            pc_vk_hw_use_recorded_opening(page->vk);
            return;
        }
        pc_vk_hw_observed_colour(page->vk, reads, sx, sy, r[0], r[1], r[2], r[3]);
    } else
#endif
    if (image->kind == IMAGE_OPENING) {
        copy_target_gl(page->fbo, replay.fbo, 0, 0, 1024, 512);
        return;
    } else {
        const int s = pc_hw_scale_x, t = pc_hw_scale;
        gl_Disable(GL_SCISSOR_TEST);
        gl_BindFramebuffer(GL_READ_FRAMEBUFFER, page->fbo);
        gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, reads ? copy_fbo : replay.fbo);
        gl_DrawBuffers(1, all_buffers);
        gl_BlitFramebuffer(sx * s, sy * t, (sx + r[2]) * s, (sy + r[3]) * t,
            r[0] * s, r[1] * t, (r[0] + r[2]) * s, (r[1] + r[3]) * t,
            GL_COLOR_BUFFER_BIT, GL_NEAREST);
        if (!reads)
            gl_DrawBuffers(4, all_buffers);
        gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    if (image->kind == IMAGE_CAPTURE)
        *captured = 1;
}

static int recording_has_opening(const recording* frame)
{
    static int none = -1; /* (ROOD_TEST_NO_OPENING: no frame has one, nor one from the frame before: the presenters' fallback to the live target, tested) */
    if (none < 0)
        none = getenv("ROOD_TEST_NO_OPENING") && getenv("ROOD_TEST_NO_OPENING")[0] == '1';
    const recorded_image_store* store = &frame->observed;
    return !none && !frame->overflow && !store->image_incomplete && store->image_count
        && store->images[0].kind == IMAGE_OPENING;
}

static int recording_opening_matches(const recording* frame)
{
    if (!recording_has_opening(frame))
        return 0;
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        return pc_vk_hw_recorded_colour_matches(frame->observed.image_pages[frame->observed.images[0].colour.page].vk);
#endif
    return 1;
}

/* A frame that lost only its opening (its page could not be made, or was made in a colour format the target has left): the frame closed
 * right before it, when that one has its own, opening and draws whole. Its opening and its draws replayed are the target as it was when
 * this frame opened (close_frame opens the next frame as it closes one), so the frame composes and replays from there
 * (replay_frame). NULL: none (the first frame, or after forget_recordings: those open with their own). */
static const recording* recording_derived_opening(const recording* frame)
{
    if (recording_opening_matches(frame) || frame->overflow || frame->observed.image_incomplete)
        return NULL;
    for (int i = 0; i < 3; i++) {
        const recording* before = &recordings[i];
        if (i != recording_index && before != frame && before->seq + 1 == frame->seq && recording_opening_matches(before))
            return before;
    }
    return NULL;
}
/* `frame`'s derived opening made its own (an opening page of its store, images[0]): the frame before it, `before`, drawn again whole on the
 * replay target is kept as it would have been at the frame's opening. close_frame does so as `before`'s slot is about to be recorded over:
 * the frame stays composable while it is the frame before the newest (the picture the display shows while the game draws the next). 0: not
 * made (no memory: it falls back as any frame without an opening). */
struct ui_composition;
static void replay_frame(const recording* a, const recording* b, float t, struct ui_composition* composition);
static int adopt_derived_opening(recording* frame, const recording* before)
{
    recorded_image_store* store = &frame->observed;
    if (!record_image_slot(store))
        return 0;
    flush();
    replay_frame(before, before, 1.0f, NULL);
    ms_end();
    recorded_colour_page* page = next_recorded_colour_page(store, 512);
    if (!page)
        return 0;
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        if (!pc_vk_hw_keep_recorded_opening(page->vk, 1))
            return 0;
    } else
#endif
    {
        gl_Disable(GL_SCISSOR_TEST);
        if (!page->depth) {
            make_depth(page->fbo, &page->depth);
            make_gbuffer(page->fbo, &page->normal, &page->albedo, &page->shade);
        }
        gl_BindFramebuffer(GL_FRAMEBUFFER, page->fbo);
        const int ready = gl_CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
        if (!ready)
            return 0;
        copy_target_gl(replay.fbo, page->fbo, 0, 0, 1024, 512);
    }
    const recorded_image opening = { .kind = IMAGE_OPENING, .op = 0, .rect = { 0, 0, 1024, 512 },
        .colour = { (int)store->image_page_count - 1, 0, 0 } };
    if (store->image_count && store->images[0].kind == IMAGE_OPENING) /* (kept in a colour format the target has left) */
        store->images[0] = opening;
    else {
        memmove(store->images + 1, store->images, store->image_count * sizeof *store->images);
        store->images[0] = opening;
        ++store->image_count;
    }
    ++derived_openings;
    return 1;
}
/* Whether `frame` can be drawn again: it has its opening, or derives it from the frame before. */
static int recording_composable(const recording* frame)
{
    return recording_opening_matches(frame) || recording_derived_opening(frame);
}

typedef struct ui_composition ui_composition;
static void draw_ordered_ui(ui_composition* composition, uint64_t order);
static int compose_frame(const recording* a, const recording* b, float t);

/* The composed image's held glyphs (its overlay: the scene's held text and what its records drew from the font, in their order) are under what
 * covers them or reads them later in the replay, as the live drawing's are (flush, overlay_bake_under; own_rects, overlay_draw_for_read): the
 * glyphs a screen copy reads (the rectangle x0, y0, x1, y1), a fill or an opaque draw covers (`v`: its triangles), are drawn into the replay's
 * picture first. Held over the finished picture instead, the HUD's numbers stayed lit through the Game Over's darkening copies of the picture
 * and the black after them. (Translucent draws leave them held, as the image between frames is drawn as the game's own frame is.) */
static int bake_replay; /* a replayed op is baked under: its triangles draw through the handles they were recorded with */
static int bake_texels_current(const hw_vertex* t, const pc_tex_sampling* sampling)
{
#ifdef ROOD_VULKAN
    tex_init();
    if (!bake_replay) /* (a live draw: it samples the current resources) */
        return 1;
    const pc_texel_resources now = { tex_layer_phys, tex_layer_version, tex_slot_of, tex_slot_version };
    return (t->window & WINDOW_RESOURCE) && pc_texel_cover_bound(t->res[0], t->res[1], tex_layer_of(t->tpage),
        (t->clut & 0x7fff) | (unsigned)(sampling->mode == PC_TEX_INDEXED8) << 15, &now, sampling);
#else
    (void)t, (void)sampling;
    return 1;
#endif
}
static void replay_bake_under(const hw_vertex* v, int count, const int* clip, int x0, int y0, int x1, int y1)
{
    if (v)
        x0 = clip[0], y0 = clip[1], x1 = clip[0] + clip[2], y1 = clip[1] + clip[3];
    if (!overlay_count || !overlay_cells_hit(x0, y0, x1, y1))
        return;
    ui_pass_fbo = replay.fbo;
    if (v)
        overlay_bake_under(v, count, clip);
    else
        overlay_bake_rect(x0, y0, x1, y1);
    ui_pass_fbo = 0;
}

/* Draw B as it would look at fraction `t` of the way from A. */
static void replay_frame(const recording* a, const recording* b, float t, ui_composition* composition)
{
    static hw_vertex scratch[MAX_VERTICES];
    const recording* before = recording_derived_opening(b);
    if (before) { /* (the target as it was when b opened: the frame before it, drawn again whole; b's own opening, if one is kept, is not used) */
        replay_frame(before, before, 1.0f, NULL);
        ++derived_openings;
    }
    const int authored = a == b;
    memset(replay_records, 0, sizeof replay_records);
    for (int i = 0; i < 3; i++) {
        replay_t[i] = a->t[i] + (b->t[i] - a->t[i]) * t;
        for (int k = 0; k < 3; k++)
            replay_r[i][k] = a->r[i][k] + (b->r[i][k] - a->r[i][k]) * t;
    }
    /* The projection too (cutscene cameras zoom: H changes frame to frame). */
    replay_h = a->h + (b->h - a->h) * t;
    replay_ofx = a->ofx + (b->ofx - a->ofx) * t;
    replay_ofy = a->ofy + (b->ofy - a->ofy) * t;
    float hx = b->h * (pc_view_k(b->narrowing)), replay_hx = replay_h * (pc_view_k(b->narrowing));
    const recorded_image_store* store = &b->observed;
    int occlusion_was = occlusion_on, surface_was = surface_valid, occlusion_rect_was[4];
    memcpy(occlusion_rect_was, occlusion_rect, sizeof occlusion_rect_was);
    occlusion_on = surface_valid = 0;
    ms_end();
    if (b->room_dim) {
        float gain[3];
        for (int c = 0; c < 3; c++) {
            float ratio = a->palette[c] > 0 && b->palette[c] > 0 ? a->palette[c] / b->palette[c] : 1.0f;
            gain[c] = 1.0f + (ratio - 1.0f) * (1.0f - t);
        }
        render_gain(gain);
    }
    size_t next_image = before && store->image_count && store->images[0].kind == IMAGE_OPENING ? 1 : 0;
    for (int o = 0; o <= b->op_count; o++) {
        int retained_capture = 0;
        while (next_image < store->image_count && store->images[next_image].op == o)
            apply_image_observation(store, &store->images[next_image++], &retained_capture);
        if (o == b->op_count) {
            break;
        }
        const recorded_op* op = &b->ops[o];
        if (op->fill == RECORDED_UI) {
            if (composition)
                draw_ordered_ui(composition, op->order);
            continue;
        }
        int clip[4], texels[4]; /* (where its drawing area and what it samples lie) */
        op_area(op, clip), op_sampled(op, texels);
        if (op->fill == 2 || op->fill == 3) {
            int origin[2];
            op_origin(op, origin);
            render_camera camera;
            memcpy(camera.rotation, replay_r, sizeof camera.rotation);
            memcpy(camera.translation, replay_t, sizeof camera.translation);
            camera.h = replay_h, camera.ofx = replay_ofx, camera.ofy = replay_ofy;
            camera.view_n = b->narrowing;
            if (op->fill == 3) {
                if (translucent_surfaces((uint32_t)op->first, clip))
                    draw_translucent(replay.fbo, (uint32_t)op->first, op->range_first, op->range_count, clip,
                        origin[0], origin[1], op->window, (int)op->mask, &camera, t);
            } else
                draw_native(replay.fbo, (uint32_t)op->first, clip, origin[0], origin[1], op->window, (int)op->mask,
                    &camera, t);
            continue;
        }
        if (op->fill) {
            if (composition)
                replay_bake_under(NULL, 0, NULL, clip[0], clip[1], clip[0] + clip[2], clip[1] + clip[3]);
            fill_target(replay.fbo, clip[0], clip[1], clip[2], clip[3], op->first, op->count,
                op->blend);
            continue;
        }
        memcpy(scratch, b->vertices + op->first, (size_t)op->count * sizeof *scratch);
        for (int v = 0; v < op->count; v += 3) {
            const recorded_triangle* tri = &b->triangles[(op->first + v) / 3];
            if (tri->screen_line && t < 1.0f) {
                int index = tri->screen_line - 1;
                const recorded_screen_line* line = &b->screen_lines[index / 2];
                float ends[4], tick[4][2], image[4][2];
                for (int i = 0; i < 4; i++)
                    ends[i] = line->ends[i] + line->delta[i] * (1.0f - t);
                joined_line_band(line->ends, line->boost, line->hair, line->edge, tick);
                joined_line_band(ends, line->boost, line->hair, line->edge, image);
                for (int i = 0; i < 3; i++) {
                    int c = line_corner[index & 1][i];
                    scratch[v + i].x += (image[c][0] - tick[c][0]) * tri->screen_line_xscale;
                    scratch[v + i].y += image[c][1] - tick[c][1];
                }
                continue;
            }
            if (tri->screen_effect) {
                const float* shift = b->screen_delta[tri->screen_effect - 1];
                for (int i = 0; i < 3; i++) {
                    scratch[v + i].x += shift[i * 2] * (1 - t);
                    scratch[v + i].y += shift[i * 2 + 1] * (1 - t);
                }
                continue;
            }
            if (authored)
                continue;
            if (tri->wire) {
                sphere_wire(a, b, &b->wire[tri->wire - 1], t, &scratch[v]);
                continue;
            }
            if (!tri->has_world)
                continue;
            const recorded_triangle* old = tri->keyed ? find_match(a, tri) : NULL;
            ++replay_tri[5];
            replay_tri[!tri->keyed ? 0 : !old ? 1 : find_match_candidates == 1 ? 2 : 3] += 1;
            float world[9];
            memcpy(world, tri->world, sizeof world);
            if (old && old->has_world) {
                float jump = 0;
                for (int k = 0; k < 9; k++)
                    jump = fmaxf(jump, fabsf(old->world[k] - tri->world[k]));
                replay_tri[4] += jump >= 256;
                if (jump < 256)
                    for (int k = 0; k < 9; k++)
                        world[k] = old->world[k] + (tri->world[k] - old->world[k]) * t;
            }
            float view[3][3];
            int ok = 1;
            for (int k = 0; k < 3; k++) {
                float was[3], now[3];
                project(b->r, b->t, tri->world + k * 3, b->h, hx, b->ofx, b->ofy, was);
                project(replay_r, replay_t, world + k * 3, replay_h, replay_hx, replay_ofx, replay_ofy, now);
                if (was[2] <= 1 || now[2] <= 1) {
                    ok = 0;
                    break;
                }
                hw_vertex* out = &scratch[v + k];
                out->x += now[0] - was[0];
                out->y += now[1] - was[1];
                out->z = now[2];
                view[k][2] = now[2];
                view[k][0] = (now[0] - replay_ofx) * now[2] / replay_hx;
                view[k][1] = (now[1] - replay_ofy) * now[2] / replay_h;
            }
            if (!ok) {
                memcpy(&scratch[v], &b->vertices[op->first + v], 3 * sizeof *scratch);
                continue;
            }
            if (scratch[v].lit) {
                float e1[3], e2[3], n[3];
                for (int k = 0; k < 3; k++)
                    e1[k] = view[1][k] - view[0][k], e2[k] = view[2][k] - view[0][k];
                n[0] = e1[1] * e2[2] - e1[2] * e2[1];
                n[1] = e1[2] * e2[0] - e1[0] * e2[2];
                n[2] = e1[0] * e2[1] - e1[1] * e2[0];
                float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (length > 1e-6f) {
                    if (n[0] * view[0][0] + n[1] * view[0][1] + n[2] * view[0][2] > 0)
                        length = -length;
                    for (int k = 0; k < 3; k++) {
                        int8_t c = (int8_t)(n[k] / length * 127.0f);
                        int8_t* dst = k == 0 ? &scratch[v].nx : k == 1 ? &scratch[v].ny : &scratch[v].nz;
                        *dst = c;
                    }
                    for (int k = 1; k < 3; k++) {
                        scratch[v + k].nx = scratch[v].nx;
                        scratch[v + k].ny = scratch[v].ny;
                        scratch[v + k].nz = scratch[v].nz;
                    }
                }
            }
        }
        /* A screen copy is drawn from the capture (WINDOW_CAPTURE): the replay target over its texels, the multisampled scope resolved there as
         * the live draw's own_apply does; the shader reads nothing else for it, so the copy of those texels into the sampled VRAM is left out. */
        int captured = 0;
#ifdef ROOD_VULKAN
        /* A capture is of a frame, as the live draw's (pc_hw_sample_texture): the texels in the frame that holds them (the drawing area's
         * first, else the one their corner is in, cut at its edge), never texture space (the replay target's texels there are unused: the
         * opening's copy of them is not the texture memory). */
        int cap[4] = { texels[0], texels[1], texels[2], texels[3] }, place[4], cap_frame = -1;
        if (texels[2] > texels[0] && texels[3] > texels[1]) {
            const int wanted[4] = { texels[0], texels[1], texels[2] - texels[0], texels[3] - texels[1] };
            cap_frame = pc_frames_holding_in(&op->frames, wanted, op->frame, place);
            if (cap_frame < 0)
                cap_frame = pc_frames_at_in(&op->frames, texels[0], texels[1], place);
            if (cap_frame >= 0) {
                cap[2] = cap[2] < place[0] + place[2] ? cap[2] : place[0] + place[2];
                cap[3] = cap[3] < place[1] + place[3] ? cap[3] : place[1] + place[3];
            }
        }
        /* (a batch that samples a frame what an earlier op of this replay drew, the live one having read it from VRAM: from the replay's capture too) */
        if (pc_vk_on() && cap_frame >= 0 && !(scratch[0].window & WINDOW_CAPTURE) && op_feedback(b, o) && ((scratch[0].tpage >> 7) & 3) == 2)
            for (int v = 0; v < op->count; v++)
                scratch[v].window |= WINDOW_CAPTURE;
        captured = pc_vk_on() && cap_frame >= 0 && (scratch[0].window & WINDOW_CAPTURE);
        if (captured && ms_scope == replay.fbo)
            ms_end_over(cap[0], cap[1], cap[2] - cap[0], cap[3] - cap[1]);
#endif
        if (composition && (captured || op_feedback(b, o))) /* (what it reads: the picture with them, as the live copy's, own_rects) */
            replay_bake_under(NULL, 0, NULL, texels[0], texels[1], texels[2], texels[3]);
        /* (the region it reads holds what the records drew; the live capture has the scene's held text drawn in, not theirs) */
        const int with_records = composition && texels[0] < replay_records[2] && replay_records[0] < texels[2]
            && texels[1] < replay_records[3] && replay_records[1] < texels[3];
#ifdef ROOD_VULKAN
        /* The game's capture, kept from the live drawing, holds the picture as the game drew it, without the records (drawn only here): where
         * they lie in it, it is taken again from the replay, so the copy reads them with the picture as the PS1's reads the HUD in its frame
         * buffer. Read from the live drawing, a darkening copy (Game Over's) left the HUD figure and the gauges' pieces over black lit (black
         * is transparent to it) and dropped them at once elsewhere. */
        if (captured && (!retained_capture || with_records))
            pc_vk_hw_capture(1, cap[0], cap[1], cap[2], cap[3]);
        /* A copy of the other frame buffer (MENU5's afterimage) reads the frame drawn there just before this one, as composed at its own
         * moment with the records drawn in (the Map's rooms; keep_frame): the live capture has the game's packets only. (Rows past that
         * picture keep the capture's.) */
        int part[4], kept_at[2], slot;
        if (captured && op_reads_other_frame(b, o) && (slot = kept_part(b->seq - 1, texels, part, kept_at)) >= 0)
            pc_vk_hw_capture_kept(slot, kept_at[0], kept_at[1], part[0], part[1], part[2], part[3]);
#else
        (void)with_records;
#endif
        int count = op->count;
        bake_replay = 1;
        if (count && composition && op->blend < 0)
            replay_bake_under(scratch, count, clip, 0, 0, 0, 0);
        bake_replay = 0;
        if (count)
            draw_batch(replay.fbo, scratch, count, op->blend, clip);
    }
    render_gain(NULL);
    occlusion_on = occlusion_was;
    surface_valid = surface_was;
    memcpy(occlusion_rect, occlusion_rect_was, sizeof occlusion_rect);
}

/* The display being presented (present_service.h: the frame on show and the part of it shown, in its units), for the replay: where it lies
 * in the target (display_rect, shown_rect) is placed here. */
void pc_hw_set_display(const pc_present_display* display)
{ PC_HW_METER(set_display);
    if (photo_restored || photo_preparing)
        return;
    pc_present_display_place(display, display_rect);
    widescreen_picture(display_rect);
    memcpy(shown_rect, display_rect, sizeof shown_rect);
    screen_display(display_rect[0], display_rect[1], display_rect[2], display_rect[3]);
    /* Widescreen: the target's picture is not the CPU's (2D compressed or
     * spread over the view only here), so whatever reads the frame buffer
     * (screen copies sampled as textures, StoreImage) takes it from the
     * target. */
    if (hw_n && cover_enabled())
        mark_stale_kind(display_rect, STALE_PLACED);
}
/* Developer RPC (ui_upscale redraw): draw the newest recorded frame again,
 * as recorded (t = 1), into the replay target, so drawing options can be
 * compared on the very same frame. `area`: the drawing area it covers. */
static int force_replay, replay_ui_composed;
static int redraw_present_ui(const recording* shown);
static int redraw_text = 1; /* pc_hw_redraw draws the held-back text into the picture */
/* RPC ui_upscale {redraw, scene: true}: pc_hw_redraw draws the frame's own draws alone, from its opening (no records, no held text): what the
 * live target holds for it (a test's oracle of the opening, ui_text_smoke.py). */
int pc_hw_redraw_scene;
int pc_hw_redraw_now(int area[4])
{ PC_HW_METER(redraw);
    if (!pc_hw_active)
        return -1;
    flush();
    sync_blend_format();
    static const int everywhere[4] = { -4096, -4096, 8192, 8192 };
    int overlap;
    recording* b = &recordings[newest];
    const recorded_op* op = recording_op(b, everywhere, 0, &overlap);
    if (!op || !recording_composable(b))
        return -1;
    op_area(op, area);
    /* A developer option can change the colour format while paused. The
     * image operations convert the retained colours to the new target. */
    /* The UI is composed from its records as the presented frame is (speech and
     * the other UI draws have no place in the retained operations). */
    pc_ui_text_frame(); /* (the lines report: this picture's own presented text, in the buffer redrawn) */
    int shown_was[2] = { shown_rect[0], shown_rect[1] };
    shown_rect[0] = area[0], shown_rect[1] = area[1]; /* (the buffer redrawn: the displayed one may be the other) */
    /* A frame drawn with the PS1 glyphs has no icons to change: its text and sprites are looked up again here, and
     * would take a prompt mode set since as icons. */
    pc_button_prompts_replay(b->prompts_family != 0);
    replay_ui_composed = !pc_hw_redraw_scene && compose_frame(&recordings[previous], b, 1.0f);
    int ui_drawn = replay_ui_composed;
    if (!replay_ui_composed) { /* (bands that blend over the finished scene: drawn over it as presenting does) */
        replay_frame(&recordings[previous], b, 1.0f, NULL);
        ui_drawn = !pc_hw_redraw_scene && redraw_present_ui(b);
    }
    pc_button_prompts_replay(1);
    shown_rect[0] = shown_was[0], shown_rect[1] = shown_was[1];
    /* Text held back for the window: drawn into the picture (as it would be). With the UI composed from its records that is the composed
     * image's own overlay (the scene's text and the records' glyphs in their order: a damage number's font digits are there alone). */
    if (redraw_text && !pc_hw_redraw_scene) {
        if (ui_drawn)
            swap_ui_overlay();
        if (overlay_count) {
            memset(overlay_pick, 1, (size_t)overlay_count);
            overlay_draw_picked(replay.fbo, 0, NULL);
        }
        if (ui_drawn)
            swap_ui_overlay();
    }
    ms_end();
    ui_image.valid = 0;
    force_replay = 1; /* the next interpolated image is drawn afresh */
    return 0;
}
/* Developer RPC (redraw {present: true}): pc_hw_redraw, then present that
 * image (B's drawing area of the replay target) until the game draws a new
 * frame: a paused game shows the same frame under each drawing option
 * (anti-aliasing comparisons, aa_smoke.py). */
static int redraw_shown, redraw_origin[2];
int pc_hw_redraw_present_now(void)
{ PC_HW_METER(redraw_present);
    int area[4];
    redraw_text = 0; /* (presented: the overlay draws it, at the window's resolution) */
    int failed = pc_hw_redraw(area);
    redraw_text = 1;
    if (failed)
        return -1;
    redraw_shown = 1;
    redraw_origin[0] = area[0], redraw_origin[1] = area[1];
    return 0;
}
/* ---- the text overlay, presented (gl_present.c, vk_present.c) ---- */
static const char* overlay_vertex_source =
    "#version 330 core\n"
    "layout(location = 0) in vec3 a_pos;\n"
    "layout(location = 1) in uvec4 a_color;\n"
    "layout(location = 2) in uvec2 a_uv;\n"
    "layout(location = 3) in uvec2 a_page;\n"
    "layout(location = 4) in uint a_window;\n"
    "layout(location = 5) in vec4 a_normal;\n"
    "layout(location = 6) in uvec4 a_bounds;\n"
    "layout(location = 7) in ivec2 a_ui;\n"
    "uniform vec4 rect;\n" /* the presented area: x, y, width, height (VRAM pixels) */
    "out vec3 v_color;\n"
    "out vec2 v_uv;\n"
    "flat out uvec4 v_state;\n"
    "flat out uvec4 v_bounds;\n"
    "flat out ivec2 v_ui;\n"
    "smooth out float v_fade;\n" /* FLAG_FADE: the opacity, per vertex (a menu list's end rows fade along their height) */
    "void main() {\n"
    "    v_fade = (a_color.a & 128u) != 0u ? clamp(a_normal.x, 0.0, 1.0) : 1.0;\n"
    "    v_color = vec3(a_color.rgb) / 255.0;\n"
    "    v_uv = vec2(a_uv);\n"
    "    v_state = uvec4(a_color.a, a_page, a_window);\n"
    "    v_bounds = a_bounds;\n"
    "    v_ui = a_ui;\n"
    "    vec2 p = (a_pos.xy - rect.xy) / rect.zw;\n"
    "    gl_Position = vec4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);\n" /* the area's top row at the top */
    "}\n";
static const char* overlay_fragment_source =
    "#version 330 core\n"
    "in vec3 v_color;\n"
    "in vec2 v_uv;\n"
    "flat in uvec4 v_state;\n"
    "flat in uvec4 v_bounds;\n"
    "flat in ivec2 v_ui;\n"
    "smooth in float v_fade;\n"
    "uniform usampler2D vram;\n"
    "uniform usampler2D ui_atlas;\n"
    "uniform int ui_scale;\n"
    "uniform int pass;\n" /* 4: opaque texels "over", 5: translucent texels by the PS1 mode, 6: the depth view (pixels covered whole, opaque: its 2D colour) */
    "uniform float text_factor;\n"
    "uniform vec3 darkening;\n" /* stem darkening (pc_ui_text_darkening) */
    "out vec4 color;\n"
    "uint fetch(int x, int y) { return texelFetch(vram, ivec2(x & 1023, y & 511), 0).r; }\n"
    "vec3 rgb(uint t) { return vec3(float(t & 31u), float((t >> 5) & 31u), float((t >> 10) & 31u)); }\n"
    PC_GLSL_TEXT_DIST
    "void main() {\n"
    "    vec2 footprint = fwidth(v_uv);\n"
    "    uint flags = v_state.x, clut = v_state.z;\n"
    "    ivec2 lo = ivec2(v_bounds.xy), hi = max(ivec2(v_bounds.zw), lo);\n"
    "    int s = ui_scale;\n"
    "    ivec2 o = v_ui * s;\n"
    "    ivec2 q = clamp(ivec2(floor(v_uv * float(s) + 0.0001)), lo * s, (hi + 1) * s - 1);\n"
    "    uint t = texelFetch(ui_atlas, q + o, 0).r;\n"
    "    if ((t & 0x80000000u) == 0u) discard;\n"
    "    float d = text_distance(ui_atlas, v_uv * float(s), lo * s, (hi + 1) * s - 1, o);\n"
    "    vec3 texel;\n"
    "    float w = max(max(footprint.x, footprint.y), 1.0 / 256.0);\n"
    "    float alpha = text_colour(t, d + text_darken(t, w, darkening), w, clut, false, texel, t);\n"
    "    if (alpha < 0.002 || t == 0u) discard;\n"
    "    bool semi = (flags & 4u) != 0u && (t & 0x8000u) != 0u;\n"
    "    if ((pass == 4 && semi) || (pass == 5 && !semi) || (pass == 6 && (semi || alpha * v_fade < 1.0))) discard;\n"
    "    vec3 c = pass == 6 ? vec3(0.6, 0.0, 0.6)\n" /* (show_depth's UI magenta) */
    "           : (flags & 2u) != 0u ? texel / 31.0 : min(texel * v_color * (255.0 / 128.0), 31.0) / 31.0;\n"
    "    color = vec4(c, alpha * (pass == 5 ? text_factor : 1.0) * v_fade);\n"
    "}\n";
static GLuint overlay_program;
static GLint u_overlay_rect, u_overlay_scale, u_overlay_pass, u_overlay_factor, u_overlay_darkening;
/* One run of held-back triangles of one blend, over the presented picture
 * (GL: the bound framebuffer and viewport; clip: the drawing area, window
 * pixels from the view's top-left). */
static void overlay_present_gl(const hw_vertex* v, int count, int blend, const float* rect, const float* clip, int depth_view)
{
    if (!overlay_program) {
        static int failed;
        if (failed)
            return;
        overlay_program = pc_gl_program(overlay_vertex_source, overlay_fragment_source);
        if (!overlay_program) {
            failed = 1;
            fprintf(stderr, "[gl] text overlay unavailable (its shader did not build)\n");
            return;
        }
        u_overlay_rect = gl_GetUniformLocation(overlay_program, "rect");
        u_overlay_scale = gl_GetUniformLocation(overlay_program, "ui_scale");
        u_overlay_pass = gl_GetUniformLocation(overlay_program, "pass");
        u_overlay_factor = gl_GetUniformLocation(overlay_program, "text_factor");
        u_overlay_darkening = gl_GetUniformLocation(overlay_program, "darkening");
        gl_UseProgram(overlay_program);
        gl_Uniform1i(gl_GetUniformLocation(overlay_program, "vram"), 0);
        gl_Uniform1i(gl_GetUniformLocation(overlay_program, "ui_atlas"), 2);
    }
    GLint view[4];
    gl_GetIntegerv(GL_VIEWPORT, view);
    gl_UseProgram(overlay_program);
    gl_ActiveTexture(GL_TEXTURE0);
    gl_BindTexture(GL_TEXTURE_2D, native_texture);
    gl_ActiveTexture(GL_TEXTURE2);
    gl_BindTexture(GL_TEXTURE_2D, pc_ui_upscale_gl_texture());
    gl_ActiveTexture(GL_TEXTURE0);
    gl_Uniform4f(u_overlay_rect, rect[0], rect[1], rect[2], rect[3]);
    gl_Uniform1i(u_overlay_scale, pc_ui_upscale_draw_factor());
    float darkening[3];
    pc_ui_text_darkening(darkening);
    gl_Uniform3f(u_overlay_darkening, darkening[0], darkening[1], darkening[2]);
    gl_BindVertexArray(vertex_array);
    gl_BindBuffer(GL_ARRAY_BUFFER, vertex_buffer);
    gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(count * sizeof(hw_vertex)), v, GL_STREAM_DRAW);
    gl_Disable(GL_DEPTH_TEST);
    gl_Enable(GL_SCISSOR_TEST);
    int x0 = (int)floorf(clip[0]), x1 = (int)ceilf(clip[2]), y0 = (int)floorf(clip[1]), y1 = (int)ceilf(clip[3]);
    gl_Scissor(view[0] + x0, view[1] + view[3] - y1, x1 - x0, y1 - y0); /* (GL: rows from the bottom) */
    gl_Enable(GL_BLEND);
    gl_BlendEquation(GL_FUNC_ADD);
    gl_BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    gl_Uniform1i(u_overlay_pass, depth_view ? 6 : 4);
    gl_DrawArrays(GL_TRIANGLES, 0, count);
    int mode = blend - BLEND_TEXT;
    if (mode < 4 && !depth_view) {
        gl_BlendEquation(mode == 2 ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD);
        gl_BlendFuncSeparate(GL_SRC_ALPHA, mode == 0 ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE, GL_ZERO, GL_ONE);
        gl_Uniform1f(u_overlay_factor, mode == 0 ? 0.5f : mode == 3 ? 0.25f : 1.0f);
        gl_Uniform1i(u_overlay_pass, 5);
        gl_DrawArrays(GL_TRIANGLES, 0, count);
        gl_BlendEquation(GL_FUNC_ADD);
    }
    gl_Disable(GL_BLEND);
    gl_Disable(GL_SCISSOR_TEST);
    gl_BindVertexArray(0);
    gl_UseProgram(0);
}

/* The held-back text inside the presented area, at the window's resolution
 * (the presenters, before the brightness curve: into the bound framebuffer
 * and viewport, GL; into the open rendering, view (view_x, view_y) view_w x
 * view_h of the window image, or of the brightness input with to_view,
 * Vulkan). */
/* The strings of the text overlay (overlay_triangle.run): each one's leftmost glyph among the triangles the image shows is its reference; the
 * others are placed on the window's pixels at their distance from it, rounded (the same whole pixels wherever the string is), so the gaps inside a word do not
 * change as the string moves by a fraction of a pixel (pc_hw_text_overlay; each glyph rounding by itself shifted them by a pixel). */
typedef struct {
    uint32_t run;
    float at, snapped; /* the reference's left edge in window pixels from the view's left, unsnapped and snapped */
} run_ref;
#define RUN_REFS 2048
static run_ref run_ref_table[RUN_REFS];
static const run_ref* run_refs_find(uint32_t run)
{
    for (int probe = 0, s = (int)(run * 2654435761u >> 21); probe < 16; probe++, s = (s + 1) & (RUN_REFS - 1))
        if (run_ref_table[s].run == run)
            return &run_ref_table[s];
        else if (!run_ref_table[s].run)
            return NULL;
    return NULL;
}
static void run_refs_make(const float rect[4], int view_w, uint32_t drop)
{
    memset(run_ref_table, 0, sizeof run_ref_table);
    float sx = (float)view_w / rect[2];
    for (int i = 0; i < overlay_count; i++) {
        const overlay_triangle* o = &overlay[i];
        if (!o->run || (o->v[0].window & drop))
            continue;
        int s = (int)(o->run * 2654435761u >> 21), probe = 0;
        while (probe < 16 && run_ref_table[s].run && run_ref_table[s].run != o->run)
            probe++, s = (s + 1) & (RUN_REFS - 1);
        if (probe == 16)
            continue; /* (full here) */
        float at = (fminf(o->run_left, fminf(o->v[0].x, fminf(o->v[1].x, o->v[2].x))) - rect[0]) * sx;
        if (!run_ref_table[s].run || at < run_ref_table[s].at) { /* (the reference is the string's leftmost glyph, held or baked under a later draw:
                                                                  * the same one whatever the order the glyphs come in) */
            run_ref_table[s].run = o->run;
            run_ref_table[s].at = at;
            run_ref_table[s].snapped = roundf(at);
        }
    }
}
static void draw_text_overlay(int view_x, int view_y, int view_w, int view_h, int to_view, int depth_view)
{ PC_HW_METER(text_overlay);
    if (!pc_hw_active || !overlay_count || view_w <= 0 || view_h <= 0 || shown_rect[2] <= 0 || shown_rect[3] <= 0)
        return;
    const int* r = shown_rect;
    float rect[4] = { (float)r[0], (float)r[1], (float)r[2], (float)r[3] };
    ++overlay_frames;
    uint32_t drop = PC_UI_DRAW_SETTING(text, pc_ui_text) == PC_UI_TEXT_FONT ? (PC_UI_DRAW_SETTING(layout, pc_ui_text_layout) == PC_UI_TEXT_LAYOUT_LINE ? TEXT_TAG_GLYPH | TEXT_TAG_CELL
                                                                                                 : TEXT_TAG_GLYPH | TEXT_TAG_LINE)
                                                  : TEXT_TAG_CELL | TEXT_TAG_LINE;
    static hw_vertex v[MAX_VERTICES];
    int n = 0, blend = 0, clip[4] = { 0, 0, 0, 0 }, snap_pair = -1;
    unsigned memo[2] = { ~0u, 0 };
    float snap_delta[2] = { 0, 0 };
    run_refs_make(rect, view_w, drop);
    /* The held text is drawn after the grade pass, which fades the picture: the text the game drew before its fade quad takes the same
     * level (its colour scaled; the digits of the HUD stayed lit over a room exit's black). */
    float text_fade = fade_image_on ? fade_image : present_fade;
    text_fade = text_fade > 0.0f ? fminf(text_fade, 1.0f) : 0.0f;
    for (int i = 0; i <= overlay_count; i++) {
        const overlay_triangle* o = i < overlay_count ? &overlay[i] : NULL;
        if (o && (o->box[2] <= r[0] || o->box[0] >= r[0] + r[2] || o->box[3] <= r[1] || o->box[1] >= r[1] + r[3]
                     || (o->v[0].window & drop)))
            continue;
        if (n && (!o || o->blend != blend || memcmp(o->clip, clip, sizeof clip) || n + 3 > MAX_VERTICES)) {
            /* The drawing area in window pixels from the view's top-left. */
            float sx = view_w / rect[2], sy = view_h / rect[3];
            float area[4] = { (clip[0] - rect[0]) * sx, (clip[1] - rect[1]) * sy, (clip[0] + clip[2] - rect[0]) * sx,
                (clip[1] + clip[3] - rect[1]) * sy };
            area[0] = fmaxf(area[0], 0), area[1] = fmaxf(area[1], 0);
            area[2] = fminf(area[2], (float)view_w), area[3] = fminf(area[3], (float)view_h);
            if (area[2] > area[0] && area[3] > area[1]) {
                unresolved_batch(v, n, 1);
#ifdef ROOD_VULKAN
                if (pc_vk_on())
                    pc_vk_hw_text_overlay(v, n, depth_view ? -1 : blend - BLEND_TEXT, rect, area, view_x, view_y, to_view);
                else
#endif
                    overlay_present_gl(v, n, blend, rect, area, depth_view);
                overlay_presented += n / 3;
            }
            n = 0;
        }
        if (!o)
            break;
        blend = o->blend;
        memcpy(clip, o->clip, sizeof clip);
        memcpy(v + n, o->v, sizeof o->v);
        if (text_fade > 0.0f && o->order && (fade_held || o->order < present_fade_order))
            for (int k = 0; k < 3; k++)
                v[n + k].r = (uint8_t)(v[n + k].r * (1.0f - text_fade)), v[n + k].g = (uint8_t)(v[n + k].g * (1.0f - text_fade)),
                v[n + k].b = (uint8_t)(v[n + k].b * (1.0f - text_fade));
        /* Distance texels read only their CLUT: from the palette resource, made current before the present drew (pc_hw_text_overlay_prepare;
         * OpenGL: the VRAM image). */
        held_text_resolve(v + n, memo);
        ++tex_stat_overlay_at(memo[1]);
        if (PC_UI_DRAW_SETTING(snap, pc_ui_text_snap) && (o->v[0].window & (TEXT_TAG_GLYPH | TEXT_TAG_CELL | TEXT_TAG_LINE))) {
            /* ui_text_snap: a glyph (its quad: this triangle and the next that shares an edge with it) starts on a whole window
             * pixel, moved by under half of one, so a thin stem is the same wherever the letter falls. A string (the glyphs of a run) is snapped as one:
             * its first glyph's place once, each other glyph at its distance from that, rounded. */
            float sx = (float)view_w / rect[2], sy = (float)view_h / rect[3];
            if (i != snap_pair) {
                const overlay_triangle* q = i + 1 < overlay_count ? &overlay[i + 1] : NULL;
                int shared = 0;
                if (q && q->blend == o->blend && q->v[0].window == o->v[0].window && !memcmp(q->clip, o->clip, sizeof o->clip))
                    for (int a = 0; a < 3; a++)
                        for (int b = 0; b < 3; b++)
                            shared += o->v[a].x == q->v[b].x && o->v[a].y == q->v[b].y;
                float x0 = fminf(o->v[0].x, fminf(o->v[1].x, o->v[2].x)), y0 = fminf(o->v[0].y, fminf(o->v[1].y, o->v[2].y));
                if (shared >= 2) {
                    x0 = fminf(x0, fminf(q->v[0].x, fminf(q->v[1].x, q->v[2].x)));
                    y0 = fminf(y0, fminf(q->v[0].y, fminf(q->v[1].y, q->v[2].y)));
                    snap_pair = i + 1;
                }
                float at = (x0 - rect[0]) * sx, snapped = roundf(at);
                const run_ref* ref = o->run ? run_refs_find(o->run) : NULL;
                if (ref)
                    snapped = ref->at == at ? ref->snapped : ref->snapped + floorf(at - ref->at + 0.5f + RUN_TIE);
                snap_delta[0] = (snapped / sx + rect[0]) - x0;
                snap_delta[1] = (roundf((y0 - rect[1]) * sy) / sy + rect[1]) - y0;
            }
            for (int k = 0; k < 3; k++)
                v[n + k].x += snap_delta[0], v[n + k].y += snap_delta[1];
        }
        if (glyph_log_on && o->glyph.piece >= 0) {
            uint32_t count = __atomic_load_n(&glyph_log_count, __ATOMIC_RELAXED);
            if (count < GLYPH_LOG_MAX) {
                glyph_record* g = &glyph_log[count];
                float sx = (float)view_w / rect[2], sy = (float)view_h / rect[3];
                g->path = 1, g->id = o->glyph.call, g->call = overlay_frames, g->vsync = pc_vsync_count(), g->tag = o->v[0].window;
                g->piece = o->glyph.piece, g->image = o->glyph.image;
                g->x = (fminf(v[n].x, fminf(v[n + 1].x, v[n + 2].x)) - rect[0]) * sx, g->y = (fminf(v[n].y, fminf(v[n + 1].y, v[n + 2].y)) - rect[1]) * sy;
                __atomic_store_n(&glyph_log_count, count + 1, __ATOMIC_RELEASE);
            } else
                ++glyph_log_dropped;
        }
        n += 3;
    }
    (void)view_x, (void)view_y, (void)to_view;
}
static int ui_overlay_selected;

/* Before the presenter opens the rendering the held text is drawn in (vk_present.c): the text's palettes made current, the uploads outside any
 * rendering. */
void pc_hw_text_overlay_prepare(void)
{
    if (!pc_hw_active)
        return;
    if (ui_overlay_selected)
        swap_ui_overlay();
    held_text_prepare(0);
    if (ui_overlay_selected)
        swap_ui_overlay();
}
void pc_hw_text_overlay(int view_x, int view_y, int view_w, int view_h, int to_view, int depth_view)
{
    if (ui_overlay_selected)
        swap_ui_overlay();
    ++tex_no_fill; /* (inside the presenter's rendering: no upload, no flush) */
    draw_text_overlay(view_x, view_y, view_w, view_h, to_view, depth_view);
    --tex_no_fill;
    if (ui_overlay_selected)
        swap_ui_overlay();
}

void pc_hw_text_overlay_stats_now(long* held, long* baked, long* presented, long* own)
{ PC_HW_METER(text_overlay_stats);
    *held = overlay_on ? overlay_count : -1, *baked = overlay_baked, *presented = overlay_presented, *own = overlay_baked_own;
}

/* The display area (RPC ui_upscale reports it for crops of gpu_dump). */
void pc_hw_display_rect_now(int r[4]) { PC_HW_METER(display_rect); memcpy(r, display_rect, sizeof display_rect); }
/* RPC graphics recorded_frames: the newest game frame's ops by the frame their drawing area is in, and its batches by the frame what they
 * sample is in ([0]: none, [1 + frame]). */
void pc_hw_recorded_frames_now(int counts[2][PC_FRAME_COUNT + 1])
{ PC_HW_METER(recorded_frames);
    memset(counts, 0, 2 * sizeof *counts);
    const recording* b = &recordings[newest];
    for (int o = 0; o < b->op_count; o++) {
        const recorded_op* op = &b->ops[o];
        if (op->fill == RECORDED_UI)
            continue;
        ++counts[0][op->frame + 1];
        if (!op->fill && op->sampled[2] > op->sampled[0] && op->sampled[3] > op->sampled[1])
            ++counts[1][op->sampled_frame + 1];
    }
}
/* After pc_hw_target: the origin of the area to present from the target it
 * returned (an interpolated frame of a double-buffered game is B's
 * off-screen area, not the displayed one). */
void pc_hw_present_origin(int* x, int* y)
{ PC_HW_METER(present_origin);
    *x = shown_rect[0], *y = shown_rect[1];
}
/* Finish the frame's drawing; returns the scaled target for presentation
 * (and pc_hw_present_origin the area to present from it). With
 * interpolation, the vsyncs between two frames show the newest frame B
 * blended from the frame A before it by t = vsyncs into A..B / (B's interval
 * after A): at 30 fps 1/2 then B, at 15 fps 1/4, 1/2, 3/4, B, so motion
 * stays even whatever the game's frame rate (cutscenes vary). */
extern unsigned pc_vsync_count(void);
extern unsigned pc_ph_vsync(void) __attribute__((weak)); /* present_header.c: the present's own vsync inside a present */
#define PH_VSYNC() (pc_ph_vsync ? pc_ph_vsync() : pc_vsync_count())
static GLuint hw_target(void);
static GLuint present_ui(GLuint source);
int pc_hw_present_lists_now(uint32_t* lists, int max, float* t);
GLuint pc_hw_target(void)
{ PC_HW_METER(target);
    GLuint target = hw_target();
    if (render_anim_trace_remaining() > 0) {
        uint32_t lists[64];
        float t;
        int n = pc_hw_present_lists(lists, 64, &t);
        if (render_anim_trace_effects) {
            n += render_effect_lists(lists + n, 64 - n);
        }
        render_anim_trace_present(PH_VSYNC(), presenting_replay, t, lists, n);
    }
    if (render_vertex_trace_remaining() > 0) {
        uint32_t lists[64];
        float t;
        pc_hw_present_lists(lists, 64, &t);
        extern int pc_hw_present_all_lists_now(uint32_t*, int);
        render_vertex_trace_present(PH_VSYNC(), t, lists, pc_hw_present_all_lists_now(lists, 64));
    }
    return present_ui(target);
}
/* Game frames finished so far: the frame a presented picture shows (film
 * grain's seed, post.h: the same on interpolated presents and redraws). */
static unsigned frame_serial;
unsigned pc_hw_frame_serial(void) { PC_HW_METER(frame_serial); return frame_serial; }
/* The vsync's end: what was drawn since the last one is a finished frame. */
static int recording_area_shift(const recording* a, const recording* b, int shift[2]);
/* Recording `b` (just closed; `a` the one before it) composed again at its own moment with its records and its buffer's area kept
 * (kept_frames), when it copies the other frame buffer: the frame after it reads it.
 *
 * The compose is the frame's own at t = 1, not the image presented last (an in-between) nor the frame skipped: every per-image state the
 * replay and the records' draw read is set to that moment for it and put back after. Checked: shown_rect (b's buffer); presenting_replay 0
 * and present_blend 1 (the frame as drawn, as present_ui composes the frame on screen); present_fade, present_fade_order, present_fade_rect,
 * present_world, present_menu_model (b's own: figure_fade_of, the text overlay); fade_image_on, fade_image, fade_held off and image_fade_time
 * -1 (at the frame: the in-between fade layers); pc_ui_text_between 1 (an image that is not the tick's: the typography's column memory is
 * not taught by it). ui_over_fade and its order are 0 between images (present_ui sets them for its own draw only); pc_present_phase is read
 * by the title menu's pose alone, in present_ui. Not kept during a photo's restored or prepared picture. */
static void keep_frame(const recording* a, const recording* b)
{
#ifdef ROOD_VULKAN
    int reads = 0, shift[2];
    for (int o = 0; o < b->op_count && !reads; ++o)
        reads = op_reads_other_frame(b, o);
    if (!pc_vk_on() || !reads || !b->valid || photo_restored || photo_preparing || !recording_composable(b)
        || recording_area_shift(a, b, shift) < 0)
        return;
    int rect[4] = { display_rect[0] + shift[0], display_rect[1] + shift[1], display_rect[2], display_rect[3] };
    if (rect[0] < 0 || rect[1] < 0 || rect[2] <= 0 || rect[3] <= 0 || rect[0] + rect[2] > 1024 || rect[1] + rect[3] > 512)
        return;
    const struct {
        int shown[4], replaying, image_on, held, world, menu_model, between;
        float blend, fade, fade_rect[4], image, time;
        uint64_t fade_order;
    } was = { { shown_rect[0], shown_rect[1], shown_rect[2], shown_rect[3] }, presenting_replay, fade_image_on, fade_held, present_world,
        present_menu_model, pc_ui_text_between, present_blend, present_fade,
        { present_fade_rect[0], present_fade_rect[1], present_fade_rect[2], present_fade_rect[3] }, fade_image, image_fade_time, present_fade_order };
    memcpy(shown_rect, rect, sizeof shown_rect);
    presenting_replay = 0, present_blend = 1.0f;
    present_fade = b->fade, present_fade_order = b->fade_order, memcpy(present_fade_rect, b->fade_rect, sizeof present_fade_rect);
    present_world = b->world, present_menu_model = b->menu_model;
    fade_image_on = 0, fade_image = 0.0f, fade_held = 0, image_fade_time = -1.0f;
    pc_ui_text_between = 1;
    if (!compose_frame(b, b, 1.0f))
        replay_frame(b, b, 1.0f, NULL);
    ms_end();
    memcpy(shown_rect, was.shown, sizeof shown_rect);
    presenting_replay = was.replaying, present_blend = was.blend;
    present_fade = was.fade, present_fade_order = was.fade_order, memcpy(present_fade_rect, was.fade_rect, sizeof present_fade_rect);
    present_world = was.world, present_menu_model = was.menu_model;
    fade_image_on = was.image_on, fade_image = was.image, fade_held = was.held, image_fade_time = was.time;
    pc_ui_text_between = was.between;
    force_replay = 1, ui_image.valid = 0; /* (the replay target holds this picture now, not the image drawn last) */
    /* (a slot by recording: the oldest goes, the frame on screen and the one before it stay) */
    int slot = 0;
    for (int i = 1; i < 3; ++i)
        if (!kept_frames[i].valid ? kept_frames[slot].valid : kept_frames[slot].valid && kept_frames[i].seq < kept_frames[slot].seq)
            slot = i;
    kept_frames[slot].valid = pc_vk_hw_keep_frame(slot, rect[0], rect[1], rect[2], rect[3]);
    kept_frames[slot].seq = b->seq;
    int place[4];
    kept_frames[slot].frames = hw_frames;
    kept_frames[slot].frame = pc_frames_holding_in(&hw_frames, rect, -1, place); /* (the buffer's frame: what lies there) */
    for (int i = 0; i < 4; ++i)
        kept_frames[slot].local[i] = rect[i] - (kept_frames[slot].frame >= 0 && i < 2 ? place[i] : 0);
#else
    (void)a, (void)b;
#endif
}
/* RPC render_stats "stale_outside" (PC_RQ_STATS: on the renderer's side, every record before applied): the stale cells meeting no
 * frame in use (none: texture space is the texture memory's alone). */
int pc_hw_cells_stale_outside(void)
{
    int kept[SPACE_PARTS][4], n = live_parts(0, 0, 1024, 512, kept);
    return pc_stale_outside(&cstale, (const int (*)[4])kept, n, 0);
}
/* `rec` begins a frame: nothing in it, its opening the target as it is now. */
static void open_recording(recording* rec)
{
    ms_end(); /* (the opening is the target with what MSAA's twins drew resolved into it: whoever opens a frame, mid-frame too) */
    fit_recording(rec);
    rec->vertex_count = rec->triangle_count = rec->op_count = rec->overflow = rec->writes = rec->wire_count = rec->segment_count = 0;
    rec->screen_effect_count = rec->screen_line_count = 0;
    memset(rec->segment_of, 0, sizeof rec->segment_of);
    rec->photo_effect_bytes = rec->photo_effect_open = 0;
    rec->photo_effect_incomplete = 0;
    reset_recorded_images(&rec->observed);
    /* Both display buffers share the target. Keep the opening for
     * authored composition and developer redraw at every display rate. */
    record_image_colour(IMAGE_OPENING, 0, 0, 0, 0, 1024, 512, 0);
    rec->photo_placement_count = rec->photo_placement_open = 0;
    rec->photo_placement_incomplete = 0;
}
static void close_frame(unsigned vsync)
{
    if (text_piece_count && !text_emitting)
        text_run_flush(); /* the frame's last text is laid out (and drawn) in its own frame, with the boxes drawn in it, not with whatever the next table starts */
    recording* now = recording_now();
    if (now->op_count || now->triangle_count || now->ui_count) {
        packet_stats.stale_rects = pc_stale_cells(cstale.missing) + pc_stale_cells(cstale.placed);
        packet_stats.vram_syncs = 0; /* (the game never waits for a read-back now; the field stays: the digest and RPC render_stats carry it) */
        render_frame_end(&packet_stats);
        memset(&packet_stats, 0, sizeof packet_stats);
        finish_recording(now);
        recording_overflows += now->overflow != 0;
        now->prompts_family = pc_ui_draw_published.prompts.family;
        ++frame_serial;
        if (restore_hold && restore_stale)
            ++restore_partial, restore_whole = 0;
        else if (restore_hold && restore_whole < 2)
            ++restore_whole;
        restore_stale = 0;
        ++restore_frames;
        if (recording_derived_opening(&recordings[newest]) == &recordings[previous])
            force_replay |= adopt_derived_opening(&recordings[newest], &recordings[previous]); /* (before the frame before it is recorded over; the replay target holds it now) */
        previous = newest;
        newest = recording_index;
        pc_ui_text_recording();
        arrival[newest] = vsync;
        keep_frame(&recordings[previous], &recordings[newest]);
        recording_index = 3 - previous - newest;
        paused_text_count = 0; /* (a new frame: its own text is in it) */
        recording* next = recording_now();
        open_recording(next);
        next->seq = ++recording_serial;
        /* (what B drew with stays; and the frame before it while B derives its opening from that one: recording_derived_opening replays
         * it, here at the next close or at a present) */
        tex_frame(next->seq, recording_derived_opening(&recordings[newest]) ? recordings[previous].seq : recordings[newest].seq);
        next->fade = 0, next->fade_order = 0, next->step_fade = 0;
        next->ui_count = next->shape_count = 0;
        next->menu_model = 0;
        next->valid = 0;
        redraw_shown = 0; /* a new frame: the redrawn one is history */
    }
}
/* A vsync the window does not present (charge_skip.c): its frame ends as at
 * a present, so the next one records on its own. */
void pc_hw_skip_present_now(unsigned vsync)
{ PC_HW_METER(skip_present);
    if (!pc_hw_active)
        return;
    flush();
    ms_end(); /* MSAA: the frame complete in the target */
    close_frame(vsync);
}
/* Where frame B is in the target against the displayed area (A's, while the game shows it): 0 drawn into the displayed area itself, 1 into the
 * other buffer, `shift` from the displayed area to it (the room list's drawing area in each, else their largest draws), -1 not known. */
static int recording_area_shift(const recording* a, const recording* b, int shift[2])
{
    static const int everywhere[4] = { -4096, -4096, 8192, 8192 };
    int overlap;
    shift[0] = shift[1] = 0;
    recording_op(b, display_rect, 0, &overlap);
    if (overlap)
        return 0;
    const recorded_op* a_area = recording_op(a, display_rect, 1, &overlap);
    const recorded_op* b_area = recording_op(b, everywhere, 1, &overlap);
    if (!a_area || !b_area) {
        a_area = recording_op(a, display_rect, 0, &overlap);
        b_area = recording_op(b, everywhere, 0, &overlap);
    }
    if (!a_area || !b_area)
        return -1;
    int ac[4], bc[4];
    op_area(a_area, ac), op_area(b_area, bc);
    const int dx = bc[0] - ac[0], dy = bc[1] - ac[1];
    if (display_rect[0] + dx < 0 || display_rect[1] + dy < 0
        || display_rect[0] + dx + display_rect[2] > 1024 || display_rect[1] + dy + display_rect[3] > 512)
        return -1;
    shift[0] = dx, shift[1] = dy;
    return 1;
}
static GLuint hw_target(void)
{
    fade_image_on = 0;
    fade_held = 0;
    image_fade_time = -1.0f;
    if (photo_restored || photo_preparing)
        return presenting_replay ? replay.color : target_texture;
    if (rewind_presented) {
        recordings[newest].valid = recordings[previous].valid = 0;
        rewind_presented = 0;
    }
    /* The text held back is drawn into the target when the overlay turns off (overlay_update). With nothing drawn since the last frame was closed (a paused
     * game) that drawing is no frame of the game's: the frames on the display are presented again, their own records and pictures, with the text they held
     * drawn at the target's resolution (paused_text), until the game draws a frame (close_frame). The recording open starts afresh, from the target with the
     * text in it. */
    const recording* open = recording_now();
    const int paused_bake = overlay_on && overlay_count && !overlay_wanted() && !batch_count && !text_piece_count && !open->op_count
        && !open->triangle_count && !open->ui_count;
    if (paused_bake)
        keep_paused_text();
    const int overlay_was = overlay_on;
    overlay_update(); /* (for this view: whether the next frame's text is held back) */
    /* The in-between image is drawn once (below), its composed UI holding the frame's text for the window or drawn into it as the overlay
     * was: when that changes, it is drawn again (a paused game's toggle showed the image composed before it, the text still held back). */
    if (overlay_on != overlay_was)
        force_replay = 1, ui_image.valid = 0;
    flush();
    ms_end(); /* MSAA: the frame complete in the target */
    pc_ui_upscale_frame(pc_hw_scale); /* a presented image: the 2D cache's clock (and its atlas) */
    presenting_replay = 0, pc_ui_text_between = 0, scene_replayed = 0;
    __atomic_store_n(&vector_image_whole, vector_image, __ATOMIC_RELEASE); /* (a new presented image: the vector bubbles it draws) */
    __atomic_store_n(&vector_image, vector_image + 1 ? vector_image + 1 : 1, __ATOMIC_RELEASE);
    memcpy(shown_rect, display_rect, sizeof shown_rect);
    if (paused_bake)
        open_recording(recording_now());
    unsigned vsync = PH_VSYNC();
    close_frame(vsync);
    static unsigned cut_seen;
    int cut = cut_seen != pc_hw_history_cut; /* the first present after a skip */
    cut_seen = pc_hw_history_cut;
    present_fade = recordings[newest].fade; /* the newest frame's screen fade (interpolated below) */
    present_fade_order = recordings[newest].fade_order;
    memcpy(present_fade_rect, recordings[newest].fade_rect, sizeof present_fade_rect);
    present_menu_model = recordings[newest].menu_model;
    present_world = recordings[newest].world;
    if (redraw_shown) { /* pc_hw_redraw_present */
        shown_rect[0] = redraw_origin[0], shown_rect[1] = redraw_origin[1];
        presenting_replay = 1;
        present_blend = 1.0f;
        return replay.color;
    }
    /* The typography's column memory learns from the first image of the newest frame only, the frame's tick image, the same however many
     * images the display shows after it (ui_text.c mark_columns). */
    static unsigned taught_arrival;
    pc_ui_text_between = taught_arrival == arrival[newest];
    taught_arrival = arrival[newest];
    /* Pinned: every image is the one the display shows at the newest frame's tick (its arrival's first image, at phase 0). */
    pc_hw_pin_between = pc_hw_pin_tick && vsync != arrival[newest];
    if (pc_hw_pin_tick)
        vsync = arrival[newest];
    recording *a = &recordings[previous], *b = &recordings[newest];
    int matching = a->valid && b->valid && a->narrowing == b->narrowing && fabsf(a->h - b->h) < 0.25f * b->h;
    /* A camera cut (a jump in rotation or position) is shown as is. */
    float turn = 0, move = 0, size = 0;
    for (int i = 0; i < 3; i++) {
        move += (a->t[i] - b->t[i]) * (a->t[i] - b->t[i]);
        size += b->t[i] * b->t[i];
        for (int k = 0; k < 3; k++)
            turn = fmaxf(turn, fabsf(a->r[i][k] - b->r[i][k]));
    }
    matching = matching && turn < 0.2f && move < 0.04f * size + 64.0f * 64.0f;
    unsigned interval = arrival[newest] - arrival[previous];
    /* At 60 fps there is nothing between vsyncs to show, unless images are
     * presented between them (pc_present_rate). */
    unsigned shortest = pc_present_phase > 0 ? 1 : 2;
    const int image_fades = pc_hw_draw_interpolate && !cut && interval >= 1 && interval <= 8
        && (interval >= 2 || (pc_window_display_images && pc_window_display_images() > 1));
    if (image_fades)
        image_fade_time = pc_screen_fade_time((int)(vsync - arrival[newest]), pc_present_phase, interval);
    /* A published fade that goes on across two frames the picture cannot be replayed between (a camera cut: the menu's close, a new room): the
     * fade's level alone is the line between the two frames' published levels (a fade that starts there, A without one, shows the new picture as drawn).
     * The line runs toward B's level, so the picture under it is B's: drawn into the buffer that is not on screen, the displayed one still holds A's,
     * which the game kept under A's level (its fade is a layer here, not drawn into it: a room left behind, an actor drawn over a freed room while it
     * loaded) and which a lower level would show. Where B's area is not known, A's picture keeps A's level. A black that turns to white (or
     * white to black: levels of opposite signs) shows no picture between them: A's picture keeps A's level until B (screen_fade.h). */
    if (image_fades && !matching && a->fade != 0) {
        int shift[2];
        fade_held = a->fade * b->fade < 0;
        const int where = fade_held ? -1 : recording_area_shift(a, b, shift);
        if (where < 0)
            fade_image = a->fade;
        else {
            shown_rect[0] += shift[0], shown_rect[1] += shift[1];
            fade_image = pc_screen_fade_level(a->fade, b->fade, image_fade_time);
        }
        fade_image_on = 1;
        return target_texture;
    }
    if (!pc_hw_draw_interpolate || !matching || interval < shortest || interval > 8 || cut
        || !recording_composable(b))
        return target_texture; /* 60 fps, a cut, stale, or after a skip: the newest frame as drawn */
    /* Where B is. The game double-buffers: it draws B into the buffer that
     * is not on screen and shows A meanwhile, flipping to B when it has
     * drawn the frame after it. Then A is shown as is when B arrives, and the
     * vsyncs after that show B's area of the replay target blended from A
     * toward B (the game shows B next: no latency added). Drawn into the
     * displayed buffer itself, B is shown from its arrival, blended. */
    int shift[2];
    const int behind = recording_area_shift(a, b, shift);
    if (behind < 0)
        return target_texture;
    float t = ((float)(vsync - arrival[newest] + !behind) + pc_present_phase) / (float)interval;
    if (t <= 0.0f || (t >= 1.0f && !behind))
        return target_texture;
    /* B stays up longer than A did (the game slows down, as at an action's release): it is whole and held until the game shows it. The buffer on
     * display is still A's: shown again, the picture stepped back. */
    const int held = t >= 1.0f;
    if (held)
        t = 1.0f, vsync = arrival[newest] + interval;
    const float phase = held ? 0.0f : pc_present_phase;
    /* Present (and light, trace) B's area: its picture, G-buffer, camera and
     * object lists. */
    shown_rect[0] += shift[0], shown_rect[1] += shift[1];
    /* The same blend is drawn once (paused redraws present repeatedly). */
    static int drawn_slot = -1;
    static unsigned drawn_vsync, drawn_arrival;
    static float drawn_phase;
    if (drawn_slot != newest || drawn_vsync != vsync || drawn_arrival != arrival[newest]
        || drawn_phase != phase || force_replay) {
        force_replay = 0;
        ui_image.valid = 0;
        ++pc_hw_stats.replays;
        replay_ui_composed = compose_frame(a, b, t);
        if (!replay_ui_composed)
            replay_frame(a, b, t, NULL);
        ms_end();
        drawn_slot = newest, drawn_vsync = vsync, drawn_arrival = arrival[newest], drawn_phase = phase;
    }
    presenting_replay = 1;
    present_blend = t;
    present_fade = pc_screen_fade_level(recordings[previous].fade, recordings[newest].fade, t);
    fade_held = recordings[previous].fade * recordings[newest].fade < 0 && t < 1.0f;
    return replay.color;
}
/* Pinned (pc_hw_pin_tick): whether the image's vsync lies inside the newest frame's interval, the display blending toward it (an interval of at
 * most 8 vsyncs, as hw_target's): an image after the tick there is the tick's whole picture held (vk_present.c). Past it the game's picture is
 * still (a screen the game draws no frames under: the manual over a still picture, a load), and what moves there (the modern menus) moves on its
 * own step, as at the display's rate. */
int pc_hw_pin_live(void)
{
    const unsigned interval = arrival[newest] - arrival[previous];
    return pc_hw_pin_tick && interval >= 1 && interval <= 8 && PH_VSYNC() - arrival[newest] < interval;
}
/* Build the UI from the recording that supplied the displayed pixels. The
 * live target can show the preceding recording while the newest is offscreen. */
static const recording* ui_recording(void)
{
    if (presenting_replay)
        return &recordings[newest];
    int a, b;
    recording_op(&recordings[previous], shown_rect, 0, &a);
    recording_op(&recordings[newest], shown_rect, 0, &b);
    return b >= a ? &recordings[newest] : &recordings[previous];
}

static int continues_ui_label(const pc_ui_record* a, const pc_ui_record* b)
{
    if (a->kind != b->kind || a->actor != b->actor || memcmp(a->spread, b->spread, sizeof a->spread))
        return 0;
    if (b->kind == PC_HUD_ACTOR_WORD)
        return a->word.miss == b->word.miss && a->word.label == b->word.label
            && a->word.lowered == b->word.lowered
            && b->word.age >= a->word.age && b->word.age - a->word.age <= 4;
    return a->damage.value == b->damage.value && a->damage.sign == b->damage.sign
        && a->damage.pool == b->damage.pool && a->damage.stat == b->damage.stat
        && b->damage.age >= a->damage.age && b->damage.age - a->damage.age <= 4;
}

static void ui_cell(const pc_ui_cell* cell)
{
    if (cell->quad) { /* (its four corners as the game drew them: a slanted edge, a turned sprite, a shade corner to corner) */
        static const int order[2][3] = { { 0, 1, 2 }, { 1, 3, 2 } };
        const pc_hw_tri_decision decision = { .action = PC_HW_TRI_DRAW, .ui = 1 };
        const int code = cell->untextured ? 0x38 | (cell->semi << 1) : 0x3c | cell->raw | (cell->semi << 1);
        for (int tri = 0; tri < 2; tri++) {
            int xy[6], uv[6], rgb[9];
            for (int i = 0; i < 3; i++) {
                const int corner = order[tri][i];
                for (int k = 0; k < 2; k++) {
                    exact_xy[2 * i + k] = shown_rect[k] + cell->corner[corner][k];
                    xy[2 * i + k] = (int)exact_xy[2 * i + k];
                    uv[2 * i + k] = cell->texel[corner][k];
                }
                for (int k = 0; k < 3; ++k)
                    rgb[3 * i + k] = (cell->corner_bgr[corner] >> (k * 8)) & 255;
            }
            pc_hw_triangle_apply(xy, uv, rgb, code, cell->tpage, cell->clut, pc_tex_window_none(), shown_rect, 0, 0, &decision);
        }
        return;
    }
    const float x = shown_rect[0] + cell->x, y = shown_rect[1] + cell->y;
    const float corners[4][2] = { { x, y }, { x + cell->w, y }, { x, y + cell->h }, { x + cell->w, y + cell->h } };
    /* (the far edge is exclusive, as a sprite's is: a cell that ends at the page's edge reads up to texel 256; wrapping that to 0 ran the
     * texture backwards across the whole page) */
    const int u = cell->u, v = cell->v, u1 = u + cell->tex_w, v1 = v + cell->tex_h;
    const int texels[4][2] = { { u, v }, { u1, v }, { u, v1 }, { u1, v1 } };
    static const int order[2][3] = { { 0, 1, 2 }, { 1, 3, 2 } };
    const pc_hw_tri_decision decision = { .action = PC_HW_TRI_DRAW, .ui = 1 };
    int rgb[9];
    const int code = cell->untextured ? 0x38 | (cell->semi << 1) : 0x2c | cell->raw | (cell->semi << 1);
    const unsigned left = cell->bgr, right = cell->untextured ? cell->right_bgr : left;
    /* (a mirrored cell, its texels running backwards: the PS1's texel at the pixel's corner, as the game's own polygon takes it
     * (pc_hw_set_flipped_uv); at the pixel's centre it reads one texel past the image, the page's neighbour a bar at its edge) */
    primitive_uv_shift[0] = !cell->untextured && cell->tex_w < 0, primitive_uv_shift[1] = !cell->untextured && cell->tex_h < 0;
    for (int tri = 0; tri < 2; tri++) {
        int xy[6], uv[6];
        for (int i = 0; i < 3; i++) {
            int corner = order[tri][i];
            for (int k = 0; k < 2; k++) {
                exact_xy[2 * i + k] = corners[corner][k];
                xy[2 * i + k] = (int)corners[corner][k];
                uv[2 * i + k] = texels[corner][k];
            }
            const unsigned bgr = cell->vertical ? (corner < 2 ? left : cell->bottom_bgr) : corner & 1 ? right : left;
            for (int k = 0; k < 3; ++k)
                rgb[3 * i + k] = (bgr >> (k * 8)) & 255;
        }
        pc_hw_triangle_apply(xy, uv, rgb, code, cell->tpage, cell->clut, pc_tex_window_none(), shown_rect, 0, 0, &decision);
    }
    primitive_uv_shift[0] = primitive_uv_shift[1] = 0;
}

#include "ui/ui_dialogue_art.h"

static float ui_between(float a, float b, float time)
{
    return a + (b - a) * time;
}

static void dialogue_polygon(const struct window_rect* point, const int (*texels)[2],
    int n, unsigned color, int code, unsigned page, unsigned clut, pc_tex_window window)
{
    const pc_hw_tri_decision decision = { .action = PC_HW_TRI_DRAW, .ui = 1 };
    static const int order[2][3] = { { 0, 1, 2 }, { 1, 3, 2 } };
    for (int tri = 0; tri < n - 2; ++tri) {
        int xy[6], uv[6] = { 0 }, rgb[9];
        for (int k = 0; k < 3; ++k) {
            int index = order[tri][k];
            xy[k * 2] = (int)(exact_xy[k * 2] = shown_rect[0] + point[index].x);
            xy[k * 2 + 1] = (int)(exact_xy[k * 2 + 1] = shown_rect[1] + point[index].y);
            if (texels) {
                uv[k * 2] = texels[index][0];
                uv[k * 2 + 1] = texels[index][1];
            }
            for (int channel = 0; channel < 3; ++channel)
                rgb[k * 3 + channel] = (color >> (8 * channel)) & 255;
        }
        const int precise = has_exact;
        if (precise == 2)
            has_exact = 0; /* At a tick, join outlines to these whole-pixel edges. */
        pc_hw_triangle_apply(xy, uv, rgb, code, page, clut, window, shown_rect, 0, 0, &decision);
        has_exact = precise;
    }
}

static void dialogue_quad(float x, float y, float w, float h, unsigned color, int code, unsigned page)
{
    if (w <= 0 || h <= 0)
        return;
    const struct window_rect p[4] = { { x, y, 0, 0 }, { x + w, y, 0, 0 },
        { x, y + h, 0, 0 }, { x + w, y + h, 0, 0 } };
    dialogue_polygon(p, NULL, 4, color, code, page, 0, pc_tex_window_none());
}

extern int pc_bubble_shadow_dx, pc_bubble_shadow_dy, pc_bubble_shadow_color, pc_bubble_outline_color;
extern int pc_bubble_outline_width;

static void dialogue_line(struct window_rect a, struct window_rect b, float width, unsigned color)
{
    if (has_exact == 2 && width == 1) {
        has_exact = 0;
        pc_hw_line(shown_rect[0] + a.x, shown_rect[1] + a.y, shown_rect[0] + b.x,
            shown_rect[1] + b.y, color, color, 0, 0, shown_rect, 0);
        has_exact = 2;
        return;
    }
    float dx = b.x - a.x, dy = b.y - a.y;
    if (fabsf(dx) >= fabsf(dy)) {
        a.x += dx < 0;
        b.x += dx >= 0;
        const struct window_rect p[4] = { a, b, { a.x, a.y + width }, { b.x, b.y + width } };
        dialogue_polygon(p, NULL, 4, color, 0, 0, 0, pc_tex_window_none());
    } else {
        a.y += dy < 0;
        b.y += dy >= 0;
        const struct window_rect p[4] = { a, b, { a.x + width, a.y }, { b.x + width, b.y } };
        dialogue_polygon(p, NULL, 4, color, 0, 0, 0, pc_tex_window_none());
    }
}

/* Vector talk bubbles (ui_bubbles vector): a coverage-blended triangle of the bubble's outline, at the frame's unrounded positions (cover:
 * each corner's coverage, 0..1). */
static void dialogue_cover(const float* a, const float* b, const float* c, float ca, float cb, float cc, unsigned color)
{
    const pc_hw_tri_decision decision = { .action = PC_HW_TRI_DRAW, .ui = 1 };
    const float* corner[3] = { a, b, c };
    const float cover[3] = { ca, cb, cc };
    int xy[6], uv[6] = { 0 }, rgb[9];
    for (int k = 0; k < 3; ++k) {
        exact_xy[k * 2] = shown_rect[0] + corner[k][0], exact_xy[k * 2 + 1] = shown_rect[1] + corner[k][1];
        xy[k * 2] = (int)exact_xy[k * 2], xy[k * 2 + 1] = (int)exact_xy[k * 2 + 1];
        uv[k * 2] = (int)(cover[k] * 256.0f + 0.5f);
        for (int channel = 0; channel < 3; ++channel)
            rgb[k * 3 + channel] = (color >> (8 * channel)) & 255;
    }
    const int saved_exact = has_exact, saved_cover = exact_cover;
    has_exact = exact_cover = 1;
    pc_hw_triangle_apply(xy, uv, rgb, 0x20, 0, 0, pc_tex_window_none(), shown_rect, 0, 0, &decision);
    has_exact = saved_exact, exact_cover = saved_cover;
}
static void dialogue_cover_quad(const float* a, const float* b, const float* c, const float* d, float ca, float cb, float cc,
    float cd, unsigned color)
{
    dialogue_cover(a, b, c, ca, cb, cc, color);
    dialogue_cover(b, d, c, cb, cd, cc, color);
}

/* A closed anti-aliased stroke through a vector bubble's outline points: each segment a band (feathered both sides: coverage 1 across the
 * core, 0 at the outer rails), and where the path turns, the gap on the outer side filled by a round wedge (core and feather), so nothing
 * overlaps there; the inner sides overlap (inside the stroke). */
static void dialogue_stroke(const struct window_rect* points, const unsigned char* path, int count, float dx, float dy, unsigned color)
{
    const float width = pc_ui_bubble_outline_width(), feather = pc_ui_bubble_feather();
    float half = width * 0.5f;
    float core = half - feather * 0.5f, outer = half + feather * 0.5f, peak = 1.0f;
    if (core < 0.0f) { /* thinner than the feather: a fainter line */
        peak = width / feather;
        core = 0.0f;
        outer = feather * 0.5f;
    }
    float p[WINDOW_ART_POINTS][2];
    int n = 0;
    for (int i = 0; i < count && n < WINDOW_ART_POINTS; i++) { /* distinct points (zero-length segments dropped) */
        const float x = points[path[i]].x + dx, y = points[path[i]].y + dy;
        if (n && fabsf(x - p[n - 1][0]) < 1e-4f && fabsf(y - p[n - 1][1]) < 1e-4f)
            continue;
        p[n][0] = x, p[n][1] = y;
        ++n;
    }
    while (n > 1 && fabsf(p[0][0] - p[n - 1][0]) < 1e-4f && fabsf(p[0][1] - p[n - 1][1]) < 1e-4f)
        --n;
    if (n < 2)
        return;
    float dir[WINDOW_ART_POINTS][2];
    for (int i = 0; i < n; i++) {
        const float* a = p[i];
        const float* b = p[(i + 1) % n];
        float ex = b[0] - a[0], ey = b[1] - a[1], len = sqrtf(ex * ex + ey * ey);
        dir[i][0] = ex / len, dir[i][1] = ey / len;
    }
    for (int i = 0; i < n; i++) {
        const float* a = p[i];
        const float* b = p[(i + 1) % n];
        float nx = -dir[i][1], ny = dir[i][0];
        float r[4] = { -outer, -core, core, outer };
        float c[4] = { 0.0f, peak, peak, 0.0f };
        float A[4][2], B[4][2];
        for (int k = 0; k < 4; k++) {
            A[k][0] = a[0] + nx * r[k], A[k][1] = a[1] + ny * r[k];
            B[k][0] = b[0] + nx * r[k], B[k][1] = b[1] + ny * r[k];
        }
        for (int k = 0; k < 3; k++)
            if (k != 1 || core > 0.0f)
                dialogue_cover_quad(A[k], B[k], A[k + 1], B[k + 1], c[k], c[k], c[k + 1], c[k + 1], color);
    }
    /* Joins: the outer side's gap between the incoming and outgoing normals, a round wedge about the point. */
    float step = 2.0f * 3.14159265f / (outer * (float)pc_hw_scale * 2.0f + 8.0f);
    if (step > 0.5f)
        step = 0.5f;
    for (int i = 0; i < n; i++) {
        const float* d0 = dir[(i + n - 1) % n];
        const float* d1 = dir[i];
        float turn = d0[0] * d1[1] - d0[1] * d1[0], dot = d0[0] * d1[0] + d0[1] * d1[1];
        float angle = atan2f(turn, dot); /* > 0: turns towards +normal; the outer side is -normal */
        if (fabsf(angle) < 1e-3f)
            continue;
        float side = angle > 0 ? -1.0f : 1.0f;
        float start = atan2f(d0[0] * side, -d0[1] * side); /* the incoming normal on the outer side */
        int steps = (int)ceilf(fabsf(angle) / step);
        if (steps < 1)
            steps = 1;
        const float* c = p[i];
        for (int k = 0; k < steps; k++) {
            float t0 = start + angle * (float)k / (float)steps, t1 = start + angle * (float)(k + 1) / (float)steps;
            float e0[2] = { cosf(t0), sinf(t0) }, e1[2] = { cosf(t1), sinf(t1) };
            float i0[2] = { c[0] + e0[0] * core, c[1] + e0[1] * core }, i1[2] = { c[0] + e1[0] * core, c[1] + e1[1] * core };
            float o0[2] = { c[0] + e0[0] * outer, c[1] + e0[1] * outer }, o1[2] = { c[0] + e1[0] * outer, c[1] + e1[1] * outer };
            if (core > 0.0f)
                dialogue_cover(c, i0, i1, peak, peak, peak, color);
            dialogue_cover_quad(i0, i1, o0, o1, peak, peak, 0.0f, 0.0f, color);
        }
    }
}

/* The vector bubbles the presenter drew (ui_bubbles.c pc_ui_bubbles_get_stats, RPC ui_bubbles): images that stroked one, and each box's
 * outline bounds at its game frame as the presenter placed it (its record's rect: PS1 pixels) in the image it last drew it in. Presented
 * images are numbered (hw_target); a box is drawn when that image is the latest whole one or the one being drawn. Replays and photo
 * redraws note nothing. */
long pc_hw_vector_bubbles_drawn;
static struct {
    unsigned image;
    unsigned frame; /* the game frame of the record it was drawn from (pc_ui_dialogue game_frame: ui_bubbles.c pairs the game's points of it) */
    float bounds[4];
} vector_box[PC_DIALOGUE_BOXES];
static void note_vector_bubble(const struct window_art* art, struct window_rect end, int box, unsigned frame)
{
    if (presenting_replay || photo_restored || photo_preparing)
        return;
    __atomic_add_fetch(&pc_hw_vector_bubbles_drawn, 1, __ATOMIC_RELAXED);
    if (box < 0 || box >= PC_DIALOGUE_BOXES || end.w <= 0)
        return;
    float b[4] = { 1e9f, 1e9f, -1e9f, -1e9f };
    for (size_t i = 0; i < art->outline_count; ++i) {
        const struct window_rect q = window_art_point_at(end, art->point[art->outline[i]], 1);
        b[0] = fminf(b[0], q.x), b[1] = fminf(b[1], q.y), b[2] = fmaxf(b[2], q.x), b[3] = fmaxf(b[3], q.y);
    }
    memcpy(vector_box[box].bounds, b, sizeof b);
    vector_box[box].frame = frame;
    __atomic_store_n(&vector_box[box].image, __atomic_load_n(&vector_image, __ATOMIC_RELAXED), __ATOMIC_RELEASE);
}
int pc_hw_vector_bubble_drawn(int box, float bounds[4], unsigned* frame)
{
    if (box < 0 || box >= PC_DIALOGUE_BOXES)
        return 0;
    const unsigned image = __atomic_load_n(&vector_box[box].image, __ATOMIC_ACQUIRE);
    if (!image || (image != __atomic_load_n(&vector_image, __ATOMIC_ACQUIRE) && image != __atomic_load_n(&vector_image_whole, __ATOMIC_ACQUIRE)))
        return 0;
    memcpy(bounds, vector_box[box].bounds, 4 * sizeof *bounds);
    if (frame)
        *frame = vector_box[box].frame;
    return 1;
}

static void dialogue_frame(const pc_ui_dialogue* a, const pc_ui_dialogue* b, float t, int shadow)
{
    struct window_art art;
    const pc_ui_dialogue* form = b->state ? b : a;
    if (!window_art_decode(&art, form->frame.art, form->frame.size, form->frame.tail, form->frame.flip))
        return;
    const struct window_rect start = { a->frame.x, a->frame.y, a->frame.w, a->frame.h };
    const struct window_rect end = b->state
        ? (struct window_rect){ b->frame.x, b->frame.y, b->frame.w, b->frame.h }
        : (struct window_rect){ b->x, b->y, 0, 0 };
    struct window_rect points[WINDOW_ART_POINTS];
    for (unsigned i = 0; i < art.point_count; ++i) {
        const struct window_rect old = window_art_point_at(start, art.point[i], 1);
        const struct window_rect now = window_art_point_at(end, art.point[i], 1);
        points[i] = (struct window_rect){ ui_between(old.x, now.x, t), ui_between(old.y, now.y, t), 0, 0 };
    }
    primitive_narrowed = 0;
    has_exact = t <= 0 || t >= 1 || !memcmp(&start, &end, sizeof start) ? 2 : 1;
    const int vector = PC_UI_DRAW_SETTING(bubbles, pc_ui_bubbles) == PC_UI_BUBBLES_VECTOR;
    for (size_t i = art.face_count; i > 0; --i) {
        const struct window_art_face* face = &art.face[i - 1];
        int count = face->point[3] == 255 ? 3 : 4;
        struct window_rect p[4];
        float x = points[face->point[0]].x, y = points[face->point[0]].y;
        for (int j = 0; j < count; ++j) {
            p[j] = points[face->point[j]];
            x = fminf(x, p[j].x), y = fminf(y, p[j].y);
        }
        if (shadow) {
            for (int j = 0; j < count; ++j) {
                p[j].x += pc_bubble_shadow_dx;
                p[j].y += pc_bubble_shadow_dy;
            }
            dialogue_polygon(p, NULL, count, pc_bubble_shadow_color, 0, 0, 0, pc_tex_window_none());
            if (vector)
                continue; /* (its outline is one stroke, below) */
            const int ring[] = { 0, 1, count == 4 ? 3 : 1, 2, 0 };
            for (int j = 0; j < 4; ++j)
                dialogue_line(p[ring[j]], p[ring[j + 1]], pc_bubble_outline_width, pc_bubble_outline_color);
        } else {
            int uv[4][2];
            x = floorf(x / 64) * 64, y = floorf(y / 64) * 64;
            for (int j = 0; j < count; ++j) {
                uv[j][0] = (int)(p[j].x - x) & 255;
                uv[j][1] = (int)(p[j].y - y) & 255;
            }
            dialogue_polygon(p, uv, count, form->frame.brightness, 4, 0x17, 0x373e, pc_tex_window_box(0, 0, 64, 64)); /* (its 64-texel tile: tex_window.h) */
        }
    }
    if (vector) { /* the outline (and the shadow's) one anti-aliased stroke, ui_bubble_outline native pixels across */
        dialogue_stroke(points, art.outline, (int)art.outline_count, shadow ? (float)pc_bubble_shadow_dx : 0.0f,
            shadow ? (float)pc_bubble_shadow_dy : 0.0f, shadow ? (unsigned)pc_bubble_shadow_color : 0x303030u);
        /* (the shapes' mask, RPC ui_upscale mask: the bubble out to its stroke's outer rail, as the vector packets' triangles noted it) */
        const float reach = pc_ui_bubble_outline_width() * 0.5f + pc_ui_bubble_feather() * 0.5f;
        const float sx = shadow ? (float)pc_bubble_shadow_dx : 0.0f, sy = shadow ? (float)pc_bubble_shadow_dy : 0.0f;
        float box[4] = { 1e9f, 1e9f, -1e9f, -1e9f };
        for (size_t i = 0; i < art.outline_count; ++i) {
            const struct window_rect q = points[art.outline[i]];
            box[0] = fminf(box[0], q.x + sx), box[1] = fminf(box[1], q.y + sy), box[2] = fmaxf(box[2], q.x + sx), box[3] = fmaxf(box[3], q.y + sy);
        }
        if (box[0] <= box[2])
            pc_ui_upscale_note(shown_rect[0] + box[0] - reach, shown_rect[1] + box[1] - reach, shown_rect[0] + box[2] + reach,
                shown_rect[1] + box[3] + reach);
        if (!shadow)
            note_vector_bubble(&art, end, b->box, b->game_frame);
    } else if (!shadow) {
        for (size_t i = 0; i < art.outline_count; ++i) {
            const unsigned from = art.outline[i], to = art.outline[(i + 1) % art.outline_count];
            /* The closing edge connects from the body to the tail. Keep the
             * authored direction for the line rasterizer's half-pixel ties. */
            if (from >= art.body_count && to < art.body_count)
                dialogue_line(points[to], points[from], 1, 0x303030);
            else
                dialogue_line(points[from], points[to], 1, 0x303030);
        }
    }
    primitive_narrowed = has_exact = 1;
}

static void dialogue_band(const pc_ui_dialogue* a, const pc_ui_dialogue* b, float t)
{
    const float grown = fmaxf(0, ui_between(a->band.edge, b->band.edge, t));
    const float feather = fminf(b->band.feather_max,
        fmaxf(b->band.feather_min, 13 * b->band.lines + 4 - grown));
    const float boundary = b->band.top ? grown + 1 : 240.0f - grown;
    const float far = boundary + (b->band.top ? -feather : feather);
    const float cover = b->band.cover;
    primitive_cover = 1;
    if (b->band.top)
        dialogue_quad(-cover, -cover, shown_rect[2] + 2 * cover, far + cover, 0, 0, 0);
    else
        dialogue_quad(-cover, far, shown_rect[2] + 2 * cover, 240.0f + cover - far, 0, 0, 0);
    edge_fade_y[0] = shown_rect[1] + boundary, edge_fade_y[1] = shown_rect[1] + far;
    edge_fade_a[0] = roundf(b->band.alpha_near * 255) / 255;
    edge_fade_a[1] = roundf(b->band.alpha_far * 255) / 255;
    primitive_edge_fade = 1;
    dialogue_quad(-cover, fminf(boundary, far), shown_rect[2] + 2 * cover, feather, 0, 0, 0);
    primitive_edge_fade = primitive_cover = 0;
}

static void dialogue_header(const pc_ui_dialogue* header)
{
    float pixel_ratio = 1.0f;
    if (&pc_gl_view && pc_gl_view[2] > 0 && pc_gl_view[3] > 0)
        pixel_ratio = ((float)pc_gl_view[2] * pc_view_k(hw_n) / 320.0f)
            / ((float)pc_gl_view[3] / 240.0f);
    const pc_ui_cell cell = {
        .x = header->band.inset / pixel_ratio,
        .y = roundf(240.0f - (13 * header->band.lines + 4) + header->band.header_dy),
        .w = header->band.wh & 0xffff, .h = (unsigned)header->band.wh >> 16,
        .u = header->band.uv & 255, .v = (header->band.uv >> 8) & 255,
        .tex_w = header->band.wh & 0xffff, .tex_h = (unsigned)header->band.wh >> 16,
        .tpage = 0x0c, .clut = (unsigned)header->band.uv >> 16, .bgr = 0x808080
    };
    primitive_narrowed = 0;
    primitive_anchor = header->band.left; /* The producer selects game placement (0) or the left edge (1). */
    ui_cell(&cell);
    primitive_anchor = 0;
    primitive_narrowed = 1;
}

/* The text pieces just put in text_pieces[0..count) laid out and emitted (pieces: their infos; quads: room for count). */
static void emit_text_run(pc_ui_text_piece_info* pieces, pc_ui_text_quad* quads, int count, float shift_x, float shift_y)
{
    const uint32_t saved_tag = triangle_tag;
    text_emitting = 1;
    if (pc_ui_text_layout_on(pc_hw_scale) && pc_ui_upscale_draw_factor()) {
        triangle_tag = PC_UI_DRAW_SETTING(layout, pc_ui_text_layout) == PC_UI_TEXT_LAYOUT_LINE ? TEXT_TAG_LINE : TEXT_TAG_CELL;
        pc_ui_text_composed_run = 1;
        {
            static const int everywhere[4] = { -4096, -4096, 8192, 8192 };
            int overlap;
            const recorded_op* recorded = recording_op(&recordings[newest], everywhere, 0, &overlap); /* (the report's frame: the newest, as a redraw) */
            int at[4] = { 0 };
            if (recorded)
                op_area(recorded, at);
            pc_ui_text_report_shift = recorded ? (float)(at[0] - shown_rect[0]) : 0.0f;
        }
        pc_ui_text_layout_run(renderer_view(), pieces, count, pc_hw_scale, PC_UI_DRAW_SETTING(layout, pc_ui_text_layout), quads);
        pc_ui_text_composed_run = 0;
    } else {
        triangle_tag = 0;
        for (int i = 0; i < count; i++)
            quads[i] = (pc_ui_text_quad){ .image = -1, .x = pieces[i].x, .y = pieces[i].y };
    }
    for (int i = 0; i < count; i++) { /* (a slide lays the string out where it rests, then moves it whole: its gaps are the layout's own at any place) */
        quads[i].x += shift_x, quads[i].y += shift_y;
        text_pieces[i].info.x += shift_x, text_pieces[i].info.y += shift_y;
    }
    text_emit(count, quads);
    text_emitting = 0;
    triangle_tag = saved_tag;
    primitive_narrowed = has_exact = 1;
    primitive_anchor = 0;
    primitive_opacity = 256;
}

static void dialogue_text_draw(const pc_ui_dialogue* a, const pc_ui_dialogue* b, float t)
{
    static pc_ui_text_piece_info pieces[PC_UI_DIALOGUE_GLYPHS];
    static pc_ui_text_quad quads[PC_UI_DIALOGUE_GLYPHS];
    int count = 0;
    const pc_ui_dialogue* run = b->state ? b : a;
    const int opacity = (int)ui_between(a->text.opacity, b->text.opacity, t);
    if (opacity <= 0)
        return;
    const float ratio = run->text.fixed && run->scale > 0
        ? ui_between(a->scale, b->scale, t) / run->scale : 1;
    const float dx = run->text.fixed ? ui_between(a->x, b->x, t) - run->x * ratio : 0;
    const float dy = run->text.fixed ? ui_between(a->y, b->y, t) - run->y * ratio : 0;
    unsigned string = 1;
    for (int i = run->text.count - 1; i >= 0; --i) {
        const pc_ui_dialogue_glyph* glyph = &run->text.glyph[i];
        if (glyph->code == 143)
            continue;
        if (i == run->text.count - 1 || glyph->y != run->text.glyph[i + 1].y
            || glyph->x >= run->text.glyph[i + 1].x)
            ++string;
        const unsigned encoded = (glyph->arrow < 0 ? glyph->code : 0xbc - glyph->arrow) + 189 * glyph->bank;
        const pc_ui_text_piece_info info = {
            .x = shown_rect[0] + dx + glyph->x * ratio / 65536,
            .y = shown_rect[1] + dy + glyph->y * ratio / 65536,
            .k = glyph->scale * ratio / 65536,
            .u = (encoded % 21) * 12, .v = (encoded / 21) * 12, .h = 12,
            .tpage = run->text.fixed ? 0x0d : 0x2d, .clut = 0x3780 | ((glyph->style + 0x34) & 63),
            .clip = { shown_rect[0], shown_rect[1], shown_rect[2], shown_rect[3] },
            .string = string, .advance = glyph->advance, .align = glyph->align, .list = glyph->list
        };
        pieces[count] = info;
        text_pieces[count++] = (text_piece){ .info = info, .order = primitive_order, .frame = (int8_t)primitive_frame,
            .rgb = run->text.fixed ? glyph->brightness & 0xffffff : (glyph->brightness & 255) * 0x010101,
            .code = run->text.fixed ? 4 | ((glyph->brightness >> 24) & 3) : 4 | ((glyph->brightness >> 7) & 2),
            .is_2d = 1, .anchor = run->text.anchor, .opacity = opacity >> 8,
            .sprite = !run->text.fixed
        };
    }
    emit_text_run(pieces, quads, count, 0, 0);
}

extern float pc_ui_glide_curve, pc_ui_glide_max;

/* Where a published element's 4:3 picture holds in a wider view (hud.h PC_HUD_ANCHOR_*): the edge it keeps its distance to, else the middle it
 * compresses about (also with the widescreen layout off: the screen compresses about its centre, a screen edge is not held). */
static float ui_anchor_origin(int anchor)
{
    return !layout_enabled() ? shown_rect[2] * 0.5f
        : anchor == PC_HUD_ANCHOR_LEFT ? 0
        : anchor == PC_HUD_ANCHOR_RIGHT ? shown_rect[2] : shown_rect[2] * 0.5f;
}

static void draw_menu_hand(const pc_ui_menu_hand* hand, const recording* prior, float time, int narrowing)
{
    pc_ui_cell sprite = hand->sprite;
    const float max = PC_UI_DRAW_SETTING(glide_max, pc_ui_glide_max);
    if (time < 1) {
        for (int i = 0; i < prior->ui_count; ++i) {
            const pc_ui_record* record = &prior->ui[i];
            if (record->kind != PC_UI_MENU_HAND)
                continue;
            const pc_ui_menu_hand* before = &record->hand;
            if ((!hand->linear && before->screen != hand->screen) || before->anchor != hand->anchor || before->layer != hand->layer || before->linear != hand->linear)
                continue;
            const float dx = sprite.x - before->sprite.x, dy = sprite.y - before->sprite.y;
            if (dx * dx + dy * dy <= max * max && before->sprite.w == sprite.w && before->sprite.h == sprite.h) {
                const float left = hand->linear ? 1 - time : powf(1 - time, PC_UI_DRAW_SETTING(glide_curve, pc_ui_glide_curve));
                sprite.x -= dx * left;
                sprite.y -= dy * left;
            }
            break;
        }
    }
    const float scale = pc_view_k(narrowing);
    const float origin = ui_anchor_origin(hand->anchor);
    sprite.x = origin + (sprite.x - origin) * scale;
    sprite.w *= scale;
    ui_cell(&sprite);
}

/* A colour (0xBBGGRR) on the line from `a` to `b` at `t`. */
static unsigned menu_band_colour(unsigned a, unsigned b, float t)
{
    unsigned out = 0;
    for (int shift = 0; shift < 24; shift += 8) {
        const float from = (float)(a >> shift & 255), to = (float)(b >> shift & 255);
        out |= (unsigned)lroundf(from + (to - from) * t) << shift;
    }
    return out;
}

/* A menu row: its cells, each a straight line between the places they had at the row's key's last tick and this one's (a row that is new, or
 * whose cells are not the same ones, or that jumped farther than the hand's glide may, is at its tick's place), and its band's stops on the line
 * between the two ticks'. */
static int ui_word(const pc_ui_cell* tick, const pc_ui_cell* drawn, int count, float lift_x, float lift_y, float origin, float k, int style,
    const pc_text_typeset* typeset, int rest_dx);
static void draw_menu_row(const pc_ui_menu_row* row, const recording* prior, float time, int narrowing)
{
    (void)prior;
    unsigned char word_done[PC_UI_ROW_CELLS] = { 0 };
    float lift_x = 0, lift_y = 0, fade[4] = { 0 }; /* where the row's cells lie before this game frame's place (the straight line to it), and, for a list scrolled a place, the feather on the row that comes in at the list's end (two lines, two opacities) */
    int fading = 0;
    const int delta = row->scroll - row->prev_scroll;
    if (delta && row->slots > 0 && (delta == 1 || delta == -1) && row->prev_x == row->x && row->prev_y == row->y) {
        /* a list that scrolled a place: its rows' text came a place on at once; slide it from the place it was at (the hand's ease-out) */
        const float s = 1 - powf(1 - time, PC_UI_DRAW_SETTING(glide_curve, pc_ui_glide_curve));
        const int slot = row->key - row->first, from = slot + delta;
        const float top = row->y - slot * 16.0f;
        lift_y = delta * 16.0f * (1 - s);
        if (from < 0 || from >= row->slots) { /* (from beyond the window: the top row's top line, the bottom row's bottom line) */
            const float clear = row->scrollable == 0 ? s * 12.0f : 0.0f; /* (at the first and last page it is fully visible when settled) */
            fading = 1;
            if (from < 0)
                fade[0] = top - clear, fade[1] = 0, fade[2] = top + 12 - clear, fade[3] = 1;
            else {
                const float bottom = top + (row->slots - 1) * 16.0f;
                fade[0] = bottom + 12 + clear, fade[1] = 0, fade[2] = bottom + clear, fade[3] = 1;
            }
        }
    } else if (!delta) {
        const float dx = (float)(row->prev_x - row->x), dy = (float)(row->prev_y - row->y), max = PC_UI_DRAW_SETTING(glide_max, pc_ui_glide_max);
        if (dx * dx + dy * dy <= max * max)
            lift_x = dx * (1 - time), lift_y = dy * (1 - time); /* (a slide: the straight line from where it was) */
    }
    /* (the text moves in whole pixels of the target, so the gaps inside a string are the same on every image: the slide's step is snapped, the cells' own places are the game's) */
    if (pc_hw_scale > 0)
        lift_x = roundf(lift_x * pc_hw_scale) / pc_hw_scale, lift_y = roundf(lift_y * pc_hw_scale) / pc_hw_scale;
    const float scale = pc_view_k(narrowing);
    const float origin = ui_anchor_origin(row->anchor);
    static pc_ui_text_piece_info pieces[PC_UI_ROW_CELLS];
    static pc_ui_text_quad quads[PC_UI_ROW_CELLS];
    int glyphs = 0;
    for (int step = 0; step < 3 * row->count; ++step) { /* (the bars first, then the sprites on them (icons, digits), then the text, its glyphs last made first as the game's packets run) */
        const int pass = step / row->count, at = step % row->count, i = pass == 2 ? row->count - 1 - at : at;
        const pc_ui_cell* const given = &row->cell[i];
        if (pass != (given->glyph ? 2 : given->untextured ? 0 : 1))
            continue;
        pc_ui_cell cell = *given;
        cell.x += lift_x, cell.y += lift_y;
        if (i == row->band - 1 && time < 1) /* (the band: each stop on the line from the frame before's, a tint ramp) */
            cell.bgr = menu_band_colour(row->band_before[0], cell.bgr, time), cell.right_bgr = menu_band_colour(row->band_before[1], cell.right_bgr, time);
        if (cell.glyph) { /* (the text goes through the typography, as the dialogue's does, in the row's own order) */
            const pc_ui_text_piece_info info = {
                .x = shown_rect[0] + cell.x - lift_x, .y = shown_rect[1] + cell.y - lift_y, .k = 1,
                .u = cell.u, .v = cell.v, .h = 12, .tpage = 0x2d, .clut = cell.clut,
                .clip = { shown_rect[0], shown_rect[1], shown_rect[2], shown_rect[3] },
                .string = (unsigned)cell.line + 1, .advance = cell.advance, .align = cell.align, .list = cell.list
            };
            pieces[glyphs] = info;
            text_pieces[glyphs] = (text_piece){ .info = info, .order = primitive_order, .frame = (int8_t)primitive_frame, .rgb = cell.bgr,
                .code = 0x64 | (cell.semi ? 2 : 0), .is_2d = 1, .anchor = row->anchor, .opacity = cell.opacity ? cell.opacity : 256, .sprite = 1 };
            if (fading)
                text_pieces[glyphs].edge_fade = 1, text_pieces[glyphs].edge_y[0] = shown_rect[1] + fade[0], text_pieces[glyphs].edge_y[1] = shown_rect[1] + fade[2],
                    text_pieces[glyphs].edge_a[0] = fade[1], text_pieces[glyphs].edge_a[1] = fade[3];
            else if (cell.has_fade)
                text_pieces[glyphs].edge_fade = 1, text_pieces[glyphs].edge_y[0] = shown_rect[1] + cell.fade_y[0] + lift_y, text_pieces[glyphs].edge_y[1] = shown_rect[1] + cell.fade_y[1] + lift_y,
                    text_pieces[glyphs].edge_a[0] = cell.fade_a[0], text_pieces[glyphs].edge_a[1] = cell.fade_a[1];
            ++glyphs;
            continue;
        }
        if (row->word[i]) { /* (a word of the raw printer's small capitals: its glyphs left to right, set by the typography as one) */
            if (word_done[i])
                continue;
            pc_ui_cell tick[PC_UI_ROW_CELLS], drawn[PC_UI_ROW_CELLS];
            int n = 0;
            for (int j = i; j < row->count; ++j) {
                if (row->word[j] != row->word[i] || row->cell[j].glyph)
                    continue;
                word_done[j] = 1;
                pc_ui_cell d = row->cell[j];
                d.x = origin + (d.x + lift_x - origin) * scale, d.y += lift_y, d.w *= scale;
                int at = n++;
                while (at > 0 && tick[at - 1].x > row->cell[j].x)
                    tick[at] = tick[at - 1], drawn[at] = drawn[at - 1], --at;
                tick[at] = row->cell[j], drawn[at] = d;
            }
            if (!ui_word(tick, drawn, n, lift_x, lift_y, origin, scale, PC_UI_TEXT_INFO, NULL, 0))
                for (int k = 0; k < n; ++k) {
                    primitive_opacity = drawn[k].opacity ? drawn[k].opacity : 256;
                    ui_cell(&drawn[k]);
                }
            primitive_opacity = 256;
            continue;
        }
        primitive_opacity = cell.opacity ? cell.opacity : 256;
        primitive_edge_fade = fading || cell.has_fade;
        if (fading)
            edge_fade_y[0] = shown_rect[1] + fade[0], edge_fade_y[1] = shown_rect[1] + fade[2], edge_fade_a[0] = fade[1], edge_fade_a[1] = fade[3];
        else if (cell.has_fade)
            edge_fade_y[0] = shown_rect[1] + cell.fade_y[0] + lift_y, edge_fade_y[1] = shown_rect[1] + cell.fade_y[1] + lift_y, edge_fade_a[0] = cell.fade_a[0], edge_fade_a[1] = cell.fade_a[1];
        /* (a bar that reaches an edge of the 4:3 screen from a tenth of it away is stretched to the view's edge, as the game's own is: its far end stays at the edge, the near one compresses;
         * with the widescreen layout off, as the game's own bar is not, none is) */
        const float edge = shown_rect[2], reach = shown_rect[2] / 10, near = cell.x, far = cell.x + cell.w;
        const int extend = !layout_enabled() ? 0 : cell.untextured || cell.w >= reach ? (far >= edge - 1 && near > 1 && edge - near >= reach ? 1 : near <= 1 && far < edge - 1 && far >= reach ? -1 : 0) : 0;
        cell.x = origin + (cell.x - origin) * scale;
        cell.w *= scale;
        if (extend > 0)
            cell.w = edge - cell.x;
        else if (extend < 0)
            cell.w += cell.x, cell.x = 0;
        ui_cell(&cell);
    }
    primitive_edge_fade = 0;
    primitive_opacity = 256;
    if (glyphs)
        emit_text_run(pieces, quads, glyphs, lift_x, lift_y);
}

/* A word of the raw printer's small capitals as the typography sets the game's own (status_rect): `tick` its glyphs where the game frame put them
 * (draw pixels, left to right: the word is found by them), `drawn` the same cells where the image draws them (moved and compressed), each drawn as
 * itself for the layout off (TEXT_TAG_GLYPH), then its glyph's image moved as the cells are; 0 when the word is not set (the cells are drawn plain). */
/* (style, typeset: the status words' (pc_ui_hud); rest_dx: the word laid out where it rests, drawn where its glyphs are) */
static int ui_word(const pc_ui_cell* tick, const pc_ui_cell* drawn, int count, float lift_x, float lift_y, float origin, float k, int style,
    const pc_text_typeset* typeset, int rest_dx)
{
    pc_ui_text_word_glyph glyphs[PC_UI_HUD_CELLS];
    pc_ui_text_quad quads[PC_UI_HUD_CELLS];
    if (count <= 0 || count > PC_UI_HUD_CELLS || !pc_ui_text_layout_on(pc_hw_scale))
        return 0;
    for (int i = 0; i < count; ++i)
        glyphs[i] = (pc_ui_text_word_glyph){ .x = (int)tick[i].x + rest_dx, .y = (int)tick[i].y, .u = tick[i].u, .v = tick[i].v, .w = (int)tick[i].w,
            .clut = tick[i].clut };
    if (!pc_ui_text_word_cells_style(renderer_view(), style, typeset, glyphs, count, tick[0].tpage, quads))
        return 0;
    for (int i = 0; i < count; ++i) {
        const pc_ui_cell* c = &tick[i];
        primitive_opacity = c->opacity ? c->opacity : 256;
        triangle_tag = TEXT_TAG_GLYPH;
        ui_cell(&drawn[i]);
        triangle_tag = 0;
        const pc_ui_text_quad* q = &quads[i];
        if (q->image < 0)
            continue;
        const int found = pc_ui_upscale_lookup_image(q->image, pc_hw_scale, text_offset);
        if (found <= 0)
            continue; /* (the atlas is full: the present pass does not reset it, as text_emit's) */
        text_piece p;
        memset(&p, 0, sizeof p);
        p.info = (pc_ui_text_piece_info){ shown_rect[0] + c->x, shown_rect[1] + c->y, 1.0f, c->u, c->v, (int)c->h, c->tpage, c->clut,
            { shown_rect[0], shown_rect[1], shown_rect[2], shown_rect[3] } };
        p.rgb = c->bgr, p.code = 0x64 | (unsigned)c->raw | (unsigned)c->semi << 1;
        text_bounds[0] = text_bounds[1] = 0, text_bounds[2] = q->w, text_bounds[3] = q->h;
        const float x0 = shown_rect[0] + origin + (c->x + lift_x + q->x - origin) * k, y0 = shown_rect[1] + c->y + lift_y + q->y;
        for (int tag = 0; tag < 2; tag++) {
            triangle_tag = tag ? TEXT_TAG_LINE : TEXT_TAG_CELL;
            text_quad(x0, y0, x0 + q->w * q->k * k, y0 + q->h * q->k, 0, 0, q->w, q->h, 1, &p);
        }
        triangle_tag = 0;
    }
    primitive_opacity = 256;
    return 1;
}

/* Cell i of a pc_ui_hud at the image's moment (`rest`: the part of the game frame still to come), moved and compressed into the view; 0 when its
 * window's cut leaves nothing of it. */
static int hud_cell_at(const pc_ui_hud* h, int i, float time, float rest, float scale, float origin, pc_ui_cell* out)
{
    pc_ui_cell cell = h->cell[i];
    if (rest > 0) {
        const float dx = h->lift[i][0] * rest, dy = h->lift[i][1] * rest;
        for (int k = 0; cell.quad && k < 4; ++k)
            cell.corner[k][0] += dx, cell.corner[k][1] += dy;
        if (h->clip[i][1] > h->clip[i][0]) {
            const float x = h->whole[i][0] + dx; /* (the whole sprite's left edge) */
            const int in = (int)ceilf(fmaxf((float)h->clip[i][0] - x, 0.0f)), out_ = (int)floorf(fminf((float)h->clip[i][1] - x, (float)h->whole[i][1]));
            if (out_ <= in)
                return 0;
            cell.x = x + (float)in, cell.w = (float)(out_ - in), cell.u = h->whole[i][2] + in, cell.tex_w = out_ - in;
        } else
            cell.x += dx;
        cell.y += dy;
        if (h->ramp) { /* (each of its colours on the line from the frame before's) */
            if (cell.quad)
                for (int k = 0; k < 4; ++k)
                    cell.corner_bgr[k] = menu_band_colour(h->before[i][k], cell.corner_bgr[k], time);
            else {
                cell.bgr = menu_band_colour(h->before[i][0], cell.bgr, time);
                cell.right_bgr = menu_band_colour(h->before[i][1], cell.right_bgr, time);
                cell.bottom_bgr = menu_band_colour(h->before[i][2], cell.bottom_bgr, time);
            }
        }
    }
    /* (an untextured bar that reaches an edge of the 4:3 screen from a tenth of it away is stretched to the view's edge, as the game's own drawing
     * of it is (pc_hw_set_bounds): its far end stays at the edge, the near one compresses. Its rule: with the widescreen layout on, never a
     * line, nor what data places or an edge holds (anchored: scaled about that edge). Where the game drew it decides, and a bar the edge
     * cuts (sliding off the screen: a target row's plate) is stretched however near the edge its other end has come) */
    const float edge = shown_rect[2], reach = edge / 10, near = h->cell[i].x, far = h->cell[i].x + h->cell[i].w;
    const int extend = cell.untextured && !cell.quad && !cell.stroke && !h->exact && h->anchor == PC_HUD_ANCHOR_CENTRE && layout_enabled()
        ? (far >= edge - 1 && near > 1 && (edge - near >= reach || far > edge + 1) ? 1
            : near <= 1 && far < edge - 1 && (far >= reach || near < -1) ? -1 : 0) : 0;
    cell.x = origin + (cell.x - origin) * scale;
    cell.w *= scale;
    if (extend > 0)
        cell.w = edge - cell.x;
    else if (extend < 0)
        cell.w += cell.x, cell.x = 0;
    if (extend && cell.w <= 0) /* (lifted wholly past the edge) */
        return 0;
    for (int k = 0; cell.quad && k < 4; ++k)
        cell.corner[k][0] = origin + (cell.corner[k][0] - origin) * scale;
    *out = cell;
    return 1;
}

/* A HUD element, marker or menu window (pc_ui_hud) at the image's moment `time` (1: the game frame, its own cells): each cell from where it was at
 * the game frame before on the straight line to its place (`lift`), its colours on the line from the frame before's (`before`, a tint ramp); a cut
 * cell's whole sprite moves under its window's columns, whole texel columns shown. A word of the raw printer is set by the typography where its
 * first glyph comes in the drawing (ui_word), moved with its cells. */
/* A cell of a pinned record (pc_ui_hud pin) drawn with the CLUT it read when the record came (`palette`), else as the CLUT is now. */
static void hud_ui_cell(const pc_ui_cell* cell, const hud_cell_palette* palette)
{
    if (!palette || !palette->slot) {
        ui_cell(cell);
        return;
    }
    tex_pin_palette(cell->tpage, cell->clut, palette->slot, palette->version);
    ui_cell(cell);
    flush();
    tex_pin_palette(0, 0, 0, 0);
}

static int ui_label_line(const pc_ui_cell* cells, const pc_ui_word_line* line);
_Static_assert(PC_UI_HUD_STATUS_STYLE == PC_UI_TEXT_STATUS, "ui_damage.h names the status style by number");
/* The edge fade a record's cell draws with (pc_ui_cell has_fade: a list's end row's value fades with its row), lifted with it. */
static void hud_cell_fade(const pc_ui_cell* c, float lift_y)
{
    primitive_edge_fade = c->has_fade;
    if (c->has_fade)
        edge_fade_y[0] = shown_rect[1] + c->fade_y[0] + lift_y, edge_fade_y[1] = shown_rect[1] + c->fade_y[1] + lift_y,
        edge_fade_a[0] = c->fade_a[0], edge_fade_a[1] = c->fade_a[1];
}
static void draw_hud_cells(const pc_ui_hud* h, const hud_cell_palette* palettes, float time, int narrowing)
{
    const float scale = pc_view_k(narrowing), origin = ui_anchor_origin(h->anchor), rest = time < 1 ? 1 - time : 0;
    unsigned char done[PC_UI_HUD_CELLS] = { 0 };
    static pc_ui_text_piece_info pieces[PC_UI_HUD_CELLS];
    static pc_ui_text_quad quads[PC_UI_HUD_CELLS];
    int glyphs = 0;
    float text_x = 0, text_y = 0;
    if (h->line.count > 0 && h->line.cells <= h->count) { /* (pictures of words set as a line of text, in place of their cells) */
        pc_ui_cell drawn[PC_UI_HUD_CELLS];
        int shown = 1;
        for (int i = 0; i < h->line.cells && shown; ++i)
            shown = hud_cell_at(h, i, time, rest, scale, origin, &drawn[i]);
        pc_ui_word_line line = h->line;
        line.first = -1; /* (its first piece's cell, by its texels: the record holds the cells in the order the game draws them) */
        for (int i = 0; i < h->line.cells && line.first < 0; ++i)
            if (!h->cell[i].untextured && h->cell[i].u == line.piece[0][1] && h->cell[i].v == line.piece[0][2]
                && h->cell[i].tex_w == line.piece[0][3])
                line.first = i;
        shown = shown && line.first >= 0;
        if (shown) {
            const pc_ui_cell* first = &drawn[line.first];
            line.x = first->x - line.piece[0][0] * scale, line.y = first->y, line.k = scale, line.origin = origin;
        }
        if (shown && ui_label_line(drawn, &line))
            memset(done, 1, (size_t)h->line.cells);
    }
    for (int i = 0; i < h->count; ++i) {
        pc_ui_cell cell;
        if (done[i])
            continue;
        if (h->cell[i].glyph) { /* (the font's text goes through the typography, as a menu row's does: laid out where it rests, then moved whole) */
            const pc_ui_cell* c = &h->cell[i];
            /* (the fonts' mask, RPC ui_upscale mask: the game's cell the glyph stands for, as its quad noted it when the font was drawn in it) */
            pc_ui_upscale_note(shown_rect[0] + c->x, shown_rect[1] + c->y, shown_rect[0] + c->x + c->w, shown_rect[1] + c->y + c->h);
            if (!glyphs) {
                text_x = h->lift[i][0] * rest, text_y = h->lift[i][1] * rest;
                if (pc_hw_scale > 0) /* (whole pixels of the target: the gaps inside a string stay the layout's) */
                    text_x = roundf(text_x * pc_hw_scale) / pc_hw_scale, text_y = roundf(text_y * pc_hw_scale) / pc_hw_scale;
            }
            const pc_ui_text_piece_info info = {
                .x = shown_rect[0] + c->x, .y = shown_rect[1] + c->y, .k = 1, .u = c->u, .v = c->v, .h = 12, .tpage = 0x2d, .clut = c->clut,
                .clip = { shown_rect[0], shown_rect[1], shown_rect[2], shown_rect[3] }, .string = (unsigned)c->line + 1, .advance = c->advance, .align = c->align, .list = c->list
            };
            pieces[glyphs] = info;
            text_pieces[glyphs++] = (text_piece){ .info = info, .order = primitive_order, .frame = (int8_t)primitive_frame,
                .rgb = c->bgr, .code = 0x64 | (c->semi ? 2 : 0),
                .is_2d = 1, .anchor = h->anchor, .opacity = c->opacity ? c->opacity : 256, .sprite = 1 };
            if (c->has_fade) {
                text_piece* tp = &text_pieces[glyphs - 1];
                tp->edge_fade = 1, tp->edge_y[0] = shown_rect[1] + c->fade_y[0] + text_y, tp->edge_y[1] = shown_rect[1] + c->fade_y[1] + text_y;
                tp->edge_a[0] = c->fade_a[0], tp->edge_a[1] = c->fade_a[1];
            }
            continue;
        }
        if (h->word[i]) { /* (the word's glyphs, left to right) */
            pc_ui_cell tick[PC_UI_HUD_CELLS], drawn[PC_UI_HUD_CELLS];
            int n = 0;
            for (int j = i; j < h->count; ++j) {
                if (h->word[j] != h->word[i])
                    continue;
                done[j] = 1;
                if (!hud_cell_at(h, j, time, rest, scale, origin, &cell))
                    continue;
                int at = n++;
                while (at > 0 && tick[at - 1].x > h->cell[j].x)
                    tick[at] = tick[at - 1], drawn[at] = drawn[at - 1], --at;
                tick[at] = h->cell[j], drawn[at] = cell;
            }
            hud_cell_fade(&h->cell[i], h->lift[i][1] * rest);
            if (!ui_word(tick, drawn, n, h->lift[i][0] * rest, h->lift[i][1] * rest, origin, scale,
                    h->style == PC_UI_HUD_STATUS_STYLE ? PC_UI_TEXT_STATUS : PC_UI_TEXT_INFO, h->typeset.set ? &h->typeset : NULL,
                    h->rest_dx))
                for (int k = 0; k < n; ++k) {
                    primitive_opacity = drawn[k].opacity ? drawn[k].opacity : 256;
                    ui_cell(&drawn[k]);
                }
            continue;
        }
        if (!hud_cell_at(h, i, time, rest, scale, origin, &cell))
            continue;
        primitive_opacity = cell.opacity ? cell.opacity : 256;
        hud_cell_fade(&h->cell[i], h->lift[i][1] * rest);
        hud_ui_cell(&cell, h->pin && palettes ? &palettes[i] : NULL);
    }
    primitive_opacity = 256;
    primitive_edge_fade = 0;
    for (int a = 0, b = glyphs - 1; a < b; ++a, --b) { /* (in the game's own piece order, the last glyph made first, as its packets run) */
        const pc_ui_text_piece_info pi = pieces[a];
        const text_piece tp = text_pieces[a];
        pieces[a] = pieces[b], text_pieces[a] = text_pieces[b];
        pieces[b] = pi, text_pieces[b] = tp;
    }
    if (glyphs)
        emit_text_run(pieces, quads, glyphs, text_x, text_y);
}

/* A selected target row's leader (pc_ui_leader) at the image's moment: the game's routine (58578.c vs_battle_drawRightTargetLabelLink, the
 * left's mirror) from the claim's ends on the line from the game frame before's to this one's (whole game pixels, as the routine's
 * arithmetic is) and each sweep's step there, between two whole steps: sixteen segments from the row's end (0) to the part's point
 * (15), those within 16 steps behind the head lit, brighter toward it. Each segment is the routine's line (semi-transparent, adding)
 * drawn as the line items are (pc_hw_line's band), the view's compression applied to its corners. */
static void leader_line(int x0, int y0, int x1, int y1, float level, float scale, float origin)
{
    const float lit = fminf(fmaxf(level, 0.0f), 16.0f);
    const int gray = (int)(lit * 12.0f), blue = (int)((lit * 255.0f + (16.0f - lit) * 32.0f) / 16.0f);
    const int colour[3] = { gray, gray, blue };
    const float p[4] = { shown_rect[0] + (float)x0, shown_rect[1] + (float)y0, shown_rect[0] + (float)x1, shown_rect[1] + (float)y1 };
    float q[4][2];
    int qc[4][3];
    joined_line_band(p, 0.0f, pc_hw_scale > 1 ? 1.0f / 256.0f : 0.0f, 0, q);
    for (int i = 0; i < 4; ++i) {
        q[i][0] = shown_rect[0] + origin + (q[i][0] - shown_rect[0] - origin) * scale;
        memcpy(qc[i], colour, sizeof colour);
    }
    line_quad(q, qc, 1, 0x20, shown_rect, 0, NULL, 0, 0, 0);
}
static void leader_sweep(int x0, int y0, int x1, int y1, float count, int left, float scale, float origin)
{
    const int out = left ? -1 : 1; /* (the routine's knee leans away from the row: right of the point for a row on the right) */
    int sign_y = 1, length = y0 - y1;
    if (length < 0)
        sign_y = -1, length = -length;
    if (length & 1)
        y0 -= sign_y;
    length >>= 1;
    const int mid = x0 + out * length;
    int sign_x = 1, dx = out * (x1 - mid);
    if (dx < 0)
        sign_x = -1, dx = -dx;
    length = length * 2 + dx;
    for (int i = 0; i < 16; ++i) {
        const float level = (float)i - count + 16.0f;
        if (count < (float)i || level < 0)
            continue;
        const int start = length * i >> 4, end = length * (i + 1) >> 4;
        if (start < dx) {
            if (end < dx)
                leader_line(x1 - out * start * sign_x, y1, x1 - out * (end - 1) * sign_x, y1, level, scale, origin);
            else {
                leader_line(x1 - out * start * sign_x, y1, mid + out * sign_x, y1, level, scale, origin);
                const int tail = length * (15 - i);
                if (y1 != y0 - (tail >> 4) * sign_y)
                    leader_line(mid, y1, x0 + out * (tail >> 5), y0 - ((tail + 16) >> 4) * sign_y, level, scale, origin);
            }
        } else {
            const int far = length * (16 - i), near = length * (15 - i);
            leader_line(x0 + out * (far >> 5), y0 - (far >> 4) * sign_y, x0 + out * (near >> 5), y0 - ((near + 16) >> 4) * sign_y,
                level, scale, origin);
        }
    }
}
static void draw_leader(const pc_ui_leader* l, float time, int narrowing)
{
    const float t = l->has_before && time < 1 ? time : 1;
    const int x0 = (int)lroundf(l->x_before + (l->x - l->x_before) * t), y0 = (int)lroundf(l->y_before + (l->y - l->y_before) * t);
    const int x1 = (int)lroundf(l->row_x_before + (l->row_x - l->row_x_before) * t), y1 = (int)lroundf(l->row_y_before + (l->row_y - l->row_y_before) * t);
    const float scale = pc_view_k(narrowing), origin = ui_anchor_origin(l->anchor);
    for (int k = 0; k < 2; ++k) { /* (the second sweep first, as the game links it at the head of the table after the first) */
        const int now = l->count[1 - k], was = l->count_before[1 - k];
        if (now == PC_UI_LEADER_NONE)
            continue;
        const float count = was != PC_UI_LEADER_NONE && was <= now ? was + (now - was) * t : (float)now;
        leader_sweep(x0, y0, x1, y1, count, l->left, scale, origin);
    }
}

/* Lines whose ends follow a moving point (ui_damage.h pc_ui_follow_lines: the Status screen's limb leaders): each line at its ends on the line
 * between the game frame before's and this one's at `time`, a joined line one native pixel across (as pc_hw_line draws the game's), its ends'
 * pixels whole when it is opaque, compressed about the middle as the menus' centred layer is. */
static void draw_follow_lines(const pc_ui_follow_lines* f, float time, int narrowing)
{
    const float t = f->has_before && time < 1 ? time : 1;
    const float scale = pc_view_k(narrowing), origin = ui_anchor_origin(PC_HUD_ANCHOR_CENTRE);
    const int outline_boost = PC_UI_DRAW_SETTING(outline_boost, pc_ui_outline_boost);
    const float boost = outline_boost > 0 ? (float)outline_boost * pc_hw_native_per_output() * 0.5f : 0.0f;
    for (int k = f->count - 1; k >= 0; --k) { /* (the game's order: the second leg's item first, as the table draws them) */
        const typeof(f->line[0])* l = &f->line[k];
        float end[2][2];
        for (int e = 0; e < 2; ++e) {
            end[e][0] = shown_rect[0] + l->x_before[e] + (l->x[e] - l->x_before[e]) * t;
            end[e][1] = shown_rect[1] + l->y_before[e] + (l->y[e] - l->y_before[e]) * t;
        }
        const float p[4] = { end[0][0], end[0][1], end[1][0], end[1][1] };
        float q[4][2];
        int qc[4][3];
        joined_line_band(p, boost, pc_hw_scale > 1 ? 1.0f / 256.0f : 0.0f, 0, q);
        for (int i = 0; i < 4; ++i) {
            q[i][0] = shown_rect[0] + origin + (q[i][0] - shown_rect[0] - origin) * scale;
            for (int c = 0; c < 3; ++c)
                qc[i][c] = l->rgb[c];
        }
        line_quad(q, qc, l->semi, (unsigned)l->blend << 5, shown_rect, 0, NULL, 0, 0, 0);
        if (l->semi || (pc_hw_scale <= 1 && boost <= 0))
            continue;
        for (int e = 0; e < 2; ++e) { /* (the end pixels whole: legs meeting at the knee join without a notch) */
            const float x = end[e][0], y = end[e][1];
            float sq[4][2] = { { x - boost, y - boost }, { x + 1 + boost, y - boost }, { x - boost, y + 1 + boost }, { x + 1 + boost, y + 1 + boost } };
            for (int i = 0; i < 4; ++i)
                sq[i][0] = shown_rect[0] + origin + (sq[i][0] - shown_rect[0] - origin) * scale;
            line_quad(sq, qc, 0, 0, shown_rect, 0, NULL, 0, 0, 0);
        }
    }
}

/* A drawing of shapes (ui_damage.h pc_ui_shapes: the Map's rooms, the minimap) at the image's moment `time`: each shape on the straight line
 * from where the game frame before drew it to where this one does, its colours likewise (1: this frame's own), placed as its 2D is (as drawn,
 * or compressed about its edge as the view narrows), inside its drawing area. Faces and tiles are the game's polygons; a line is drawn as
 * pc_hw_line draws the game's: a band a native pixel across, its end pixels whole when opaque, reaching the edge of a face drawn before it
 * that it runs along. */
/* A game camera as MENU5's _buildCamera makes it (rotation pitch x yaw, translation the rotated eye's opposite) and the projection's offset and
 * lens: what a room vertex is projected through (vs_gte_project, RTPS), in floats. */
typedef struct {
    float r[3][3], t[3], ofx, ofy, h;
} shape_lens;
typedef struct {
    int on;        /* reprojection between the two frames' cameras */
    float k;       /* the projection's narrowing (PsyX_GTE.cpp GTE_RotTransPers: about the projection space's middle) */
    shape_lens at, from, to; /* the image's camera, the frame before's, this frame's */
} shape_view;
static void shape_lens_of(float yaw, float pitch, float distance, float ofx, float ofy, float h, shape_lens* l)
{
    const float turn = 6.28318530718f / 4096.0f, a = yaw * turn, p = pitch * turn;
    const float sy = sinf(-a), cy = cosf(-a), sp = sinf(p), cp = cosf(p);
    const float yawm[3][3] = { { cy, 0, -sy }, { 0, 1, 0 }, { sy, 0, cy } }, pitchm[3][3] = { { 1, 0, 0 }, { 0, cp, -sp }, { 0, sp, cp } };
    const float eye[3] = { sinf(a) * distance * cp, -sp * distance, -cosf(a) * distance * cp };
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j)
            l->r[i][j] = pitchm[i][0] * yawm[0][j] + pitchm[i][1] * yawm[1][j] + pitchm[i][2] * yawm[2][j];
    }
    for (int i = 0; i < 3; ++i)
        l->t[i] = -(l->r[i][0] * eye[0] + l->r[i][1] * eye[1] + l->r[i][2] * eye[2]);
    l->ofx = ofx / 65536.0f, l->ofy = ofy / 65536.0f, l->h = h;
}
static void shape_lens_camera(const pc_ui_shape_camera* c, shape_lens* l)
{
    shape_lens_of((float)c->yaw, (float)c->pitch, (float)c->distance, (float)c->ofx, (float)c->ofy, (float)c->h, l);
}
static void shape_project(const shape_lens* l, const short v[3], float k, float out[2])
{
    float x[3];
    for (int i = 0; i < 3; ++i)
        x[i] = l->r[i][0] * v[0] + l->r[i][1] * v[1] + l->r[i][2] * v[2] + l->t[i];
    const float z = x[2] > 1.0f ? x[2] : 1.0f, middle = PC_VIEW_BASE_W * 0.5f; /* (the Map's camera orbits outside its rooms: never nearer) */
    out[0] = middle + (l->ofx + x[0] * l->h / z - middle) * k, out[1] = l->ofy + x[1] * l->h / z;
}
/* Corner k of a shape at the image's moment `t`: projected again from the image's camera when the game projected it from a room vertex (the
 * difference from the game's whole pixels, and a line's pixel beside, carried on the line between the two frames', so each frame's own image
 * is the game's); else on the line between the two frames' corners. */
static void shape_corner(const pc_ui_shape* s, int k, float t, float origin, float scale, const shape_view* view, float out[2])
{
    float x = s->x[k], y = s->y[k];
    int moved = s->moved && t < 1;
    if (view && view->on && t < 1 && k < s->projected) {
        const float kk = s->place == PC_UI_SHAPE_AS_DRAWN ? view->k : 1.0f; /* (else placed as 2D: narrowed by the compression after) */
        float to[2], from[2], at[2];
        shape_project(&view->to, s->world[k], kk, to), shape_project(&view->at, s->world[k], kk, at);
        const float r1[2] = { x - to[0], y - to[1] };
        float r0[2] = { r1[0], r1[1] };
        if (s->moved)
            shape_project(&view->from, s->world[k], kk, from), r0[0] = s->bx[k] - from[0], r0[1] = s->by[k] - from[1];
        x = at[0] + r0[0] + (r1[0] - r0[0]) * t, y = at[1] + r0[1] + (r1[1] - r0[1]) * t;
        moved = 0;
    }
    if (moved)
        x = s->bx[k] + (x - s->bx[k]) * t, y = s->by[k] + (y - s->by[k]) * t;
    out[0] = shown_rect[0] + origin + (x - origin) * scale, out[1] = shown_rect[1] + y;
}
/* How a shape's 2D is placed as the view narrows (pc_hw_set_bounds' rules for the game's own): about its edge when it is held to one; else
 * compressed about the middle, unless it covers the screen (reaches both sides, or well past the top or bottom), which spans the view. */
static void shape_place(const pc_ui_shape* s, int narrowing, float* origin, float* scale)
{
    *scale = pc_view_k(narrowing);
    if (s->place == PC_UI_SHAPE_AS_DRAWN) {
        *scale = 1, *origin = 0;
        return;
    }
    if (s->place) {
        *origin = ui_anchor_origin(s->place - 1);
        return;
    }
    *origin = shown_rect[2] * 0.5f;
    const int n = s->kind == PC_UI_SHAPE_TILE ? 1 : s->kind == PC_UI_SHAPE_LINE ? 2 : 4;
    int x0 = s->x[0], x1 = s->x[0], y0 = s->y[0], y1 = s->y[0];
    for (int k = 1; k < n; ++k)
        x0 = s->x[k] < x0 ? s->x[k] : x0, x1 = s->x[k] > x1 ? s->x[k] : x1, y0 = s->y[k] < y0 ? s->y[k] : y0, y1 = s->y[k] > y1 ? s->y[k] : y1;
    if (s->kind == PC_UI_SHAPE_TILE)
        x1 = x0 + s->x[1], y1 = y0 + s->y[1];
    const int w = shown_rect[2], h = shown_rect[3], tolerance = w / 64;
    const int wide = x0 <= tolerance && x1 >= w - tolerance;
    const int tall = y0 < -32 || y1 > h + 32 || (y0 < 0 && y1 > h);
    if (wide || tall || !layout_enabled())
        *scale = 1, *origin = 0;
}
static void shape_colour(const pc_ui_shape* s, int k, float t, int out[3])
{
    for (int c = 0; c < 3; ++c)
        out[c] = s->moved && t < 1 ? (int)lroundf(s->brgb[k][c] + (s->rgb[k][c] - s->brgb[k][c]) * t) : s->rgb[k][c];
}
static void shape_polygon(const float corner[4][2], const int rgb[4][3], const pc_ui_shape* s, const int* clip)
{
    static const int order[2][3] = { { 0, 1, 2 }, { 1, 3, 2 } };
    const pc_hw_tri_decision decision = { .action = PC_HW_TRI_DRAW, .ui = 1 };
    const unsigned code = 0x38 | (s->semi << 1);
    const int was_exact = has_exact, was_cover = exact_cover;
    for (int tri = 0; tri < 2; ++tri) {
        int xy[6], uv[6] = { 0 }, c[9];
        for (int i = 0; i < 3; ++i) {
            const int k = order[tri][i];
            for (int d = 0; d < 2; ++d)
                xy[2 * i + d] = (int)floorf((exact_xy[2 * i + d] = corner[k][d]) + 0.5f);
            memcpy(c + 3 * i, rgb[k], sizeof rgb[k]);
        }
        has_exact = 1, exact_cover = 0; /* (drawn at its unrounded corners: a line drawn before it leaves the packets' whole pixels on) */
        pc_hw_triangle_apply(xy, uv, c, code, (unsigned)s->blend << 5, 0, pc_tex_window_none(), clip, 0, 0, &decision); /* (the blend: the draw mode's bits 5-6) */
    }
    has_exact = was_exact, exact_cover = was_cover;
}
static int shape_edge_find(uint64_t* keys, uint64_t key, int add)
{
    uint32_t h = (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> 52);
    for (int probe = 0; probe < 64; probe++, h = (h + 1) & 4095) {
        if (!keys[h]) {
            if (add)
                keys[h] = key;
            return 0;
        }
        if (keys[h] == key)
            return 1;
    }
    return 0;
}
static void draw_shapes(const recording* shown, const pc_ui_shapes* r, float time, int narrowing)
{
    if (r->count <= 0 || r->first < 0 || r->first + r->count > shown->shape_count)
        return;
    const pc_ui_shape* shapes = shown->shapes + r->first;
    const float t = time < 1 ? time : 1;
    shape_view view = { 0 };
    if (r->cameras == 2 && t < 1) { /* (the camera between the two frames': the game's yaw the short way round) */
        const pc_ui_shape_camera *c0 = &r->camera[0], *c1 = &r->camera[1];
        const int turn = ((c1->yaw - c0->yaw) % 4096 + 4096 + 2048) % 4096 - 2048;
        view.on = 1, view.k = pc_view_k(narrowing);
        shape_lens_camera(c0, &view.from), shape_lens_camera(c1, &view.to);
        shape_lens_of(c0->yaw + turn * t, c0->pitch + (c1->pitch - c0->pitch) * t, c0->distance + (c1->distance - c0->distance) * t,
            c0->ofx + ((float)c1->ofx - c0->ofx) * t, c0->ofy + ((float)c1->ofy - c0->ofy) * t, c0->h + (float)(c1->h - c0->h) * t, &view.at);
    }
    float origin, scale;
    int clip[4] = { shown_rect[0], shown_rect[1], shown_rect[2], shown_rect[3] };
    if (r->clip[2] > 0 && r->clip[3] > 0) {
        shape_place(&shapes[0], narrowing, &origin, &scale);
        const float x0 = origin + (r->clip[0] - origin) * scale, x1 = origin + (r->clip[0] + r->clip[2] - origin) * scale;
        clip[0] = shown_rect[0] + (int)floorf(x0 + 0.001f), clip[2] = (int)ceilf(x1 - 0.001f) - (int)floorf(x0 + 0.001f);
        clip[1] = shown_rect[1] + r->clip[1], clip[3] = r->clip[3];
    }
    const int upscaled = pc_hw_scale > 1, joined = PC_UI_DRAW_SETTING(lines, pc_ui_lines) == PC_UI_LINES_JOINED;
    const int outline_boost = PC_UI_DRAW_SETTING(outline_boost, pc_ui_outline_boost);
    const float boost = outline_boost > 0 ? (float)outline_boost * pc_hw_native_per_output() * 0.5f : 0.0f;
    static uint64_t edges[4096]; /* (the faces' edges drawn so far, as the game drew them: a line along one reaches it) */
    memset(edges, 0, sizeof edges);
    for (int i = 0; i < r->count; ++i) {
        const pc_ui_shape* s = &shapes[i];
        shape_place(s, narrowing, &origin, &scale);
        if (s->kind == PC_UI_SHAPE_LINE) {
            float a[2], b[2];
            int colours[2][3];
            /* (held to an edge, each end is shifted as the view narrows there and the band in between by the share of the way, so it keeps its
             * native pixel across, as pc_hw_line places the game's; compressed about the middle, the band is) */
            const int held = s->place == PC_HUD_ANCHOR_LEFT + 1 || s->place == PC_HUD_ANCHOR_RIGHT + 1;
            const float squeeze = held ? 1 : scale, middle = shown_rect[0] + origin;
            shape_corner(s, 0, t, 0, 1, &view, a), shape_corner(s, 1, t, 0, 1, &view, b);
            float shift[2] = { 0, 0 };
            for (int e = 0; held && e < 2; ++e) {
                const float x = (e ? b : a)[0];
                shift[e] = middle + (x + 0.5f - middle) * scale - 0.5f - x;
            }
            const float sx0 = a[0] + 0.5f, sx1 = b[0] + 0.5f;
            shape_colour(s, 0, t, colours[0]), shape_colour(s, 1, t, colours[1]);
            const int dx = s->x[1] - s->x[0], dy = s->y[1] - s->y[0];
            const int edge = upscaled && joined && (dx < 0) != (dy < 0) && dx && dy
                && shape_edge_find(edges, edge_key(s->x[0], s->y[0], s->x[1], s->y[1]), 0);
            const float p[4] = { a[0], a[1], b[0], b[1] };
            float q[4][2];
            int qc[4][3];
            const int forward = joined_line_band(p, boost, upscaled ? 1.0f / 256.0f : 0.0f, edge, q);
            for (int k = 0; k < 4; ++k)
                memcpy(qc[k], colours[forward == ((k & 1) == 0) ? 0 : 1], sizeof qc[k]);
            for (int pass = 0; pass < 1 + ((upscaled || boost > 0) && !s->semi ? (dx || dy ? 2 : 1) : 0); ++pass) {
                float c[4][2];
                int cc[4][3];
                if (pass == 0)
                    memcpy(c, q, sizeof c), memcpy(cc, qc, sizeof cc);
                else { /* (each end's pixel whole) */
                    const float* at = pass == 1 ? a : b;
                    const float sq[4][2] = { { at[0] - boost, at[1] - boost }, { at[0] + 1 + boost, at[1] - boost },
                        { at[0] - boost, at[1] + 1 + boost }, { at[0] + 1 + boost, at[1] + 1 + boost } };
                    memcpy(c, sq, sizeof c);
                    for (int k = 0; k < 4; ++k)
                        memcpy(cc[k], colours[pass - 1], sizeof cc[k]);
                }
                for (int k = 0; k < 4; ++k) {
                    if (held) {
                        float f = sx1 != sx0 ? (c[k][0] - sx0) / (sx1 - sx0) : 0.0f;
                        f = f < 0 ? 0 : f > 1 ? 1 : f;
                        c[k][0] += shift[0] + (shift[1] - shift[0]) * f;
                    } else
                        c[k][0] = middle + (c[k][0] - middle) * squeeze;
                }
                line_quad(c, cc, pass ? 0 : s->semi, (unsigned)s->blend << 5, clip, 0, NULL, 0, 0, 0);
            }
            continue;
        }
        float corner[4][2];
        int rgb[4][3];
        if (s->kind == PC_UI_SHAPE_TILE) {
            float at[2];
            shape_corner(s, 0, t, origin, scale, &view, at);
            const float w = s->x[1] * scale, h = s->y[1];
            for (int k = 0; k < 4; ++k) {
                corner[k][0] = at[0] + (k & 1 ? w : 0), corner[k][1] = at[1] + (k & 2 ? h : 0);
                shape_colour(s, 0, t, rgb[k]);
            }
        } else {
            for (int k = 0; k < 4; ++k)
                shape_corner(s, k, t, origin, scale, &view, corner[k]), shape_colour(s, k, t, rgb[k]);
            static const int sides[6][2] = { { 0, 1 }, { 1, 2 }, { 2, 0 }, { 1, 3 }, { 3, 2 }, { 2, 1 } };
            for (int e = 0; e < 6; ++e) {
                const int u = sides[e][0], v = sides[e][1];
                if (s->x[u] != s->x[v] || s->y[u] != s->y[v])
                    shape_edge_find(edges, edge_key(s->x[u], s->y[u], s->x[v], s->y[v]), 1);
            }
        }
        shape_polygon(corner, rgb, s, clip);
    }
}

static int continues_dialogue(const pc_ui_record* a, const pc_ui_record* b)
{
    return a->kind == b->kind && a->dialogue.box == b->dialogue.box
        && a->dialogue.lifetime == b->dialogue.lifetime && a->dialogue.state != 0;
}

static int ui_fade_narrowing; /* the shown frame's view (draw_present_ui) */
static const recording* ui_fade_shown; /* the frame whose pixels are shown (draw_present_ui): the fade layer's level runs from its level to the other frame's (the older when it is the newest, else the newest) */
static void draw_dialogue(const pc_ui_record* item, const recording* prior, float time)
{
    const pc_ui_dialogue* b = &item->dialogue;
    const pc_ui_dialogue* a = b;
    if (time < 1) {
        for (int i = 0; i < prior->ui_count; ++i) {
            const pc_ui_record* prev = &prior->ui[i];
            if (continues_dialogue(prev, item)) {
                a = &prev->dialogue;
                break;
            }
        }
    }
    switch (item->kind) {
    case PC_UI_DIALOGUE_TEXT:
        dialogue_text_draw(a, b, time);
        break;
    case PC_UI_DIALOGUE_FACE: {
        const pc_ui_dialogue *shadow = NULL, *ink = NULL;
        if (!b->state) {
            if (a == b || time >= 1)
                break;
            for (int i = 0; i < prior->ui_count; ++i) {
                const pc_ui_record* prev = &prior->ui[i];
                if (prev->dialogue.box != b->box || prev->dialogue.lifetime != b->lifetime)
                    continue;
                if (prev->kind == PC_UI_DIALOGUE_SHADOW)
                    shadow = &prev->dialogue;
                if (prev->kind == PC_UI_DIALOGUE_TEXT)
                    ink = &prev->dialogue;
            }
        }
        if (shadow)
            dialogue_frame(shadow, b, time, 1);
        dialogue_frame(a, b, time, 0);
        if (ink && ink->text.fixed) {
            pc_ui_dialogue end = { .x = b->x, .y = b->y };
            end.text.opacity = ink->text.opacity;
            dialogue_text_draw(ink, &end, time);
        }
        break;
    }
    case PC_UI_DIALOGUE_SHADOW:
        dialogue_frame(a, b, time, 1);
        break;
    case PC_UI_DIALOGUE_BAND:
        dialogue_band(a, b, time);
        break;
    case PC_UI_DIALOGUE_HEADER:
        dialogue_header(b);
        break;
    case PC_UI_SCREEN_FADE: { /* the layer */
        /* the level between the two game frames' at this image's moment: from the older frame's to the newer's when the newer's picture is shown, from
         * the shown (older) frame's to the newer's when the older's is (a fade the other has none of is 0 there) */
        const int shown_newest = ui_fade_shown == &recordings[newest];
        const recording* other = shown_newest ? &recordings[previous] : &recordings[newest];
        const pc_ui_dialogue* o = NULL;
        for (int i = 0; i < other->ui_count && !o; ++i)
            if (other->ui[i].kind == PC_UI_SCREEN_FADE && other->ui[i].dialogue.fade.white == b->fade.white && !other->ui[i].dialogue.fade.step)
                o = &other->ui[i].dialogue;
        const float other_level = o ? (float)o->fade.level : 0.0f;
        /* ... or of a step over a picture the game keeps (the game's own tile is in it): the fraction of the step this image has passed since the frame */
        int level = b->fade.step ? (int)roundf(b->fade.level * time)
            : (int)roundf(shown_newest ? ui_between(other_level, (float)b->fade.level, time) : ui_between((float)b->fade.level, other_level, time));
        if (b->fade.step && level == 0)
            break;
        const int screen = primitive_screen;
        primitive_screen = 1;
        /* (widescreen_cover 0, the comparison the smoke keeps: the quad is the 4:3 screen's, laid in the middle of the view) */
        const float width = cover_enabled() ? shown_rect[2] : shown_rect[2] * pc_view_k(ui_fade_narrowing);
        dialogue_quad((shown_rect[2] - width) * 0.5f, 0, width, shown_rect[3], (unsigned)level * 0x010101,
            b->fade.white && level == 255 ? 0 : 2, b->fade.white ? 32 : 64);
        primitive_screen = screen;
        break;
    }
    }
}

/* Held glyphs are input to this pass alongside native records. Bucket them
 * by the next native draw while keeping the glyph order within each gap. */
typedef struct {
    const overlay_triangle* scene;
    int first[PC_UI_RECORDS + 1];
    int next[OVERLAY_MAX];
} ui_glyph_order;

static void order_ui_glyphs(ui_glyph_order* order, const recording* shown,
    const overlay_triangle* scene, int count)
{
    order->scene = scene;
    for (int i = 0; i <= shown->ui_count; ++i)
        order->first[i] = -1;
    for (int i = count - 1; i >= 0; --i) {
        const overlay_triangle* glyph = &scene[i];
        int lo = 0, hi = shown->ui_count;
        while (lo < hi) {
            const int mid = lo + (hi - lo) / 2;
            if (shown->ui[mid].order <= glyph->order)
                lo = mid + 1;
            else
                hi = mid;
        }
        order->next[i] = order->first[lo];
        order->first[lo] = i;
    }
}

static void append_ui_glyphs(const ui_glyph_order* order, int gap)
{
    int index = order->first[gap];
    if (index < 0)
        return;
    flush();
    while (index >= 0) {
        if (overlay_count == overlay_cap && !overlay_reserve(overlay_count + 1))
            overlay_bake_all();
        const overlay_triangle* glyph = &order->scene[index];
        overlay[overlay_count++] = *glyph;
        overlay_cells_set(glyph->box);
        index = order->next[index];
    }
}

/* The art of `id` a game frame published (PC_UI_SCREEN_ART), or NULL. */
static const pc_ui_screen_art* screen_art_of(const recording* rec, int id)
{
    for (int i = 0; i < rec->ui_count; ++i)
        if (rec->ui[i].kind == PC_UI_SCREEN_ART && rec->ui[i].art.id == id)
            return &rec->ui[i].art;
    return NULL;
}

/* A word of the raw printer's small capitals (the OK of the Workshop or Storage) as the typography sets the game's own (status_rect): each sprite drawn as itself for the
 * layout off (TEXT_TAG_GLYPH), then its glyph's image where the word is set (both layouts); 0 when the word is not set: the sprites are drawn plain. The
 * cells are in draw pixels, the string's last letter first; `origin` and `k` place them in the view. */
static int screen_art_word(const pc_ui_screen_art* art, const pc_ui_cell* cells, float origin, float k, unsigned bgr)
{
    pc_ui_text_word_glyph glyphs[PC_UI_ART_CELLS];
    pc_ui_text_quad quads[PC_UI_ART_CELLS];
    if (!pc_ui_text_layout_on(pc_hw_scale))
        return 0;
    for (int i = 0; i < art->count; ++i) {
        const pc_ui_cell* c = &art->cell[art->count - 1 - i];
        glyphs[i] = (pc_ui_text_word_glyph){ .x = (int)c->x, .y = (int)c->y, .u = c->u, .v = c->v, .w = (int)c->w, .clut = c->clut };
    }
    if (!pc_ui_text_word_cells(renderer_view(), glyphs, art->count, art->cell[0].tpage, quads))
        return 0;
    for (int i = 0; i < art->count; ++i) {
        triangle_tag = TEXT_TAG_GLYPH;
        ui_cell(&cells[i]);
        triangle_tag = 0;
        const pc_ui_text_quad* q = &quads[art->count - 1 - i];
        if (q->image < 0)
            continue;
        const pc_ui_cell* c = &art->cell[i];
        const int found = pc_ui_upscale_lookup_image(q->image, pc_hw_scale, text_offset);
        if (found <= 0)
            continue; /* (the atlas is full: the present pass does not reset it, as text_emit's) */
        text_piece p;
        memset(&p, 0, sizeof p);
        p.info = (pc_ui_text_piece_info){ shown_rect[0] + c->x, shown_rect[1] + c->y, 1.0f, c->u, c->v, (int)c->h, c->tpage, c->clut,
            { shown_rect[0], shown_rect[1], shown_rect[2], shown_rect[3] } };
        p.rgb = bgr, p.code = 0x64 | (unsigned)c->raw | (unsigned)c->semi << 1;
        text_bounds[0] = text_bounds[1] = 0, text_bounds[2] = q->w, text_bounds[3] = q->h;
        const float x0 = shown_rect[0] + origin + (c->x + q->x - origin) * k, y0 = shown_rect[1] + c->y + q->y;
        for (int tag = 0; tag < 2; tag++) {
            triangle_tag = tag ? TEXT_TAG_LINE : TEXT_TAG_CELL;
            text_quad(x0, y0, x0 + q->w * q->k * k, y0 + q->h * q->k, 0, 0, q->w, q->h, 1, &p);
        }
        triangle_tag = 0;
    }
    return 1;
}

/* Screen art that fades by its colour (PC_UI_SCREEN_ART: the logos, the credits' backdrop, Game Over's choices, the OKs of the Workshop and Storage): the game's sprites at the
 * grey level of the image's moment, on the line between the two game frames' published levels (screen_fade.h, as the fade layer: 0 at the older frame's, 1
 * at the newer's); an image at a game frame (a display at the game's rate) the shown frame's own level, the game's picture. In a wider view the sprites
 * hold the edge their items held, or compress about the middle, as the game's own 2D does (ui_anchor_origin). `time` is a replay's moment. */
/* A palette pulse's (pc_ui_art_ramp) colours at a whole `weight` (0..16), the 16 a cell reads (the run's first or, `second`, the next): each
 * channel the game's blend (_pulseTimeAttackEnd: a * weight + b * (16 - weight), over 16, rounded down), the game's own palette; the top
 * bit `a`'s. */
static void art_ramp_palette(const pc_ui_art_ramp* r, int second, int weight, uint16_t out[16])
{
    const int base = second ? 16 : 0;
    for (int i = 0; i < 16; ++i) {
        const unsigned a = r->a[base + i], b = r->b[base + i];
        unsigned c = a & 0x8000u;
        for (int shift = 0; shift < 15; shift += 5) {
            const int mix = (int)(a >> shift & 31u) * weight + (int)(b >> shift & 31u) * (16 - weight);
            c |= ((unsigned)(mix / 16) & 31u) << shift;
        }
        out[i] = (uint16_t)c;
    }
}

/* Cell `i` of the shown frame's screen art `index`, with its palette: `made` (16 colours the present pass made) or the art's own captured one. */
static void art_cell_draw(const recording* shown, int index, int i, const pc_ui_cell* cell, const uint16_t* made)
{
    const unsigned page = cell->tpage, palette = cell->clut;
    if (!made || !tex_pin_made_palette(page, palette, made, 16))
        tex_pin_palette(page, palette, shown->art_palette[index][i].slot, shown->art_palette[index][i].version);
    ui_cell(cell);
    flush();
    tex_pin_palette(0, 0, 0, 0);
}

static void draw_screen_art(const recording* shown, int index, float time)
{
    const pc_ui_screen_art* art = &shown->ui[index].art;
    if (art->ramp.on) {
        /* (the pulse: the cells' own colours with the game's palette of the frame before, then this frame's over it at the image's moment
         * (0 at the older frame, 1 at the newer): each channel on the line between the two frames' colours, finer than the palette's 5 bits;
         * at a game frame the frame's own palette alone, the game's picture) */
        const float t = presenting_replay ? time : image_fade_time;
        const pc_ui_screen_art* newer = t >= 0.0f ? screen_art_of(&recordings[newest], art->id) : NULL;
        const pc_ui_art_ramp* r = newer && newer->ramp.on ? &newer->ramp : &art->ramp;
        const float over = t >= 0.0f && t < 1.0f ? t : 1.0f;
        const float k = pc_view_k(shown->narrowing), origin = ui_anchor_origin(art->anchor);
        for (int i = 0; i < art->count; ++i) {
            pc_ui_cell cell = art->cell[i];
            cell.x = origin + (cell.x - origin) * k, cell.w *= k;
            for (int c = 0; cell.quad && c < 4; ++c)
                cell.corner[c][0] = origin + (cell.corner[c][0] - origin) * k;
            /* (an additive cell, MENUF's pop-in while it comes in: drawn once, with the newer frame's palette; two draws would add twice) */
            const int adds = (int)(art->ramp.adds >> i & 1u);
            for (int pass = over < 1.0f && !adds ? 0 : 1; pass < 2; ++pass) {
                uint16_t colours[16];
                art_ramp_palette(r, (int)(art->ramp.second >> i & 1u), pass ? r->weight : r->from, colours);
                primitive_opacity = pass && over < 1.0f && !adds ? (int)lroundf(over * 256.0f) : 256;
                art_cell_draw(shown, index, i, &cell, colours);
            }
        }
        primitive_opacity = 256;
        return;
    }
    const int narrowing = shown->narrowing;
    const float t = presenting_replay ? time : image_fade_time;
    float level = (float)art->level;
    if (t >= 0.0f) {
        const pc_ui_screen_art* older = screen_art_of(&recordings[previous], art->id);
        const pc_ui_screen_art* newer = screen_art_of(&recordings[newest], art->id);
        const float to = newer ? (float)newer->level : level;
        const float from = older ? (float)older->level : newer ? (float)newer->from : level;
        level = pc_screen_fade_level(from, to, t);
    }
    level = fminf(fmaxf(level, 0.0f), 255.0f);
    const int whole = (int)level;
    const float k = pc_view_k(narrowing), origin = ui_anchor_origin(art->anchor);
    pc_ui_cell cells[PC_UI_ART_CELLS];
    for (int i = 0; i < art->count; ++i) {
        cells[i] = art->cell[i];
        cells[i].x = origin + (cells[i].x - origin) * k;
        cells[i].w *= k;
        cells[i].bgr = (unsigned)whole * 0x010101u;
    }
    primitive_rgb_fraction = (int8_t)lroundf((level - (float)whole) * 127.0f); /* (the level between two whole ones: the shader adds it to the colour) */
    if (art->word && screen_art_word(art, cells, origin, k, (unsigned)whole * 0x010101u)) {
        primitive_rgb_fraction = 0;
        return;
    }
    for (int i = 0; i < art->count; ++i)
        art_cell_draw(shown, index, i, &cells[i], NULL);
    primitive_rgb_fraction = 0;
}

/* The loading screen (pc_ui_loading: NOW LOADING) where the frame buffer's picture was: the picture's texels as runs of one colour on each row (the
 * screen behind is black, as the game cleared it) across the view as the frame buffer is shown, or its lines' glyph images placed as the
 * carriers drawn into the frame were. */
static void draw_loading(const pc_ui_loading* l, int narrowing)
{
    const float k = pc_view_k(narrowing), origin = ui_anchor_origin(PC_HUD_ANCHOR_CENTRE), across = shown_rect[2] / 320.0f;
    primitive_opacity = 256;
    primitive_cover = 1, primitive_direct = 1; /* (the picture is the frame buffer's: across the whole view, as the frame is shown, in its colours) */
    for (int y = 0; y < l->h; ++y)
        for (int x = 0, end; x < l->w; x = end) {
            const unsigned c = l->texel[y * l->w + x] & 0x7fffu;
            for (end = x + 1; end < l->w && (l->texel[y * l->w + end] & 0x7fffu) == c; ++end)
                ;
            if (!c)
                continue;
            unsigned bgr = 0;
            for (int ch = 0; ch < 3; ++ch) {
                const unsigned v = c >> (5 * ch) & 31u;
                bgr |= (v << 3) << (8 * ch); /* (primitive_direct: the channel's 5 bits, shown as v / 31 exactly, the frame buffer's texel) */
            }
            const pc_ui_cell cell = { .x = (float)(l->x + x) * across, .y = (float)(l->y + y), .w = (float)(end - x) * across, .h = 1.0f,
                .untextured = 1, .bgr = bgr, .right_bgr = bgr, .bottom_bgr = bgr };
            ui_cell(&cell);
        }
    flush();
    primitive_cover = primitive_direct = 0;
    for (int i = 0; i < l->lines; ++i) {
        const int found = pc_ui_upscale_lookup_image(l->line[i].image, pc_hw_scale, text_offset);
        if (found <= 0)
            continue; /* (the atlas is full: the present pass does not reset it, as text_emit's) */
        text_piece p;
        memset(&p, 0, sizeof p);
        const float x0 = shown_rect[0] + origin + ((float)l->line[i].x - origin) * k, y0 = shown_rect[1] + (float)l->line[i].y;
        p.info = (pc_ui_text_piece_info){ x0, y0, 1.0f, PC_PICTURE_U, PC_PICTURE_V, 1, 0, PC_PICTURE_CLUT,
            { shown_rect[0], shown_rect[1], shown_rect[2], shown_rect[3] } };
        p.rgb = 0x808080u, p.code = 0x64;
        text_bounds[0] = text_bounds[1] = 0, text_bounds[2] = l->line[i].w, text_bounds[3] = l->line[i].h;
        for (int tag = 0; tag < 2; tag++) {
            triangle_tag = tag ? TEXT_TAG_LINE : TEXT_TAG_CELL;
            text_quad(x0, y0, x0 + (float)l->line[i].w * k, y0 + (float)l->line[i].h, 0, 0, l->line[i].w, l->line[i].h, 1, &p);
        }
        triangle_tag = 0;
    }
}

/* The menu's background (pc_ui_menu_background) at the step of the image's moment `time` (1: the game frame's own step), on the line from the
 * frame before's: what 58EC.c _renderBackground draws at that step. Plain: the black tile at the opacity the step gives the field (0 to 1 over
 * the fade's first `cut`), then the picture at its brightness at the opacity after it. The game's own: the frame behind at 128 less the
 * picture's level (a half blend), then the picture added at step * 8. At 16 the picture whole. The tile and the frame behind cover the view;
 * the picture compresses about the middle in a wider view, as the game's 2D does (_anchorPicture). */
static void draw_menu_background(const pc_ui_menu_background* b, float time, int narrowing)
{
    const float step = fminf(fmaxf((float)b->before + (float)(b->step - b->before) * time, 0.0f), 16.0f);
    const float bright = (float)b->brightness_before + (float)(b->brightness - b->brightness_before) * time;
    float tile = 0.0f, picture = 1.0f, level = bright, behind = -1.0f;
    int semi = 0;
    if (step >= 16.0f)
        level = fminf(bright, 255.0f);
    else if (b->plain) {
        const float u = step / 16.0f;
        tile = fminf(fmaxf(u / b->cut, 0.0f), 1.0f);
        picture = fminf(fmaxf((u - b->cut) / (1.0f - b->cut), 0.0f), 1.0f);
        level = fminf(fmaxf(bright, 0.0f), 255.0f);
    } else {
        level = step * 8.0f, behind = 128.0f - level, semi = 1;
    }
    const float k = pc_view_k(narrowing), origin = ui_anchor_origin(PC_HUD_ANCHOR_CENTRE);
    /* (the frame behind first, under the picture: the game draws the frame buffer over itself, half and half at 128 - level, so what is
     * behind keeps 1 - level / 256 of its light; here it is under this pass already, darkened by black at that opacity) */
    for (int i = 0; behind >= 0.0f && i < b->count[PC_UI_BACKGROUND_BEHIND]; ++i) {
        pc_ui_cell cell = b->cell[PC_UI_BACKGROUND_BEHIND][i];
        cell.untextured = 1, cell.bgr = cell.right_bgr = cell.bottom_bgr = 0, cell.semi = 0, cell.raw = 0;
        primitive_rgb_fraction = 0;
        primitive_opacity = (int)lroundf((128.0f - behind) * 256.0f / 256.0f);
        ui_cell(&cell);
    }
    primitive_opacity = 256;
    for (int i = 0; tile > 0.0f && i < b->count[PC_UI_BACKGROUND_TILE]; ++i) { /* (the tile first: it dims what is behind the picture) */
        pc_ui_cell cell = b->cell[PC_UI_BACKGROUND_TILE][i];
        cell.bgr = cell.right_bgr = cell.bottom_bgr = 0, cell.semi = 0;
        primitive_rgb_fraction = 0;
        primitive_opacity = (int)lroundf(tile * 256.0f);
        ui_cell(&cell);
    }
    for (int i = 0; picture > 0.0f && level > 0.0f && i < b->count[PC_UI_BACKGROUND_PICTURE]; ++i) {
        pc_ui_cell cell = b->cell[PC_UI_BACKGROUND_PICTURE][i];
        const int whole = (int)level;
        cell.x = origin + (cell.x - origin) * k, cell.w *= k;
        cell.bgr = (unsigned)whole * 0x010101u, cell.semi = semi;
        primitive_rgb_fraction = (int8_t)lroundf((level - (float)whole) * 127.0f);
        primitive_opacity = (int)lroundf(picture * 256.0f);
        ui_cell(&cell);
    }
    primitive_rgb_fraction = 0;
    primitive_opacity = 256;
}

/* The title's 4:3 picture compresses about the middle of its draw area in a wider view, as the game's own sprites do. */
static float title_menu_scale = 1.0f;

/* `light`: the grey level (0..255), whole and the part between two whole levels (primitive_rgb_fraction: the lights between two game frames'). */
static void title_menu_sprite(float x, float y, int w, int h, unsigned page,
    unsigned uv, float light, int semi)
{
    const float middle = shown_rect[2] * 0.5f;
    const int whole = (int)light;
    const pc_ui_cell cell = {
        .x = middle + (x - shown_rect[0] - middle) * title_menu_scale, .y = y - shown_rect[1],
        .w = w * title_menu_scale, .h = (float)h,
        .u = uv & 255, .v = (uv >> 8) & 255, .tex_w = w, .tex_h = h,
        .tpage = page, .clut = uv >> 16, .bgr = (unsigned)whole * 0x010101, .semi = semi,
    };
    primitive_rgb_fraction = (int8_t)lroundf((light - (float)whole) * 127.0f);
    ui_cell(&cell);
    primitive_rgb_fraction = 0;
}

/* A colour of a label's palette between two game frames' (PS1 5551: each channel on the line, the mask bit the newer one's). */
static uint16_t title_menu_colour(uint16_t a, uint16_t b, float t)
{
    if (!a || !b) /* (a transparent entry stays one until the frame it changes) */
        return t < 1.0f ? a : b;
    unsigned out = b & 0x8000u;
    for (int shift = 0; shift < 15; shift += 5) {
        const float from = (float)(a >> shift & 31), to = (float)(b >> shift & 31);
        out |= (unsigned)lroundf(from + (to - from) * t) << shift;
    }
    return (uint16_t)out;
}

/* The menu at an image: the places on the line between the two game frames' poses at `time`; the lights and the text's palette on it on the
 * line between the two frames' too (the tint ramps). */
static void draw_title_menu(const pc_ui_title_menu* title, float time, int narrowing)
{
    const float glide = time, tint = time;
    title_menu_scale = pc_view_k(narrowing);
    for (int i = 0; i < 2; ++i) {
        pc_ui_cell cell = title->background[i];
        cell.x += title->draw_x - shown_rect[0];
        cell.y += title->draw_y - shown_rect[1];
        const float middle = shown_rect[2] * 0.5f;
        cell.x = middle + (cell.x - middle) * title_menu_scale;
        cell.w *= title_menu_scale;
        ui_cell(&cell);
    }
    for (int i = PC_UI_TITLE_LABELS - 1; i >= 0; --i) {
        const pc_ui_title_label* label = &title->labels[i];
        const pc_ui_title_pose* a = &label->before;
        const pc_ui_title_pose* b = &label->now;
        if (!b->enabled)
            continue;
        float y = b->outline, x = b->submenu ? 64 : y, light = b->outline_light;
        if (a->enabled) {
            y = a->outline + (y - a->outline) * glide;
            float ax = a->submenu ? 64 : a->outline;
            x = ax + (x - ax) * glide;
            light = a->outline_light + (light - a->outline_light) * tint;
        }
        if (light >= 1) {
            title_menu_sprite(title->draw_x + (short)label->outline_xy + x,
                title->draw_y + (short)(label->outline_xy >> 16) + y,
                label->outline_wh & 0xffff, label->outline_wh >> 16, label->outline_page,
                label->outline_uv, fminf(light, 255.0f), 1);
        }
    }
    for (int i = PC_UI_TITLE_LABELS - 1; i >= 0; --i) {
        const pc_ui_title_label* label = &title->labels[i];
        const pc_ui_title_pose* a = &label->before;
        const pc_ui_title_pose* b = &label->now;
        if (!b->enabled)
            continue;
        float text = b->text, saturation = b->text_light;
        int pinned = 0;
        if (a->enabled) {
            text = a->text + (text - a->text) * glide;
            saturation = a->text_light + (saturation - a->text_light) * tint;
            if (tint < 1.0f && memcmp(a->clut, b->clut, sizeof b->clut)) {
                uint16_t colours[16];
                for (int c = 0; c < 16; ++c)
                    colours[c] = title_menu_colour(a->clut[c], b->clut[c], tint);
                pinned = tex_pin_made_palette(label->text_page, label->text_uv >> 16, colours, 16);
            }
        }
        /* Keep the original strip window and texture crop. */
        int x = b->submenu ? 192 : (int)text + 128;
        const int left = x < 176 ? 176 - x : 0;
        int w = 128 - left;
        x += left;
        if (x + w > 336)
            w = 336 - x;
        for (int row = 0; row < 32; ++row) {
            const float y = row + text;
            const int band = ((int)y >> 5) & 3;
            if (!band || w <= 0)
                continue;
            float alpha = saturation;
            if (!b->submenu && band == 1)
                alpha *= (y - 32) / 32;
            if (!b->submenu && band == 3)
                alpha *= (127 - y) / 32;
            const float light = fminf(255, fmaxf(0, alpha));
            title_menu_sprite(title->draw_x + x, title->draw_y + y + 240, w, 1, label->text_page,
                label->text_uv + left + ((unsigned)row << 8), light, (int)light != 128 || (!b->submenu && band != 2));
        }
        if (pinned) {
            flush();
            tex_pin_palette(0, 0, 0, 0);
        }
    }
}

/* The level of the screen fade the picture under the UI being drawn is at (0: none). The UI of a frame the live target no longer shows
 * belongs to that picture, which the grade pass fades; the UI is drawn after it, so it takes the same fade (else the HUD of the room left
 * behind showed unfaded over a door's black; a retained picture's at the level its 3D pixels are, not the step of the game frame). */
static float ui_over_fade;
/* With a level of fade over the UI of the newest frame (the picture is still the live target's): the submission order of the frame's last fade quad. What the
 * game drew before that quad is under it and takes the level; what it drew after (a menu, a message) stays lit, as on the screen. 0: all of the UI is
 * under the fade (the UI of a frame the target no longer shows). */
static uint64_t ui_over_fade_order;

static void draw_ui_fade_quad(uint64_t order)
{
    const int screen = primitive_screen;
    primitive_screen = 1;
    primitive_order = order;
    dialogue_quad(0, 0, shown_rect[2], shown_rect[3], (unsigned)roundf(fminf(ui_over_fade, 1.0f) * 255.0f) * 0x010101, 2, 64);
    primitive_screen = screen;
}

/* Whether any label of the title menu is between two poses in what the present pass draws between game frames (its places,
 * its lights and palette): else the game's own picture is the menu, and nothing is drawn over it. */
static int title_menu_moving(const pc_ui_title_menu* title)
{
    for (int i = 0; i < PC_UI_TITLE_LABELS; ++i) {
        const pc_ui_title_pose *a = &title->labels[i].before, *b = &title->labels[i].now;
        if ((a->enabled != b->enabled || a->submenu != b->submenu || a->outline != b->outline || a->text != b->text))
            return 1;
        if (a->enabled && b->enabled && (a->outline_light != b->outline_light || a->text_light != b->text_light
            || memcmp(a->clut, b->clut, sizeof b->clut)))
            return 1;
    }
    return 0;
}

/* The battle HUD's figure as Ashley's model (hud_figure.c): its lit triangles, back to front, untextured Gouraud in the UI pass at the sprites' place
 * (x narrowed as the view's). */
/* The fade the model figure takes: the largest of the shown frame's, the newest's and the one before's. The sprites sit under the game's own quad at a level between the two
 * frames', so the model, which is drawn a step at a time, is never lighter than they are, and is black wherever they are. */
static float figure_fade_of(const recording* shown)
{
    const float level = fmaxf(fmaxf(shown == &recordings[newest] ? 0.0f : shown->fade, present_fade), recordings[previous].fade);
    return level > 0.0f && !present_world ? 1.0f : level;
}

static void draw_figure(const pc_ui_figure* figure, int narrowing, float picture_fade)
{
    static pc_figure_tri tris[PC_FIGURE_TRIANGLES];
    int opaque = 0;
    const float edge = pc_hud_figure_edge; /* output pixels the soft edge reaches out */
    const int count = pc_hud_figure_triangles(figure->status, figure->x, figure->y, figure->w, figure->h, pc_view_k(narrowing),
        edge / (float)pc_hw_scale_x, edge / (float)pc_hw_scale, tris, PC_FIGURE_TRIANGLES, &opaque);
    const pc_hw_tri_decision decision = { .action = PC_HW_TRI_DRAW, .ui = 1 };
    const int saved_cover = exact_cover;
    /* The screen fade over the picture: the figure is under it as the sprites were (their items sit before the game's fade quad). A pass that draws a fade quad
     * itself (ui_over_fade) dims it there too; the figure's own take keeps it dark where that quad's rounding leaves a trace. */
    const float fade = fminf(fmaxf(picture_fade, ui_over_fade), 1.0f);
    const int subtract = (int)(fade * 255.0f + 0.5f);
    int brightest = 0;
    for (int t = 0; t < opaque; ++t)
        for (int i = 0; i < 3; ++i)
            for (int c = 0; c < 3; ++c)
                brightest = tris[t].rgb[i][c] > brightest ? tris[t].rgb[i][c] : brightest;
    if (brightest <= subtract)
        return; /* the fade has taken the whole figure to black: nothing to draw (a black figure still marks its outline in the grade) */
    for (int pass = 0; pass < 2; ++pass) /* the outline first, under the figure */
        for (int t = 0; t < count; ++t) {
            int xy[6], uv[6] = { 0 }, rgb[9];
            if (tris[t].outline != (pass == 0))
                continue;
            exact_cover = tris[t].soft;
            if (exact_cover && !tris[t].outline && tris[t].rgb[0][0] <= subtract && tris[t].rgb[0][1] <= subtract && tris[t].rgb[0][2] <= subtract)
                continue; /* (an edge strip of a colour the fade has taken to black draws nothing; the outline's, black, still darkens what is behind it) */
            for (int i = 0; i < 3; ++i) {
                exact_xy[2 * i] = shown_rect[0] + tris[t].xy[i][0], exact_xy[2 * i + 1] = shown_rect[1] + tris[t].xy[i][1];
                xy[2 * i] = (int)exact_xy[2 * i], xy[2 * i + 1] = (int)exact_xy[2 * i + 1];
                uv[2 * i] = tris[t].cover[i];
                for (int c = 0; c < 3; ++c)
                    rgb[3 * i + c] = tris[t].rgb[i][c] > subtract ? tris[t].rgb[i][c] - subtract : 0;
            }
            pc_hw_triangle_apply(xy, uv, rgb, 0x30, 0, 0, pc_tex_window_none(), shown_rect, 0, 0, &decision);
        }
    exact_cover = saved_cover;
}

/* A damage number's cells at the UI text scale (ui_text font: as ui_text.c pc_ui_text_popup_place places the game's own popup quads): that much
 * larger about its middle across, and down the middle of its last digit (the least of the bounce). `digits`: the digit cells, first. */
static void scale_popup_cells(pc_ui_cell* cells, int count, int digits)
{
    const float scale = PC_UI_DRAW_SETTING(text_scale, pc_ui_text_scale());
    if (count <= 0 || digits <= 0 || scale == 1.0f || PC_UI_DRAW_SETTING(text, pc_ui_text) != PC_UI_TEXT_FONT)
        return;
    float x0 = cells[0].x, x1 = cells[0].x + cells[0].w;
    for (int i = 1; i < count; ++i)
        x0 = fminf(x0, cells[i].x), x1 = fmaxf(x1, cells[i].x + cells[i].w);
    const float ax = (x0 + x1) * 0.5f, ay = cells[digits - 1].y + cells[digits - 1].h * 0.5f;
    for (int i = 0; i < count; ++i) {
        cells[i].x = ax + (cells[i].x - ax) * scale, cells[i].y = ay + (cells[i].y - ay) * scale;
        cells[i].w *= scale, cells[i].h *= scale;
    }
}

/* Pictures of words as one line of text with ui_text font (pc_ui_word_line: a combat label over an actor, from its record's cells,
 * pc_ui_actor_word_cells; the equipment stat change and the battle-mode word, from their HUD records' cells at the image's moment): the
 * labels style (ui_text.h pc_ui_text_label_line), placed as its pieces are (the slide, the view's compression, the shift between the ticks'
 * places), at the UI text scale about the line's middle, coloured as its first cell through its CLUT and colour (the fade, the light,
 * a pulse), in place of its pieces. 0 when it is not set (its pieces are drawn). */
static int ui_label_line(const pc_ui_cell* cells, const pc_ui_word_line* line)
{
    pc_ui_text_quad quads[24];
    int slot = -1;
    if (line->count <= 0 || line->cells <= 0 || !pc_ui_text_layout_on(pc_hw_scale))
        return 0;
    const pc_ui_cell* c = &cells[line->first];
    const int n = pc_ui_text_label_line(renderer_view(), line->text, c->tpage, c->clut, line->count,
        (const int (*)[4])line->piece, line->h, line->span, quads, 24, &slot);
    if (n <= 0)
        return 0;
    float middle = 0;
    if (line->span[1] > line->span[0])
        middle = (line->span[0] + line->span[1]) * 0.5f;
    else
        for (int i = 0; i < line->count; ++i)
            middle += line->piece[i][3] * 0.5f;
    const float k = line->k, scale = PC_UI_DRAW_SETTING(text_scale, pc_ui_text_scale());
    const float ax = line->x + middle * k, ay = line->y + line->h * 0.5f;
    primitive_opacity = c->opacity ? c->opacity : 256;
    float box[4] = { 1e9f, 1e9f, -1e9f, -1e9f };
    for (int i = 0; i < n; ++i) {
        const pc_ui_text_quad* q = &quads[i];
        const float x0 = ax + (line->x + q->x * k - ax) * scale, y0 = ay + (line->y + q->y - ay) * scale;
        const float x1 = x0 + q->w * q->k * k * scale, y1 = y0 + q->h * q->k * scale;
        box[0] = fminf(box[0], x0), box[1] = fminf(box[1], y0), box[2] = fmaxf(box[2], x1), box[3] = fmaxf(box[3], y1);
        if (pc_ui_upscale_lookup_image(q->image, pc_hw_scale, text_offset) <= 0)
            continue; /* (the atlas is full: the present pass does not reset it, as text_emit's) */
        text_piece p;
        memset(&p, 0, sizeof p);
        p.info = (pc_ui_text_piece_info){ shown_rect[0] + c->x, shown_rect[1] + c->y, 1.0f, c->u, c->v, (int)c->h, c->tpage, c->clut,
            { shown_rect[0], shown_rect[1], shown_rect[2], shown_rect[3] } };
        p.rgb = c->bgr, p.code = 0x64 | (unsigned)c->raw | (unsigned)c->semi << 1;
        text_bounds[0] = text_bounds[1] = 0, text_bounds[2] = q->w, text_bounds[3] = q->h;
        for (int tag = 0; tag < 2; tag++) {
            triangle_tag = tag ? TEXT_TAG_LINE : TEXT_TAG_CELL;
            text_quad(shown_rect[0] + x0, shown_rect[1] + y0, shown_rect[0] + x1, shown_rect[1] + y1, 0, 0, q->w, q->h, 1, &p);
        }
        triangle_tag = 0;
    }
    primitive_opacity = 256;
    /* (where it was drawn, in game pixels before the view's compression: RPC ui_text label_lines) */
    pc_ui_text_label_line_placed(slot, line->origin + (box[0] - line->origin) / k, box[1], line->origin + (box[2] - line->origin) / k, box[3]);
    return 1;
}

/* MISS over an actor (its record's letters, the info style's small capitals, right to left, squashed about their middle as it comes
 * and goes) with ui_text font: set as one word of the small capitals (ui_text.h pc_ui_text_word_cells), squashed as its letters are, at
 * the UI text scale about the word's middle. 0 when the word is not set (its letters are drawn plain). */
static int ui_miss_word(const pc_ui_cell* cells, int count, const float shift[2])
{
    pc_ui_cell drawn[PC_UI_WORD_CELLS];
    pc_ui_text_word_glyph glyphs[PC_UI_WORD_CELLS];
    pc_ui_text_quad quads[PC_UI_WORD_CELLS];
    if (count <= 0 || count > PC_UI_WORD_CELLS || !pc_ui_text_layout_on(pc_hw_scale))
        return 0;
    for (int i = 0; i < count; ++i) { /* (left to right: the word is set by its letters' places) */
        int at = i;
        while (at > 0 && drawn[at - 1].x > cells[i].x)
            drawn[at] = drawn[at - 1], --at;
        drawn[at] = cells[i];
    }
    /* The letters' places as the game sets them (the view's compression undone: the cells' widths against their texels), unsquashed. */
    const float k = drawn[0].tex_w > 0 ? drawn[0].w / (float)drawn[0].tex_w : 1.0f;
    const float mid = drawn[0].y + drawn[0].h * 0.5f, sy = drawn[0].tex_h > 0 ? drawn[0].h / (float)drawn[0].tex_h : 1.0f;
    const int base = (int)lroundf((drawn[0].x - shift[0]) / k);
    for (int i = 0; i < count; ++i)
        glyphs[i] = (pc_ui_text_word_glyph){ .x = base + (int)lroundf((drawn[i].x - drawn[0].x) / k),
            .y = (int)lroundf(mid - shift[1] - drawn[i].tex_h * 0.5f), .u = drawn[i].u, .v = drawn[i].v, .w = drawn[i].tex_w,
            .clut = drawn[i].clut };
    if (!pc_ui_text_word_cells(renderer_view(), glyphs, count, drawn[0].tpage, quads))
        return 0;
    float x0 = drawn[0].x, x1 = drawn[count - 1].x + drawn[count - 1].w;
    const float scale = PC_UI_DRAW_SETTING(text_scale, pc_ui_text_scale()), ax = (x0 + x1) * 0.5f;
    for (int i = 0; i < count; ++i) {
        const pc_ui_cell* c = &drawn[i];
        primitive_opacity = c->opacity ? c->opacity : 256;
        triangle_tag = TEXT_TAG_GLYPH;
        ui_cell(c);
        triangle_tag = 0;
        const pc_ui_text_quad* q = &quads[i];
        if (q->image < 0 || pc_ui_upscale_lookup_image(q->image, pc_hw_scale, text_offset) <= 0)
            continue;
        text_piece p;
        memset(&p, 0, sizeof p);
        p.info = (pc_ui_text_piece_info){ shown_rect[0] + c->x, shown_rect[1] + c->y, 1.0f, c->u, c->v, (int)c->h, c->tpage, c->clut,
            { shown_rect[0], shown_rect[1], shown_rect[2], shown_rect[3] } };
        p.rgb = c->bgr, p.code = 0x64 | (unsigned)c->raw | (unsigned)c->semi << 1;
        text_bounds[0] = text_bounds[1] = 0, text_bounds[2] = q->w, text_bounds[3] = q->h;
        /* (the glyph's image from its letter's unsquashed top, squashed about the word's middle with its letters) */
        const float top = mid - c->tex_h * 0.5f;
        const float gx = c->x + q->x * k;
        const float gy0 = mid + (top + q->y - mid) * sy, gy1 = mid + (top + q->y + q->h * q->k - mid) * sy;
        const float qx0 = ax + (gx - ax) * scale, qx1 = ax + (gx + q->w * q->k * k - ax) * scale;
        const float qy0 = mid + (gy0 - mid) * scale, qy1 = mid + (gy1 - mid) * scale;
        for (int tag = 0; tag < 2; tag++) {
            triangle_tag = tag ? TEXT_TAG_LINE : TEXT_TAG_CELL;
            text_quad(shown_rect[0] + qx0, shown_rect[1] + qy0, shown_rect[0] + qx1, shown_rect[1] + qy1, 0, 0, q->w, q->h, 1, &p);
        }
        triangle_tag = 0;
    }
    primitive_opacity = 256;
    return 1;
}

static void draw_present_ui(const recording* shown, float time, const ui_glyph_order* glyphs,
    int first, int end, unsigned char used[PC_UI_RECORDS])
{
    const recording* prior = &recordings[previous];
    /* The quad path normally takes attributes and pending geometry from
     * the draw stream. Give the pass its own unrounded 2D state. */
    pc_hw_attr saved_attr = cur_attr;
    const uintptr_t saved_packet = current_packet;
    const int saved_effect = poly_effect;
    const uint64_t saved_order = primitive_order;
    const int saved_2d = primitive_2d, saved_cover = primitive_cover, saved_extend = primitive_extend;
    const int saved_anchor = primitive_anchor, saved_narrowed = primitive_narrowed, saved_opacity = primitive_opacity;
    const int saved_fade = primitive_edge_fade, saved_depth = has_pending_depth, saved_precise = has_pending_precise;
    const int saved_exact = has_exact, saved_exact_cover = exact_cover, saved_text_xy = has_text_xy;
    const int saved_line = has_line_x, saved_occlusion = occlusion_on, saved_pure = tex_pure;
    int saved_uv[2];
    float saved_xy[6];
    memcpy(saved_uv, primitive_uv_shift, sizeof saved_uv);
    memcpy(saved_xy, exact_xy, sizeof saved_xy);

    cur_attr = (pc_hw_attr){ .effect = -1 };
    primitive_2d = primitive_narrowed = has_exact = 1;
    primitive_cover = primitive_extend = primitive_anchor = primitive_edge_fade = 0;
    primitive_opacity = 256;
    const int suppressed = rsuppress;
    rsuppress = 0;
    primitive_uv_shift[0] = primitive_uv_shift[1] = 0;
    has_pending_depth = has_pending_precise = exact_cover = has_text_xy = has_line_x = occlusion_on = 0;
    const float saved_anchor_left = anchor_left, saved_anchor_right = anchor_right;
    const float saved_edge_y[2] = { edge_fade_y[0], edge_fade_y[1] };
    const float saved_edge_a[2] = { edge_fade_a[0], edge_fade_a[1] };
    anchor_left = shown_rect[0];
    anchor_right = shown_rect[0] + shown_rect[2];
    const float ordered_time = shown == &recordings[newest]
        && shown->seq == prior->seq + 1 ? time : 1;
    int fade_drawn = 0;
    ui_fade_narrowing = shown->narrowing;
    ui_fade_shown = shown;
    for (int i = first; i < end; ++i) {
        append_ui_glyphs(glyphs, i);
        const pc_ui_record* item = &shown->ui[i];
        if (ui_over_fade > 0.0f && ui_over_fade_order && !fade_drawn && item->order > ui_over_fade_order)
            draw_ui_fade_quad(ui_over_fade_order), fade_drawn = 1;
        primitive_order = item->order;
        if (item->kind == PC_UI_TITLE_MENU) {
            draw_title_menu(&item->title, time, shown->narrowing);
            continue;
        }
        if (item->kind == PC_UI_SCREEN_ART) {
            draw_screen_art(shown, i, time);
            continue;
        }
        if (item->kind == PC_UI_LOADING) {
            draw_loading(&item->loading, shown->narrowing);
            continue;
        }
        if (item->kind == PC_UI_MENU_BACKGROUND) {
            draw_menu_background(&item->background, ordered_time, shown->narrowing);
            continue;
        }
        if (item->kind == PC_UI_MENU_HAND) {
            draw_menu_hand(&item->hand, prior, ordered_time, shown->narrowing);
            continue;
        }
        if (item->kind == PC_UI_MENU_ROW) {
            draw_menu_row(&item->row, prior, ordered_time, shown->narrowing);
            continue;
        }
        if (pc_ui_record_hud(item->kind)) {
            draw_hud_cells(&item->hud, shown->hud_palette[i], ordered_time, shown->narrowing);
            continue;
        }
        if (item->kind == PC_UI_LEADER_KIND) {
            draw_leader(&item->leader, ordered_time, shown->narrowing);
            continue;
        }
        if (item->kind == PC_UI_FOLLOW_LINES) {
            draw_follow_lines(&item->follow, ordered_time, shown->narrowing);
            continue;
        }
        if (item->kind == PC_UI_SHAPES) {
            draw_shapes(shown, &item->shapes, ordered_time, shown->narrowing);
            continue;
        }
        if (item->kind >= PC_UI_DIALOGUE_TEXT) {
            const float sample_time = item->kind == PC_UI_SCREEN_FADE && item->dialogue.fade.step
                ? (image_fade_time >= 0.0f && !presenting_replay ? image_fade_time : 0.0f)
                : item->kind == PC_UI_SCREEN_FADE && image_fade_time >= 0.0f && !presenting_replay
                ? image_fade_time : item->kind == PC_UI_SCREEN_FADE && shown != &recordings[newest] ? 0.0f : item->kind != PC_UI_SCREEN_FADE && dialogue_tick_pose(ordered_time) ? 1 : ordered_time;
            draw_dialogue(item, prior, sample_time);
            continue;
        }
        if (item->kind == PC_HUD_FIGURE) {
            draw_figure(&item->figure, shown->narrowing, figure_fade_of(shown));
            continue;
        }
        if (item->kind == PC_HUD_GAUGES) {
            /* The adjacent tick samples are the start and end of the
             * interval. With one sample, hold its values and slide. */
            const pc_ui_gauges* before = &item->gauges;
            if (time < 1) {
                for (int j = prior->ui_count - 1; j >= 0; --j) {
                    if (prior->ui[j].kind == PC_HUD_GAUGES) {
                        before = &prior->ui[j].gauges;
                        break;
                    }
                }
            }
            pc_ui_cell cells[PC_UI_GAUGE_CELLS];
            pc_ui_gauge_word word;
            const int count = pc_ui_gauge_cells(before, &item->gauges, time, shown->narrowing, cells, &word);
            for (int j = 0; j < count; ++j) {
                if (j == word.first && word.count > 0) { /* (RISK ZERO: set as the tick's word is, its glyphs where this image has them) */
                    pc_ui_cell tick[PC_UI_GAUGE_CELLS], drawn[PC_UI_GAUGE_CELLS];
                    const int n = word.count;
                    for (int k = 0; k < n; ++k) { /* (left to right: the word is found by its glyphs' places) */
                        int at = k;
                        const pc_ui_cell* c = &cells[word.first + k];
                        while (at > 0 && drawn[at - 1].x > c->x)
                            tick[at] = tick[at - 1], drawn[at] = drawn[at - 1], --at;
                        drawn[at] = tick[at] = *c;
                        tick[at].x = roundf(word.origin + (c->x - word.origin) / word.k), tick[at].w = roundf(c->w / word.k);
                    }
                    if (ui_word(tick, drawn, n, 0, 0, word.origin, word.k, PC_UI_TEXT_INFO, NULL, 0)) {
                        j += n - 1;
                        continue;
                    }
                }
                ui_cell(&cells[j]);
            }
            continue;
        }
        const int word = item->kind == PC_HUD_ACTOR_WORD;
        const int now = word ? item->word.age : item->damage.age;
        float age = now, shift[2] = { 0, 0 };
        if (time < 1) {
            for (int j = prior->ui_count - 1; j >= 0; --j) {
                const pc_ui_record* before = &prior->ui[j];
                if (used[j] || !continues_ui_label(before, item))
                    continue;
                used[j] = 1;
                const int start = word ? before->word.age : before->damage.age;
                age = start + (now - start) * time;
                if (before->has_world && item->has_world)
                    present_shift(before->world, item->world, shown, time, shift);
                break;
            }
        }
        pc_ui_cell cells[PC_UI_DAMAGE_CELLS];
        pc_ui_word_line line;
        int count = word ? pc_ui_actor_word_cells(&item->word, age, shown->narrowing, shift, cells, &line)
                         : pc_ui_damage_cells(&item->damage, age, shown->narrowing, shift, cells);
        int from = 0; /* (the cells the typography drew: a combat label's pieces, MISS's letters) */
        if (word && item->word.miss)
            from = ui_miss_word(cells, count, shift) ? count : 0;
        else if (word)
            from = ui_label_line(cells, &line) ? line.cells : 0;
        else
            scale_popup_cells(cells, count, count - (item->damage.pool == 2 ? 2 : 0));
        for (int j = from; j < count; ++j)
            ui_cell(&cells[j]);
    }
    if (ui_over_fade > 0.0f && !fade_drawn)
        draw_ui_fade_quad(ui_over_fade_order ? ui_over_fade_order : shown->ui[end - 1].order + 1);
    flush();

    rsuppress = suppressed;
    anchor_left = saved_anchor_left, anchor_right = saved_anchor_right;
    memcpy(edge_fade_y, saved_edge_y, sizeof saved_edge_y);
    memcpy(edge_fade_a, saved_edge_a, sizeof saved_edge_a);
    cur_attr = saved_attr;
    current_packet = saved_packet;
    poly_effect = saved_effect;
    primitive_order = saved_order;
    primitive_2d = saved_2d, primitive_cover = saved_cover, primitive_extend = saved_extend;
    primitive_anchor = saved_anchor, primitive_narrowed = saved_narrowed, primitive_opacity = saved_opacity;
    primitive_edge_fade = saved_fade, has_pending_depth = saved_depth, has_pending_precise = saved_precise;
    has_exact = saved_exact, exact_cover = saved_exact_cover, has_text_xy = saved_text_xy;
    has_line_x = saved_line, occlusion_on = saved_occlusion, tex_pure = saved_pure;
    memcpy(primitive_uv_shift, saved_uv, sizeof saved_uv);
    memcpy(exact_xy, saved_xy, sizeof saved_xy);
}

struct ui_composition {
    const recording* shown;
    const ui_glyph_order* glyphs;
    float time;
    int next;
    unsigned char used[PC_UI_RECORDS];
};

static void draw_ordered_ui(ui_composition* composition, uint64_t order)
{
    const int index = composition->next;
    if (index >= composition->shown->ui_count || composition->shown->ui[index].order != order)
        return;
    while (composition->next < composition->shown->ui_count && composition->shown->ui[composition->next].order == order)
        ++composition->next; /* (a window's records share its place: draw_items.c join_window) */
    ui_pass_fbo = replay.fbo;
    draw_present_ui(composition->shown, composition->time, composition->glyphs,
        index, composition->next, composition->used);
    flush(); /* (its text held as the record's) */
    ui_pass_fbo = 0;
}

/* `replayed`: the scene under the UI is replayed from the shown frame's records, which do not hold the text the frame held back. The live target has
 * the text the overlay held when it turned off drawn into it already (hw_target): only a replayed scene takes it again (paused_text), so it is drawn
 * once whichever picture is under the UI. */
static int start_ui_overlay(const recording* shown, float time, ui_glyph_order* glyphs, int replayed)
{
    ui_overlay_paused = replayed && !overlay_count && paused_text_count;
    const overlay_triangle* scene_text = ui_overlay_paused ? paused_text : overlay;
    const int scene_count = ui_overlay_paused ? paused_text_count : overlay_count;
    swap_ui_overlay();
    overlay_count = 0;
    memset(overlay_cells, 0, sizeof overlay_cells);
    if (scene_count && !overlay_reserve(scene_count)) {
        swap_ui_overlay();
        return 0;
    }
    order_ui_glyphs(glyphs, shown, scene_text, scene_count);
    return 1;
}

static int compose_frame(const recording* a, const recording* b, float time)
{
    static ui_glyph_order glyphs;
    if (!b->ui_count || shown_rect[2] <= 0 || shown_rect[3] <= 0)
        return 0;
    /* A record with no place among the draws (a step fade over a held picture) puts all of them over the finished scene, where a record covers
     * what the game drew after it (a menu row's band over an option's slider): each kind that can have its place has it. */
    for (int i = 0; i < b->ui_count; ++i) {
        if (!pc_ui_record_placed(&b->ui[i]))
            return 0;
    }
    if (!start_ui_overlay(b, time, &glyphs, 1))
        return 0;
    ui_composition composition = { .shown = b, .glyphs = &glyphs, .time = time };
    replay_frame(a, b, time, &composition);
    ui_pass_fbo = replay.fbo;
    append_ui_glyphs(&glyphs, b->ui_count);
    ui_pass_fbo = 0;
    swap_ui_overlay();
    return 1;
}

static int redraw_present_ui(const recording* shown)
{
    if (!shown->ui_count)
        return 0;
    static ui_glyph_order glyphs;
    if (!start_ui_overlay(shown, 1.0f, &glyphs, 1))
        return 0;
    unsigned char used[PC_UI_RECORDS] = { 0 };
    ui_pass_fbo = replay.fbo;
    draw_present_ui(shown, 1.0f, &glyphs, 0, shown->ui_count, used);
    append_ui_glyphs(&glyphs, shown->ui_count);
    ui_pass_fbo = 0;
    swap_ui_overlay();
    return 1;
}

/* Where the image lies between the title menu's two poses: from its game frame's first field (`elapsed` vsyncs before `shown` was drawn) on to
 * the next frame's, the frame `period` vsyncs long. */
static float title_menu_time(const recording* shown, const pc_ui_title_menu* menu)
{
    const unsigned since = PH_VSYNC() - arrival[shown == &recordings[newest] ? newest : previous] + (unsigned)menu->elapsed;
    return fminf(1.0f, ((float)since + pc_present_phase) / (float)(menu->period > 0 ? menu->period : 2));
}

/* Whether the picture shown is one the recordings drew: the display is where it was when one of them was closed. A screen that draws nothing does not
 * close a frame, so the recordings stay the last drawn ones; when the display has moved on to a picture the game uploaded (the title's backdrop
 * after the logos), their UI is not on it. */
static int displayed_frame(void)
{
    return (recordings[newest].display[0] == shown_rect[0] && recordings[newest].display[1] == shown_rect[1])
        || (recordings[previous].display[0] == shown_rect[0] && recordings[previous].display[1] == shown_rect[1]);
}

static GLuint present_ui(GLuint source)
{
    ui_overlay_selected = 0;
    scene_redrawn = 0;
    scene_shown = shown_rect[2] > 0 && shown_rect[3] > 0 ? ui_recording()->seq : 0;
    if (photo_preparing || shown_rect[2] <= 0 || shown_rect[3] <= 0
        || (!recordings[newest].ui_count && !recordings[previous].ui_count))
        return source;
    const recording* shown = ui_recording();
    if (!shown->ui_count || (!presenting_replay && !displayed_frame()))
        return source;
    const int last = shown->ui_count - 1;
    const int title = shown->ui[last].kind == PC_UI_TITLE_MENU;
    if (title && (!pc_hw_draw_interpolate || pc_hw_pin_tick || pc_present_phase <= 0 || !title_menu_moving(&shown->ui[last].title)))
        return source;
    const float time = title ? title_menu_time(shown, &shown->ui[last].title) : presenting_replay ? present_blend : 1;
    GLuint fbo, colour;
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        fbo = colour = VK_TOKEN_UI;
    else
#endif
    {
        if (!ui_target.fbo)
            make_ui_target();
        fbo = ui_target.fbo, colour = ui_target.color;
    }
    if (ui_image.valid && ui_image.frame == frame_serial && ui_image.sequence == shown->seq
        && ui_image.source == source && ui_image.time == time && ui_image.overlay == overlay_on
        && ui_image.figure_fade == figure_fade_of(shown) && ui_image.fade_time == image_fade_time
        && !memcmp(ui_image.rect, shown_rect, sizeof shown_rect)) {
        ui_overlay_selected = 1;
        scene_replayed = ui_image.replayed, scene_redrawn = ui_image.redrawn;
        return colour;
    }

    /* Evaluate the authored scene from the same opening and ordered draw
     * records as an in-between. Keep the live framebuffer available for
     * game-side image operations and for frames without a retained opening. */
    GLuint scene = source;
    /* (the frame whose pixels are shown: with the buffers alternating that is the older game frame's while the newer is drawn. Its records are
     * drawn at their places among its own draws: one the game covered after it (the gauges under the memory card screen's backdrop) stays covered) */
    const recording* scene_frame = shown;
    int composed = presenting_replay && replay_ui_composed && source == replay.color && !photo_restored;
    /* Without an opening, its own or the frame before's (only the first frame, or memory running out), the live target is the scene and the
     * records are drawn over it all: never exact, as a record's place among the game's draws is lost (a record the game covered after it,
     * a menu's background under the rows drawn on it, comes over them) and the target may hold a newer frame's draws than the records'. */
    if (!title && !presenting_replay && !photo_restored && recording_composable(scene_frame)) {
        render_uv_trace_redraw(scene_frame->seq);
        composed = compose_frame(scene_frame, scene_frame, 1.0f);
        if (!composed)
            replay_frame(scene_frame, scene_frame, 1.0f, NULL);
        render_uv_trace_redraw(0);
        ms_end();
        scene = replay.color;
        force_replay = 1;
        scene_redrawn = scene_frame->seq;
    }

    const int x = shown_rect[0], y = shown_rect[1], x1 = x + shown_rect[2], y1 = y + shown_rect[3];
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        if (!pc_vk_hw_ui_copy(scene, x * pc_hw_scale_x, y * pc_hw_scale, x1 * pc_hw_scale_x, y1 * pc_hw_scale))
            return source;
    } else
#endif
    {
        gl_Disable(GL_SCISSOR_TEST);
        copy_target_gl(scene == replay.color ? replay.fbo : target_fbo, fbo, x, y, x1, y1);
    }
    if (!composed) {
        static ui_glyph_order glyphs;
        if (!start_ui_overlay(shown, time, &glyphs, scene == replay.color)) {
            ui_image.valid = 0;
            return source;
        }
        unsigned char used[PC_UI_RECORDS] = { 0 };
        ui_pass_fbo = fbo;
        if (shown != &recordings[newest]) {
            ui_over_fade = fade_image_on ? fade_image : 0.0f;
            ui_over_fade_order = 0;
        } else { /* (the grade pass fades the picture under the UI, not the UI: what the game drew before its fade quad takes the level, as the held text does) */
            ui_over_fade = fade_image_on ? fade_image : present_fade;
            ui_over_fade = ui_over_fade > 0.0f ? fminf(ui_over_fade, 1.0f) : 0.0f;
            ui_over_fade_order = fade_held ? 0 : present_fade_order; /* (0: over all of it) */
        }
        draw_present_ui(shown, time, &glyphs, title ? last : 0, shown->ui_count, used);
        ui_over_fade = 0.0f;
        ui_over_fade_order = 0;
        append_ui_glyphs(&glyphs, shown->ui_count);
        ui_pass_fbo = 0;
        swap_ui_overlay();
    }
    if (ui_overlay_paused && !overlay_on) { /* (the text the paused frame held, the overlay off: drawn into the image as the target has it) */
        ui_pass_fbo = fbo;
        swap_ui_overlay();
        overlay_bake_all();
        swap_ui_overlay();
        ui_pass_fbo = 0;
    }
    ui_overlay_selected = 1;
    scene_replayed = scene == replay.color;

    ui_image.valid = 1;
    ui_image.replayed = scene_replayed, ui_image.redrawn = scene_redrawn;
    ui_image.frame = frame_serial, ui_image.sequence = shown->seq, ui_image.source = source;
    ui_image.time = time;
    ui_image.figure_fade = figure_fade_of(shown);
    ui_image.fade_time = image_fade_time;
    ui_image.overlay = overlay_on;
    memcpy(ui_image.rect, shown_rect, sizeof shown_rect);
    return colour;
}

int pc_hw_present_replayed(void) { return presenting_replay || scene_replayed; }
/* The presenter's (RPC present_dump_scene): the recording the picture being presented was drawn again from (0: none), the newest recording and
 * the one whose picture is on screen. */
void pc_hw_presented_scene(unsigned* out)
{
    out[0] = scene_redrawn, out[1] = recordings[newest].seq, out[2] = scene_shown;
}
/* The blend of the image being presented between two game frames (0 the one before, 1 the newest): 1 at a game frame. Moving world objects the presenter draws (range_disk.c) follow it. */
float pc_hw_present_blend(void) { return presenting_replay ? present_blend : 1.0f; }

/* The object lists (characters, weapons, props) of the frame being
 * presented and the blend their palettes are drawn at (1: as recorded;
 * replays blend from the frame before): the path tracer's moving geometry. */
int pc_hw_present_lists_now(uint32_t* lists, int max, float* t)
{ PC_HW_METER(present_lists);
    if (photo_studio_lists[0]) {
        int count = 0;
        *t = 1.0f;
        for (int i = 1; i < 4 && count < max; ++i)
            if (photo_studio_lists[i])
                lists[count++] = photo_studio_lists[i];
        return count;
    }
    /* The recording whose picture is shown (its surfaces are in the
     * G-buffer), at the blend it was drawn with. */
    int replayed;
    uint32_t room;
    const recording* b = shown_recording(&replayed, &room);
    if (!b)
        b = &recordings[newest], replayed = presenting_replay;
    int n = 0;
    *t = replayed ? present_blend : 1.0f;
    for (int o = 0; o < b->op_count && n < max; o++) {
        uint32_t id = (uint32_t)b->ops[o].first;
        if (b->ops[o].fill != 2 || render_list_objects(id) != 1)
            continue;
        int seen = 0;
        for (int i = 0; i < n && !seen; i++)
            seen = lists[i] == id;
        if (!seen)
            lists[n++] = id;
    }
    return n;
}
/* The room list of the frame being presented (0: none): its moving groups are the path tracer's rigid movers (vk_rt.inc). */
uint32_t pc_hw_present_room_list_now(void)
{ PC_HW_METER(present_lists);
    if (photo_studio_lists[0])
        return 0;
    int replayed;
    uint32_t room = 0;
    return shown_recording(&replayed, &room) ? room : 0;
}
/* Every native list of the frame being presented (room, other room blocks,
 * objects; not effects): the editor's texture picking (emissive_editor.cpp). */
int pc_hw_present_all_lists_now(uint32_t* lists, int max)
{ PC_HW_METER(present_all_lists);
    if (photo_studio_lists[0]) {
        int count = 0;

        for (int i = 0; i < 4 && count < max; ++i)
            if (photo_studio_lists[i])
                lists[count++] = photo_studio_lists[i];
        return count;
    }
    int replayed;
    uint32_t room;
    const recording* b = shown_recording(&replayed, &room);
    if (!b)
        b = &recordings[newest];
    int n = 0;
    for (int o = 0; o < b->op_count && n < max; o++) {
        uint32_t id = (uint32_t)b->ops[o].first;
        if (b->ops[o].fill != 2 || render_list_objects(id) < 0 || render_list_effects(id) != 0)
            continue;
        int seen = 0;
        for (int i = 0; i < n && !seen; i++)
            seen = lists[i] == id;
        if (!seen)
            lists[n++] = id;
    }
    return n;
}
GLuint pc_hw_depth_texture(void) { PC_HW_METER(depth_texture); return presenting_replay ? replay.depth : depth_texture; }
void pc_hw_gbuffer(GLuint* normal, GLuint* albedo)
{ PC_HW_METER(gbuffer);
    *normal = presenting_replay ? replay.normal : normal_texture;
    *albedo = presenting_replay ? replay.albedo : albedo_texture;
}
/* Vertex colour per pixel: rgb as drawn (0..1, 128/255 = unlit), a = 1
 * textured (the colour modulates the texel by 255/128), 0.5 untextured
 * (it is the surface colour), 0 not a lit surface. */
GLuint pc_hw_shade_texture(void) { PC_HW_METER(shade_texture); return presenting_replay ? replay.shade : shade_texture; }
/* The GL presentation shader samples the composited attachments. The
 * scene's GI and readbacks still use the live or replay attachments. */
void pc_hw_present_attachments(GLuint colour, GLuint* depth, GLuint* normal, GLuint* albedo, GLuint* shade)
{
    if (colour == ui_target.color) {
        *depth = ui_target.depth, *normal = ui_target.normal, *albedo = ui_target.albedo, *shade = ui_target.shade;
    } else {
        *depth = pc_hw_depth_texture();
        pc_hw_gbuffer(normal, albedo);
        *shade = pc_hw_shade_texture();
    }
}
/* After each present: light animation (lights.cpp) samples its clock
 * afresh for the next image, so every pass of one image sees the same lights. */
extern void pc_lights_new_frame(void) __attribute__((weak));
void pc_hw_present_done(void)
{ PC_HW_METER(present_done);
    /* Keep the selected target/camera until the next presentation. Editor
     * camera queries and photo checkpoints run between presents and must
     * describe the actual image, including an interpolated one. hw_target
     * selects afresh before the next present. */
    if (pc_lights_new_frame)
        pc_lights_new_frame();
}
/* What was presented from the frames before now is not used again: the kept frames are cut at the frame in progress (kept_frames.h),
 * and no replay, cached image or restored picture carries over. */
static void cut_presented(void)
{
    kept_cut = recording_serial, kept_cut_valid = 1;
    rewind_presented = photo_restored = 0;
    presenting_replay = 0;
    force_replay = 1; /* (the replay target holds no picture of them) */
    ui_image.valid = 0;
    ui_overlay_selected = 0;
}
/* The frames recorded so far cannot be replayed (the target was made again at another resolution, the 2D atlas they sample started afresh, or
 * a restore put the game at another time): the frames closed are let go, and the frame in progress begins again here with the target as it
 * is now for its opening (open_recording), so it composes and replays like any other frame from its next draw on. Its draws so far are in
 * that opening; with FORGET_KEEP_RECORDS its UI records and their places stay (they are the same frame's: the places, before every draw
 * that comes after, draw them over the opening), else they go with the rest (a restore: the frame is of another time). */
static void forget_recordings(forget_kind kind)
{
    ++recordings_forgotten;
    cut_presented();
    for (int i = 0; i < 3; i++) {
        recording* rec = &recordings[i];
        if (i == recording_index)
            continue;
        rec->vertex_count = rec->triangle_count = rec->op_count = rec->overflow = rec->writes = rec->wire_count = rec->segment_count = 0;
        rec->screen_effect_count = rec->screen_line_count = 0;
        rec->photo_effect_bytes = rec->photo_effect_open = 0;
        rec->photo_effect_incomplete = 0;
        reset_recorded_images(&rec->observed);
        rec->photo_placement_count = rec->photo_placement_open = 0;
        rec->photo_placement_incomplete = 0;
        memset(rec->segment_of, 0, sizeof rec->segment_of);
        rec->valid = rec->menu_model = 0;
        rec->fade = 0;
        rec->ui_count = rec->shape_count = 0;
    }
    recording* open = recording_now();
    int places = 0;
    for (int o = 0; o < open->op_count; o++) /* (the record places, in order, at the front of the ops: open_recording keeps the array) */
        if (open->ops[o].fill == RECORDED_UI && kind == FORGET_KEEP_RECORDS)
            open->ops[places++] = open->ops[o];
    uint64_t* orders = places ? malloc((size_t)places * sizeof *orders) : NULL;
    for (int o = 0; o < places && orders; o++)
        orders[o] = open->ops[o].order;
    open_recording(open);
    open->valid = 0;
    if (kind != FORGET_KEEP_RECORDS || (places && !orders)) /* (no memory for the places: the records go too, as they have no place) */
        open->ui_count = open->shape_count = 0, open->menu_model = 0, open->fade = 0;
    for (int o = 0; o < places && orders; o++)
        if (recording_op_room(open))
            open->ops[open->op_count++] = (recorded_op){ .fill = RECORDED_UI, .order = orders[o], .frame = -1, .sampled_frame = -1 };
    free(orders);
}
/* The renderer's first frame opens as every frame after it does (close_frame opens the next): with the target for its opening. */
static void open_first_recording(void)
{
    open_recording(recording_now());
}


#include "gpu_hw_photo.inc"

/* Developer RPC: write the whole scaled VRAM target as a PPM (row 0 = VRAM
 * row 0). The composed image includes the selected present-time UI,
 * with its held glyphs drawn at the target's resolution for pixel analysis. */
int pc_hw_dump_now(const char* path, pc_hw_dump_target target, int rect[4])
{ PC_HW_METER(dump);
    if (!pc_hw_active)
        return -1;
    flush();
    const int selected = target == PC_HW_DUMP_COMPOSED;
    const int composed = selected && ui_overlay_selected;
    const int use_replay = selected ? presenting_replay : target == PC_HW_DUMP_REPLAY;
    if (rect)
        memcpy(rect, selected ? shown_rect : display_rect, sizeof shown_rect);
    if (composed) {
#ifdef ROOD_VULKAN
        ui_pass_fbo = pc_vk_on() ? VK_TOKEN_UI : ui_target.fbo;
#else
        ui_pass_fbo = ui_target.fbo;
#endif
        swap_ui_overlay();
        overlay_bake_all();
        swap_ui_overlay();
        ui_pass_fbo = 0;
        ui_image.valid = 0; /* The next present rebuilds the window-resolution overlay. */
        force_replay = 1;
    } else if (!use_replay) {
        overlay_bake_all(); /* (the target as the game drew it) */
        int parts[SPACE_PARTS][4]; /* (texture space: the texture memory's picture, into the target's unused texels there) */
        const int n = space_parts(&hw_frames, 0, 0, 0, 1024, 512, parts, SPACE_PARTS);
        ms_end();
        if (n)
            own_fold();
        for (int i = 0; i < n; i++)
            upload_target_part(parts[i][0], parts[i][1], parts[i][2], parts[i][3]);
    }
    ms_end();
#ifdef ROOD_VULKAN
    if (pc_vk_on()) { /* (past the target's far corner: the texture memory's picture) */
        uint16_t* vram = malloc(1024 * 512 * sizeof *vram);
        if (vram)
            pc_tex_read(renderer_view(), 0, 0, 1024, 512, vram);
        const int result = pc_vk_hw_dump(path, composed ? VK_TOKEN_UI : use_replay ? VK_TOKEN_REPLAY : VK_TOKEN_LIVE, vram);
        free(vram);
        return result;
    }
#endif
    int w = 1024 * pc_hw_scale_x, h = 512 * pc_hw_scale;
    unsigned char* pixels = malloc((size_t)w * h * 4);
    FILE* f = pixels ? fopen(path, "wb") : NULL;
    if (!f) {
        free(pixels);
        return -1;
    }
    gl_BindFramebuffer(GL_FRAMEBUFFER, composed ? ui_target.fbo : use_replay ? replay.fbo : target_fbo);
    gl_ReadBuffer(GL_COLOR_ATTACHMENT0);
    gl_PixelStorei(GL_PACK_ALIGNMENT, 1);
    gl_ReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (size_t i = 0; i < (size_t)w * h; i++) /* RGBA to RGB in place, written at once */
        memmove(pixels + i * 3, pixels + i * 4, 3);
    fwrite(pixels, 3, (size_t)w * h, f);
    free(pixels);
    return fclose(f) ? -1 : 0;
}

/* Editor picking: depth (GTE SZ, 0 = 2D/UI or nothing) and view-space normal
 * of the scaled target at native VRAM coordinates. Returns 1 for a lit 3D
 * surface. */
/* One target pixel's G-buffer normal (alpha: 255 room, 191 moving, 140 an
 * editor cutaway ghost, below 128 nothing) and depth. */
static int pick_pixel(int x, int y, unsigned char n[4], float* depth)
{
    if (x < 0 || y < 0 || x >= 1024 * pc_hw_scale_x || y >= 512 * pc_hw_scale)
        return 0;
    ms_end();
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        return pc_vk_hw_pick(x, y, depth, n);
#endif
    gl_BindFramebuffer(GL_FRAMEBUFFER, target_fbo);
    gl_PixelStorei(GL_PACK_ALIGNMENT, 1);
    gl_ReadBuffer(GL_COLOR_ATTACHMENT1);
    gl_ReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, n);
    gl_ReadPixels(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, depth);
    gl_ReadBuffer(GL_COLOR_ATTACHMENT0);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    return 1;
}
static int ghost_alpha(unsigned a) { return a >= 128 && a < 166; }
int pc_hw_pick_now(float vram_x, float vram_y, float* sz, float normal[3], float at[2])
{ PC_HW_METER(pick);
    if (!pc_hw_active)
        return 0;
    flush();
    int x = (int)(vram_x * pc_hw_scale_x), y = (int)(vram_y * pc_hw_scale);
    unsigned char n[4];
    float depth = 1;
    if (!pick_pixel(x, y, n, &depth))
        return 0;
    /* An editor cutaway ghost (render.c): pick what it lets through, a
     * nearby pixel the dither left to the surface behind it. */
    for (int r = 1; r <= 3 && ghost_alpha(n[3]); r++)
        for (int dy = -r; dy <= r && ghost_alpha(n[3]); dy++)
            for (int dx = -r; dx <= r; dx++) {
                if (dx > -r && dx < r && dy > -r && dy < r)
                    continue; /* the ring at distance r */
                unsigned char m[4];
                float d = 1;
                if (pick_pixel(x + dx, y + dy, m, &d) && !ghost_alpha(m[3])) {
                    memcpy(n, m, sizeof m);
                    depth = d;
                    x += dx, y += dy;
                    break;
                }
            }
    /* the centre of the pixel the depth is from: the point the picture shows there */
    at[0] = (x + 0.5f) / (float)pc_hw_scale_x, at[1] = (y + 0.5f) / (float)pc_hw_scale;
    *sz = depth * 65536.0f;
    for (int k = 0; k < 3; k++)
        normal[k] = n[k] / 127.5f - 1.0f;
    return n[3] > 127 && depth < 1.0f && *sz >= 0.5f;
}

/* Native VRAM as an R16UI texture, fully up to date (editor view texturing). */
GLuint pc_hw_native_texture_now(void)
{ PC_HW_METER(native_texture);
    if (!pc_hw_active)
        return 0;
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        return 0; /* the editor's GL view has no Vulkan counterpart yet */
#endif
    flush();
    return native_texture;
}
/* hw_registry.c reads the widescreen switches through these. */
int pc_hw_layout_enabled(void) { return layout_enabled(); }
int pc_hw_scene_enabled(void) { return scene_enabled(); }
