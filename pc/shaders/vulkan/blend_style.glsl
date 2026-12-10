#ifndef ROOD_BLEND_STYLE_GLSL
#define ROOD_BLEND_STYLE_GLSL

vec3 blend_decode(vec3 c)
{
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), greaterThan(c, vec3(0.04045)));
}

vec3 blend_encode(vec3 c)
{
    c = max(c, 0.0);
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, greaterThan(c, vec3(0.0031308)));
}

// A semi-transparent texel's source for the fixed-function blend of a linear-light target (vk_hw.c's linear session: the
// target holds light there, the pipeline's blend state does the arithmetic). The rgb is the foreground in light, scaled by
// the style's strength, so the state's factors (one, one: add; reverse subtract; zero, one minus source: darken) are all
// there is to it; the alpha is the weight of the half blend (the state keeps the target's own alpha).
vec4 blend_source(vec3 foreground, int mode, vec3 modern, float coverage)
{
    vec3 f = blend_decode(foreground);
    switch (mode) {
    case 0: return vec4(f, modern.x * coverage);
    case 1: return vec4(f * (modern.z * coverage), 1.0);
    case 2: return vec4(f * ((modern.y < 0.0 ? 1.0 : modern.y) * coverage), 1.0);
    default: return vec4(f * (0.25 * modern.z * coverage), 1.0);
    }
}
#endif
