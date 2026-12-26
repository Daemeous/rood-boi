#version 450
#extension GL_GOOGLE_include_directive : require
#include "tex_layout.glsl"
// An upload's picture into the scaled target (uploads, LoadImage): staged in the resources image at (VK_TEX_STAGE_X, VK_TEX_TABLE_Y), tex_layout.glsl.
layout(push_constant) uniform Push {
    ivec4 rect;
    vec2 scale;
} pc;
layout(binding = 0) uniform usampler2D vram;
layout(location = 0) out vec4 color;
void main() {
    ivec2 p = ivec2(floor(gl_FragCoord.xy / pc.scale));
    uint t = texelFetch(vram, ivec2(VK_TEX_STAGE_X, VK_TEX_TABLE_Y) + clamp(p - pc.rect.xy, ivec2(0), pc.rect.zw - 1), 0).r;
    color = vec4(float(t & 31u), float((t >> 5) & 31u), float((t >> 10) & 31u), 31.0 * float(t >> 15)) / 31.0;
}
