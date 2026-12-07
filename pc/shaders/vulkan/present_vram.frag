#version 450
// Native VRAM to the window (no hardware target, or while the intro movie is on show):
// BGR555 with the mask bit on top; with the movie, its RGB picture (binding 1).
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(binding = 0) uniform usampler2D vram;
layout(binding = 1) uniform sampler2D movie;
layout(push_constant) uniform Push {
    ivec4 rect; // display x, y, width, height in VRAM pixels
    int rgb24;
    float crop_u, crop_v;
} pc;
void main() {
    ivec2 p = ivec2(floor(uv * vec2(pc.rect.zw)));
    p = clamp(p, ivec2(0), pc.rect.zw - 1);
    if (pc.rgb24 != 0) {
        vec2 crop = vec2(pc.crop_u, pc.crop_v);
        vec2 sample_uv = uv * crop + (1.0 - crop) * 0.5;
        color = vec4(texture(movie, sample_uv).rgb, 1.0);
        return;
    }
    uint v = texelFetch(vram, ivec2((pc.rect.x + p.x) & 1023, (pc.rect.y + p.y) & 511), 0).r;
    color = vec4(float(v & 31u), float((v >> 5) & 31u), float((v >> 10) & 31u), 31.0) / 31.0;
}
