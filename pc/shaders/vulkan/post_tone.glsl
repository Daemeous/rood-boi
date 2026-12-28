// The tone curves (pc/docs/Post_Processing.md): linear scene light in, linear display light out (0..1), each channel (or
// the luminance) bent as the curve has it. Used by the grade pass (post_grade.glsl) and by the present's glow
// (scaled.frag glow_burn).
#ifndef ROOD_POST_TONE_GLSL
#define ROOD_POST_TONE_GLSL
const vec3 PG_LUMA = vec3(0.2126, 0.7152, 0.0722);

// The game's picture is display-referred (the PS1's colours): a 2.2 power
// between it and linear light, exactly undone on the way back.
vec3 pg_linear(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }
vec3 pg_display(vec3 c) { return pow(max(c, vec3(0.0)), vec3(1.0 / 2.2)); }

// ACES fitted (the RRT + ODT fit with its sRGB input and output matrices).
vec3 pg_aces_curve(vec3 v)
{
    vec3 a = v * (v + 0.0245786) - 0.000090537;
    vec3 b = v * (0.983729 * v + 0.4329510) + 0.238081;
    return a / b;
}
vec3 pg_aces(vec3 c, float white)
{
    const mat3 to_aces = mat3(0.59719, 0.07600, 0.02840, 0.35458, 0.90834, 0.13383, 0.04823, 0.01566, 0.83777);
    const mat3 from_aces = mat3(1.60475, -0.10208, -0.00327, -0.53108, 1.10813, -0.07276, -0.07367, -0.00605, 1.07602);
    vec3 v = pg_aces_curve(to_aces * c);
    float w = pg_aces_curve(vec3(white)).x;
    return clamp(from_aces * (v / w), 0.0, 1.0);
}
// AgX (Troy Sobotka's; the polynomial fit of its default contrast), white at `white`.
vec3 pg_agx_contrast(vec3 x)
{
    vec3 x2 = x * x, x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}
vec3 pg_agx(vec3 c, float white)
{
    const mat3 inset = mat3(0.842479062253094, 0.0423282422610123, 0.0423756549057051, 0.0784335999999992,
        0.878468636469772, 0.0784336, 0.0792237451477643, 0.0791661274605434, 0.879142973793104);
    const mat3 outset = mat3(1.19687900512017, -0.0528968517574562, -0.0529716355144438, -0.0980208811401368,
        1.15190312990417, -0.0980434501171241, -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
    const float lo = -12.47393, hi = 4.026069;
    c *= exp2(hi) / white; // `white` maps to the top of AgX's range
    vec3 v = clamp(log2(max(inset * c, vec3(1e-10))), lo, hi);
    v = pg_agx_contrast((v - lo) / (hi - lo));
    return clamp(pow(max(outset * v, vec3(0.0)), vec3(2.2)), 0.0, 1.0);
}
// Filmic (John Hable's curve), white point normalised.
vec3 pg_hable_curve(vec3 x)
{
    const float A = 0.15, B = 0.50, C = 0.10, D = 0.20, E = 0.02, F = 0.30;
    return (x * (A * x + C * B) + D * E) / (x * (A * x + B) + D * F) - E / F;
}
vec3 pg_filmic(vec3 c, float white) { return clamp(pg_hable_curve(c * 2.0) / pg_hable_curve(vec3(white * 2.0)), 0.0, 1.0); }
// Reinhard (extended, on luminance: hues kept).
vec3 pg_reinhard(vec3 c, float white)
{
    float l = dot(c, PG_LUMA);
    float m = l * (1.0 + l / (white * white)) / (1.0 + l);
    return clamp(c * (m / max(l, 1e-6)), 0.0, 1.0);
}
// Khronos PBR Neutral: linear up to 0.76, then a soft roll-off that desaturates toward white.
vec3 pg_neutral(vec3 c, float white)
{
    c *= 4.0 / white;
    const float start = 0.8 - 0.04, desaturation = 0.15;
    float x = min(c.r, min(c.g, c.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    c -= offset;
    float peak = max(c.r, max(c.g, c.b));
    if (peak < start)
        return c;
    const float d = 1.0 - start;
    float new_peak = 1.0 - d * d / (peak + d - start);
    c *= new_peak / peak;
    float g = 1.0 - 1.0 / (desaturation * (peak - new_peak) + 1.0);
    return clamp(mix(c, vec3(new_peak), g), 0.0, 1.0);
}
// The curve of a tonemapper (post_profile.cpp PC_TONEMAP_*; not None, which is no curve).
vec3 pg_curve(vec3 c, float mode, float white)
{
    if (mode < 1.5) return pg_aces(c, white);
    if (mode < 2.5) return pg_agx(c, white);
    if (mode < 3.5) return pg_filmic(c, white);
    if (mode < 4.5) return pg_reinhard(c, white);
    return pg_neutral(c, white);
}
#endif
