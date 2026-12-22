#version 450
// The intro movie's picture to the window (its own layer: the game's target does not hold it), cropped for fill.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(binding = 0) uniform sampler2D movie;
layout(push_constant) uniform Push {
    float crop_u, crop_v;
} pc;
void main() {
    vec2 crop = vec2(pc.crop_u, pc.crop_v);
    color = vec4(texture(movie, uv * crop + (1.0 - crop) * 0.5).rgb, 1.0);
}
