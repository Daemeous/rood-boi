// The texture resources (T5-7b; pc/docs/plans/2026-11-17-vram.md, pc/src/vk_hw.h): a page's texels decoded, 256 x 256 a layer (144 layers, 12 across), the palettes 256 a row
// and the rays' table, all in the image bound as usampler2D `vram` (the name it had when it held the PS1's VRAM). The packet and native-list draws read their texels
// here through their handles (texel_hand).
const uint WINDOW_RESOURCE = 0x08000000u; // the draw's page and palette were made current resources (gpu_hw.c tex_note)
#include "tex_pages.glsl"
// A packet draw's texel through the handles it carries (gpu_hw.c hw_vertex res: its physical layer and palette slot, resolved where it was made).
uint texel_hand(uint u, uint v, uint tpage, uvec2 res, uint win) {
    uvec2 wrapped = window_wrap(u, v, win);
    u = wrapped.x, v = wrapped.y;
    uint t = texel_layer(u, v, res.x);
    return min((tpage >> 7) & 3u, 2u) == 2u ? t : texel_slot(t, res.y);
}
