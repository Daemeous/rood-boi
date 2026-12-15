#version 450
// A state file's or a mark's picture of the target (snapshot.c, state_rewind.c: 16-bit floats a channel at the 1x grid) into the scaled target.
layout(push_constant) uniform Push {
    ivec4 rect;
    vec2 scale;
} pc;
layout(binding = 0) uniform sampler2D picture;
layout(location = 0) out vec4 color;
void main() {
    ivec2 p = ivec2(floor(gl_FragCoord.xy / pc.scale));
    color = texelFetch(picture, ivec2(p.x & 1023, p.y & 511), 0);
}
