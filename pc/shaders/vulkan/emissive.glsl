#ifndef ROOD_EMISSIVE_GLSL
#define ROOD_EMISSIVE_GLSL
// Emissive texels (pc/src/emissive.cpp, pc/docs/Emissive.md), shared by the
// packet and native-list shaders. Reads a texel's CLUT index from the draw's physical layer (tex_pages.glsl), and needs a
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
uint emissive_layer = 0xffffffffu; // a packet draw's physical layer (its handle, gpu_hw.c hw_vertex res): the index sets read the indices there
// The key planes, cell for cell (image_cells.h): 0 the slot, 1 its amount, 2-4 the glow colour, 5-13 the material planes, 14-17 the tint;
// each plane's first row in emissive_map and its "none" (no key: roughness 255, else 0).
int cell_plane_row(int plane) { return plane == 0 ? 0 : plane == 1 ? 516 : plane < 5 ? 1028 + (plane - 2) * 512 : plane < 14 ? 2564 + (plane - 5) * 512 : 7172 + (plane - 14) * 512; }
uint cell_none(int plane) { return plane == 5 ? 255u : 0u; }
// The image a native draw reads (an actor's twin: native_frag.glsl sets these from u.twin), 0 none: its first texel in the page and its size.
uint cell_image = 0u;
ivec2 cell_image_at = ivec2(0), cell_image_size = ivec2(0);
// Plane `plane`'s cell for texel (u, v) of `tpage` (the texture window already applied), the one rule every reader goes through (the CPU's
// is image_cells.c rule_value): a draw through an image reads that image's area of the plane by its own coordinates, or the
// plane's none with no fetch when the image has no key there; anything else (no image, no area image yet, an area the card refused) reads
// the cell at the texel's place in the space.
uint plane_cell(int plane, uint u, uint v, uint tpage)
{
    uint depth = min((tpage >> 7) & 3u, 2u);
#ifdef IMAGE_CELLS
    if (cell_image != 0u && textureSize(image_cells, 0).x == IMAGE_CELL_W) {
        uint a = texelFetch(image_cells, ivec2(int(cell_image) - 1, plane), 0).r | texelFetch(image_cells, ivec2(int(cell_image) - 1, 18 + plane), 0).r << 8;
        ivec2 at = ivec2(uvec2(u, v)) - cell_image_at;
        if (a == 0u || any(lessThan(at, ivec2(0))) || any(greaterThanEqual(at, cell_image_size)))
            return cell_none(plane);
        if (a != 0xffffu) { // (the table's 16 bits: image_cells.h; areas from row 64)
            int k = int(a) - 1;
            return texelFetch(image_cells, ivec2(k % 2 * 1024 + (at.x << int(depth)), 64 + k / 2 * 256 + at.y), 0).r;
        }
    }
#endif
    int tx = int(tpage & 15u) * 64, ty = int((tpage >> 4) & 1u) * 256;
    return texelFetch(emissive_map, ivec2((tx * 4 + int(u << depth)) & 4095, cell_plane_row(plane) + ty + int(v)), 0).r;
}
uint em_param(uint s, uint i)
{
    uint a = s * 64u + i;
    return texelFetch(emissive_map, ivec2(int(a & 4095u), 512 + int(a >> 12)), 0).r;
}
// The emission of texel (u, v) of `tpage` (through texture window `win`,
// tex_pages.glsl window_wrap), whose colour is `t` (0x7fff-style 15-bit), in display
// light (1 = the texel's own colour), drawn by a polygon with these scope
// bits; zero where nothing glows.
vec3 emissive_texel(uint u, uint v, uint tpage, uint win, uint t, uint scope)
{
    uvec2 wrapped = window_wrap(u, v, win);
    u = wrapped.x, v = wrapped.y;
    uint depth = min((tpage >> 7) & 3u, 2u);
    uint s = plane_cell(0, u, v, tpage);
    if (s == 0u)
        return vec3(0.0);
    uint flags = em_param(s, 12u), bit = em_param(s, 13u);
    if (bit != 0u && ((scope >> (bit - 1u)) & 1u) == 0u)
        return vec3(0.0);
    if ((flags & 1u) != 0u && depth < 2u) {
        uint index = emissive_index;
        if (index == 0xffffffffu)
            index = emissive_layer == 0xffffffffu ? 0xffffffffu // (the draw's layer holds the indices, an image's by its own coordinates; none: no index matches)
                : cell_image != 0u ? texel_layer(uint(int(u) - cell_image_at.x), uint(int(v) - cell_image_at.y), emissive_layer) : texel_layer(u, v, emissive_layer);
        if (index == 0xffffffffu)
            return vec3(0.0);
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
        uvec3 pc = uvec3(plane_cell(2, u, v, tpage), plane_cell(3, u, v, tpage), plane_cell(4, u, v, tpage));
        if (pc.x + pc.y + pc.z != 0u)
            tint = vec3(pc) / 255.0;
    }
    float amount = float(plane_cell(1, u, v, tpage)) / 255.0;
    return vec3(c) / 31.0 * tint * (float(em_param(s, 3u)) / 63.75 * amount);
}
// The slot of texel (u, v) of `tpage` (0: none), as emissive_texel reads it.
uint emissive_slot(uint u, uint v, uint tpage, uint win)
{
    uvec2 wrapped = window_wrap(u, v, win);
    return plane_cell(0, wrapped.x, wrapped.y, tpage);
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
    uvec2 wrapped = window_wrap(u, v, win);
    u = wrapped.x, v = wrapped.y;
    uint a = plane_cell(17, u, v, tpage);
    if (a == 0u)
        return;
    vec3 rgb = vec3(float(plane_cell(14, u, v, tpage)), float(plane_cell(15, u, v, tpage)), float(plane_cell(16, u, v, tpage))) / 255.0;
    c = mix(c, rgb, float(a) / 255.0);
    is_flat = a == 255u;
}
#endif
