#version 450
#extension GL_GOOGLE_include_directive : require
// The text overlay (text_overlay.vert): each pixel's coverage of the glyph's
// edge at the window's resolution, coloured as the packet shader colours it
// (hw_frag.glsl), blended over the presented picture. Pass 4: opaque texels
// "over", 5: translucent texels by the PS1 mode, 6: the depth view (the
// pixels the text covers whole, opaque, in its 2D colour: the text is 2D, as
// the game's own; a pixel it covers in part keeps the depth under it).
layout(location = 0) in vec3 v_color;
layout(location = 1) in vec2 v_uv;
layout(location = 2) flat in uvec4 v_state; // flags, tpage, clut, window
layout(location = 3) flat in uvec4 v_bounds;
layout(location = 4) flat in ivec2 v_ui;
layout(location = 5) smooth in float v_fade;
layout(location = 6) flat in uint v_slot; // the glyph's palette slot (gpu_hw.c hw_vertex res)
layout(push_constant) uniform Push {
    vec4 rect;
    int pass, ui_scale;
    float text_factor;
    float darken_amount, darken_full, darken_none; // stem darkening (text_darken)
} pc;
layout(binding = 0) uniform usampler2D vram;
layout(binding = 1) uniform usampler2D ui_atlas;
layout(location = 0) out vec4 color;
#include "tex_pages.glsl"
#include "text_dist.glsl"
void main() {
    vec2 footprint = fwidth(v_uv);
    uint flags = v_state.x;
    ivec2 lo = ivec2(v_bounds.xy), hi = max(ivec2(v_bounds.zw), lo);
    int s = pc.ui_scale;
    ivec2 o = v_ui * s;
    ivec2 q = clamp(ivec2(floor(v_uv * float(s) + 0.0001)), lo * s, (hi + 1) * s - 1);
    uint t = texelFetch(ui_atlas, q + o, 0).r;
    if ((t & 0x80000000u) == 0u) discard;
    float d = text_distance(ui_atlas, v_uv * float(s), lo * s, (hi + 1) * s - 1, o);
    vec3 texel;
    float w = max(max(footprint.x, footprint.y), 1.0 / 256.0);
    d += text_darken(t, w, vec3(pc.darken_amount, pc.darken_full, pc.darken_none));
    bool direct = (t & 0x40000000u) != 0u;
    float alpha = text_colour(t, d, w, v_slot, texel, t);
    if (alpha < 0.002 || t == 0u) discard;
    if (direct) texel = text_direct_rgb(ui_atlas, v_uv * float(s), lo * s, (hi + 1) * s - 1, o, texel);
    bool semi = (flags & 4u) != 0u && (t & 0x8000u) != 0u;
    if ((pc.pass == 4 && semi) || (pc.pass == 5 && !semi) || (pc.pass == 6 && (semi || alpha * v_fade < 1.0))) discard;
    vec3 c = pc.pass == 6 ? vec3(0.6, 0.0, 0.6) // (scaled.frag show_depth's UI magenta)
           : (flags & 2u) != 0u ? texel / 31.0 : min(texel * v_color * (255.0 / 128.0), 31.0) / 31.0;
    color = vec4(c, alpha * (pc.pass == 5 ? pc.text_factor : 1.0) * v_fade);
}
