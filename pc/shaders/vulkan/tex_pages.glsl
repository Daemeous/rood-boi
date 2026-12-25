#ifndef TEX_PAGES_GLSL
#define TEX_PAGES_GLSL
// A page's texel through its resources (T5-7b; tex_resources.glsl is the draw path's use of it, rt_common.glsl and probe_bvh.glsl the ray readers'): the layer, the CLUT's
// palette slot and the palette entry, all in the VRAM image below the VRAM rectangle (vk_hw.h). Needs usampler2D `vram`.
const int TEX_PAGES_Y = 512, TEX_PALETTES_Y = 3584, TEX_TABLE_Y = 4608, TEX_LAYER_TABLE_X = 128; // vk_hw.h
// The colour of palette index `t` of the CLUT's palette resource (depth 0: 4-bit, 1: 8-bit).
uint texel_palette(uint t, uint depth, uint clut) {
    uint slot = texelFetch(vram, ivec2(int((clut & 63u) + depth * 64u), TEX_TABLE_Y + int((clut >> 6) & 511u)), 0).r;
    return texelFetch(vram, ivec2(int(t), TEX_PALETTES_Y + int(slot) - 1), 0).r;
}
// The texel (u, v) of the page's resource as it is stored: a palette index (4- and 8-bit pages), else the colour (no texture window).
uint texel_index(uint u, uint v, uint tpage) {
    uint depth = min((tpage >> 7) & 3u, 2u);
    uint layer = max(texelFetch(vram, ivec2(TEX_LAYER_TABLE_X + int(depth * 32u + (tpage & 31u)), TEX_TABLE_Y), 0).r, 1u) - 1u; // the logical page's physical layer
    return texelFetch(vram, ivec2(int(layer % 12u * 256u + u), TEX_PAGES_Y + int(layer / 12u * 256u + v)), 0).r;
}
// The texel (u, v) of the page's resource, through its palette (no texture window).
uint texel_page(uint u, uint v, uint tpage, uint clut) {
    uint depth = min((tpage >> 7) & 3u, 2u), t = texel_index(u, v, tpage);
    if (depth == 2u)
        return t;
    return texel_palette(t, depth, clut);
}
#endif
