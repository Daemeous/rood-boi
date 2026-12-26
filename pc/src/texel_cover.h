/* Where a textured triangle really draws: its box narrowed to the texels that draw (a texel of colour 0 draws nothing on the PS1), so a sprite's
 * clear margin is not taken as covering what lies under it (gpu_hw.c: held text is baked into the target only where a later draw covers it).
 * The texels and their colours come from the texture provider (tex_provider.h): what the draw's sampling names, through its page and palette. */
#ifndef PC_TEXEL_COVER_H
#define PC_TEXEL_COVER_H
#include <math.h>
#include <stdint.h>
#include "tex_provider.h"

typedef struct {
    float x, y; /* its place (VRAM pixels) */
    float u, v; /* its texel coordinates */
} pc_texel_corner;

/* The renderer's resources now: the physical layer (+ 1) bound to each logical page and the version it was filled at, the slot (+ 1) bound to each
 * palette key and each slot's version. */
typedef struct {
    const int16_t* layer_phys;
    const uint32_t* layer_version;
    const int16_t* slot_of;
    const uint32_t* slot_version;
} pc_texel_resources;
/* Whether a replayed draw that reads physical layer `phys` and palette slot `slot` (its handles, gpu_hw.c hw_vertex res) samples the texels `now`
 * describes (its page `layer`, its palette `key`): its layer and slot are still the ones bound, at the version the texels are at now. Otherwise
 * the texels it draws are not the current ones (the texture memory was written since its recording), and where they draw is not known from them. */
static inline int pc_texel_cover_bound(int phys, int slot, int layer, unsigned key, const pc_texel_resources* res, const pc_tex_sampling* now)
{
    const int page = res->layer_phys[layer] == phys + 1 && res->layer_version[layer] == now->page.version;
    const int palette = now->mode == PC_TEX_DIRECT16 || (res->slot_of[key] == slot + 1 && res->slot_version[slot] == now->palette.version);
    return page && palette;
}

enum { PC_TEXEL_COVER_MOST = 64 * 64 }; /* texels: a sprite's; a larger area is left as its box */

/* Triangle `t`, sampling `sampling` (its box: the texels it reaches) as `view` holds it: its box `b` (x0, y0, x1, y1, exclusive, VRAM pixels)
 * narrowed to the rectangle its drawing texels map to, a texel around (filtering). 0 when none of them draws (b is then left as it was); 1
 * otherwise, b narrowed where the texels allow (left whole for a larger area than a sprite's or a triangle whose texel coordinates do not
 * span it; a draw through a texture window is not asked about: gpu_hw.c texels_drawn_box). */
static inline int pc_texel_cover_box(const pc_texel_corner t[3], pc_tex_view view, const pc_tex_sampling* sampling, int b[4])
{
    const int u0 = sampling->box[0], v0 = sampling->box[1], w = sampling->box[2] - u0 + 1, h = sampling->box[3] - v0 + 1;
    if (w <= 0 || h <= 0 || w * h > PC_TEXEL_COVER_MOST)
        return 1;
    uint16_t texels[PC_TEXEL_COVER_MOST], colours[256];
    if (pc_tex_box_indices(view, sampling, texels, PC_TEXEL_COVER_MOST) != (size_t)(w * h))
        return 1;
    const int indexed = sampling->mode != PC_TEX_DIRECT16;
    const size_t entries = indexed ? pc_tex_palette_colours(view, sampling, colours, 256) : 0;
    int lo_u = 1 << 30, hi_u = -1, lo_v = 1 << 30, hi_v = -1;
    for (int row = 0; row < h; row++)
        for (int col = 0; col < w; col++) {
            const unsigned texel = texels[row * w + col];
            if ((indexed ? (texel < entries ? colours[texel] : 0) : texel) == 0)
                continue;
            const int u = u0 + col, v = v0 + row;
            lo_u = u < lo_u ? u : lo_u, hi_u = u > hi_u ? u : hi_u;
            lo_v = v < lo_v ? v : lo_v, hi_v = v > hi_v ? v : hi_v;
        }
    if (hi_u < 0)
        return 0;
    /* (the drawing texels' rectangle on the screen: the triangle's map from its texel coordinates to its place) */
    const float du1 = t[1].u - t[0].u, dv1 = t[1].v - t[0].v, du2 = t[2].u - t[0].u, dv2 = t[2].v - t[0].v;
    const float det = du1 * dv2 - du2 * dv1;
    if (fabsf(det) < 1e-6f)
        return 1;
    const float ax = ((t[1].x - t[0].x) * dv2 - (t[2].x - t[0].x) * dv1) / det, bx = ((t[2].x - t[0].x) * du1 - (t[1].x - t[0].x) * du2) / det;
    const float ay = ((t[1].y - t[0].y) * dv2 - (t[2].y - t[0].y) * dv1) / det, by = ((t[2].y - t[0].y) * du1 - (t[1].y - t[0].y) * du2) / det;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int k = 0; k < 4; k++) {
        const float u = (float)(k & 1 ? hi_u + 2 : lo_u - 1) - t[0].u, v = (float)(k & 2 ? hi_v + 2 : lo_v - 1) - t[0].v;
        const float x = t[0].x + ax * u + bx * v, y = t[0].y + ay * u + by * v;
        x0 = fminf(x0, x), x1 = fmaxf(x1, x), y0 = fminf(y0, y), y1 = fmaxf(y1, y);
    }
    const int c[4] = { (int)floorf(x0), (int)floorf(y0), (int)ceilf(x1), (int)ceilf(y1) };
    b[0] = c[0] > b[0] ? c[0] : b[0], b[1] = c[1] > b[1] ? c[1] : b[1];
    b[2] = c[2] < b[2] ? c[2] : b[2], b[3] = c[3] < b[3] ? c[3] : b[3];
    return 1;
}
#endif
