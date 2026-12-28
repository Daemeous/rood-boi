#ifndef ROOD_HW_FRAG_GLSL
#define ROOD_HW_FRAG_GLSL
// Packet primitives into the scaled VRAM target (gpu_hw.c's draw shader).
layout(location = 0) noperspective centroid in vec3 v_color_affine;
layout(location = 1) noperspective centroid in vec2 v_uv_affine;
layout(location = 2) smooth centroid in vec3 v_color_persp;
layout(location = 3) smooth centroid in vec2 v_uv_persp;
layout(location = 4) flat in uvec4 v_state;
layout(location = 5) flat in vec4 v_normal;
layout(location = 6) flat in uvec4 v_bounds; // u min, v min, u max, v max
layout(location = 7) smooth centroid in float v_z_persp;
layout(location = 8) noperspective centroid in float v_z_affine;
layout(location = 9) flat in ivec2 v_ui; // FLAG_UI: atlas origin - v_bounds.xy, in texels
layout(location = 10) smooth in float v_fade; // FLAG_FADE: the opacity, interpolated
layout(location = 11) flat in uvec2 v_res; // WINDOW_RESOURCE: the physical layer and palette slot the draw reads (gpu_hw.c hw_vertex res)
layout(push_constant) uniform Push {
    vec4 occlusion_rect; // scaled pixels: x0, y0, x1, y1
    int perspective, filtering, occlusion, pass; // pass: 0 all, 1 opaque texels only, 2 translucent texels only;
    // text from distance texels (gpu_hw.c BLEND_TEXT): 3 its solid pixels' G-buffer and depth, 4 its opaque
    // texels' colour, 5 its translucent texels' colour, by coverage
    int ui_scale; // the UI atlas's magnification (pc/src/ui_upscale.c), 0: none
    float text_factor; // pass 5: the PS1 mode's alpha factor (B/2 + F/2: 0.5, B + F/4: 0.25)
    int emissive; // emissive texels: the slot map (binding 3) is read
    int materials; // material response: the slot map's material planes (material.glsl)
    int composite_mode;
    float half_alpha, sub_strength, add_gain;
    float darken_amount, darken_full, darken_none; // text's stem darkening (text_darken)
    float darken_target; // the target's pixels per output pixel (the darkening is sized in output pixels)
    ivec2 scale; // the target's (and the capture's) pixels per VRAM pixel
    float fx_mode; // pass 2 with a classic pipeline: its blend (0 B/2 + F/2, 1 B + F, 2 B - F, 3 B + F/4: fx_light_source)
} pc;
layout(binding = 0) uniform usampler2D vram;
#ifdef SURFACE_MS // MSAA (hw_ms.frag): the native surfaces' depth multisampled, sample 0
layout(binding = 1) uniform sampler2DMS room_depth;
#else
layout(binding = 1) uniform sampler2D room_depth;
#endif
layout(binding = 2) uniform usampler2D ui_atlas; // 2D regions magnified with MMPX
layout(binding = 3) uniform usampler2D emissive_map; // emissive texels' slot map (emissive.glsl)
layout(binding = 6) uniform sampler2DArray host_pictures; // full-colour pictures shown in place of a sprite's texels (WINDOW_PICTURE; vk_hw.c pc_vk_hw_picture_set)
layout(binding = 4) uniform sampler2D capture; // the render-target capture (vk_hw.c pc_vk_hw_capture): a frame buffer at the target's resolution
layout(location = 0) out vec4 color;
layout(location = 1) out vec4 normal_out;
layout(location = 2) out vec4 albedo_out;
layout(location = 3) out vec4 shade_out;
layout(location = 4) out vec4 material_out; // material_pack.glsl (lit textured 3D packets only)
// The effects record (vk_hw.h vk_target fx): written by the opaque pipelines (0), the blend pipelines (pass 2, blended as the
// colour: an adding blend's light, blend_style.glsl fx_light_source) and the 2D shapes' cover; the other pipelines leave it.
layout(location = 5) out vec4 fx_out;
#include "blend_style.glsl"
#include "tex_resources.glsl"
#include "text_dist.glsl"
#include "emissive.glsl"
#include "material.glsl"
void main() {
    // A pixel's footprint in texels (text from distance texels: edges one pixel wide).
    vec2 footprint = fwidth(pc.perspective != 0 ? v_uv_persp : v_uv_affine);
    float text_alpha = -1.0;
    // Behind a native list's surface (room_depth, SZ / 65536) by more than a
    // small tolerance: hidden.
    if (pc.occlusion != 0 && v_z_affine > 0.0 && all(greaterThanEqual(gl_FragCoord.xy, pc.occlusion_rect.xy))
        && all(lessThan(gl_FragCoord.xy, pc.occlusion_rect.zw))) {
        float room = texelFetch(room_depth, ivec2(gl_FragCoord.xy), 0).r * 65536.0;
        float z = pc.perspective != 0 ? v_z_persp : v_z_affine;
        float slack = v_normal.w > 0.9 ? room * 0.002 + 1.0 : room * 0.02 + 8.0;
        if (room < 65535.0 && z > room + slack) discard;
    }
    uint flags = v_state.x, tpage = v_state.y, clut = v_state.z, win = v_state.w;
    bool semi = (flags & 4u) != 0u;
    uint mask = (flags & 8u) >> 3;
    vec3 v_color = pc.perspective != 0 ? v_color_persp : v_color_affine;
    vec2 v_uv = pc.perspective != 0 ? v_uv_persp : v_uv_affine;
    vec3 c = v_color;
    // FLAG_RAW untextured (gpu_hw.c primitive_direct): a 15-bit colour, its channels x 8 in the vertex colour, shown as its texel is (v / 31).
    if ((flags & 3u) == 2u) c = floor(v_color * (255.0 / 8.0) + 0.5) / 31.0;
    vec3 albedo = v_color;
    vec4 shade = vec4(v_color, 0.5);
    bool tint_flat = false; // the studio's flat tint (tint_apply): unlit
    vec4 material = vec4(0.0), relief = vec4(0.0);
    if ((flags & 1u) != 0u) {
        uint t;
        vec3 texel;
        if ((win & 0x04000000u) != 0u) {
            // WINDOW_PICTURE: a host picture over the sprite's texel box ([bounds.xy, bounds.zw]), its layer in the CLUT word,
            // filtered from its mip levels: the picture's own colours (8 bits a channel), the sprite's colour scaling as ever.
            vec2 span = max(vec2(v_bounds.zw) + 1.0 - vec2(v_bounds.xy), vec2(1.0));
            vec2 at = clamp((v_uv - vec2(v_bounds.xy)) / span, vec2(0.0), vec2(1.0));
            texel = texture(host_pictures, vec3(at, float(clut))).rgb * 31.0;
            t = 0x7fffu;
        } else if ((win & 0x10000000u) != 0u && ((tpage >> 7) & 3u) < 2u) {
            // WINDOW_CAPTURE, an indexed page over a frame buffer (gpu_hw.c tex_palette_ready): the texel's index is its bits of the halfword the
            // captured target holds there (the centre sample of the native pixel, 5 bits a channel), its
            // colour the palette resource's.
            uint depth = (tpage >> 7) & 3u;
            ivec2 q = ivec2(floor(v_uv + 0.0001));
            if ((flags & 32u) != 0u) q = clamp(q, ivec2(v_bounds.xy), max(ivec2(v_bounds.zw), ivec2(v_bounds.xy)));
            uvec2 wrapped = window_wrap(uint(q.x), uint(q.y), win);
            uint u = wrapped.x, v = wrapped.y;
            uint shift = depth == 0u ? 2u : 1u;
            ivec2 at = ivec2(int((tpage & 15u) * 64u + (u >> shift)), int(((tpage >> 4) & 1u) * 256u + v));
            ivec2 scale = pc.scale;
            uvec4 cap = uvec4(round(texelFetch(capture, at * scale + scale / 2, 0) * 255.0));
            uint half_word = (cap.r >> 3) | ((cap.g >> 3) << 5) | ((cap.b >> 3) << 10) | (cap.a >= 128u ? 0x8000u : 0u);
            uint index = depth == 0u ? (half_word >> (4u * (u & 3u))) & 15u : (half_word >> (8u * (u & 1u))) & 255u;
            emissive_index = index; // (an emissive index set reads it: emissive.glsl)
            t = texel_slot(index, v_res.y);
            texel = rgb(t);
        } else if ((win & 0x10000000u) != 0u && ((tpage >> 7) & 3u) == 2u) {
            // WINDOW_CAPTURE: a screen copy (15-bit texels of a frame buffer): the texels' own pixels of the captured target,
            // not the PS1-resolution copy of VRAM (a point sample of the target at each PS1 pixel: smooth text turned into
            // blocks). The captured picture is 8 bits a channel; the PS1's texel is 5 and black is transparent.
            vec2 scale = vec2(pc.scale);
            vec2 at = (vec2(float((tpage & 15u) * 64u), float(((tpage >> 4) & 1u) * 256u)) + v_uv) * scale;
            vec2 lo = (vec2(float((tpage & 15u) * 64u), float(((tpage >> 4) & 1u) * 256u)) + vec2(v_bounds.xy)) * scale;
            vec2 hi = (vec2(float((tpage & 15u) * 64u), float(((tpage >> 4) & 1u) * 256u)) + vec2(max(v_bounds.zw + 1u, v_bounds.xy + 1u))) * scale;
            vec4 cap = texelFetch(capture, ivec2(floor(clamp(at, lo, hi - 1.0))), 0);
            texel = cap.rgb * 31.0;
            vec3 q = floor(texel + 0.5);
            t = uint(q.r) | (uint(q.g) << 5) | (uint(q.b) << 10) | (cap.a >= 0.5 ? 0x8000u : 0u);
        } else if ((flags & 16u) != 0u && pc.ui_scale > 0) {
            // The texel's block in the atlas, clamped to the region ([min, max]: both inclusive).
            ivec2 lo = ivec2(v_bounds.xy), hi = max(ivec2(v_bounds.zw), lo);
            ivec2 q = clamp(ivec2(floor(v_uv * float(pc.ui_scale) + 0.0001)), lo * pc.ui_scale, (hi + 1) * pc.ui_scale - 1);
            t = texelFetch(ui_atlas, q + v_ui * pc.ui_scale, 0).r;
            texel = rgb(t);
            if ((t & 0x80000000u) != 0u) { // text: anti-aliased by its distance
                ivec2 o = v_ui * pc.ui_scale;
                float d = text_distance(ui_atlas, v_uv * float(pc.ui_scale), lo * pc.ui_scale, (hi + 1) * pc.ui_scale - 1, o);
                float w = max(max(footprint.x, footprint.y), 1.0 / 64.0);
                d += text_darken(t, w * pc.darken_target, vec3(pc.darken_amount, pc.darken_full, pc.darken_none));
                bool direct = (t & 0x40000000u) != 0u;
                text_alpha = text_colour(t, d, w, v_res.y, texel, t);
                if (text_alpha < 0.002) discard;
                if (direct) texel = text_direct_rgb(ui_atlas, v_uv * float(pc.ui_scale), lo * pc.ui_scale, (hi + 1) * pc.ui_scale - 1, o, texel);
            }
        } else {
            ivec2 q = ivec2(floor(v_uv + 0.0001));
            // FLAG_CLAMP (2D): the texels the PS1 samples, [min, max] (both inclusive).
            if ((flags & 32u) != 0u) q = clamp(q, ivec2(v_bounds.xy), max(ivec2(v_bounds.zw), ivec2(v_bounds.xy)));
            t = texel_hand(uint(q.x) & 255u, uint(q.y) & 255u, tpage, v_res, win);
            texel = rgb(t);
        }
        if (pc.filtering != 0 && v_normal.w > 0.5) {
            vec2 p = v_uv - 0.5;
            vec2 f = fract(p);
            ivec2 base = ivec2(floor(p));
            vec3 sum = vec3(0.0);
            float cover = 0.0;
            for (int k = 0; k < 4; k++) {
                ivec2 q = clamp(base + ivec2(k & 1, k >> 1), ivec2(v_bounds.xy), ivec2(v_bounds.zw));
                uint tk = texel_hand(uint(q.x) & 255u, uint(q.y) & 255u, tpage, v_res, win);
                float w = ((k & 1) != 0 ? f.x : 1.0 - f.x) * ((k >> 1) != 0 ? f.y : 1.0 - f.y);
                if (tk != 0u) { sum += rgb(tk) * w; cover += w; }
            }
            if (cover < 0.5) discard;
            texel = sum / cover;
            if (t == 0u) t = 0x7fffu;
        }
        if (t == 0u) discard;
        semi = semi && (t & 0x8000u) != 0u;
        mask |= t >> 15;
        c = (flags & 2u) != 0u ? texel / 31.0 : min(texel * v_color * (255.0 / 128.0), 31.0) / 31.0;
        albedo = texel / 31.0;
        shade = (flags & 2u) != 0u ? vec4(vec3(128.0 / 255.0), 1.0) : vec4(v_color, 1.0);
        // Emissive texels: at least their own colour x tint x strength, never
        // darkened; the G-buffer's shade carries the emission (a 0.25, rgb / 2).
        if (pc.emissive != 0 && v_normal.w > 0.5 && (flags & 16u) == 0u) {
            ivec2 eq = ivec2(floor(v_uv + 0.0001));
            if ((win & (WINDOW_RESOURCE | 0x10000000u)) == WINDOW_RESOURCE) emissive_layer = v_res.x; // (a capture's indices: emissive_index)
            emissive_apply(uint(eq.x) & 255u, uint(eq.y) & 255u, tpage, win, t, 0u, c, albedo, shade); // (no scope bits: packets)
            if ((pc.emissive & 2) != 0)
                tint_apply(uint(eq.x) & 255u, uint(eq.y) & 255u, tpage, win, c, tint_flat);
        }
        if (pc.materials != 0 && v_normal.w > 0.5 && (flags & 16u) == 0u) {
            ivec2 mq = ivec2(floor(v_uv + 0.0001));
            material = material_texel(uint(mq.x) & 255u, uint(mq.y) & 255u, tpage, win, relief);
        }
    }
    if ((pc.pass == 1 && semi) || (pc.pass == 2 && !semi)) discard;
    // (texels of a recorded frame redrawn with ui_text original: whole)
    // FLAG_FADE (2D at an opacity, gpu_hw.c text batches): the opacity, one value to a vertex.
    float fade = (flags & 128u) != 0u ? clamp(v_fade, 0.0, 1.0) : 1.0;
    // Pass 3 makes a pixel UI (its depth and G-buffer: the post chain leaves it as drawn); a pixel it leaves is still the scene's (lit,
    // hazed, exposed, graded). A pixel is one or the other. An opacity that is the same across the primitive (a fade in time) makes it UI
    // from half. One that runs across it (v_normal.z: a ramp, gpu_hw.c; a list's end row fades along its height) makes it UI only where
    // it is whole: with the half rule the ramp's two halves were treated apart, its outer half graded with the scene behind it and its
    // inner half not, a hard line across the row. The scene shows through all of a ramp but its whole end, which is the shape's edge.
    float claim = (flags & 128u) != 0u && v_normal.z > 0.5 ? 1.0 - 0.5 / 127.0 : 0.5;
    if ((pc.pass == 3 && (semi || fade < claim || (text_alpha >= 0.0 && text_alpha < 0.5))) || (pc.pass == 4 && semi)
        || (pc.pass == 5 && !semi)) discard;
    color = vec4(c, float(mask));
    if (pc.composite_mode >= 1 && pc.composite_mode <= 4) {
        float coverage = 1.0;
        if (pc.sub_strength >= 0.0 && pc.composite_mode == 1 && pc.occlusion != 0 && v_z_affine > 0.0
                && all(greaterThanEqual(gl_FragCoord.xy, pc.occlusion_rect.xy))
                && all(lessThan(gl_FragCoord.xy, pc.occlusion_rect.zw))) {
            float wall = texelFetch(room_depth, ivec2(gl_FragCoord.xy), 0).r * 65536.0;
            coverage = smoothstep(0.0, 8.0, wall - v_z_affine);
        }
        color = blend_source(c, pc.composite_mode - 1, vec3(pc.half_alpha, pc.sub_strength, pc.add_gain), coverage);
    } else if (pc.composite_mode == 5) {
        color.rgb = blend_decode(c); // (into the linear target: its light; the blend_style.glsl states)
    }
    if (pc.pass >= 4) color.a = (text_alpha < 0.0 ? 1.0 : text_alpha) * (pc.pass == 5 ? pc.text_factor : 1.0) * fade;
    // FLAG_COVER (untextured 2D shapes, gpu_hw.c BLEND_COVER): U is the coverage.
    if ((flags & 65u) == 64u) {
        float cover = clamp(v_uv.x / 256.0, 0.0, 1.0);
        if (cover < 0.002) discard;
        color = vec4(c, cover);
    }
    // The effects record (fx_light_source): the light adding blends leave in the colour; 0 from opaque texels. A 2D shape over
    // ("over" by coverage) covers it as it covers the colour.
    fx_out = (flags & 65u) == 64u ? vec4(0.0, 0.0, 0.0, color.a)
           : pc.pass == 2 ? fx_light_source(color, pc.composite_mode, pc.sub_strength, int(pc.fx_mode)) : vec4(0.0);
    bool lit = v_normal.w > 0.5 && !tint_flat;
    // a: 1 room surface, 0.75 something moving (character, prop), 0 unlit
    normal_out = lit ? vec4(normalize(v_normal.xyz) * 0.5 + 0.5, v_normal.w > 0.9 ? 1.0 : 0.75) : vec4(0.0);
    albedo_out = lit ? vec4(albedo, 1.0) : vec4(0.0);
    shade_out = lit ? shade : vec4(0.0);
    material_out = lit ? material_pack(material, vec4(0.0, 0.0, relief.z, 0.0), vec3(0.0)) /* (packets carry no position for the relief's frame: its cavity only) */ : vec4(0.0);
}
#endif
