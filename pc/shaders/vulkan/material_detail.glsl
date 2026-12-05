#ifndef ROOD_MATERIAL_DETAIL_GLSL
#define ROOD_MATERIAL_DETAIL_GLSL
// Material detail (pc/docs/plans/2026-12-04-material-detail.md, pc/src/material_detail.cpp): TextureCan's normal and roughness as
// fine surface detail on top of the game's own material. Only reads and bends the normal and the roughness: never the colour, the
// metal, the emissive or any light.
//
// The slot map's planes 7 and 8 give each texel a binding id (0 none) and its coverage. A binding's table entry (two vec4):
//   gain:  x slope per decoded tile unit, y roughness per decoded tile unit, z and w the roughness the detail stays within
//   tile:  x first row of the set's 256 x 256 tile in the atlas, y tile repeats per model-space unit, z the axis the tile's V follows
//          (0 x, 1 y, 2 z), w 1 (all 0: no detail)
// The tile is sampled nearest (texelFetch), RG the slope along the tile's u and v (-1..1 of the scale already in `gain`), B the
// roughness modulation (mean 0).
struct DetailBinding { vec4 gain; vec4 tile; };
layout(std430, binding = 11) readonly buffer DetailBindings { DetailBinding detail_bindings[]; };
layout(binding = 12) uniform usampler2D detail_tiles;
// The planes' two bytes at the texel (the texture's own planes; variant_texel reads the same for a polygon's object entry).
uvec2 material_detail_texel(uint u, uint v, uint tpage, uint win)
{
    ivec2 cell = material_cell(u, v, tpage, win);
    return uvec2(texelFetch(emissive_map, cell + ivec2(0, 3584), 0).r, texelFetch(emissive_map, cell + ivec2(0, 4096), 0).r);
}
// Bends `bent` (the normal, or the relief's) and moves the roughness of `material` by the detail. `local`, dl1, dl2: the model-space
// position and its screen derivatives; the face's plane is the one its geometric normal is most perpendicular to. dp1, dp2: the view-space
// derivatives (relief_gradient's frame), `view_z` the depth. `relief`.w is set where the normal was bent.
void detail_apply(uint id, float cover, vec3 local, vec3 dl1, vec3 dl2, float view_z, vec3 n, vec3 dp1, vec3 dp2,
                  inout vec3 bent, inout vec4 material, inout vec4 relief)
{
    DetailBinding b = detail_bindings[id];
    if (b.tile.w == 0.0)
        return;
    vec3 gn = abs(cross(dl1, dl2));
    if (max(gn.x, max(gn.y, gn.z)) <= 0.0)
        return;
    int axis = gn.x >= gn.y && gn.x >= gn.z ? 0 : gn.y >= gn.z ? 1 : 2;
    int along = int(b.tile.z), a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
    int au = a1, av = a2;
    if (axis != along && along == a1)
        au = a2, av = a1; // the tile's V runs along the named axis where the face has it
    vec2 st = vec2(local[au], local[av]) * b.tile.y;
    vec2 d1 = vec2(dl1[au], dl1[av]) * b.tile.y, d2 = vec2(dl2[au], dl2[av]) * b.tile.y;
    // Fade by the footprint: tile texels a pixel spans along its long side (the tile is nearest, never filtered), the pixel's
    // stretch, and the distance envelope. Cover is the layer's coverage.
    vec2 sides = footprint_sides(d1 * 256.0, d2 * 256.0);
    float keep = 1.0 - smoothstep(u.detail.y, u.detail.z, sides.x);
    if (u.detail_distance.y > 0.0)
        keep *= 1.0 - smoothstep(u.detail_distance.x, u.detail_distance.y, view_z);
    if (u.relief_fade.x > 0.0)
        keep *= 1.0 - smoothstep(u.relief_fade.x, 2.0 * u.relief_fade.x, sides.x / max(sides.y, 1e-6));
    keep *= cover;
    if (keep <= 0.0)
        return;
    ivec2 tc = ivec2(min(floor(fract(st) * 256.0), vec2(255.0)));
    vec3 t = (vec3(texelFetch(detail_tiles, ivec2(tc.x, int(b.tile.x) + tc.y), 0).rgb) - 128.0) / 127.0;
    // (the tile's rows run down, its slope's Y up: along the tile's v, the slope is the other way)
    vec3 g = relief_gradient(n, vec2(t.x, -t.y) * b.gain.x, dp1, dp2, d1, d2);
    if (relief.w < 0.5)
        bent = n;
    bent = normalize(bent - g * keep);
    relief.w = 1.0;
    if (material.a < 0.5) {
        material = vec4(1.0, 0.0, 0.0, 1.0); // no material of its own: roughness 1, specular 0, metal 0 (the lighting takes the bent normal, nothing is reflected)
        return;
    }
    float r = material.r, moved = r + t.z * b.gain.y * keep;
    material.r = clamp(moved, min(r, b.gain.z), max(r, b.gain.w)); // (never beyond the binding's range, unless the base already is)
}
#endif
