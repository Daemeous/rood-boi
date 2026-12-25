#ifndef ROOD_EMISSIVE_GLSL
#define ROOD_EMISSIVE_GLSL
// Emissive texels (pc/src/emissive.cpp, pc/docs/Emissive.md), shared by the
// packet and native-list shaders of both renderers (the OpenGL ones splice
// it in as PC_GLSL_EMISSIVE). Needs `fetch` (vram.glsl or the GL twin; a draw of the resources, WINDOW_RESOURCE, reads its CLUT
// index from the page's resource when tex_pages.glsl is included) and a
// usampler2D named `emissive_map`: R8UI, 4096 x 1028 (x 2564 with the colour planes).
//  - rows 0-511: one cell per texel position of VRAM (x = page x * 4 + u
//    shifted by the page's colour depth, y = page y + v): 0 none, else the
//    slot (catalog entry + 1) whose mask covers the texel. The CPU writes the
//    masks' shapes (rects, polygons) where the catalog's textures were found.
//  - rows 512-515: per slot 64 parameter bytes (slot s at byte s * 64):
//    0-2 tint, 3 strength x 63.75 (the setting folded in), 4-6 / 7-9 colour
//    range (5-bit), 10-11 luminance range x 255, 12 flags (1 CLUT index set,
//    2 colour range, 4 a light, 8 flat: the tint itself, not the texel's
//    colour x the tint), 13 scope: 0 everywhere the cells are
//    marked, else bit + 1 of the polygon's scope bits that must be set (the
//    entry is limited to some surfaces or models: emissive.cpp
//    render_mesh_emissive_scope), 16-47 the index set (256 bits). The last
//    slot (255) is the Material review's highlight; its bytes 14-15 are
//    Isolate's (emissive_apply): every other texel's dimming and greying x 255.
//  - rows 516-1027: per cell its amount (a painted map's value, else 255),
//    the emission's factor / 255.
//  - rows 1028-2563: three planes of 512 rows, per cell the glow colour's red,
//    green and blue (an emissive_rgb map's texel, x 255); all three 0: the
//    slot's tint (bytes 0-2) as above. Never read on a smaller image.
// Texels the shapes cover still pass the slot's filters here, per drawn
// texel: CLUT animations and palette swaps keep exact masks.
// The CLUT index of the texel being drawn when the caller read it from elsewhere than the page's resource (hw_frag.glsl: a page over a
// frame buffer, from the capture); ~0: read it here.
uint emissive_index = 0xffffffffu;
uint em_param(uint s, uint i)
{
    uint a = s * 64u + i;
    return texelFetch(emissive_map, ivec2(int(a & 4095u), 512 + int(a >> 12)), 0).r;
}
// The emission of texel (u, v) of `tpage` (texture window `win` applied as
// texel_at applies it), whose colour is `t` (0x7fff-style 15-bit), in display
// light (1 = the texel's own colour), drawn by a polygon with these scope
// bits; zero where nothing glows.
vec3 emissive_texel(uint u, uint v, uint tpage, uint win, uint t, uint scope)
{
    uint mx = (win & 31u) * 8u, my = ((win >> 5) & 31u) * 8u;
    u = ((u & ~mx) | ((((win >> 10) & 31u) * 8u) & mx)) & 255u;
    v = ((v & ~my) | ((((win >> 15) & 31u) * 8u) & my)) & 255u;
    int tx = int(tpage & 15u) * 64, ty = int((tpage >> 4) & 1u) * 256;
    uint depth = min((tpage >> 7) & 3u, 2u);
    uint s = texelFetch(emissive_map, ivec2((tx * 4 + int(u << depth)) & 4095, ty + int(v)), 0).r;
    if (s == 0u)
        return vec3(0.0);
    uint flags = em_param(s, 12u), bit = em_param(s, 13u);
    if (bit != 0u && ((scope >> (bit - 1u)) & 1u) == 0u)
        return vec3(0.0);
    if ((flags & 1u) != 0u && depth < 2u) {
        uint index = emissive_index;
        if (index != 0xffffffffu)
            ;
#ifdef TEX_PAGES_GLSL
        else if ((win & WINDOW_RESOURCE) != 0u) // (the page's resource holds the indices: tex_pages.glsl)
            index = texel_index(u, v, tpage);
#endif
        else
            index = depth == 0u ? (fetch(tx + int(u >> 2), ty + int(v)) >> ((u & 3u) * 4u)) & 15u
                                : (fetch(tx + int(u >> 1), ty + int(v)) >> ((u & 1u) * 8u)) & 255u;
        if (((em_param(s, 16u + (index >> 3)) >> (index & 7u)) & 1u) == 0u)
            return vec3(0.0);
    }
    uvec3 c = (flags & 8u) != 0u ? uvec3(31u) : uvec3(t & 31u, (t >> 5) & 31u, (t >> 10) & 31u);
    if ((flags & 2u) != 0u) {
        uvec3 lo = uvec3(em_param(s, 4u), em_param(s, 5u), em_param(s, 6u));
        uvec3 hi = uvec3(em_param(s, 7u), em_param(s, 8u), em_param(s, 9u));
        if (any(lessThan(c, lo)) || any(greaterThan(c, hi)))
            return vec3(0.0);
        float luma = dot(vec3(c), vec3(0.299, 0.587, 0.114)) * (255.0 / 31.0);
        if (luma < float(em_param(s, 10u)) - 0.5 || luma > float(em_param(s, 11u)) + 0.5)
            return vec3(0.0);
    }
    vec3 tint = vec3(em_param(s, 0u), em_param(s, 1u), em_param(s, 2u)) / 255.0;
    if ((flags & 8u) == 0u && textureSize(emissive_map, 0).y >= 2564) {
        int cx = (tx * 4 + int(u << depth)) & 4095, cy = 1028 + ty + int(v);
        uvec3 pc = uvec3(texelFetch(emissive_map, ivec2(cx, cy), 0).r, texelFetch(emissive_map, ivec2(cx, cy + 512), 0).r,
            texelFetch(emissive_map, ivec2(cx, cy + 1024), 0).r);
        if (pc.x + pc.y + pc.z != 0u)
            tint = vec3(pc) / 255.0;
    }
    float amount = float(texelFetch(emissive_map, ivec2((tx * 4 + int(u << depth)) & 4095, 516 + ty + int(v)), 0).r) / 255.0;
    return vec3(c) / 31.0 * tint * (float(em_param(s, 3u)) / 63.75 * amount);
}
// The slot of texel (u, v) of `tpage` (0: none), as emissive_texel reads it.
uint emissive_slot(uint u, uint v, uint tpage, uint win)
{
    uint mx = (win & 31u) * 8u, my = ((win >> 5) & 31u) * 8u;
    u = ((u & ~mx) | ((((win >> 10) & 31u) * 8u) & mx)) & 255u;
    v = ((v & ~my) | ((((win >> 15) & 31u) * 8u) & my)) & 255u;
    int tx = int(tpage & 15u) * 64, ty = int((tpage >> 4) & 1u) * 256;
    uint depth = min((tpage >> 7) & 3u, 2u);
    return texelFetch(emissive_map, ivec2((tx * 4 + int(u << depth)) & 4095, ty + int(v)), 0).r;
}
// A lit texel's emission (emissive_texel: never darkened; the G-buffer's
// shade carries it, a 0.25, rgb / 2), then the Material review's Isolate:
// every texel outside the highlight (slot 255) dimmed and greyed (its
// bytes 14, 15), the colour and the albedo the lighting starts from alike.
void emissive_apply(uint u, uint v, uint tpage, uint win, uint t, uint scope, inout vec3 c, inout vec3 albedo,
    inout vec4 shade)
{
    vec3 em = emissive_texel(u, v, tpage, win, t, scope);
    if (any(greaterThan(em, vec3(0.0)))) { c = max(c, min(em, vec3(1.0))); shade = vec4(min(em * 0.5, vec3(1.0)), 0.25); }
    uint dim = em_param(255u, 14u), grey = em_param(255u, 15u);
    if (dim + grey == 0u || emissive_slot(u, v, tpage, win) == 255u)
        return;
    float keep = 1.0 - float(dim) / 255.0, g = float(grey) / 255.0;
    const vec3 luma = vec3(0.299, 0.587, 0.114);
    c = mix(c, vec3(dot(c, luma)), g) * keep;
    albedo = mix(albedo, vec3(dot(albedo, luma)), g) * keep;
    if (abs(shade.a - 0.25) < 0.05)
        shade.rgb *= keep; /* (another glow) */
}
// The studio's display-only tint (emissive.h PC_TINT_ROW: four planes of 512
// rows from row 7172: red, green, blue, alpha per cell; the image has them
// only on the Vulkan renderer). Alpha 255: a flat colour, drawn unlit like the
// occlusion silhouette (no emission marker, nothing for the GI or bloom: `is_flat`
// tells the caller to write the unlit outputs); less: the texel's colour mixed
// toward it, the lighting untouched. Called when bit 2 of the emissive switch is set.
void tint_apply(uint u, uint v, uint tpage, uint win, inout vec3 c, inout bool is_flat)
{
    if (textureSize(emissive_map, 0).y < 8196)
        return;
    uint mx = (win & 31u) * 8u, my = ((win >> 5) & 31u) * 8u;
    u = ((u & ~mx) | ((((win >> 10) & 31u) * 8u) & mx)) & 255u;
    v = ((v & ~my) | ((((win >> 15) & 31u) * 8u) & my)) & 255u;
    int tx = int(tpage & 15u) * 64, ty = int((tpage >> 4) & 1u) * 256;
    uint depth = min((tpage >> 7) & 3u, 2u);
    int cx = (tx * 4 + int(u << depth)) & 4095, cy = 7172 + ty + int(v);
    uint a = texelFetch(emissive_map, ivec2(cx, cy + 1536), 0).r;
    if (a == 0u)
        return;
    vec3 rgb = vec3(float(texelFetch(emissive_map, ivec2(cx, cy), 0).r), float(texelFetch(emissive_map, ivec2(cx, cy + 512), 0).r),
                    float(texelFetch(emissive_map, ivec2(cx, cy + 1024), 0).r)) / 255.0;
    c = mix(c, rgb, float(a) / 255.0);
    is_flat = a == 255u;
}
#endif
