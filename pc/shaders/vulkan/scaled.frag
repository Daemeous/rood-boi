#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_control_flow_attributes : require
// Present from the hardware rasterizer's scaled VRAM target with lighting,
// GI, haze and the post effects' inputs (gl_present.c's scaled shader).
// Depth is GTE SZ / 65536 (0 = 2D/UI, 1 = far); effects leave UI alone.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(std140, binding = 0) uniform Present {
    ivec4 rect; // display x, y, width, height in VRAM pixels
    ivec4 i0; // scale, filtered (0 nearest, 1 bilinear, 2 supersample), show_depth, post
    ivec4 i1; // view_mode, light_count, gi_on (bits: 1 add, 2 show alone, 4 traced visibility, 8 show it, 16 baked visibility, 32 show it, 64 probe field, 128 a GI result is bound, 256 its rgb is the probe field, 512 the probe field is readable), the translucent layer is bound
    ivec4 i2; // gi_size.xy, the target's pixels per VRAM pixel (x, y: the target reaches from (0, 0) to the frames' far corner only)
    vec4 view_; // viewport size in window pixels
    vec4 f0; // focus_sz, dof_radius, aperture, baked
    vec4 f1; // gi_strength, fog_density, shadow_softness, normal_smoothing
    vec4 tilt_; // band centre (0..1 from top), half width, radius; w: near blur share
    vec4 fog_; // rgb colour, a = density
    vec4 fog_range_; // SZ where fog starts and saturates
    vec4 room_lo_, room_hi_;
    vec4 projection_; // H (widescreen-narrowed for x), H
    vec4 screen_offset_; // OFX, OFY
    vec4 inverse_rotation_[3]; // view -> world: R^-1 (columns)
    vec4 normal_to_world_[3]; // R^T (columns)
    vec4 camera_translation_;
    ivec4 haze_grid; // GX, GY, GZ, on (the froxel volume, vk_rt.inc)
    vec4 haze_range; // znear, log(zfar / znear)
    // Lighting quality (lighting_quality.cpp): unshadowed haze density (0
    // off), its anisotropy, screen-space AO radius and strength; shadow map
    // filter (0 hard, 1 PCF, 2 PCSS), screen-space AO on; light size (PCSS).
    vec4 quality0;
    ivec4 quality1;
    vec4 quality2;
    // The room's sun and sky (environment.h pc_env_gpu), and how they light
    // here: x the sun's shadows (-2 traced: in gi.a, 0 its shadow map, -1
    // none), y 1 the sky's ambient term (nothing traced carries the sky this
    // frame), z 1 any on; the sun's shadow map (vk_shadows.c): its matrix,
    // far point and radius, its tile in the atlas (x, y, size).
    vec4 env_[5];
    ivec4 env_mode;
    mat4 env_sun_matrix_;
    vec4 env_sun_light_;
    vec4 env_sun_tile;
    // The room's medium for the unshadowed haze (haze Low; quality0.x 1):
    // the uniform haze, the ground fog, the fog volumes (medium.glsl).
    vec4 medium_[167];
    // The fog volumes' own renderer (vk_fogvol.inc): its image's size, on, the debug view (1 their
    // light alone, 2 their transmittance); its pixels per display pixel.
    ivec4 fogvol;
    vec4 fogvol_scale;
    // The modern menu's model view (vk_present.c backdrop_keep): 2D pixels show the kept picture of the
    // world (backdrop.x 2) or the ground (1) under the menu's ground colour (rgb) at its opacity (a).
    vec4 backdrop_color;
    ivec4 backdrop; // y: the model view's studio light (menu_studio.glsl)
    vec4 studio_[9]; // its rig (ui/menu_light.h pc_menu_light_pack: PC_MENU_LIGHT_VEC4S)
    ivec4 particles_; // the particles (vk_particles.inc): on, the display's size in game pixels
    vec4 look_; // post.h pc_post_frame: the soft shoulder's start and width, tilt-shift's feather, the focus range's far edge
    // Material response (emissive.h, pc/docs/Materials.md): x global specular
    // strength, y roughness bias, z 1 the material target is lit (0: the
    // specular lobe off, the picture exactly as without materials), w 1 a
    // traced reflection result is bound (binding 24, at GI resolution).
    vec4 material_;
    // x the relief's depth in texels per height unit (bump_strength), y the
    // cavities' share of ambient light lost (bump_occlusion), z the Fresnel
    // reflection of the room's own light where no traced reflection is bound
    // (env_specular), w how far the game's baked light obeys the material's
    // energy split (baked_energy; 0: baked light untouched). Debug views
    // (view_mode): 9 the shading normals with the relief, 10 the cavities.
    vec4 material2_;
    // The baked shadow (room settings baked_shadow_*, lights.cpp): x the baked light at and above
    // which a room surface is open to the light we add (1 = the game's neutral 128), y the curve
    // below it, z its strength on the sun and sky, w on the indirect light and glows; [1].x on the
    // dynamic lights. Debug view (view_mode) 11: the three factors as rgb.
    vec4 baked_shadow_[2];
    // The relief under light without a direction (emissive.h relief_*): x its strength on the game's
    // baked light, y on the indirect light and the sky (0: as without), z the reach (world units) that
    // turns the light's change along the surface into its tilt, w the share of light from above.
    // Debug view (view_mode) 12: the baked and indirect factors (r, g; 0.5 = 1) and the baked tilt (b).
    vec4 material3_;
    // The room's key light (room_settings.cpp pc_key_light_params): [0] x azimuth, y elevation (radians),
    // z 1 the azimuth is relative to the view's, w the relief share (1: it only reshapes the light the
    // surface already has by its normal map, 0: a plain additive light); [1] rgb colour x intensity (all
    // zero: off), w the highlight's strength; [2].x the relief gain (how many times the maps' slopes the
    // relief share exaggerates).
    vec4 key_[3];
    // The battle range disk (range_disk.c, vk_present.c): [0] the circle's centre (world), w 1 on; [1] its axes' inverse (row-major 2 x 2);
    // [2] its colour, mean radius (world units); [3] the ramp's top and bottom strength down the screen, the rim's softness (game pixels);
    // [4] a surface above the plane still takes the disk up to this much (x), the fade over it (z), and how upward it must face (the y of its normal, full + 0.3).
    vec4 disk_[5];
    // A character's rim light (actor_rim.h pc_actor_rim_slots): per slot (tag 1..8) [2 tag - 2] the colour (texel x it),
    // w 1 in use, [2 tag - 1] the copy's offset in view space; [16] strength, softness, width (times the copy's).
    vec4 rim_[17];
    vec4 glow_[2]; // the grade pass's exposure, tonemappers (from, to: 0 none) and their mix; [1].x its white point (glow_burn)
} u;
#include "material_pack.glsl"
#include "blend_style.glsl"
#include "post_tone.glsl"
layout(binding = 23) uniform sampler2D material_tex; // the material target (material_pack.glsl)
layout(binding = 24) uniform sampler2D reflect_tex; // traced reflections (rgb), GI resolution
// The target's effects record (vk_hw.h vk_target fx; i1.w & 2 when bound): the light adding blends left in the colour, so
// the rest is lit and the light is added over it at its own value (surface_colour).
layout(binding = 31) uniform sampler2D fx_tex;
// The target's translucent layer (vk_hw.h vk_layer; i1.w & 1 when bound): the G-buffer and depth of the nearest
// translucent surface in front of what the target holds (colour .a its opacity; depth 1 where there is none).
layout(binding = 25) uniform sampler2D layer_color;
layout(binding = 26) uniform sampler2D layer_normal;
layout(binding = 27) uniform sampler2D layer_albedo;
layout(binding = 28) uniform sampler2D layer_shade;
layout(binding = 29) uniform sampler2D layer_material;
layout(binding = 30) uniform sampler2D layer_depth;
layout(binding = 20) uniform sampler2D backdrop_tex;
layout(binding = 21) uniform usampler2D particle_keys; // the particles' key image (particles.glsl)
layout(binding = 22) uniform sampler2D particle_colours;
#include "particles.glsl"
#define MEDIUM(i) u.medium_[i]
layout(binding = 17) uniform sampler3D medium_tex; // the medium's texture (atmosphere.h pc_medium_texture)
#define MEDIUM_TEX medium_tex
#include "medium.glsl"
#define MENU_STUDIO(i) u.studio_[i]
#include "light_shape.glsl"
#include "menu_studio.glsl"
#define env_sun_dir u.env_[0]
#define env_sun_col u.env_[1]
#define env_zenith u.env_[2]
#define env_horizon u.env_[3]
#define env_ground u.env_[4]
#define env_sun_matrix u.env_sun_matrix_
#define env_sun_light u.env_sun_light_
#define env_sun_texel (1.0 / u.env_sun_tile.z)
// Every dynamic light (vk_present.c, any number: light_count), world space.
struct Light {
    vec4 pos; // xyz, radius
    vec4 col; // rgb * intensity, type (0 point, 1 spot, 2 rect)
    vec4 right, up; // rect half extents; right.w the light's own size (soft shadows)
    vec4 dir; // direction, cos(half cone)
    vec4 world; // shadow map lookups: position, radius
    ivec4 info; // x: -2 ray-traced visibility (gi alpha), >= 0 its shadow map, else unshadowed
    vec4 pattern_cdf[64]; // same std430 stride as light_list.h
    vec4 pattern_dir;
};
layout(std430, binding = 16) readonly buffer LightList { Light lights[]; };
#define WINDOW_LIGHT(i) lights[i]
#include "window_pattern.glsl"
layout(binding = 1) uniform sampler2D target;
layout(binding = 2) uniform sampler2D depth_tex;
layout(binding = 3) uniform sampler2D normal_tex;
layout(binding = 4) uniform sampler2D albedo_tex;
layout(binding = 5) uniform sampler2D shade_tex;
layout(binding = 6) uniform sampler2D gi_tex;
layout(binding = 7) uniform sampler2D gi_position;
layout(binding = 8) uniform sampler2D gi_normal;
layout(binding = 9) uniform sampler2D gi_extra;
layout(binding = 11) uniform sampler2D shadow_atlas; // vk_shadows.c: SLOTS rows of six 512 x 512 cube faces, the sun's tile
#define ENV_SUN_MAP(st) texture(shadow_atlas, (u.env_sun_tile.xy + clamp(st, vec2(0.5 / u.env_sun_tile.z), vec2(1.0 - 0.5 / u.env_sun_tile.z)) * u.env_sun_tile.z) / vec2(textureSize(shadow_atlas, 0))).r
#include "environment.glsl"
layout(binding = 18) uniform sampler2D fogvol_light; // rgb the fog volumes' light, a their transmittance
layout(binding = 19) uniform sampler2D fogvol_aux; // x the scene's view depth the march stopped at
layout(binding = 10) uniform sampler2D haze_volume; // GZ tiles of GX x GY: rgb in-scattered light, a transmittance
// Probe GI (gi_method probes; vk_probes.inc): the volume (binding 12) and its atlases.
#include "probe_volume.glsl"
#define PROBE_SAMPLING
layout(binding = 13) uniform sampler2D probe_irradiance;
layout(binding = 14) uniform sampler2D probe_depth;
layout(binding = 15) uniform sampler2D probe_data;
#include "probe_common.glsl"
#define rect u.rect
#define scale (u.i2.zw)
#define filtered u.i0.y
#define show_depth u.i0.z
#define post u.i0.w
#define view_mode u.i1.x
#define light_count u.i1.y
#define gi_on u.i1.z
#define gi_size u.i2.xy
#define view u.view_.xy
#define focus_sz u.f0.x
#define dof_radius u.f0.y
#define aperture u.f0.z
#define baked u.f0.w
// The game's baked light as the shadow of the light added to it. The PS1's vertex light is the
// artists' answer to how much light reaches a room surface: a floor slab under an open sky that
// they left dark is in shadow there, though nothing above it occludes the moon, the sky or the
// path tracer's rays. Below baked_shadow_level the sun and sky, the indirect light and the
// dynamic lights fade as (baked / level)^curve, each by its own strength (0: untouched); only
// textured room surfaces (G-buffer normal alpha 1), never characters, props or effects.
// Returns the factors for (sun and sky, indirect and glows, lights).
vec3 baked_shadow(vec3 vertex_light, float shade_a, float surface)
{
    if (surface < 0.9 || shade_a < 0.75 || u.baked_shadow_[0].x <= 0.0) return vec3(1.0);
    float b = max(vertex_light.r, max(vertex_light.g, vertex_light.b));
    float v = pow(clamp(b / u.baked_shadow_[0].x, 0.0, 1.0), max(u.baked_shadow_[0].y, 0.05));
    return mix(vec3(1.0), vec3(v), clamp(vec3(u.baked_shadow_[0].zw, u.baked_shadow_[1].x), 0.0, 1.0));
}
#define gi_strength u.f1.x
#define fog_density u.f1.y
#define normal_smoothing u.f1.w
#define tilt u.tilt_.xyz
#define shoulder u.look_.xy
#define tilt_feather u.look_.z
#define focus_far u.look_.w
#define fog u.fog_
#define fog_range u.fog_range_.xy
#define room_lo u.room_lo_.xyz
#define room_hi u.room_hi_.xyz
#define projection u.projection_.xyz
#define screen_offset u.screen_offset_.xy
#define camera_translation u.camera_translation_.xyz
mat3 inverse_rotation() { return mat3(u.inverse_rotation_[0].xyz, u.inverse_rotation_[1].xyz, u.inverse_rotation_[2].xyz); }
mat3 normal_to_world() { return mat3(u.normal_to_world_[0].xyz, u.normal_to_world_[1].xyz, u.normal_to_world_[2].xyz); }
int light_shadow(int i) { return lights[i].info.x; }
// Depth- and crease-aware average of nearby normals (screen space). The
// target's rows are VRAM rows in both APIs, so texel offsets match GL's.
vec3 smooth_normal(ivec2 q, vec3 n, float z) {
    if (normal_smoothing <= 0.0) return n;
    vec3 sum = n;
    vec2 r = normal_smoothing * vec2(scale);
    for (int k = 0; k < 12; k++) {
        float a = float(k) * 0.5236, f = (k & 1) != 0 ? 1.0 : 0.55;
        ivec2 o = q + ivec2(vec2(cos(a), sin(a)) * r * f);
        if (any(lessThan(o, ivec2(0))) || any(greaterThanEqual(o, textureSize(normal_tex, 0)))) continue; // (past the target: no surface)
        vec4 m = texelFetch(normal_tex, o, 0);
        if (m.a < 0.5) continue;
        vec3 mn = normalize(m.xyz * 2.0 - 1.0);
        float mz = texelFetch(depth_tex, o, 0).r * 65536.0;
        float w = step(0.64, dot(n, mn)) * exp(-abs(mz - z) / (0.03 * z + 1.0));
        sum += mn * w;
    }
    return normalize(sum);
}
ivec2 texel(vec2 uv_) {
    vec2 size = vec2(rect.zw * scale);
    ivec2 p = clamp(ivec2(floor(uv_ * size)), ivec2(0), ivec2(size) - 1);
    return ((rect.xy * scale + p) % (ivec2(1024, 512) * scale));
}
float depth_at(vec2 uv_) { return texelFetch(depth_tex, texel(uv_), 0).r; }
// What a target texel is lit as, by its depth: 0 drawn flat over the scene (UI: depth 0; shown as drawn, not graded),
// 1 a surface (lit and graded), 2 the backdrop (far).
int side_of(float d) { return d * 65536.0 < 0.5 ? 0 : d < 1.0 ? 1 : 2; }
// The target's value under this window pixel: `src` the colour, or the effects record (the same taps: the record and the colour
// describe the same footprint). The pixel is lit as its own depth texel says (main: ui, the surface or the backdrop), so a
// filter takes only the texels on that texel's side: a mix would be lit as the one while holding the other (an unfaded
// surface shown as UI along the HUD's edge through a fade; a line along the stage's far rim).
vec4 base_of(sampler2D src, vec2 uv_) {
    vec2 size = vec2(rect.zw * scale);
    ivec2 wrap = ivec2(1024, 512) * scale;
    int side = side_of(depth_at(uv_));
    vec4 sum = vec4(0.0);
    float kept = 0.0;
    if (filtered == 2) { // average every target texel under this window pixel
        vec2 per = size / view;
        ivec2 n = clamp(ivec2(ceil(per - 0.001)), ivec2(1), ivec2(8));
        vec2 origin = uv_ * size - per * 0.5;
        for (int j = 0; j < n.y; j++)
            for (int i = 0; i < n.x; i++) {
                ivec2 p = clamp(ivec2(origin + (vec2(i, j) + 0.5) * per / vec2(n)), ivec2(0), ivec2(size) - 1);
                ivec2 t = (rect.xy * scale + p) % wrap;
                if (side_of(texelFetch(depth_tex, t, 0).r) == side) sum += texelFetch(src, t, 0), kept += 1.0;
            }
    } else if (filtered == 1) { // bilinear inside the display area
        vec2 p = clamp(uv_ * size, vec2(0.5), size - 0.5) - 0.5;
        ivec2 p0 = ivec2(floor(p));
        vec2 f = p - vec2(p0);
        for (int j = 0; j < 2; j++)
            for (int i = 0; i < 2; i++) {
                ivec2 t = (rect.xy * scale + min(p0 + ivec2(i, j), ivec2(size) - 1)) % wrap;
                float w = (i == 0 ? 1.0 - f.x : f.x) * (j == 0 ? 1.0 - f.y : f.y);
                if (w > 0.0 && side_of(texelFetch(depth_tex, t, 0).r) == side) sum += texelFetch(src, t, 0) * w, kept += w;
            }
    }
    return kept > 0.0 ? sum / kept : texelFetch(src, texel(uv_), 0);
}
vec3 base(vec2 uv_) { return base_of(target, uv_).rgb; }
// A cube-map lookup in shadow slot `slot` (GL face selection and
// orientation, as the faces were rendered).
float stored(int slot, vec3 d) {
    vec3 a = abs(d); float face, sc, tc, ma;
    if (a.x >= a.y && a.x >= a.z) { ma = a.x; face = d.x > 0.0 ? 0.0 : 1.0; sc = d.x > 0.0 ? -d.z : d.z; tc = -d.y; }
    else if (a.y >= a.z) { ma = a.y; face = d.y > 0.0 ? 2.0 : 3.0; sc = d.x; tc = d.y > 0.0 ? d.z : -d.z; }
    else { ma = a.z; face = d.z > 0.0 ? 4.0 : 5.0; sc = d.z > 0.0 ? d.x : -d.x; tc = -d.y; }
    vec2 st = 0.5 * (vec2(sc, tc) / ma + 1.0);
    vec2 px = clamp(st * 512.0, vec2(0.5), vec2(511.5)) + vec2(face, float(slot)) * 512.0;
    return texture(shadow_atlas, px / vec2(textureSize(shadow_atlas, 0))).r;
}
// Interleaved gradient noise: a per-pixel rotation for the sample patterns.
float ign(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }
// Shadow-map visibility (gl_present.c the same). Filter 0: one tap; 1 (PCF):
// 8 taps on a small cone around the light direction; 2 (PCSS): a blocker
// search over the light's size, then a cone as wide as the penumbra the
// blockers' distance gives (sharp at contact, softer further away). `slope`:
// tan of the angle between the surface normal and the light (biases).
float map_visibility(int slot, vec3 world, vec4 light, float size, float slope) {
    vec3 d = world - light.xyz;
    float dw = max(length(d), 1e-3), dist = dw / light.w;
    vec3 axis = d / dw;
    vec3 t = normalize(cross(abs(axis.y) < 0.9 ? vec3(0, 1, 0) : vec3(1, 0, 0), axis));
    vec3 b = cross(axis, t);
    int filter_ = u.quality1.x;
    if (filter_ == 0)
        return dist - 0.004 <= stored(slot, axis) ? 1.0 : 0.0;
    float lit = 0.0;
    if (filter_ == 1) {
        for (int k = 0; k < 8; k++) {
            float a = float(k) * 0.785398 + 0.39;
            vec3 dir = axis + (t * cos(a) + b * sin(a)) * u.f1.z * (0.5 + 0.5 * float(k & 1));
            lit += dist - 0.004 <= stored(slot, dir) ? 1.0 : 0.0;
        }
        return lit / 8.0;
    }
    float rot = ign(gl_FragCoord.xy) * 6.2831853;
    float search = clamp(2.0 * size / dw, 0.01, 0.15);
    float blockers = 0.0, sum = 0.0, search_bias = 0.004 + dist * search * slope * 0.5;
    for (int k = 0; k < 8; k++) {
        float r = sqrt((float(k) + 0.5) / 8.0), a = float(k) * 2.39996323 + rot;
        float s = stored(slot, axis + (t * cos(a) + b * sin(a)) * r * search);
        if (s < dist - search_bias) { blockers += 1.0; sum += s; }
    }
    if (blockers == 0.0)
        return 1.0;
    float blocker = sum / blockers;
    float width = clamp(2.0 * size * (dist - blocker) / (max(blocker, 1e-3) * dist * light.w), 0.25 * u.f1.z, 0.15);
    float bias = 0.004 + dist * width * slope * 0.5;
    for (int k = 0; k < 16; k++) {
        float r = sqrt((float(k) + 0.5) / 16.0), a = float(k) * 2.39996323 + rot;
        lit += dist - bias <= stored(slot, axis + (t * cos(a) + b * sin(a)) * r * width) ? 1.0 : 0.0;
    }
    return lit / 16.0;
}
// Screen-space ambient occlusion from the depth buffer: points in the
// hemisphere around the surface, projected through the GTE camera; one that
// lies behind the depth there (within the radius) is occluded.
float screen_ao(vec3 world, vec3 wn) {
    float radius = u.quality0.z, strength = u.quality0.w;
    mat3 to_view = transpose(normal_to_world()); // R: world -> view (with camera_translation)
    vec3 t = normalize(cross(abs(wn.y) < 0.9 ? vec3(0, 1, 0) : vec3(1, 0, 0), wn)), b = cross(wn, t);
    float rot = ign(gl_FragCoord.xy) * 6.2831853, occlusion = 0.0;
    const int N = 12;
    for (int k = 0; k < N; k++) {
        float f = (float(k) + 0.5) / float(N), a = float(k) * 2.39996323 + rot;
        float r = sqrt(f);
        vec3 dir = (t * cos(a) + b * sin(a)) * r * 0.9 + wn * (sqrt(1.0 - f * 0.81) + 0.1);
        vec3 v = to_view * (world + dir * radius * mix(0.2, 1.0, f)) + camera_translation;
        if (v.z < 1.0) continue;
        vec2 s = v.xy * projection.xy / v.z + screen_offset;
        if (any(lessThan(s, vec2(0.0))) || any(greaterThanEqual(s, vec2(rect.zw)))) continue;
        ivec2 q = ivec2((s + vec2(rect.xy)) * vec2(scale));
        q = (q % (ivec2(1024, 512) * scale));
        float sz = texelFetch(depth_tex, q, 0).r * 65536.0;
        if (sz < 0.5) continue; // UI
        float behind = v.z - sz;
        if (behind > 1.0) occlusion += 1.0 - smoothstep(radius, radius * 2.0, behind);
    }
    return 1.0 - strength * occlusion / float(N);
}
// Unshadowed haze between the eye and `world` (haze Low; High traces it):
// the room's medium (medium.glsl) at 8 jittered steps of the part of the
// ray it can be in, every light's in-scattering (unshadowed) and the sun's
// (through its shadow map where it has one), the traced haze's phase
// function and units, Beer-Lambert between the steps.
vec3 low_haze(vec3 c, vec3 world) {
    float g = medium_g();
    vec3 eye = inverse_rotation() * -camera_translation;
    vec3 v = world - eye; float length_ = length(v); vec3 dir = v / max(length_, 1e-3);
    vec2 span = medium_span(eye, dir, length_);
    if (!(span.y > span.x)) return c;
    const int STEPS = 8;
    float step_ = (span.y - span.x) / float(STEPS), jitter = ign(gl_FragCoord.xy + 17.0);
    vec3 sum = vec3(0.0);
    float transmittance = 1.0;
    for (int k = 0; k < STEPS; k++) {
        vec3 x = eye + dir * (span.x + (float(k) + jitter) * step_);
        vec3 scatter, emit;
        float extinction = medium_at(x, scatter, emit);
        if (extinction <= 0.0) continue;
        vec3 here = vec3(0.0);
        for (int i = 0; i < light_count; i++) {
            vec3 centre = window_aperture(i) ? window_centre(i, x) : lights[i].pos.xyz;
            vec3 to = centre - x; float dl = length(to); vec3 l = to / max(dl, 1e-3);
            float f = clamp(dl / lights[i].pos.w, 0.0, 1.0);
            float a = (1.0 - f * f) * (1.0 - f * f);
            a *= light_shape(lights[i].col.w, lights[i].pos.xyz, lights[i].dir, lights[i].right, lights[i].up, x, l);
            if (window_aperture(i)) a *= window_transmission(i, x);
            here += lights[i].col.rgb * a * medium_phase(dot(dir, l), g);
        }
        if (env_sun_on())
            here += env_sun_col.rgb * medium_phase(dot(dir, env_sun_dir.xyz), g)
                  * (u.env_mode.x == 0 ? medium_sun_visibility(env_sun_map_point(x, fract(jitter + float(k) * 0.618034))) : 1.0);
        float a = medium_step(extinction, step_, transmittance);
        sum += transmittance * (scatter * here + emit) * ((1.0 - a) / extinction);
        transmittance *= a;
    }
    return c * transmittance + medium_limit_light(sum);
}
vec3 world_at(ivec2 q, float z) {
    vec2 s = (vec2(q) + 0.5) / vec2(scale) - vec2(rect.xy) - screen_offset;
    return inverse_rotation() * (vec3(s.x * z / projection.x, s.y * z / projection.y, z) - camera_translation);
}
// The battle range disk (range_disk.c): the circle's flat sheet at the plane's height, added to what is behind it and clipped by the scene's own
// depth. Per pixel the first thing its ray meets, the plane or the surface: where the plane comes first (it is in front of the surface) that point
// is the sheet's, else the surface's (the floor a little above the plane: it takes the disk too, up to `above`, fading out over `soft`, and only
// where it faces up: a wall or a character's side is not painted). The point inside the circle's ellipse in x and z is painted; the rim is
// coverage over `rim` game pixels, from the neighbours' own points, so it is as smooth as the picture is fine.
// The strength is the game's own ramp: green, 0 at the picture's top to 112 / 255 at its bottom (the rows of its lines).
// Returns f (world units out of the rim, negative inside), gap (the surface below the plane: positive), and whether the plane is in front.
void range_disk_at(ivec2 q, out float f, out float gap, out bool sheet) {
    ivec2 c = clamp(q, ivec2(0), textureSize(depth_tex, 0) - 1);
    float zs = max(texelFetch(depth_tex, c, 0).r * 65536.0, 1.0);
    vec2 s = (vec2(c) + 0.5) / vec2(scale) - vec2(rect.xy) - screen_offset;
    mat3 rot = inverse_rotation();
    vec3 eye = rot * -camera_translation;
    vec3 dir = rot * vec3(s.x / projection.x, s.y / projection.y, 1.0);
    vec3 surface = eye + dir * zs;
    float zp = abs(dir.y) > 1e-5 ? (u.disk_[0].y - eye.y) / dir.y : -1.0;
    sheet = zp > 0.0 && zp <= zs;
    vec3 w = sheet ? eye + dir * zp : surface;
    gap = surface.y - u.disk_[0].y;
    vec2 r = w.xz - u.disk_[0].xz;
    vec2 e = vec2(u.disk_[1].x * r.x + u.disk_[1].y * r.y, u.disk_[1].z * r.x + u.disk_[1].w * r.y);
    f = (length(e) - 1.0) * u.disk_[2].w;
}
vec3 range_disk_add(ivec2 q, float d, vec4 n, bool void_px) {
    // (the void around the room, nothing drawn or the black shells: no floor there for it to lie over)
    if (u.disk_[0].w < 0.5 || d <= 0.0 || d >= 1.0 || view_mode != 0 || void_px) return vec3(0.0);
    float z = d * 65536.0;
    if (z < 0.5) return vec3(0.0);
    float f, gap, fx, fy, unused;
    bool sheet, other;
    range_disk_at(q, f, gap, sheet);
    // The rim: this pixel's change of f across the picture, from its neighbours (clamped: a silhouette's neighbour is another surface).
    float per = z / projection.y / float(scale.y); // world units across one texel, face on
    range_disk_at(q + ivec2(1, 0), fx, unused, other);
    range_disk_at(q + ivec2(0, 1), fy, unused, other);
    float g = clamp(max(abs(fx - f), abs(fy - f)), per * 0.5, per * 6.0);
    float rim = max(u.disk_[3].z, 0.05) * float(scale.y);
    float inside = clamp(0.5 - f / (g * rim), 0.0, 1.0);
    if (inside <= 0.0) return vec3(0.0);
    // A surface higher than the plane is cut, fading in from `above` over it over `soft`; one that takes the disk itself must face up.
    float soft = max(u.disk_[4].z, 1.0);
    float band = smoothstep(-u.disk_[4].x, -u.disk_[4].x + soft, gap);
    // (the plane over a drop deeper than `below`, a pit or the black shell under the room: no floor there for the sheet to lie over)
    band *= 1.0 - smoothstep(u.disk_[4].y, u.disk_[4].y + soft, gap);
    float facing = 1.0;
    if (!sheet) {
        if (n.a < 0.5) return vec3(0.0);
        vec3 wn = normalize(normal_to_world() * normalize(n.xyz * 2.0 - 1.0));
        facing = smoothstep(u.disk_[4].w, u.disk_[4].w + 0.3, -wn.y);
    }
    float row = clamp(((float(q.y) + 0.5) / float(scale.y) - float(rect.y)) / float(rect.w), 0.0, 1.0);
    float strength = mix(u.disk_[3].x, u.disk_[3].y, row);
    return u.disk_[2].rgb * (strength * inside * band * facing);
}
// The GI result at this pixel: its 2 x 2 GI pixels weighted bilinearly and by
// how well their surface matches this one (joint bilateral); when none
// matches (silhouettes, thin geometry), the best-matching of the 3 x 3 around.
// The translucent layer's surface (search 3) was not traced (the GI follows the
// target's depth, the surface behind it): its own surface's GI pixels nearby,
// the best-matching of the 7 x 7 around, and none (nothing traced: no indirect
// light, nothing shadowed) where none of them is its surface.
float gi_match(ivec2 h, vec3 world, vec3 wn) {
    vec4 gp = texelFetch(gi_position, h, 0);
    if (gp.w < 0.5) return 0.0;
    vec3 gn = texelFetch(gi_normal, h, 0).xyz;
    return exp(-abs(dot(gp.xyz - world, wn)) / 4.0) * pow(max(dot(gn, wn), 0.0), 8.0);
}
vec4 gi_at(vec2 display, vec3 world, vec3 wn, out vec4 extra_out, int search) {
    vec2 sp = display / vec2(rect.zw) * vec2(gi_size) - 0.5;
    ivec2 b = ivec2(floor(sp)); vec2 f = sp - vec2(b);
    vec4 sum = vec4(0.0), extra = vec4(0.0); float weight = 0.0;
    for (int y = 0; y <= 1; y++)
        for (int x = 0; x <= 1; x++) {
            ivec2 h = clamp(b + ivec2(x, y), ivec2(0), gi_size - 1);
            float w = ((x == 1 ? f.x : 1.0 - f.x) * (y == 1 ? f.y : 1.0 - f.y) + 1e-3) * gi_match(h, world, wn);
            sum += texelFetch(gi_tex, h, 0) * w; extra += texelFetch(gi_extra, h, 0) * w; weight += w;
        }
    if (weight < 1e-4) {
        ivec2 c = clamp(ivec2(floor(sp + 0.5)), ivec2(0), gi_size - 1), best = c;
        float best_w = -1.0;
        for (int y = -search; y <= search; y++)
            for (int x = -search; x <= search; x++) {
                ivec2 h = clamp(c + ivec2(x, y), ivec2(0), gi_size - 1);
                float w = gi_match(h, world, wn) - 1e-3 * float(abs(x) + abs(y));
                if (w > best_w) { best_w = w; best = h; }
            }
        if (texelFetch(gi_position, best, 0).w > 0.5 && (search <= 1 || best_w > 1e-3)) {
            sum = texelFetch(gi_tex, best, 0); extra = texelFetch(gi_extra, best, 0); weight = 1.0;
        }
    }
    // extra: r baked-light visibility, gba light from the glows.
    extra_out = weight > 1e-5 ? extra / weight : vec4(1.0, 0.0, 0.0, 0.0);
    return weight > 1e-5 ? sum / weight : vec4(0.0, 0.0, 0.0, 1.0);
}
// ---- the relief under the baked and indirect light (pc/docs/Materials.md "Height and normals") ----
// That light is irradiance without a direction. Over a relief whose tilt is t (the unnormalised bent
// normal's part along the surface: the height's slope), light arriving from direction l delivers
// dot(n + t, l) per unit of flat area (each facet's cosine times its area), i.e. its flat value times
// 1 + dot(t, tau), tau the light's tilt from the normal along the surface (tan of its angle): a flat
// surface keeps exactly its light, and over slopes that cancel the mean is unchanged. A share k of the
// light from that direction (the rest from all around) gives 1 + k dot(t, tau).
// Where nothing says where the light comes from: an irradiance field rises toward its light along a
// surface (a point light h above it, x along: grad E / E = 3x / (h^2 + x^2) where the tilt is x / h),
// so tau = reach x grad E / E, reach about the light's height over the surface; plus a share of light
// from above (the world's up along the surface: what we read bumps by when nothing else tells).
// The room's key light (pc/docs/Materials.md "The key light"): its direction toward the light, in the world
// (y down; the sun's convention: azimuth 0 from +z, 90 from +x), turned with the view's when relative.
bool key_on() { return dot(u.key_[1].rgb, vec3(1.0)) > 0.0; }
vec3 key_direction() {
    float az = u.key_[0].x;
    if (u.key_[0].z > 0.5) {
        vec3 fwd = inverse_rotation() * vec3(0.0, 0.0, 1.0); // the view's heading: the light comes from behind it
        az += atan(-fwd.x, -fwd.z);
    }
    float e = u.key_[0].y;
    return vec3(cos(e) * sin(az), -sin(e), cos(e) * cos(az));
}
float relief_luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
// The gradient along the surface of a scalar from its values at two screen-axis neighbours' offsets
// a and b (world vectors along the surface, 0 when that axis has no neighbour) and their changes.
vec3 relief_solve(vec3 a, vec3 b, float da, float db, vec3 n) {
    vec3 ab = cross(a, b);
    float det = dot(ab, n), la = dot(a, a), lb = dot(b, b);
    if (abs(det) > 0.05 * sqrt(la * lb) && la > 0.0 && lb > 0.0)
        return (da * cross(b, n) + db * cross(n, a)) / det;
    return (la > 0.0 ? a * da / la : vec3(0.0)) + (lb > 0.0 ? b * db / lb : vec3(0.0));
}
// The relative gradients (grad E / E, world, along the surface) of the baked light (x the vertex
// light's luminance) and, with `want_gi`, of the GI result's indirect light around pixel q: central
// differences over a footprint of reach / 8 (8..64 units) between neighbours on the same surface
// (one-sided at an edge, none across a crease or a depth step).
void relief_gradients(ivec2 q, vec3 world, vec3 wn, float z, float e_baked, float e_gi, bool want_gi,
                      out vec3 g_baked, out vec3 g_gi) {
    float radius = clamp(u.material3_.z * 0.125, 8.0, 64.0);
    ivec2 r = ivec2(clamp(radius * projection.x / max(z, 1.0) * vec2(scale), vec2(1.0), 32.0 * vec2(scale)));
    vec3 axis_w[2] = vec3[2](vec3(0.0), vec3(0.0));
    float axis_b[2] = float[2](0.0, 0.0), axis_g[2] = float[2](0.0, 0.0);
    mat3 to_world = normal_to_world();
    for (int a = 0; a < 2; a++) {
        vec3 wp[2]; float eb[2], eg[2]; bool ok[2];
        for (int sgn = 0; sgn < 2; sgn++) {
            ivec2 o = q + (a == 0 ? ivec2(r.x, 0) : ivec2(0, r.y)) * (sgn == 0 ? 1 : -1);
            ok[sgn] = false; wp[sgn] = world; eb[sgn] = e_baked; eg[sgn] = e_gi;
            vec2 disp = (vec2(o) + 0.5) / vec2(scale) - vec2(rect.xy);
            if (any(lessThan(disp, vec2(0.0))) || any(greaterThanEqual(disp, vec2(rect.zw)))) continue;
            o = (o % (ivec2(1024, 512) * scale));
            vec4 nn = texelFetch(normal_tex, o, 0);
            vec4 sh = texelFetch(shade_tex, o, 0);
            float zo = texelFetch(depth_tex, o, 0).r * 65536.0;
            if (nn.a < 0.5 || sh.a < 0.75 || zo < 0.5) continue;
            vec3 wno = normalize(to_world * normalize(nn.xyz * 2.0 - 1.0));
            vec3 w = world_at(o, zo), dw = w - world;
            if (dot(wno, wn) < 0.9 || abs(dot(dw, wn)) > 0.1 * length(dw) + 1.0) continue;
            ok[sgn] = true; wp[sgn] = w;
            eb[sgn] = relief_luma(sh.rgb * (255.0 / 128.0));
            if (want_gi) { vec4 ex; eg[sgn] = relief_luma(gi_at(disp, w, wno, ex, 1).rgb); }
        }
        if (ok[0] && ok[1]) { axis_w[a] = wp[0] - wp[1]; axis_b[a] = eb[0] - eb[1]; axis_g[a] = eg[0] - eg[1]; }
        else if (ok[0]) { axis_w[a] = wp[0] - world; axis_b[a] = eb[0] - e_baked; axis_g[a] = eg[0] - e_gi; }
        else if (ok[1]) { axis_w[a] = world - wp[1]; axis_b[a] = e_baked - eb[1]; axis_g[a] = e_gi - eg[1]; }
    }
    g_baked = relief_solve(axis_w[0], axis_w[1], axis_b[0], axis_b[1], wn) / max(e_baked, 0.02);
    g_gi = want_gi ? relief_solve(axis_w[0], axis_w[1], axis_g[0], axis_g[1], wn) / max(e_gi, 0.005) : vec3(0.0);
}
// A light's tilt along the surface from its relative gradient (reach) and the light from above.
vec3 relief_tilt(vec3 g, vec3 wn) {
    vec3 up = vec3(0.0, -1.0, 0.0);
    vec3 tau = g * u.material3_.z + (up - wn * dot(up, wn)) * u.material3_.w;
    tau -= wn * dot(tau, wn);
    float l = length(tau);
    return l > 2.0 ? tau * (2.0 / l) : tau; // at most about 63 degrees from the normal
}
// The probe field's response to the relief (DDGI: irradiance by the normal, so it has the direction
// itself): (E(n + t) - E(n - t)) / 2 at the unnormalised bent normals, over E(n): for irradiance linear in
// the normal (the field's first order) exactly the flux change dot(t, grad), mean zero over the slopes.
// The weights (trilinear, wrapped cosine, visibility) are the geometry normal's for all three.
float probe_relief(vec3 p, vec3 n, vec3 eye_dir, vec3 t) {
    vec3 biased = p + n * pv_bias.x - eye_dir * pv_bias.y;
    vec3 cell = clamp((biased - pv_origin.xyz) / pv_spacing.xyz, vec3(0.0), vec3(pv_counts.xyz - 1));
    ivec3 base = min(ivec3(cell), pv_counts.xyz - 2);
    vec3 alpha = cell - vec3(base);
    vec2 irradiance_texel = 1.0 / vec2(textureSize(probe_irradiance, 0));
    vec2 depth_texel = 1.0 / vec2(textureSize(probe_depth, 0));
    vec2 uv0 = (probe_oct_encode(n) * 0.5 + 0.5) * float(PROBE_IRRADIANCE) + 1.0;
    vec2 uvp = (probe_oct_encode(normalize(n + t)) * 0.5 + 0.5) * float(PROBE_IRRADIANCE) + 1.0;
    vec2 uvm = (probe_oct_encode(normalize(n - t)) * 0.5 + 0.5) * float(PROBE_IRRADIANCE) + 1.0;
    int base_index = probe_index(base);
    float depth_scale = 1.0 / pv_spacing.w;
    float e0 = 0.0, de = 0.0;
    for (int i = 0; i < 8; i++) {
        ivec3 offset = ivec3(i, i >> 1, i >> 2) & 1;
        int index = base_index + offset.x + pv_counts.x * (offset.y + pv_counts.y * offset.z);
        ivec2 tile = ivec2(index % pv_counts.w, index / pv_counts.w);
        vec4 data = texelFetch(probe_data, tile, 0);
        if (data.w <= 0.0) continue;
        vec3 from_probe = biased - (pv_origin.xyz + vec3(base + offset) * pv_spacing.xyz + data.xyz);
        float distance = length(from_probe);
        vec3 direction = from_probe / max(distance, 1e-4);
        float wrap = (0.5 - 0.5 * dot(direction, n));
        float weight = wrap * wrap + 0.2;
        vec2 depth_uv = (vec2(tile * (PROBE_DEPTH + 2)) + 1.0 + (probe_oct_encode(direction) * 0.5 + 0.5) * float(PROBE_DEPTH)) * depth_texel;
        vec2 moments = textureLod(probe_depth, depth_uv, 0.0).rg;
        distance *= depth_scale;
        if (distance > moments.x) {
            float variance = abs(moments.y - moments.x * moments.x);
            float d = distance - moments.x;
            float chebyshev = variance / (variance + d * d);
            weight *= max(chebyshev * chebyshev * chebyshev, 0.05);
        }
        weight = max(weight, 1e-6);
        const float crush = 0.2;
        if (weight < crush) weight *= weight * weight / (crush * crush);
        vec3 trilinear = mix(1.0 - alpha, alpha, vec3(offset));
        weight *= trilinear.x * trilinear.y * trilinear.z * data.w;
        vec2 corner = vec2(tile * (PROBE_IRRADIANCE + 2));
        e0 += relief_luma(textureLod(probe_irradiance, (corner + uv0) * irradiance_texel, 0.0).rgb) * weight;
        de += (relief_luma(textureLod(probe_irradiance, (corner + uvp) * irradiance_texel, 0.0).rgb)
             - relief_luma(textureLod(probe_irradiance, (corner + uvm) * irradiance_texel, 0.0).rgb)) * weight;
    }
    return e0 > 1e-5 ? 0.5 * de * sqrt(1.0 + dot(t, t)) / e0 : 0.0;
}
// ---- material response (pc/docs/Materials.md "Shading") ----
// GGX (Trowbridge-Reitz) with the height-correlated Smith visibility, in the
// lights' own units: the diffuse term is albedo x light x cosine (no 1 / pi),
// so the specular lobe carries pi to match. `alpha` is roughness squared.
float ggx_d(float nh, float alpha) {
    float a2 = alpha * alpha, d = nh * nh * (a2 - 1.0) + 1.0;
    return a2 / max(3.14159265 * d * d, 1e-7);
}
float smith_vis(float nl, float nv, float alpha) {
    float a2 = alpha * alpha;
    float gv = nl * sqrt(nv * nv * (1.0 - a2) + a2), gl = nv * sqrt(nl * nl * (1.0 - a2) + a2);
    return 0.5 / max(gv + gl, 1e-5);
}
vec3 schlick(vec3 f0, float f90, float c) { float k = pow(1.0 - c, 5.0); return f0 + (vec3(f90) - f0) * k; }
// The specular reflectance of a light from direction l (without its cosine,
// which the caller's attenuation already lacks): pi D V F. `widen`: the
// light's angular size as a roughness floor (sphere lights, Karis 2013),
// with the lobe renormalised so a larger source is not brighter.
vec3 spec_brdf(vec3 n, vec3 v, vec3 l, float alpha, vec3 f0, float f90, float widen) {
    vec3 h = normalize(l + v);
    float nl = max(dot(n, l), 0.0), nv = max(dot(n, v), 1e-4), nh = max(dot(n, h), 0.0), vh = max(dot(v, h), 0.0);
    if (nl <= 0.0) return vec3(0.0);
    float a = clamp(alpha + widen, alpha, 1.0), norm = (alpha / a) * (alpha / a);
    return 3.14159265 * ggx_d(nh, a) * norm * smith_vis(nl, nv, a) * schlick(f0, f90, vh) * nl;
}
// Split-sum environment term (Karis' analytic fit): scale and bias of F0.
vec2 env_brdf(float roughness, float nv) {
    vec4 r = roughness * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);
    float a004 = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
    return vec2(-1.04, 1.04) * a004 + r.zw;
}
// A rect light's point nearest the reflection ray (its specular centre).
vec3 rect_spec_point(int i, vec3 p, vec3 r) {
    vec3 c = lights[i].pos.xyz, rr = lights[i].right.xyz, ru = lights[i].up.xyz;
    vec3 pn = cross(rr, ru);
    float dn = dot(r, pn);
    vec3 hit = abs(dn) > 1e-6 ? p + r * max(dot(c - p, pn) / dn, 0.0) : c;
    vec3 rel = hit - c;
    return c + rr * clamp(dot(rel, rr) / dot(rr, rr), -1.0, 1.0) + ru * clamp(dot(rel, ru) / dot(ru, ru), -1.0, 1.0);
}
// Haze between the eye and view depth z at display position `display`
// (froxel volume: bilinear in the tile, linear between slices).
vec4 haze_at(vec2 display, float z) {
    vec2 tile = vec2(u.haze_grid.xy);
    vec2 xy = clamp(display / vec2(rect.zw) * tile, vec2(0.5), tile - 0.5);
    float k = clamp(log(max(z, 1.0) / u.haze_range.x) / u.haze_range.y * float(u.haze_grid.z) - 1.0, 0.0, float(u.haze_grid.z - 1));
    float k0 = floor(k), f = k - k0, k1 = min(k0 + 1.0, float(u.haze_grid.z - 1));
    vec2 size = vec2(textureSize(haze_volume, 0));
    vec4 a = texture(haze_volume, (xy + vec2(k0 * tile.x, 0.0)) / size);
    vec4 b = texture(haze_volume, (xy + vec2(k1 * tile.x, 0.0)) / size);
    return mix(a, b, f);
}
vec3 hazed(vec3 c, ivec2 q, float d) {
    vec4 h = haze_at((vec2(q) + 0.5) / vec2(scale) - vec2(rect.xy), d * 65536.0);
    return any(isnan(h)) ? c : c * clamp(h.a, 0.0, 1.0) + max(h.rgb, vec3(0.0));
}
// A void pixel's haze (medium.glsl medium_void_pixel): the traced haze's froxels, else haze Low, only
// over the share `reach` of its ray (medium_void_reach) that crosses the room's interior.
vec3 void_haze(vec3 c, ivec2 q, float d, float reach) {
    if (reach <= 0.0) return c;
    if (u.haze_grid.w != 0) return hazed(c, q, d * reach);
    if (u.quality0.x > 0.0) return low_haze(c, mix(inverse_rotation() * -camera_translation, world_at(q, d * 65536.0), reach));
    return c;
}
// The fog volumes between the eye and view depth z at display position
// `display`: their march image (a lower resolution) upsampled with a joint
// bilateral filter (the 2 x 2 march pixels around, weighted bilinearly and
// by how close the depth they marched to is to this pixel's; with none
// close, the closest one), so fog never bleeds across an edge.
vec4 fogvol_at(vec2 display, float z) {
    vec2 sp = display * u.fogvol_scale.xy - 0.5;
    ivec2 b = ivec2(floor(sp)), size = u.fogvol.xy;
    vec2 f = sp - vec2(b);
    vec4 sum = vec4(0.0), best = vec4(0.0, 0.0, 0.0, 1.0);
    float weight = 0.0, best_dz = 1e30;
    for (int y = 0; y <= 1; y++)
        for (int x = 0; x <= 1; x++) {
            ivec2 h = clamp(b + ivec2(x, y), ivec2(0), size - 1);
            float zh = texelFetch(fogvol_aux, h, 0).x, dz = abs(zh - z);
            vec4 c = texelFetch(fogvol_light, h, 0);
            float w = (x == 1 ? f.x : 1.0 - f.x) * (y == 1 ? f.y : 1.0 - f.y) + 1e-3;
            w *= exp(-dz / (0.03 * min(z, zh) + 4.0));
            sum += c * w; weight += w;
            if (dz < best_dz) { best_dz = dz; best = c; }
        }
    vec4 r = weight > 1e-4 ? sum / weight : best;
    return any(isnan(r)) ? vec4(0.0, 0.0, 0.0, 1.0) : r;
}
vec3 fogvol_apply(vec3 c, ivec2 q, float d) {
    bool far = d >= 1.0 || d * 65536.0 < 0.5;
    vec4 f = fogvol_at((vec2(q) + 0.5) / vec2(scale) - vec2(rect.xy), far ? 1e6 : d * 65536.0);
    return c * clamp(f.a, 0.0, 1.0) + max(f.rgb, vec3(0.0));
}
// A surface's picture at window position uv (target texel q): the surface the target's G-buffer holds, or the
// translucent layer's in front of it (vk_hw.h vk_layer: its own G-buffer and depth, read the same way): its light at
// its own position, then the battle disk, the particles in front of it, the fog volumes and the haze along its own
// ray. Its neighbours (normal smoothing, AO, the relief's light gradients, the GI's bilateral match) are the target's.
// early: a debug view's colour, returned as it is; over: the colour may stay above 1.
struct Surface {
    vec3 c; // the target's colour (the PS1's own light)
    vec4 n, albedo, shade, material; // the G-buffer
    float d; // depth (SZ / 65536)
    bool layer; // the translucent layer's (not what the GI traced)
};
// A character's rim light (actor_rim.h). The game drew a lit character's body a second time, moved a few world units
// (the slot's offset), behind it and flat in a colour (texel x colour / 128): a sliver of the copy showed past the
// outline on the offset's side, at least a pixel of the PS1's 320x240 wide. Here a pixel of that body (its slot's tag
// in the albedo's alpha, native_frag.glsl) takes the copy's colour where the copy, moved from this point, would have
// shown: where the picture at the moved point holds neither this body nor anything nearer than the copy. That is the
// copy's band, inside the outline instead of past it: the offset as the camera sees it, times `width` (an offset under
// a game pixel: a pixel's band at that share, as the PS1's whole-pixel sliver shows along that share of the outline);
// its inner edge fades over `softness` of it (samples along the offset). Something drawn over the body (a menu's lines) hides what is under it: a point with this body past it (one
// band further) counts as the body (and so does a gap in the body narrower than the band). Returns the colour (rgb) and its share (a; 0 none).
bool rim_body(ivec2 q2, int tag) {
    float d2 = texelFetch(depth_tex, q2, 0).r;
    return d2 * 65536.0 >= 0.5 && d2 < 1.0 && int(round(texelFetch(albedo_tex, q2, 0).a * 255.0)) == tag;
}
vec4 actor_rim(Surface s, ivec2 q) {
    if (s.layer || u.rim_[16].x <= 0.0 || projection.x <= 0.0 || projection.y <= 0.0) return vec4(0.0);
    int tag = int(round(s.albedo.a * 255.0));
    if (tag < 1 || tag > 8) return vec4(0.0);
    vec4 slot = u.rim_[tag * 2 - 2];
    vec3 o = u.rim_[tag * 2 - 1].xyz;
    float z = s.d * 65536.0;
    if (slot.w <= 0.0 || s.d >= 1.0 || z < 0.5 || z + o.z < 1.0) return vec4(0.0);
    vec2 sp = (vec2(q) + 0.5) / vec2(scale) - vec2(rect.xy) - screen_offset;
    vec3 p = vec3(sp.x * z / projection.x, sp.y * z / projection.y, z);
    vec2 step_ = projection.xy * (p.xy + o.xy) / (z + o.z) - sp; // the copy's shift on screen (game pixels)
    float len = length(step_);
    if (len < 1e-4) return vec4(0.0);
    // Rasterised, a sliver is whole game pixels: an offset under a pixel shows a one-pixel sliver along that share of
    // the outline (where the shifted corners round across a pixel), so a pixel's band at that share.
    float coverage = min(len, 1.0);
    step_ *= max(len, 1.0) * u.rim_[16].z / len;
    float soft = clamp(u.rim_[16].y, 0.0, 1.0), lit = 0.0, copy_z = z + o.z;
    vec2 lo = vec2(rect.xy * scale), hi = vec2((rect.xy + rect.zw) * scale);
    const int samples = 6;
    for (int k = 0; k < samples; k++) {
        float t = 1.0 - soft * (float(k) + 0.5) / float(samples);
        vec2 at = (sp + step_ * t + screen_offset + vec2(rect.xy)) * vec2(scale);
        if (any(lessThan(at, lo)) || any(greaterThanEqual(at, hi))) { lit += 1.0; continue; } // past the picture's edge
        ivec2 q2 = ivec2(floor(at));
        if (rim_body(q2, tag)) continue;
        // something drawn over the body (a menu's lines, 2D or not): the body goes on past it
        vec2 past = (sp + step_ * (t + 1.0) + screen_offset + vec2(rect.xy)) * vec2(scale);
        if (all(greaterThanEqual(past, lo)) && all(lessThan(past, hi)) && rim_body(ivec2(floor(past)), tag)) continue;
        float d2 = texelFetch(depth_tex, q2, 0).r * 65536.0;
        if (d2 < 0.5 || d2 >= 65535.5 || d2 >= copy_z - 0.5) lit += 1.0; // 2D under it, nothing, or farther than the copy
    }
    float share = coverage * lit / float(samples);
    return share > 0.0 ? vec4(s.albedo.rgb * slot.rgb * u.rim_[16].x, share) : vec4(0.0);
}
// Light added over a surface (a glow, a spell, the save circle) burns to white: the grade pass bends the brightest channel
// and keeps the colour's ratios, so that a sunlit wall stays its colour (post_grade.glsl pg_tonemap), and a bright blue
// glow would stay blue at any strength. So the glow's share of the pixel's light (`scene`: what lies under it) comes in
// with the ratios the curve gives bent channel by channel, at the same brightest channel, which the grade pass then keeps.
vec3 glow_bent(vec3 lin, float mode)
{
    if (mode < 0.5 || (mode > 3.5 && mode < 4.5)) return lin; // None, and Reinhard (on luminance): no channel bent alone
    float m = max(lin.r, max(lin.g, lin.b));
    vec3 bent = pg_curve(lin * u.glow_[0].x, mode, u.glow_[1].x);
    float top = max(bent.r, max(bent.g, bent.b));
    return top > 1e-5 ? bent * (m / top) : lin;
}
vec3 glow_burn(vec3 c, vec3 scene)
{
    vec3 lin = pg_linear(c), under = pg_linear(scene);
    float m = max(lin.r, max(lin.g, lin.b));
    if ((u.glow_[0].y < 0.5 && u.glow_[0].z < 0.5) || m <= 1e-6) return c;
    float share = clamp(1.0 - max(under.r, max(under.g, under.b)) / m, 0.0, 1.0);
    vec3 bent = mix(glow_bent(lin, u.glow_[0].y), glow_bent(lin, u.glow_[0].z), u.glow_[0].w);
    return pg_display(mix(lin, bent, share));
}
vec3 rim_over(vec3 c, vec4 rim) { return rim.a > 0.0 ? mix(c, max(c, rim.rgb), rim.a) : c; }
vec4 surface_colour(Surface s, ivec2 q, out bool early, out bool over) {
    early = false;
    float d = s.d;
    // The void around the room (medium.glsl medium_void_pixel): the room's haze and ground fog only up to
    // where the ray leaves the interior (none past a cut-away wall; all of it in front of a black doorway).
    bool void_px = medium_void_pixel(d, s.shade);
    float reach = void_px && d < 1.0 && d * 65536.0 >= 0.5
        ? medium_void_reach(inverse_rotation() * -camera_translation, world_at(q, d * 65536.0)) : 0.0;
    bool haze_done = false, fogvol_done = false, particles_done = false, disk_done = false;
    vec3 c = s.c;
    bool blend_hdr = (post & 64) != 0 && any(greaterThan(c, vec3(1.0)));
    // Emissive texels (post bit 16; emissive.h): the shade target's alpha 0.25
    // marks them, its rgb is their emission / 2. Kept above the lit result
    // (never darkened), above 1 for bloom when the grade pass runs (bit 32).
    bool em_px = false, lit_done = false;
    vec3 em = vec3(0.0);
    vec4 rim = actor_rim(s, q); // a character's rim light (above): over the lit surface, never darkened
    if ((post & 16) != 0 && view_mode != 1) {
        vec4 es = s.shade;
        if (abs(es.a - 0.25) < 0.05 && d > 0.0) { em_px = true; em = es.rgb * 2.0; }
    }
    // The menu's model view: its own studio light (menu_studio.glsl), not the room's.
    if (u.backdrop.y != 0 && view_mode == 0) {
        vec4 n = s.n;
        if (n.a > 0.5 && d > 0.0) {
            float z = d * 65536.0;
            vec2 sp = (vec2(q) + 0.5) / vec2(scale) - vec2(rect.xy) - screen_offset;
            vec3 p = vec3(sp.x * z / projection.x, sp.y * z / projection.y, z);
            c = menu_studio(s.albedo.rgb, smooth_normal(q, normalize(n.xyz * 2.0 - 1.0), z), p);
            if (em_px) c = max(c, em);
            else if ((post & 8) == 0 && rim.a <= 0.0) c = mix(c, 1.0 - shoulder.y * exp(-(c - shoulder.x) / shoulder.y), step(shoulder.x, c));
            if (any(isnan(c)) || any(isinf(c))) c = s.c;
            c = rim_over(c, rim);
            lit_done = haze_done = fogvol_done = particles_done = true;
        }
    }
    if (!lit_done && (light_count > 0 || baked != 1.0 || gi_on != 0 || view_mode != 0 || u.quality1.y != 0 || u.env_mode.z != 0 || key_on()) && view_mode != 1) {
        vec4 n = s.n;
        if (n.a > 0.5 && d > 0.0) { // lit 3D surface (not under UI): its view-space position
            float z = d * 65536.0;
            vec2 sp = (vec2(q) + 0.5) / vec2(scale) - vec2(rect.xy) - screen_offset;
            vec3 p = vec3(sp.x * z / projection.x, sp.y * z / projection.y, z);
            vec3 normal = smooth_normal(q, normalize(n.xyz * 2.0 - 1.0), z);
            vec3 albedo = s.albedo.rgb;
            vec3 sum = vec3(0.0);
            vec4 shade = s.shade;
            vec3 vertex_light = shade.a > 0.75 ? shade.rgb * (255.0 / 128.0) : shade.rgb;
            // The light adding blends left in the colour (the effects record, A: hw_frag.glsl, native_frag.glsl fx_out; read
            // through the colour's own footprint, base_of) is not lit: the rest (C - A, everything else the blends made, surface,
            // smoke and shadows, as the scene) is lit, and A added over the light below. A is held at most C, per channel: a
            // subtraction after the light (a shadow over a glow) takes from the colour, not the record, and where the target's
            // values saturated C - A is less than the rest was; there the rest is lit darker, the sum never above C at baked 1.
            // A record in light (a = 0: the linear session's) is compared, taken off and added in light. (An emissive texel's
            // G-buffer carries its emission instead: lit with its effects, as before.)
            vec3 fx_light = vec3(0.0);
            bool fx_in_light = false;
            if ((u.i1.w & 2) != 0 && !s.layer && !em_px) {
                vec4 fx = base_of(fx_tex, uv);
                if (any(greaterThan(fx.rgb, vec3(0.0)))) {
                    fx_in_light = fx.a < 0.125;
                    vec3 own = fx_in_light ? blend_decode(c) : c;
                    fx_light = clamp(fx.rgb, vec3(0.0), max(own, vec3(0.0)));
                    c = fx_in_light ? blend_encode(own - fx_light) : own - fx_light;
                }
            }
            vec3 bsh = baked_shadow(vertex_light, shade.a, n.a); // (sun and sky, indirect, lights)
            vec3 world = inverse_rotation() * (p - camera_translation);
            vec3 world_normal = normalize(normal_to_world() * normal);
            vec4 extra = vec4(1.0, 0.0, 0.0, 0.0);
            vec4 gi = (gi_on & 128) != 0 ? gi_at((vec2(q) + 0.5) / vec2(scale) - vec2(rect.xy), world, world_normal, extra, s.layer ? 3 : 1) : vec4(0.0, 0.0, 0.0, 1.0);
            // gi_on 64: indirect light from the probe field (in place of the path-traced gi.rgb).
            vec3 eye_world = inverse_rotation() * -camera_translation;
            if ((gi_on & 64) != 0) gi.rgb += probe_irradiance_at(world, world_normal, normalize(world - eye_world));
            float baked_vis = (gi_on & 16) != 0 ? extra.r : 1.0;
            float ao = u.quality1.y != 0 ? screen_ao(world, world_normal) : 1.0;
            // Material response: this pixel's roughness, specular, metal, relief (material_pack.glsl).
            Material mp = material_unpack(u.material_.z > 0.5 ? s.material : vec4(0.0));
            vec4 mat = mp.surface;
            bool has_mat = mat.a > 0.5;
            float m_rough = clamp(mat.r + u.material_.y, 0.03, 1.0), m_alpha = m_rough * m_rough;
            vec3 m_view = normalize(eye_world - world);
            vec3 m_f0 = mix(vec3(0.04 * mat.g), albedo * mat.g, mat.b);
            float m_f90 = mix(mat.g, 1.0, mat.b);
            vec3 spec = vec3(0.0);
            // The relief (bump_strength texels of depth per height unit) bends the shading normal of the
            // dynamic light and the specular lobe; the geometry's own normal keeps the shadows, GI and AO.
            // Its normal was made for a unit depth on the polygon's flat normal: its tangential part,
            // scaled, goes onto the smoothed normal.
            bool m_relief = has_mat && mp.relief && u.material2_.x > 0.0;
            vec3 n_s = world_normal;
            if (m_relief) {
                vec3 flat_n = normalize(n.xyz * 2.0 - 1.0);
                float along = max(dot(mp.bent, flat_n), 0.2);
                vec3 tangential = flat_n - mp.bent / along; // the surface gradient of the height
                n_s = normalize(normal_to_world() * normalize(normal - tangential * u.material2_.x));
                if (dot(n_s, m_view) < 0.0 && dot(world_normal, m_view) > 0.0) n_s = normalize(n_s - m_view * dot(n_s, m_view) * 1.01);
            }
            // The relief under the baked and indirect light (relief_*): their factors here (exactly 1 when
            // off, flat or without a relief; see relief_gradients).
            float f_baked = 1.0, f_indirect = 1.0, f_sky = 1.0;
            vec3 tau_b = vec3(0.0);
            bool r_baked = m_relief && u.material3_.x > 0.0 && shade.a > 0.75;
            bool r_indirect = m_relief && u.material3_.y > 0.0;
            if (r_baked || r_indirect) {
                vec3 flat_n = normalize(n.xyz * 2.0 - 1.0);
                vec3 tangential = flat_n - mp.bent / max(dot(mp.bent, flat_n), 0.2);
                vec3 t = normal_to_world() * (-tangential * u.material2_.x);
                t -= world_normal * dot(t, world_normal); // the relief's tilt along the surface (world)
                bool probe_field = (gi_on & 512) != 0;
                bool traced_gi = r_indirect && (gi_on & 128) != 0 && (gi_on & 256) == 0 && !probe_field;
                vec3 g_b = vec3(0.0), g_i = vec3(0.0);
                if (r_baked || traced_gi)
                    relief_gradients(q, world, world_normal, z, relief_luma(vertex_light), relief_luma(gi.rgb), traced_gi, g_b, g_i);
                if (r_baked) {
                    tau_b = relief_tilt(g_b, world_normal);
                    f_baked = clamp(1.0 + u.material3_.x * dot(t, tau_b), 0.0, 2.0);
                }
                if (r_indirect) {
                    float k = probe_field ? probe_relief(world, world_normal, normalize(world - eye_world), t)
                                          : dot(t, relief_tilt(g_i, world_normal));
                    f_indirect = clamp(1.0 + u.material3_.y * k, 0.0, 2.0);
                    if (u.env_mode.y != 0) { // the sky's ambient has its own direction (environment.glsl)
                        float e0 = relief_luma(env_ambient(world_normal));
                        float de = relief_luma(env_ambient(normalize(world_normal + t))) - relief_luma(env_ambient(normalize(world_normal - t)));
                        f_sky = e0 > 1e-5 ? clamp(1.0 + u.material3_.y * 0.5 * de * sqrt(1.0 + dot(t, t)) / e0, 0.0, 2.0) : 1.0;
                    }
                }
            }
            // The cavities' ambient occlusion (the baked, indirect and sky light; never the direct lights').
            float m_cav = has_mat ? 1.0 - mp.cavity * clamp(u.material2_.y, 0.0, 1.0) * min(u.material2_.x, 1.0) : 1.0;
            vec3 m_r = reflect(-m_view, n_s);
            // The key light: with its relief share k (key_[0].w) it reshapes the room's own (baked, indirect, sky)
            // light by the normal map, 1 + G I dot(n_s - n, l) per unit of flat area (a flat surface keeps its light,
            // and over slopes that cancel the mean is unchanged), and with the rest (1 - k) it is a plain light
            // (diffuse and the same GGX lobe as every light), dimmed by the baked shadow.
            float f_key = 1.0;
            if (key_on()) {
                vec3 kl = key_direction();
                vec3 kc = u.key_[1].rgb;
                float kr = clamp(u.key_[0].w, 0.0, 1.0);
                if (m_relief && kr > 0.0) {
                    float x = kr * u.key_[2].x * relief_luma(kc) * dot(n_s - world_normal, kl);
                    f_key = 1.0 + 0.9 * tanh(x / 0.9); // (linear near 1, odd about it: the mean kept; 0.1..1.9)
                }
                if (kr < 1.0) sum += kc * (1.0 - kr) * max(dot(n_s, kl), 0.0) * bsh.x * ao;
                if (has_mat && u.key_[1].w > 0.0)
                    spec += kc * u.key_[1].w * bsh.x * ao * max(spec_brdf(n_s, m_view, kl, m_alpha, m_f0, m_f90, 0.0)
                        - kr * spec_brdf(world_normal, m_view, kl, m_alpha, m_f0, m_f90, 0.0), vec3(0.0));
            }
            for (int i = 0; i < light_count; i++) {
                vec3 centre = lights[i].pos.xyz;
                if (window_aperture(i)) centre = window_centre(i, world);
                else if (lights[i].col.w > 1.5) { // rect: nearest point on the emitter
                    vec3 rr = lights[i].right.xyz, ru = lights[i].up.xyz, rel = world - centre;
                    centre += rr * clamp(dot(rel, rr) / dot(rr, rr), -1.0, 1.0)
                            + ru * clamp(dot(rel, ru) / dot(ru, ru), -1.0, 1.0);
                }
                vec3 to = centre - world;
                float dl = length(to);
                vec3 l = to / max(dl, 1e-3);
                float x = clamp(dl / lights[i].pos.w, 0.0, 1.0);
                float a = (1.0 - x * x) * (1.0 - x * x) * max(dot(world_normal, l), 0.0);
                // a spot's edge, a rect's front face and barn doors (light_shape.glsl)
                a *= light_shape(lights[i].col.w, lights[i].pos.xyz, lights[i].dir, lights[i].right, lights[i].up, world, l);
                if (window_aperture(i)) a *= window_transmission(i, world);
                if (light_shadow(i) == -2) // ray-traced
                    a *= clamp(gi.a, 0.0, 1.0);
                else if (light_shadow(i) >= 0 && a > 0.0) { // shadow map (no ray tracing)
                    float cosine = clamp(dot(world_normal, l), 0.05, 1.0);
                    a *= map_visibility(light_shadow(i), world + world_normal * max(2.0, lights[i].world.w * 0.01), lights[i].world,
                        lights[i].col.w < 1.5 && lights[i].right.w > 0.0 ? lights[i].right.w : u.quality2.x, min(sqrt(1.0 - cosine * cosine) / cosine, 4.0));
                }
                // The light's attenuation without its cosine (the relief's cosine replaces the geometry's).
                float ndl = max(dot(world_normal, l), 0.0);
                float att = has_mat && ndl > 1e-3 ? a / ndl : 0.0;
                a *= bsh.z, att *= bsh.z;
                sum += lights[i].col.rgb * (m_relief ? att * max(dot(n_s, l), 0.0) : a);
                if (has_mat && a > 0.0) {
                    vec3 ls = l, ps = centre;
                    if (lights[i].col.w > 1.5 && !window_aperture(i)) { ps = rect_spec_point(i, world, m_r); ls = normalize(ps - world); }
                    float size = lights[i].right.w > 0.0 ? lights[i].right.w : u.quality2.x;
                    float widen = lights[i].col.w > 1.5 ? 0.0 : clamp(size / max(3.0 * distance(ps, world), 1.0), 0.0, 1.0);
                    spec += lights[i].col.rgb * att * spec_brdf(n_s, m_view, ls, m_alpha, m_f0, m_f90, widen);
                }
            }
            // The sun: traced visibility (the trace weighs it into gi.a with the lights), else
            // unshadowed (with the screen-space AO when on); the sky's ambient where nothing traces it.
            if (env_sun_on())
                sum += env_sun_unshadowed(m_relief ? n_s : world_normal) * bsh.x * (u.env_mode.x == -2 ? clamp(gi.a, 0.0, 1.0)
                    : u.env_mode.x == 0 ? env_sun_map_visibility(world, world_normal, ign(gl_FragCoord.xy) * 6.2831853) : ao);
            if (u.env_mode.y != 0) {
                vec3 sky = env_ambient(world_normal);
                if (r_indirect) sky *= f_sky;
                sky *= f_key;
                sum += sky * ao * m_cav * bsh.x;
            }
            if (has_mat && env_sun_on()) { // the sun's highlight: its disc's angular size widens the lobe
                float sv = u.env_mode.x == -2 ? clamp(gi.a, 0.0, 1.0)
                    : u.env_mode.x == 0 ? env_sun_map_visibility(world, world_normal, ign(gl_FragCoord.xy) * 6.2831853) : ao;
                spec += env_sun_col.rgb * sv * bsh.x * spec_brdf(n_s, m_view, env_sun_dir.xyz, m_alpha, m_f0, m_f90, env_sun_dir.w);
            }
            if ((gi_on & 2) != 0) { early = true; return vec4(min((gi.rgb + extra.gba) * gi_strength, vec3(1.0)), 1.0); }
            if ((gi_on & 8) != 0) { early = true; return vec4(vec3(gi.a), 1.0); }
            if ((gi_on & 32) != 0) { early = true; return vec4(vec3(baked_vis * ao), 1.0); }
            vec3 indirect = vec3(0.0); // (the material's environment where no reflection is traced)
            vec3 gi_lit = gi.rgb; // on the relief (relief_indirect)
            if (r_indirect) gi_lit *= f_indirect;
            gi_lit *= f_key;
            if ((gi_on & 1) != 0) { indirect = gi.rgb * ao * gi_strength * bsh.y; sum += (gi_lit * ao * m_cav + extra.gba) * gi_strength * bsh.y; } // indirect + glows
            else if ((gi_on & (64 | 256)) != 0) { indirect = gi.rgb * ao * gi_strength * bsh.y; sum += ((r_indirect || f_key != 1.0) ? gi_lit * ao * gi_strength * bsh.y : indirect) * m_cav; } // probes alone (no traced GI result)
            if (view_mode == 11) { early = true; return vec4(bsh, 1.0); }
            if (view_mode == 3) { early = true; return vec4(shade.a > 0.75 ? albedo : shade.rgb, 1.0); }
            if (view_mode == 4) { early = true; return vec4(min(shade.a > 0.75 ? vertex_light * 0.5 : shade.rgb, vec3(1.0)), 1.0); }
            if (view_mode == 5) { early = true; return vec4(world_normal * 0.5 + 0.5, 1.0); }
            // Click-to-inspect's view modes (editor_inspect.cpp): 13 roughness, 14 metal, 15 emissive, 16 AO
            if (view_mode == 13) { early = true; return vec4(vec3(has_mat ? m_rough : 0.0), 1.0); }
            if (view_mode == 14) { early = true; return vec4(vec3(has_mat ? mat.b : 0.0), 1.0); }
            if (view_mode == 15) { early = true; return vec4(em_px ? min(em, vec3(1.0)) : vec3(0.0), 1.0); }
            if (view_mode == 16) { early = true; return vec4(vec3(ao * m_cav), 1.0); }
            if (view_mode == 2) { c = vertex_light * 0.5; albedo = vec3(0.5); }
            if (has_mat) {
                // Energy: what the lobe reflects (Fresnel at the view) is not diffused; metal diffuses nothing.
                float nv = max(dot(n_s, m_view), 1e-4);
                vec2 ab = env_brdf(m_rough, nv);
                vec3 f_env = m_f0 * ab.x + m_f90 * ab.y;
                vec3 kd = (1.0 - f_env) * (1.0 - mat.b);
                // The game's baked light on this pixel (its vertex light: the light arriving from the room).
                vec3 baked_in = (shade.a > 0.75 ? vertex_light : vec3(1.0)) * baked * baked_vis * ao * m_cav;
                // The environment the lobe reflects, split-sum: the traced reflections (the path
                // tracer's specular rays, GI resolution) show the room's geometry; the game's baked
                // light comes from lights the trace cannot see (they have no geometry), so the
                // light it brings here is reflected as a uniform surround (env_specular), as is the
                // indirect light where no reflection is traced.
                float env_k = clamp(u.material2_.z, 0.0, 1.0);
                if (u.material_.w > 0.5) spec += (texture(reflect_tex, ((vec2(q) + 0.5) / vec2(scale) - vec2(rect.xy)) / vec2(rect.zw)).rgb * ao * m_cav + baked_in * env_k) * f_env;
                else spec += (baked_in + indirect * m_cav) * f_env * env_k;
                spec *= u.material_.x;
                if (view_mode == 6) { early = true; return vec4(mat.rgb, 1.0); }
                if (view_mode == 9) { early = true; return vec4(n_s * 0.5 + 0.5, 1.0); }
                if (view_mode == 10) { early = true; return vec4(vec3(m_cav), 1.0); }
                if (view_mode == 12) { early = true; return vec4(f_baked * 0.5, f_indirect * 0.5, min(length(tau_b) * 0.5, 1.0), 1.0); }
                // 8: the traced reflections alone (before Fresnel), magenta when none is bound
                if (view_mode == 8) { early = true; return u.material_.w > 0.5 ? vec4(min(texture(reflect_tex, ((vec2(q) + 0.5) / vec2(scale) - vec2(rect.xy)) / vec2(rect.zw)).rgb, vec3(1.0)), 1.0) : vec4(1.0, 0.0, 1.0, 1.0); }
                if (view_mode == 7) { early = true; return vec4(min(spec, vec3(1.0)), 1.0); }
                // The baked light under the same split as the dynamic light (baked_energy; 0: untouched).
                vec3 kb = mix(vec3(1.0), kd, clamp(u.material2_.w, 0.0, 1.0) * min(u.material_.x, 1.0));
                if (r_baked) c *= f_baked; // the baked light on the relief (relief_baked)
                c *= f_key; // and under the key light
                c = c * baked * baked_vis * ao * m_cav * kb + albedo * sum * mix(vec3(1.0), kd, min(u.material_.x, 1.0)) + spec;
            } else {
                if ((view_mode >= 6 && view_mode <= 10) || view_mode == 12) { early = true; return vec4(0.0, 0.0, 0.0, 1.0); }
                c = c * baked * baked_vis * ao + albedo * sum;
            }
            if (em_px) c = max(c, em);
            c = rim_over(c, rim);
            if (any(greaterThan(fx_light, vec3(0.0)))) { // over the light; the exposure then takes both alike
                vec3 lit = c;
                c = fx_in_light ? blend_encode(blend_decode(c) + fx_light) : c + fx_light;
                c = glow_burn(c, lit);
            }
            lit_done = true;
            c += range_disk_add(q, d, n, void_px); // the battle range disk (above), under the fog and the haze like the surface
            disk_done = true;
            if (u.particles_.x != 0 && view_mode == 0) { // the motes in front of it, before the fog and haze
                c += particles_at(particle_keys, particle_colours, u.particles_.yz, uv, d);
                particles_done = true;
            }
            if (u.fogvol.z != 0) { c = fogvol_apply(c, q, d); fogvol_done = true; }
            if (void_px) { c = void_haze(c, q, d, reach); haze_done = true; } // the void: clean darkness, as on the PS1
            else if (u.haze_grid.w != 0) { c = hazed(c, q, d); haze_done = true; }
            else if (u.quality0.x > 0.0) { c = low_haze(c, world); haze_done = true; }
            // Soft shoulder above 0.8 (post shoulder_start, _width) instead of clipping at white (lit pixels only).
            if ((post & 8) == 0 && !em_px && rim.a <= 0.0 && !blend_hdr) c = mix(c, 1.0 - shoulder.y * exp(-(c - shoulder.x) / shoulder.y), step(shoulder.x, c)); // 8: HDR out
            if (any(isnan(c)) || any(isinf(c))) c = s.c;
        }
    }
    bool ui = d * 65536.0 < 0.5;
    if (em_px && !lit_done) c = max(c, em); // unlit: the raster's colour has it up to 1
    if (!lit_done) c = rim_over(c, rim);
    if (!disk_done && u.disk_[0].w > 0.5 && !ui) c += range_disk_add(q, d, s.n, void_px); // (the lit branch's, else here)
    over = blend_hdr || (post & 8) != 0 || (em_px && (post & 32) != 0);
    if (ui && u.backdrop.x != 0) // the menu's model view: the world behind, under the ground
        c = mix(u.backdrop.x == 2 ? texture(backdrop_tex, uv).rgb : u.backdrop_color.rgb, u.backdrop_color.rgb,
            u.backdrop_color.a);
    // Unlit 3D pixels (effects, particles, glows) get the same haze as their
    // neighbours: no dark cut-outs around them. The fog volumes also cover
    // where nothing is drawn (their far side).
    if (u.particles_.x != 0 && !particles_done && view_mode == 0) // unlit pixels, and where nothing is drawn
        c += particles_at(particle_keys, particle_colours, u.particles_.yz, uv, d);
    if (u.fogvol.z != 0 && !fogvol_done && !ui && view_mode != 1) c = fogvol_apply(c, q, d);
    if (void_px && !haze_done && !ui && d < 1.0 && view_mode != 1) c = void_haze(c, q, d, reach);
    else if (u.haze_grid.w != 0 && !haze_done && !ui && !void_px && d < 1.0 && view_mode != 1) c = hazed(c, q, d);
    else if (u.quality0.x > 0.0 && !haze_done && !ui && !void_px && d < 1.0 && view_mode != 1)
        c = low_haze(c, world_at(q, d * 65536.0));
    return vec4(c, 0.0);
}
void main() {
    float d = depth_at(uv);
    ivec2 q = texel(uv);
    if (u.fogvol.w != 0) { // fog_volume_debug: 1 the volumes' light alone, 2 their transmittance
        bool ui_ = d * 65536.0 < 0.5;
        vec4 f = ui_ || u.fogvol.z == 0 ? vec4(0.0, 0.0, 0.0, 1.0) : fogvol_at((vec2(q) + 0.5) / vec2(scale) - vec2(rect.xy), d >= 1.0 ? 1e6 : d * 65536.0);
        color = vec4(u.fogvol.w == 2 ? vec3(clamp(f.a, 0.0, 1.0)) : min(f.rgb, vec3(1.0)), ui_ ? 9999.0 : 0.0);
        return;
    }
    if (u.quality1.z != 0) { // haze_debug 1: the haze's light alone (over black); 2: where the room's air is
        bool ui_ = d * 65536.0 < 0.5;
        bool void_px = medium_void_pixel(d, texelFetch(shade_tex, q, 0));
        float reach = void_px && d < 1.0 && d * 65536.0 >= 0.5
            ? medium_void_reach(inverse_rotation() * -camera_translation, world_at(q, d * 65536.0)) : 0.0;
        if (u.quality1.z == 2) { // red: a void pixel; green: the room's interior at the surface (medium_interior);
                                 // blue: a void pixel's reach (the share of its ray that keeps the room's air)
            float inside = !ui_ && d < 1.0 ? medium_interior(world_at(q, d * 65536.0)) : 0.0;
            color = vec4(!ui_ && void_px ? 1.0 : 0.0, inside, !ui_ && void_px ? reach : 0.0, ui_ ? 9999.0 : 0.0);
            return;
        }
        vec3 hz = vec3(0.0);
        if (!ui_ && void_px) hz = void_haze(vec3(0.0), q, min(d, 1.0), reach);
        else if (!ui_ && u.haze_grid.w != 0) hz = hazed(vec3(0.0), q, min(d, 1.0));
        else if (!ui_ && u.quality0.x > 0.0) hz = low_haze(vec3(0.0), world_at(q, min(d, 0.999) * 65536.0));
        if (!ui_ && u.fogvol.z != 0) hz += fogvol_apply(vec3(0.0), q, d);
        color = vec4(min(hz, vec3(1.0)), ui_ ? 9999.0 : 0.0);
        return;
    }
    if (show_depth != 0) { // far black, UI magenta, 3D log-grey near-bright
        float sz = d * 65536.0;
        color = d >= 1.0 ? vec4(0.0, 0.0, 0.0, 1.0)
              : sz < 0.5 ? vec4(0.6, 0.0, 0.6, 1.0)
              : vec4(vec3(1.0 - clamp((log2(sz) - 6.0) / 8.0, 0.0, 1.0)), 1.0);
        return;
    }
    bool ui = d * 65536.0 < 0.5;
    // The surface, then the translucent layer's (vk_hw.h vk_layer; i1.w 1: bound) where it holds the nearest
    // translucent surface in front of it (a see-through wall, the soft edge of the hole around Ashley): lit where it
    // stands and over the first by its opacity. One call site for both (a loop, not unrolled), so the shader's size
    // and registers are those of one surface's lighting.
    Surface s = Surface(base(uv), texelFetch(normal_tex, q, 0), texelFetch(albedo_tex, q, 0), texelFetch(shade_tex, q, 0),
        texelFetch(material_tex, q, 0), d, false);
    vec4 r = vec4(0.0);
    bool early = false, over = false;
    float layer_a = 0.0, layer_d = 1.0;
    [[dont_unroll]] for (int k = 0; k < 2; k++) {
        bool e, o;
        vec4 x = surface_colour(s, q, e, o);
        if (k == 1) {
            if (e == early) {
                r = mix(r, x, layer_a);
                if (layer_a >= 0.5) over = o;
            } else {
                layer_a = 0.0;
            }
            break;
        }
        r = x, early = e, over = o;
        if ((u.i1.w & 1) == 0 || ui)
            break;
        vec4 lc = texelFetch(layer_color, q, 0);
        layer_d = texelFetch(layer_depth, q, 0).r;
        if (!(lc.a > 0.0 && layer_d < d && layer_d * 65536.0 >= 0.5))
            break;
        layer_a = clamp(lc.a, 0.0, 1.0);
        s = Surface(lc.rgb, texelFetch(layer_normal, q, 0), texelFetch(layer_albedo, q, 0), texelFetch(layer_shade, q, 0),
            texelFetch(layer_material, q, 0), layer_d, true);
    }
    vec3 c = r.rgb;
    if (early) { color = r; return; }
    if (layer_a >= 0.5) d = layer_d; // (the post effects' depth: the nearer surface, where it is most of the pixel)
    vec3 out_c = over && !ui ? max(c, vec3(0.0)) : min(c, vec3(1.0));
    if ((post & 7) == 0 || ui) { color = vec4(out_c, ui ? 9999.0 : 0.0); return; }
    float sz = d >= 1.0 ? 65535.0 : d * 65536.0;
    if ((post & 4) != 0) {
        float f = clamp((sz - fog_range.x) / max(fog_range.y - fog_range.x, 1.0), 0.0, 1.0);
        c = mix(c, fog.rgb, f * fog.a);
    }
    // Blur radius for the blur pass (alpha), signed: negative in front of the
    // focal plane.
    float coc = 0.0;
    if ((post & 1) != 0) {
        float focus = focus_sz;
        if (focus <= 0.0) { // auto: mean log depth of 3D samples near the centre
            float sum = 0.0, n = 0.0;
            for (int i = 0; i < 9; i++) {
                float fd = depth_at(vec2(0.5, 0.55) + vec2(i % 3 - 1, i / 3 - 1) * 0.04);
                if (fd * 65536.0 >= 0.5 && fd < 1.0) { sum += log2(fd * 65536.0); n += 1.0; }
            }
            focus = n > 0.0 ? exp2(sum / n) : 1024.0;
        }
        // A focus range (post.h focus_far): no blur between its edges, growing outside from the nearer or the farther one.
        float focus_edge = sz > focus ? max(focus, focus_far) : focus;
        coc = sz > focus && sz <= focus_edge ? 0.0 : dof_radius * clamp(aperture * (1.0 - focus_edge / sz), -1.0, 1.0);
        if (coc < 0.0) coc *= u.tilt_.w; // the share in front of the focal plane (post.h near_blur)
    }
    if ((post & 2) != 0) {
        float t = tilt.z * smoothstep(tilt.y, tilt.y + tilt_feather, abs(uv.y - tilt.x));
        coc = abs(coc) >= t ? coc : t;
    }
    color = vec4(over ? max(c, vec3(0.0)) : min(c, vec3(1.0)), coc);
}
