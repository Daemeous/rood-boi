#ifndef ROOD_NATIVE_FRAG_GLSL
#define ROOD_NATIVE_FRAG_GLSL
// Native lists (render.c's fragment stage): VRAM texels as the packet path
// samples them, the same G-buffer, exact depth.
#include "native_common.glsl"
layout(location = 0) noperspective centroid in vec3 v_color_affine;
layout(location = 1) noperspective centroid in vec2 v_uv_affine;
layout(location = 2) smooth centroid in vec3 v_color_persp;
layout(location = 3) smooth centroid in vec2 v_uv_persp;
layout(location = 4) smooth centroid in float v_z;
layout(location = 5) flat in uvec4 v_state;
layout(location = 6) in vec3 v_normal;
layout(location = 7) flat in uvec4 v_bounds;
layout(location = 8) smooth centroid in vec3 v_view;
layout(location = 9) flat in int v_cut;
layout(location = 10) noperspective in vec3 v_bary;
layout(location = 11) flat in uint v_order;
layout(location = 12) smooth centroid in vec3 v_local; // model space of the vertex's bone (material detail)
layout(location = 13) flat in uint v_image; // a room polygon's image (native.geom; 0 none)
layout(binding = 2) uniform usampler2D vram;
layout(binding = 6) uniform usampler2D emissive_map; // emissive texels' slot map (emissive.glsl)
// The list's resolved table (gpu_hw.c tex_list_pure, built as the list is walked): [0, 96) a logical page's physical layer (depth * 32 + page),
// [96] the palette count, then (palette key << 16 | slot) sorted by key (key: CLUT word & 0x7fff, 8-bit << 15), then the image count and
// (image id << 16 | physical layer) sorted by id: the actors' twins its instances read (u.twin).
#include "tex_layout.glsl"
layout(std430, binding = 13) readonly buffer TexTable { uint tex_table[]; };
uint list_layer(uint tpage) { return tex_table[min((tpage >> 7) & 3u, 2u) * 32u + (tpage & 31u)]; }
uint list_slot(uint clut, uint depth) {
    uint key = (clut & 0x7fffu) | (depth == 1u ? 0x8000u : 0u);
    int lo = 0, hi = int(tex_table[VK_TEX_LOGICAL_PAGES]) - 1;
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        if ((tex_table[VK_TEX_TABLE_HEAD + mid] >> 16) < key) lo = mid + 1; else hi = mid;
    }
    return tex_table[VK_TEX_TABLE_HEAD + lo] & 0xffffu;
}
// The handles (physical layer, palette slot) of a polygon's page and CLUT, from the list's table.
uvec2 list_res(uint tpage, uint clut) {
    uint depth = min((tpage >> 7) & 3u, 2u);
    return uvec2(list_layer(tpage), depth < 2u ? list_slot(clut, depth) : 0u);
}
// The physical layer of host image `id` (an actor's twin), from the list's table (its walk made it current: gpu_hw.c tex_ensure_image).
uint list_image_layer(uint id) {
    int at = VK_TEX_TABLE_HEAD + int(tex_table[VK_TEX_LOGICAL_PAGES]);
    int lo = 0, hi = int(tex_table[at]) - 1;
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        if ((tex_table[at + 1 + mid] >> 16) < id) lo = mid + 1; else hi = mid;
    }
    return tex_table[at + 1 + lo] & 0xffffu;
}
layout(binding = 10) uniform usampler2D variant_map; // materials by object: variant records and cells (variant_texel)
layout(binding = 14) uniform usampler2D image_cells; // the images' key cells, the actors' twins' and the rooms' pages' (image_cells.h; emissive.glsl plane_cell)
#define IMAGE_CELLS
#define IMAGE_CELL_W 2048
// MSAA (native_ms.frag): the surfaces' depth read from multisampled twins, sample 0.
#ifdef SURFACE_MS
layout(binding = 3) uniform sampler2DMS surface_depth;
layout(binding = 4) uniform sampler2DMS surface_before;
layout(binding = 8) uniform sampler2DMS room_key;
layout(binding = 9) uniform sampler2DMS room_only;
#else
layout(binding = 3) uniform sampler2D surface_depth;
layout(binding = 4) uniform sampler2D surface_before; // the native surfaces' depth before this list
// The room list in PS1 order (vk_render.inc vk_draw_room_ordered): the order
// key of its polygon on top (bucket << 10 | sequence, as depth) and its own depth.
layout(binding = 8) uniform sampler2D room_key;
layout(binding = 9) uniform sampler2D room_only;
#endif
layout(location = 0) out vec4 color;
layout(location = 1) out vec4 normal_out;
layout(location = 2) out vec4 albedo_out;
layout(location = 3) out vec4 shade_out;
layout(location = 4) out vec4 material_out; // material_pack.glsl (all 0: no material)
// The effects record (vk_hw.h vk_target fx): 0 from every opaque draw; blended texels (semi_pass 2, any list) blend it as the colour,
// an adding one's colour into it (blend_style.glsl fx_light_source), so the present pass adds that light over the lit rest.
layout(location = 5) out vec4 fx_out;
#include "tex_resources.glsl"
// A list's texel (u, v) of its page, every pass's one fetch (raster, depth, alpha and semi-transparency tests, silhouettes, photo mode): from
// the instance's twin image when it has one (S2: the texel less the image's place in the page, inside it: actor_native.c proves every
// polygon's box lies in its image, and a texel outside it is drawn magenta, never another page's), else from the page. `res` is the page's
// handles (the palette slot is the same for both).
uint list_texel(uint uu, uint vv, uint tpage, uvec2 res, uint win) {
    if (u.twin.x == 0)
        return texel_hand(uu, vv, tpage, res, win);
    uvec2 w = window_wrap(uu, vv, win);
    ivec2 at = ivec2(w) - u.twin.yz;
    if (at.x < 0 || at.y < 0 || at.x >= (u.twin.w & 0xffff) || at.y >= (u.twin.w >> 16))
        return 0x7c1fu;
    uint t = texel_layer(uint(at.x), uint(at.y), list_image_layer(uint(u.twin.x)));
    return min((tpage >> 7) & 3u, 2u) == 2u ? t : texel_slot(t, res.y);
}
#include "emissive.glsl"
#include "material_graph.glsl"
#include "material.glsl"
#include "material_detail.glsl"
// An animated material between game frames: texels past the effect's
// window wrap back by its period (the game's scroll wraps there).
ivec2 uv_wrap(ivec2 t, uint e, float k) {
    for (int a = 0; a < 2; a++) {
        if (uv_effects[e].window[a + 2] <= 0) continue;
        float r = float(t[a]) - floor(float(uv_effects[e].window[a]) * k);
        int p = int(floor(uv_effects[e].shift[a + 2] * k));
        if (r >= floor(float(uv_effects[e].window[a + 2]) * k)) t[a] -= p; else if (r < 0.0) t[a] += p;
    }
    return t;
}
// An actor scroll samples the atlas at the source window's position at
// image time. The original texel still determines coverage and blend mode.
uint atlas_texel(ivec2 p, int texels_per_word, uint clut) {
    // The source window's page resource (render_list_pages makes the pages current).
    int px = clamp((p.x / texels_per_word) / 64, 0, 15), py = clamp(p.y / 256, 0, 1);
    uint depth = texels_per_word == 4 ? 0u : texels_per_word == 2 ? 1u : 2u;
    return texel_hand(uint(p.x - px * 64 * texels_per_word) & 255u, uint(p.y - py * 256) & 255u, depth << 7, list_res(uint(px | py << 4) | depth << 7, clut), 0u);
}
vec3 atlas_motion(vec3 color, uvec2 at, uint tpage, uint clut, uint texel) {
    int first = uv_effects[0].offset.x;
    if (first == 0 || (u.window & 0xfffffu) != 0u || texel == 0u) return color;
    int depth = int((tpage >> 7) & 3u);
    if (depth > 2) return color;
    int pack = 4 >> depth;
    ivec2 p = ivec2(int(tpage & 15u) * 64 * pack, int((tpage >> 4) & 1u) * 256) + ivec2(at & 255u);
    for (int i = first; i < u.uv_count; i++) {
        float phase = uv_effects[i].shift.x;
        ivec4 dest = uv_effects[i].offset;
        ivec2 rel = p - dest.xy * ivec2(pack, 1);
        if (phase == 0.0 || any(lessThan(rel, ivec2(0))) || any(greaterThanEqual(rel, dest.zw * ivec2(pack, 1))))
            continue;
        ivec4 sources = uv_effects[i].window;
        int period = int(uv_effects[i].shift.w);
        vec2 src;
        if (period > 0) {
            src = vec2(sources.x * pack + rel.x, mod(float(rel.y) + mix(float(sources.z), float(sources.w), phase), float(period)));
        } else {
            src = mix(vec2(sources.xy), vec2(sources.zw), phase) * vec2(pack, 1) + vec2(rel);
        }
        ivec2 base = ivec2(floor(src));
        vec2 f = fract(src);
        vec3 sum = vec3(0.0);
        for (int j = 0; j < 4; j++) {
            ivec2 axis = ivec2(j & 1, j >> 1);
            float w = (axis.x == 0 ? 1.0 - f.x : f.x) * (axis.y == 0 ? 1.0 - f.y : f.y);
            if (w == 0.0) continue;
            ivec2 sample_at = base + axis;
            if (period > 0) sample_at.y = sources.y + sample_at.y % period;
            uint sample_texel = atlas_texel(sample_at, pack, clut);
            if (sample_texel == 0u || ((sample_texel ^ texel) & 0x8000u) != 0u) return color;
            sum += rgb(sample_texel) * w;
        }
        return sum;
    }
    return color;
}
// 4 x 4 ordered dither threshold (Bayer) in [0, 1).
float bayer4(ivec2 q) {
    int a = (q.x ^ q.y) & 3, b = q.y & 3;
    return float(((a & 1) << 3) | ((b & 1) << 2) | ((a >> 1) << 1) | (b >> 1)) / 16.0 + 1.0 / 32.0;
}
// Occlusion's dither (fixed to the screen's pixels, the same every frame
// unless animated): 8 x 8 Bayer, or interleaved gradient noise, in cells of
// occl_style.y pixels (render.c the same).
float bayer8(ivec2 q) {
    int a = (q.x ^ q.y) & 7, b = q.y & 7;
    return float(((a & 1) << 5) | ((b & 1) << 4) | ((a & 2) << 2) | ((b & 2) << 1) | ((a & 4) >> 1) | ((b & 4) >> 2)) / 64.0 + 1.0 / 128.0;
}
float occl_threshold(ivec2 q) {
    if (u.occl_style.y > 1.0) q = ivec2(floor(vec2(q) / u.occl_style.y));
    float t = u.occl_params.w > 0.5 ? fract(52.9829189 * fract(dot(vec2(q) + 0.5, vec2(0.06711056, 0.00583715)))) : bayer8(q);
    return u.occl_style.w > 0.0 ? fract(t + u.occl_style.w) : t;
}
// The dither's density: the share a fade leaves out (1 - cover) times occl_style.z.
float occl_dense(float cover) { return u.occl_style.z == 1.0 ? cover : clamp(1.0 - (1.0 - cover) * u.occl_style.z, 0.0, 1.0); }
// A subject's ellipse at this pixel: 1 inside, falling to 0 at its rim over occl_params.y of the radius.
float occl_falloff(int i) {
    vec4 s = u.occl_subject[i];
    vec2 d = (v_view.xy / v_view.z - s.xy / s.z) * s.z / max(u.occl_shape[i].xy, vec2(1.0));
    return 1.0 - smoothstep(1.0 - u.occl_params.y, 1.0, length(d));
}
// See-through cut walls (render.c walls_params): each subject's region is a cone from the eye around the capsule from
// its feet to its head (radius see_a.w at the subject: constant on the screen), for wall fragments in front of the
// subject's body; the wall keeps see_params.x of its opacity in the middle, all of it beyond the edge
// (see_params.y of the radius), times the instance's strength (instance_cut.x). The whole piece fades too, to
// instance_cut.y at full strength (gameplay_walls_see_whole; 1 the window alone).
float walls_alpha() {
    float f = 0.0;
    for (int i = 0; i < 4; i++) {
        if (i >= u.see.z || v_view.z <= 1.0) continue;
        vec3 a = u.see_a[i].xyz, b = u.see_b[i].xyz;
        float zs = 0.5 * (a.z + b.z);
        float front = 1.0 - smoothstep(zs - u.see_b[i].w - 48.0, zs - u.see_b[i].w, v_view.z);
        if (front <= 0.0) continue;
        vec2 q = v_view.xy / v_view.z * zs, pa = a.xy / a.z * zs, pb = b.xy / b.z * zs;
        vec2 d = pb - pa;
        float t = clamp(dot(q - pa, d) / max(dot(d, d), 1e-6), 0.0, 1.0);
        float r = length(q - pa - d * t) / max(u.see_a[i].w, 1.0);
        f = max(f, (1.0 - smoothstep(1.0 - u.see_params.y, 1.0, r)) * front);
    }
    float s = clamp(u.instance_cut.x, 0.0, 1.0);
    float window = 1.0 - clamp(f * s, 0.0, 1.0) * (1.0 - u.see_params.x);
    return min(window, 1.0 - s * (1.0 - clamp(u.instance_cut.y, 0.0, 1.0)));
}
// The see-through walls' dither (fixed to the screen): 8 x 8 Bayer or interleaved gradient noise in cells of
// see_params.z pixels.
float walls_threshold(ivec2 q) {
    if (u.see_params.z > 1.0) q = ivec2(floor(vec2(q) / u.see_params.z));
    return u.see_params.w > 0.5 ? fract(52.9829189 * fract(dot(vec2(q) + 0.5, vec2(0.06711056, 0.00583715)))) : bayer8(q);
}
// Seeing Ashley through walls (render.c hole_params; see_player.c): a fragment inside the tube of radius hole_axis.w
// (at his chest; toward the eye narrowed by the taper hole_look.w, 1 a cone from the eye) about the line from the eye
// (the origin) to his chest, nearer the eye along it than his chest less hole_params.z,
// and higher than hole_up.w above his feet (the floor and anything lower is never cut), keeps hole_params.x of its
// opacity in the middle, all of it beyond the edge (hole_params.y of the radius; the cut's end fades over the same
// length), times the strength hole_params.w. 1: solid.
float hole_alpha(vec3 face) {
    if (u.hole.x == 0 || v_view.z <= 1.0) return 1.0;
    vec3 chest = u.hole_axis.xyz;
    float reach = length(chest);
    if (reach < 1.0) return 1.0;
    vec3 dir = chest / reach;
    float along = dot(v_view, dir);
    float edge = max(u.hole_axis.w, 1.0) * u.hole_params.y;
    float end = reach - u.hole_params.z;
    float front = 1.0 - smoothstep(end - edge, end, along);
    if (front <= 0.0) return 1.0;
    if (dot(v_view - chest, u.hole_up.xyz) + u.hole_look.z <= u.hole_up.w) return 1.0;
    // Only a surface he stands behind: its plane (the face's own, from the position's derivatives, turned to the
    // eye) has his chest at least hole.z units on its far side. A wall he leans on or walks along, the floor, a
    // side seen beside him are never cut (behind them is outside the room, or nothing of him).
    vec3 n = normalize(face);
    if (dot(n, v_view) > 0.0) n = -n;
    float behind = dot(v_view - chest, n) - float(u.hole.z);
    if (behind <= 0.0) return 1.0;
    float radius = max(u.hole_axis.w * mix(1.0, clamp(along / reach, 0.0, 1.0), u.hole_look.w), 1.0);
    float r = length(v_view - dir * along) / radius;
    float f = (1.0 - smoothstep(1.0 - u.hole_params.y, 1.0, r)) * front * smoothstep(0.0, edge, behind)
            * clamp(u.hole_params.w, 0.0, 1.0);
    return 1.0 - f * (1.0 - u.hole_params.x);
}
// Its dither (fixed to the screen): 8 x 8 Bayer or interleaved gradient noise in cells of hole_look.x pixels.
float hole_threshold(ivec2 q) {
    if (u.hole_look.x > 1.0) q = ivec2(floor(vec2(q) / u.hole_look.x));
    return u.hole_look.y > 0.5 ? fract(52.9829189 * fract(dot(vec2(q) + 0.5, vec2(0.06711056, 0.00583715)))) : bayer8(q);
}
// Materials by object (pc/src/emissive.cpp variants, pc/docs/Materials.md): a polygon of an object that has its own
// entry carries a variant (v_state.x >> 8). Rows 0-127 of the variant map hold 8-byte records (variant * 8: the box's
// u0, v0, width - 1, height - 1, and the cells' x and y as 16 bits each); a variant's cells are the nine planes of
// material.glsl stacked, each `height` rows, box-relative. False where the texel lies outside the variant's box (the
// texture's own planes then answer).
bool variant_texel(uint variant, uint u, uint v, uint win, out vec4 material, out vec4 relief, out uint slot, out uvec2 detail, bool with_detail)
{
    uvec2 wrapped = window_wrap(u, v, win);
    u = wrapped.x, v = wrapped.y;
    int rec = int(variant) * 8, rx = rec & 4095, ry = rec >> 12;
    uint u0 = texelFetch(variant_map, ivec2(rx, ry), 0).r, v0 = texelFetch(variant_map, ivec2(rx + 1, ry), 0).r;
    uint w = texelFetch(variant_map, ivec2(rx + 2, ry), 0).r + 1u, h = texelFetch(variant_map, ivec2(rx + 3, ry), 0).r + 1u;
    material = vec4(0.0), relief = vec4(0.0), slot = 0u, detail = uvec2(0u);
    if (u < u0 || v < v0 || u >= u0 + w || v >= v0 + h)
        return false;
    int ax = int(texelFetch(variant_map, ivec2(rx + 4, ry), 0).r | (texelFetch(variant_map, ivec2(rx + 5, ry), 0).r << 8));
    int ay = int(texelFetch(variant_map, ivec2(rx + 6, ry), 0).r | (texelFetch(variant_map, ivec2(rx + 7, ry), 0).r << 8));
    ivec2 cell = ivec2(ax + int(u - u0), ay + int(v - v0));
    int ph = int(h);
    uint r = texelFetch(variant_map, cell, 0).r;
    uint sp = texelFetch(variant_map, cell + ivec2(0, ph), 0).r;
    uint m = texelFetch(variant_map, cell + ivec2(0, 2 * ph), 0).r;
    uint su = texelFetch(variant_map, cell + ivec2(0, 3 * ph), 0).r;
    slot = texelFetch(variant_map, cell + ivec2(0, 6 * ph), 0).r;
    if (with_detail)
        detail = uvec2(texelFetch(variant_map, cell + ivec2(0, 7 * ph), 0).r, texelFetch(variant_map, cell + ivec2(0, 8 * ph), 0).r);
    if (su != 0u) {
        uint sv = texelFetch(variant_map, cell + ivec2(0, 4 * ph), 0).r;
        uint cv = texelFetch(variant_map, cell + ivec2(0, 5 * ph), 0).r;
        relief = vec4((float(su) - 128.0) / 63.5, (float(sv) - 128.0) / 63.5, float(cv) / 255.0, 1.0);
    }
    if (sp != 0u || m != 0u || su != 0u)
        material = vec4(float(r) / 255.0, float(sp) / 255.0, float(m) / 255.0, 1.0);
    return true;
}
#include "blend_style.glsl"
// Cloth (RENDER_OVERRIDE_TINT, untextured): a grain in the polygon's own texels, so it sits beside the painted
// textures: felt (v below 128) a fine weave with darker specks, fur (above) soft tufts.
float cloth_hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
float cloth_grain(vec2 at) {
    vec2 t = floor(at + 0.0001);
    float fine = cloth_hash(t), wide = cloth_hash(floor(t * 0.5) + 37.0);
    if (t.y < 128.0)
        return 0.76 + 0.28 * fine + 0.16 * wide - (mod(t.x + t.y, 3.0) < 0.5 ? 0.09 : 0.0);
    float tuft = cloth_hash(floor((t + vec2(floor(t.y * 0.5), 0.0)) * vec2(0.5, 0.34)) + 91.0);
    return 0.74 + 0.16 * fine + 0.26 * tuft;
}
void render() {
    fx_out = vec4(0.0);
    // The editor's cutaway: inside the cone from the eye to the focus (its
    // radius at the focus cut_focus.w: a circle of constant size on screen),
    // a ghost out to 3/4 of the radius (cut_scale.w of its pixels kept, and
    // its polygon edges), blending to solid at the radius (render.c).
    vec3 bary_step = fwidth(v_bary); // outside the branch: derivatives stay defined
    // The relief's frame (material.glsl relief_normal): the position's and the texture coordinates' derivatives.
    vec3 relief_dp1 = dFdx(v_view), relief_dp2 = dFdy(v_view);
    vec2 relief_uv = u.perspective != 0 ? v_uv_persp : v_uv_affine;
    vec2 relief_duv1 = dFdx(relief_uv), relief_duv2 = dFdy(relief_uv);
    // Material detail: the model-space position's derivatives (uniform control flow, like the relief's above).
    vec3 detail_dl1 = vec3(0.0), detail_dl2 = vec3(0.0);
    if (u.detail.x != 0.0)
        detail_dl1 = dFdx(v_local), detail_dl2 = dFdy(v_local);
    bool ghost = false;
    if ((v_cut & 1) != 0) {
        vec3 f = u.cut_focus.xyz;
        float t = clamp(dot(v_view, f) / max(dot(f, f), 1e-6), 0.0, 1.0);
        float keep = clamp((length(v_view - f * t) / max(u.cut_focus.w * t, 1e-3) - 0.75) * 4.0, 0.0, 1.0);
        float cover = mix(u.cut_scale.w, 1.0, keep);
        if (u.cut_scale.w > 0.0 && cover < 1.0) {
            vec3 d = v_bary / max(bary_step, vec3(1e-6)); // pixels to each edge
            int e = v_cut >> 1;
            float near_edge = min(min((e & 1) != 0 ? d.x : 1e9, (e & 2) != 0 ? d.y : 1e9), (e & 4) != 0 ? d.z : 1e9);
            if (near_edge < 1.0) cover = 1.0;
        }
        if (cover < bayer4(ivec2(gl_FragCoord.xy))) discard;
        ghost = keep < 0.5;
    }
    // A dithered share of the whole instance left out (gameplay smart walls
    // fading; render.c instance_cut). See-through walls read it as the region's strength.
    if (u.see.x == 0 && u.instance_cut.x > 0.0 && 1.0 - u.instance_cut.x < bayer4(ivec2(gl_FragCoord.xy))) discard;
    // See-through cut walls: the wall's opacity here (1 solid, outside every region). Pass 1 draws the solid part, the
    // region passes (vk_draw_region) the rest.
    float see_alpha = u.see.x != 0 ? walls_alpha() : 1.0;
    if (u.see.x == 1 && see_alpha < 0.999) discard;
    if (u.see.x >= 2 && see_alpha >= 0.999) discard;
    // Seeing Ashley through walls: the room list leaves all of its cut out; the region list's passes draw only that
    // (2, 3: into the translucent layer with its opacity, or the dither's share kept whole). Where the room drew nothing behind a cut
    // fragment (surface_depth still clear: past the room's shell) the cut would show the void, and a blend there
    // would be lit as the void (black): pass 4 draws those fragments whole instead, as the room list would have.
    float hole_a = u.hole.x != 0 ? hole_alpha(cross(relief_dp1, relief_dp2)) : 1.0;
    if (u.hole.x == 1 && hole_a < 0.999) discard;
    if (u.hole.x >= 2) {
        if (hole_a >= 0.999) discard;
        bool hole_void = texelFetch(surface_depth, ivec2(gl_FragCoord.xy), 0).r >= 1.0;
        if (u.hole.x == 4) {
            if (!hole_void) discard;
            hole_a = 1.0;
        } else if (hole_void) discard;
        else if (u.hole.x == 3 && u.hole.y == 1 && hole_a < hole_threshold(ivec2(gl_FragCoord.xy))) discard;
    }
    // Occlusion in play: a polygon between the eye and a subject, nearer than
    // it, inside its ellipse on the screen, keeps occl_params.x of its pixels
    // at the centre, more toward the rim, all beyond it.
    // Semi-transparent texels (a save point's light, glass) hide nothing:
    // never faded (decided below, once the texel is known).
    // The soft look (occl_style.x): real alpha, in the PS1's order. The room is drawn before any subject: it stays
    // solid, and the subject's hidden pixels blend over it (below). A prop drawn after a subject (occl_soft.y) blends
    // over it with alpha occl_cover, in vk_draw_soft's passes (left out of the list's own).
    bool occl_soft_look = u.occl_style.x > 0.5;
    float occl_cover = 1.0;
    if (u.occl_params.z > 0.0 && u.occl_instance.x == 0.0 && v_view.z > 1.0 && (!occl_soft_look || u.objects != 0)) {
        vec2 sp = v_view.xy / v_view.z;
        float fade = 0.0;
        for (int i = 0; i < 4; i++) {
            vec4 s = u.occl_subject[i];
            if (s.w <= 0.0 || v_view.z > s.z - u.occl_shape[i].z * 0.5) continue;
            if (occl_soft_look && ((u.occl_soft.y >> i) & 1) == 0) continue;
            // In front: its plane separates the eye from the subject, or it
            // stands above the subject's feet (not the floor under it): a
            // pillar's narrow side seen edge on, a blade, the cap on a post.
            if (((v_cut >> (4 + i)) & 1) == 0 && dot(v_view - s.xyz, u.occl_up.xyz) + u.occl_feet[i] < 12.0) continue;
            vec2 d = (sp - s.xy / s.z) * s.z / max(u.occl_shape[i].xy, vec2(1.0));
            fade = max(fade, (1.0 - smoothstep(1.0 - u.occl_params.y, 1.0, length(d))) * s.w);
        }
        occl_cover = 1.0 - fade * (1.0 - u.occl_params.x);
        if (!occl_soft_look) occl_cover = occl_dense(occl_cover);
    }
    float depth = clamp(v_z / 65536.0, 0.0, 1.0);
    // Objects and other room blocks are painted after the room surfaces they
    // lie on (nearer buckets): tested as if room_slack nearer.
    float tested = u.layer_slack != 0 ? max(depth * (1.0 - u.room_slack.x) - u.room_slack.y / 65536.0, 0.0) : depth;
    // vk_draw_soft's passes: which fragments blend, and how much. A subject's (occl_instance.w: its index + 1): hidden
    // by a surface drawn before its list (by more than 8 units) where the list drew nothing of its own (the surfaces
    // after its pass, surface_depth, are still those before, surface_before); a prop's: faded (occl_cover < 1) and in
    // front of what is there now. Alpha: a subject's real colour at the fade's share (behind the room's own surfaces,
    // as the dither would show it), its tint at the silhouette's strength over that; a prop's colour at occl_cover.
    float soft_fade = 0.0, soft_tint = 0.0;
    if (u.occl_soft.x != 0) {
        ivec2 q = ivec2(gl_FragCoord.xy);
        float before = texelFetch(surface_before, q, 0).r, after = texelFetch(surface_depth, q, 0).r;
        int i = int(u.occl_instance.w) - 1;
        if (i >= 0) {
            if (!(depth > before && v_z >= before * 65536.0 + 8.0 && after == before)) discard;
            float rim = smoothstep(0.25, 0.9, 1.0 - abs(dot(normalize(v_normal), normalize(-v_view))));
            float ellipse = v_view.z > 1.0 ? occl_falloff(i) : 0.0;
            soft_tint = clamp(u.occl_instance.y * mix(1.0, rim, u.occl_instance.z) * ellipse, 0.0, 1.0);
            bool room_own = u.occl_soft.z == 0 || before == texelFetch(room_only, q, 0).r;
            if (room_own)
                soft_fade = clamp(u.occl_subject[i].w * ellipse * (1.0 - u.occl_params.x), 0.0, 1.0);
            if (soft_tint <= 0.002 && soft_fade <= 0.002) discard;
        } else if (u.occl_instance.x != 0.0 || occl_cover >= 1.0 || depth >= after) {
            discard;
        }
    }
    // PS1 order within a model: hidden only by what was drawn before the
    // model (the room, other models); its own polygons paint over each other.
    // Occlusion's silhouettes: a subject's own pixels hidden by a surface drawn
    // before it (by more than 8 units) are drawn, in a dither of
    // occl_instance.y (more toward its rim), in occl_tint, unlit, at the
    // surface's depth.
    bool silhouette = false;
    float silhouette_depth = 0.0;
    if (u.painter != 0) {
        ivec2 q = ivec2(gl_FragCoord.xy);
        float before = texelFetch(surface_before, q, 0).r;
        // The PS1 painted the model's polygons into the room's ordering
        // table: behind the room surface in front of it by at most
        // actor_window, a polygon in a nearer bucket than that surface's
        // (painted after it) wins, as on the PS1 (a leg just behind a door's
        // plane). Only where that surface is the room's own (no model drawn
        // there before), and further behind, depth decides.
        bool ordered = u.actor_window.x > 0.0 && tested > before && before < 1.0
            && v_z <= before * 65536.0 + u.actor_window.x && before == texelFetch(room_only, q, 0).r
            && v_order < (uint(texelFetch(room_key, q, 0).r * 16777215.0 + 0.5) >> 10);
        if (tested > before && !ordered) {
            if (u.occl_instance.y <= 0.0 || u.depth_pass != 0 || v_z < before * 65536.0 + 8.0 || occl_soft_look) discard;
            float rim = smoothstep(0.25, 0.9, 1.0 - abs(dot(normalize(v_normal), normalize(-v_view))));
            float cover = u.occl_instance.y * mix(1.0, rim, u.occl_instance.z);
            if (u.occl_style.z != 1.0) cover = clamp(cover * u.occl_style.z, 0.0, 1.0);
            if (cover < occl_threshold(ivec2(gl_FragCoord.xy) + ivec2(3, 5))) discard;
            silhouette = true;
            silhouette_depth = before;
        }
    }
    if (u.depth_pass != 0 && u.painter == 0 && tested > texelFetch(surface_depth, ivec2(gl_FragCoord.xy), 0).r + 1.0 / 4194304.0)
        discard;
    if (u.surface_test != 0) {
        float surface_z = texelFetch(surface_depth, ivec2(gl_FragCoord.xy), 0).r;
        // Room translucent polygons lie on or against room surfaces: the
        // packet path's room slack.
        if (u.surface_test == 1 ? tested > surface_z + 1.0 / 4194304.0
            : u.surface_test == 2 ? surface_z < 1.0 && v_z > surface_z * 65536.0 * 1.002 + 1.0
            // drop shadows and effects: the packet path's slack for decals
            : u.surface_test == 3 ? surface_z < 1.0 && v_z > surface_z * 65536.0 * 1.02 + 8.0
            // a room list's ordered pass: only fragments on (or within the
            // slack of) the nearest room surface take part
                                  : v_z > surface_z * 65536.0 * (1.0 + u.room_slack.x) + u.room_slack.y)
            discard;
    }
    uint code = v_state.x, tpage = v_state.y, clut = v_state.z;
    vec3 v_color = u.perspective != 0 ? v_color_persp : v_color_affine;
    vec2 v_uv = u.perspective != 0 ? v_uv_persp : v_uv_affine;
    if (u.override_color.w == 2 && (code & 4u) == 0u) v_color = min(v_color * cloth_grain(v_uv), vec3(1.0));
    vec3 c = v_color, albedo = v_color;
    vec4 shade = vec4(v_color, 0.5);
    bool tint_flat = false; // the studio's flat tint (tint_apply): written unlit
    vec4 material = vec4(0.0), relief = vec4(0.0);
    uvec2 detail_plane = uvec2(0u); // material detail: binding id, coverage (x 255)
    uint mask = uint(u.mask_set);
    bool semi = (code & 2u) != 0u;
    if ((code & 4u) != 0u) {
        // Stay inside the polygon's UV range (pages are atlases).
        uvec2 at = uvec2(clamp(floor(v_uv + 0.0001), vec2(v_bounds.xy), vec2(v_bounds.zw)));
        uint e = v_state.w & 255u;
        float k = (v_state.w & 256u) != 0u ? 0.5 : 1.0;
        vec2 sh = e != 0u ? uv_effects[e].shift.xy * k : vec2(0.0);
        bool moving = sh != vec2(0.0);
        if (moving) at = uvec2(uv_wrap(ivec2(floor(clamp(v_uv + 0.0001, vec2(v_bounds.xy), vec2(v_bounds.zw) + 0.999) + sh)), e, k));
        uvec2 res = list_res(tpage, clut);
        emissive_layer = res.x; // (the index sets read the page's layer, a twin's its own: its keys by its own coordinates, emissive.glsl plane_cell)
        if (u.twin.x != 0) {
            cell_image = uint(u.twin.x), cell_image_at = u.twin.yz, cell_image_size = ivec2(u.twin.w & 0xffff, u.twin.w >> 16);
            emissive_layer = list_image_layer(uint(u.twin.x));
        } else if (v_image != 0u) // (a room's page: the whole page its image, at place zero; its texels still the page's layer)
            cell_image = v_image, cell_image_at = ivec2(0), cell_image_size = ivec2(256u >> min((tpage >> 7) & 3u, 2u), 256);
        uint t = list_texel(at.x & 255u, at.y & 255u, tpage, res, u.window);
        vec3 texel = rgb(t);
        if (u.filtering != 0) {
            vec2 q = v_uv - 0.5 + sh;
            vec2 f = fract(q);
            ivec2 base = ivec2(floor(q));
            vec3 sum = vec3(0.0);
            float cover = 0.0;
            for (int i = 0; i < 4; i++) {
                ivec2 s = clamp(base + ivec2(i & 1, i >> 1), ivec2(floor(vec2(v_bounds.xy) + sh)), ivec2(floor(vec2(v_bounds.zw) + sh)));
                if (moving) s = uv_wrap(s, e, k);
                uint tk = list_texel(uint(s.x) & 255u, uint(s.y) & 255u, tpage, res, u.window);
                float w = ((i & 1) != 0 ? f.x : 1.0 - f.x) * ((i >> 1) != 0 ? f.y : 1.0 - f.y);
                if (tk != 0u) { sum += rgb(tk) * w; cover += w; }
            }
            if (cover < 0.5) discard;
            texel = sum / cover;
            if (t == 0u) t = 0x7fffu;
        }
        texel = atlas_motion(texel, at, tpage, clut, t);
        if (t == 0u) discard;
        // Only texels with the STP bit are semi-transparent.
        semi = semi && (t & 0x8000u) != 0u;
        mask |= t >> 15;
        c = (code & 1u) != 0u ? texel / 31.0 : min(texel * v_color * (255.0 / 128.0), 31.0) / 31.0;
        albedo = texel / 31.0;
        shade = (code & 1u) != 0u ? vec4(vec3(128.0 / 255.0), 1.0) : vec4(v_color, 1.0);
        // Emissive texels (emissive.glsl): never darkened; the shade carries the emission (and Isolate).
        if (u.emissive != 0)
            emissive_apply(at.x & 255u, at.y & 255u, tpage, u.window, t, v_state.w >> 16, c, albedo, shade);
        if ((u.emissive & 2) != 0)
            tint_apply(at.x & 255u, at.y & 255u, tpage, u.window, c, tint_flat);
        // Material response: the texel's own cell (nearest, like the colour).
        if (u.materials != 0) {
            // The polygon's variant (an entry for its object), else the texture's own planes.
            uint slot = 0u;
            bool with_detail = u.detail.x != 0.0;
            if ((v_state.x >> 8) == 0u || !variant_texel(v_state.x >> 8, at.x & 255u, at.y & 255u, u.window, material, relief, slot, detail_plane, with_detail)) {
                material = material_texel(at.x & 255u, at.y & 255u, tpage, u.window, relief);
                if (with_detail)
                    detail_plane = material_detail_texel(at.x & 255u, at.y & 255u, tpage, u.window);
                // A node material graph on this texel (material_graph.glsl: the generated include, the
                // slot from the seventh plane): it decides the surface inputs, the lighting stays.
                slot = material_graph_slot(at.x & 255u, at.y & 255u, tpage, u.window);
            }
            if (slot != 0u) {
                GraphIn gi;
                gi.texel = texel / 31.0, gi.vcolor = v_color, gi.uv = v_uv, gi.normal = normalize(v_normal);
                gi.planes = material, gi.relief = relief;
                vec3 base = gi.texel, glow = vec3(0.0);
                int set = 0;
                material_graph(slot, gi, material, relief, base, glow, set);
                if ((set & 1) != 0) {
                    albedo = base;
                    c = (code & 1u) != 0u ? base : min(base * v_color * (255.0 / 128.0), 1.0);
                }
                if ((set & 2) != 0 && any(greaterThan(glow, vec3(0.0)))) {
                    c = max(c, min(glow, vec3(1.0)));
                    shade = vec4(min(glow * 0.5, vec3(1.0)), 0.25);
                }
            }
        }
    }
    if ((u.semi_pass == 1 && semi) || (u.semi_pass == 2 && !semi)) discard;
    if (u.see.x != 0) {
        // see-through walls: never the black outside (an untextured or unlit polygon with every colour 0)
        if (((code & 4u) == 0u || (code & 1u) == 0u) && all(lessThan(v_color, vec3(0.5 / 255.0)))) discard;
        if (u.see.x == 2) { // the region's nearest fragment in front of the surfaces
            if (depth >= texelFetch(surface_depth, ivec2(gl_FragCoord.xy), 0).r) discard;
            gl_FragDepth = depth;
            return;
        }
        if (u.see.x == 3 && u.see.y == 1 && see_alpha < walls_threshold(ivec2(gl_FragCoord.xy))) discard;
    }
    if (u.hole.x == 2) { // the region list's nearest cut fragment in front of the surfaces
        if (depth >= texelFetch(surface_depth, ivec2(gl_FragCoord.xy), 0).r) discard;
        gl_FragDepth = depth;
        return;
    }
    // Additive light (B + F, B + F/4: a save point's glow) hides nothing:
    // never faded; other semi-transparent texels hide what is behind them.
    uint occl_blend = (tpage >> 5) & 3u;
    bool occl_light = semi && (occl_blend == 1u || occl_blend == 3u);
    if (occl_soft_look) {
        // the faded share of a prop is the soft passes' (and additive light stays solid there too)
        if (occl_cover < 1.0 && !occl_light && u.occl_soft.x == 0) discard;
        if (u.occl_soft.x != 0 && u.occl_instance.w <= 0.0 && occl_light) discard;
        if (u.occl_soft.x == 1) { // the soft passes' depth: the nearest fragment that blends
            gl_FragDepth = depth;
            return;
        }
    } else if (occl_cover < 1.0 && !occl_light && occl_cover < occl_threshold(ivec2(gl_FragCoord.xy))) discard;
    if (silhouette) {
        color = vec4(u.occl_tint.rgb, float(mask));
        normal_out = vec4(0.5, 0.5, 0.0, 0.0); // unlit
        albedo_out = vec4(u.occl_tint.rgb, 1.0);
        shade_out = vec4(u.occl_tint.rgb, 0.5);
        material_out = vec4(0.0);
        gl_FragDepth = silhouette_depth;
        return;
    }
    color = vec4(c, float(mask));
    if (u.composite_mode >= 1 && u.composite_mode <= 4) {
        float coverage = 1.0;
        if (u.sub_strength >= 0.0 && u.composite_mode == 1 && u.surface_test == 3) {
            ivec2 pixel = ivec2(gl_FragCoord.xy);
            float wall = texelFetch(surface_depth, pixel, 0).r * 65536.0;
            coverage = smoothstep(0.0, 8.0, wall - v_z);
        }
        color = blend_source(c, u.composite_mode - 1, vec3(u.half_alpha, u.sub_strength, u.add_gain), coverage);
    }
    if (u.semi_pass == 2) // (as hw_frag.glsl's)
        fx_out = fx_light_source(color, u.composite_mode, u.sub_strength, int(u.fx.x));
    normal_out = vec4(normalize(v_normal) * 0.5 + 0.5, ghost ? 0.55 : u.surface);
    // A character with the game's rim light (actor_rim.h): its slot's tag in the albedo's alpha (1 elsewhere); the
    // present pass lights the band (scaled.frag actor_rim).
    albedo_out = vec4(albedo, u.rim.x > 0.0 && u.objects != 0 ? u.rim.x : 1.0);
    shade_out = shade;
    // The region passes' fragment (vk_draw_region: the cut's, the see-through walls'): the whole surface into the
    // translucent layer, its opacity in the colour's alpha (the dither look's kept share: opaque). The present pass
    // lights it where it stands and blends it over the lit surface behind it.
    float layer_alpha = u.hole.x == 3 ? (u.hole.y == 1 ? 1.0 : hole_a) : u.see.x == 3 ? (u.see.y == 1 ? 1.0 : see_alpha) : -1.0;
    if (u.occl_soft.x == 2) {
        // the soft blend (vk_native_soft: colour and albedo over what is there by the alpha, the rest kept): lit as the
        // surface under it, as the PS1's own semi-transparent polygons are
        float a = u.occl_instance.w > 0.0 ? 1.0 - (1.0 - soft_fade) * (1.0 - soft_tint) : occl_cover;
        vec3 rgb = color.rgb, base = albedo;
        if (u.occl_instance.w > 0.0) {
            rgb = (c * soft_fade * (1.0 - soft_tint) + u.occl_tint.rgb * soft_tint) / max(a, 1e-4);
            base = (albedo * soft_fade * (1.0 - soft_tint) + u.occl_tint.rgb * soft_tint) / max(a, 1e-4);
        }
        color = vec4(rgb, a);
        albedo_out = vec4(base, a); // (each attachment blends by its own alpha)
        fx_out = vec4(0.0, 0.0, 0.0, a); // (the light under it covered as the colour is)
        gl_FragDepth = depth;
        return;
    }
    if (tint_flat) { // (as the occlusion silhouette: unlit, nothing glowing)
        normal_out = vec4(0.5, 0.5, 0.0, 0.0);
        albedo_out = vec4(c, 1.0);
        shade_out = vec4(c, 0.5);
        material_out = vec4(0.0);
        if (layer_alpha >= 0.0) color.a = layer_alpha;
        gl_FragDepth = layer_alpha >= 0.0 ? depth : u.room_order != 0 ? float(v_order) / 16777215.0 : u.layer_slack == 2 ? tested : depth;
        return;
    }
    vec3 bent = vec3(0.0);
    if (relief.w > 0.5) {
        vec3 n = normalize(v_normal);
        float keep = relief_keep(relief_duv1, relief_duv2, u.relief_fade);
        bent = keep > 0.0 ? normalize(mix(n, relief_normal(n, relief.xy, relief_dp1, relief_dp2, relief_duv1, relief_duv2), keep)) : n;
        relief.z *= keep; // the cavities speckle the same way
    }
    // Material detail: a texel the bake gave a binding, when the draw has any (u.detail.x): the normal bent and the roughness moved
    // by the set's tile, faded by the pixel's footprint; nothing else read or written (a texel with no material of its own, a dielectric
    // with no specular, takes one with specular 0 where the detail is, and only in a draw with a bind pose (an actor), so weapons and rooms keep main's frame: the bent normal reaches the lighting, nothing is reflected).
    if (u.detail.x != 0.0 && detail_plane.x != 0u && detail_plane.y != 0u && (material.a > 0.5 || u.detail.w > 0.0) && !ghost)
        detail_apply(detail_plane.x, float(detail_plane.y) / 255.0, v_local, detail_dl1, detail_dl2, v_view.z, normalize(v_normal),
            relief_dp1, relief_dp2, bent, material, relief);
    material_out = ghost ? vec4(0.0) : material_pack(material, relief, bent);
    if (layer_alpha >= 0.0) color.a = layer_alpha;
    gl_FragDepth = u.hole.x == 4 || layer_alpha >= 0.0 ? depth : u.room_order != 0 ? float(v_order) / 16777215.0 : u.layer_slack == 2 ? tested : depth;
}
#endif
// composite_mode 1..4: a semi-transparent texel's source for the fixed-function blend (blend_source); 5: a texel drawn into
// the linear target as it is (opaque, or the surface a blend is drawn over): its light.
void main() {
    render();
    if (u.composite_mode == 5)
        color.rgb = blend_decode(color.rgb);
}
