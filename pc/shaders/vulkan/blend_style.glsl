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

vec3 blend_composite(vec3 background, vec3 foreground, int mode, vec3 modern, float coverage)
{
    vec3 b = blend_decode(background), f = blend_decode(foreground);
    switch (mode) {
    case 0: return blend_encode(mix(b, f, modern.x * coverage));
    case 1: return blend_encode(b + f * (modern.z * coverage));
    case 2:
        return blend_encode(modern.y < 0.0 ? b - f * coverage : b * (1.0 - f * (modern.y * coverage)));
    default: return blend_encode(b + f * (0.25 * modern.z * coverage));
    }
}
#endif
