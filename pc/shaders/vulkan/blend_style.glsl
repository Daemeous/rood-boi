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

// A semi-transparent texel's source for the effects record (vk_hw.h vk_target fx), blended with the colour's own blend state:
// the record is the share of the colour that came from adding blends, after every blend drawn later acted on it (a half blend
// halves it). An adding blend's source is its colour (B + F, B + F/4: the state takes the quarter; in light, the light it
// adds); the half blend's adds nothing (0). Subtracting (B - F) and darkening (B (1 - F)) give their colour too, for the state
// weighs the record by it as the colour (the darkening's source factor is zero) or would take it off: a subtraction's source
// is 0, so the record keeps the light under a subtraction (a shadow over a glow is the floor's, lit with it) and the present
// pass holds the record at most the colour (scaled.frag surface_colour). a, where the state is the target's own values'
// (classic, `classic` the pipeline's blend: 0 B/2 + F/2, 1 B + F, 2 B - F, 3 B + F/4): 1 (0 subtracting), so a record a
// classic blend reached is marked as in the target's own values (a > 0); the linear states keep the record's alpha (0 from
// the opaque surface: in light).
vec4 fx_light_source(vec4 color, int composite_mode, float sub_strength, int classic)
{
    if (composite_mode == 0)
        return vec4(classic == 1 || classic == 3 ? color.rgb : vec3(0.0), classic == 2 ? 0.0 : 1.0);
    bool darken = composite_mode == 3 && sub_strength >= 0.0;
    return vec4(composite_mode == 2 || composite_mode == 4 || darken ? color.rgb : vec3(0.0), color.a);
}
#endif
