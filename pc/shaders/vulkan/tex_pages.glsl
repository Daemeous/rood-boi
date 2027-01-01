#ifndef TEX_PAGES_GLSL
#define TEX_PAGES_GLSL
// A texel through its resources (T5 slice 4): a physical layer and a palette slot, the handles a draw carries (packets), its list's table resolves (native
// lists) or the rays' table resolves (ray_res), all in the resources image (vk_hw.h). Needs usampler2D `vram`.
#include "tex_layout.glsl"
const int TEX_PAGES_Y = VK_TEX_PAGES_Y, TEX_PALETTES_Y = VK_TEX_PALETTES_Y, TEX_TABLE_Y = VK_TEX_TABLE_Y;
// Texel (u, v) through texture window `win`: its box (pc/src/tex_window.h: origin / 8 in bits 0-4 and 5-9, log2(256 / size) in bits
// 10-12 and 13-15; 0 the whole page), the texels wrapping inside it.
uvec2 window_wrap(uint u, uint v, uint win) {
    uint su = 255u >> ((win >> 10) & 7u), sv = 255u >> ((win >> 13) & 7u);
    return uvec2(((win & 31u) * 8u + (u & su)) & 255u, (((win >> 5) & 31u) * 8u + (v & sv)) & 255u);
}
// A 15-bit PS1 colour's channels (0-31).
vec3 rgb(uint t) { return vec3(float(t & 31u), float((t >> 5) & 31u), float((t >> 10) & 31u)); }
// The colour of palette index `t` of palette slot `slot` (a draw's handle: gpu_hw.c hw_vertex res).
uint texel_slot(uint t, uint slot) { return texelFetch(vram, ivec2(int(t), TEX_PALETTES_Y + int(slot)), 0).r; }
// The texel (u, v) of physical layer `layer` as it is stored (a draw's handle): a palette index (4- and 8-bit pages), else the colour.
uint texel_layer(uint u, uint v, uint layer) { return texelFetch(vram, ivec2(int(layer % uint(VK_TEX_LAYER_ROW) * 256u + u), TEX_PAGES_Y + int(layer / uint(VK_TEX_LAYER_ROW) * 256u + v)), 0).r; }
// The rays' handles for a triangle's page and CLUT words, from their resolved table (gpu_hw.c pc_tex_resources_refresh, vk_hw.h VK_TEX_RAYS_X): the page's
// physical layer, the palette's slot (a binary search of the (key, slot) pairs by key).
const int TEX_RAYS_X = VK_TEX_RAYS_X, TEX_RAYS_W = VK_TEX_RAYS_W;
uint ray_pair_word(int i) { return texelFetch(vram, ivec2(TEX_RAYS_X + i % TEX_RAYS_W, TEX_TABLE_Y + 1 + i / TEX_RAYS_W), 0).r; }
uvec2 ray_res(uint tpage, uint clut) {
    uint depth = min((tpage >> 7) & 3u, 2u);
    uint layer = max(texelFetch(vram, ivec2(TEX_RAYS_X + int(depth * 32u + (tpage & 31u)), TEX_TABLE_Y), 0).r, 1u) - 1u;
    if (depth == 2u)
        return uvec2(layer, 0u);
    uint key = (clut & 0x7fffu) | (depth == 1u ? 0x8000u : 0u);
    int lo = 0, hi = int(texelFetch(vram, ivec2(TEX_RAYS_X + VK_TEX_LOGICAL_PAGES, TEX_TABLE_Y), 0).r) - 1;
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        if (ray_pair_word(mid * 2) < key) lo = mid + 1; else hi = mid;
    }
    return uvec2(layer, ray_pair_word(lo * 2 + 1));
}
// The physical layer of host image `id` (an actor's twin) for the rays (gpu_hw.c pc_tex_resources_refresh).
uint ray_image_layer(uint id) { return max(texelFetch(vram, ivec2(VK_TEX_RAYS_IMAGES + int(id) - 1, TEX_TABLE_Y), 0).r, 1u) - 1u; }
// A ray's texel (u, v) of a triangle's page through its resolved handles; `image` nonzero: of that host image (an actor's twin: the
// triangle's (u, v) are the image's own, rt_skin.comp), its palette still the page's CLUT word's.
uint texel_ray(uint u, uint v, uint tpage, uint clut, uint image) {
    uvec2 res = ray_res(tpage, clut);
    uint t = texel_layer(u, v, image != 0u ? ray_image_layer(image) : res.x);
    return min((tpage >> 7) & 3u, 2u) == 2u ? t : texel_slot(t, res.y);
}
#endif
