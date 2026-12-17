#version 450
#extension GL_GOOGLE_include_directive : require
// Native lists (render.c's geometry stage): the PS1's per-polygon rules on
// real view-space positions, then the polygon's triangles projected as the
// GTE projects, with real clipping and exact per-pixel depth.
layout(lines_adjacency) in;
layout(triangle_strip, max_vertices = 6) out;
#include "native_common.glsl"
layout(location = 0) in vec3 g_pos[];
layout(location = 1) in vec3 g_normal[];
layout(location = 2) flat in uvec4 g_color[];
layout(location = 3) flat in uvec4 g_uvf[];
layout(location = 4) flat in uvec2 g_page[];
layout(location = 5) flat in uint g_bias[];
layout(location = 6) flat in uint g_effect[];
layout(location = 7) flat in uint g_scope[];
layout(location = 8) flat in uint g_variant[];
layout(location = 9) in vec3 g_local[];
layout(location = 10) flat in uint g_image[];
layout(location = 0) noperspective centroid out vec3 v_color_affine;
layout(location = 1) noperspective centroid out vec2 v_uv_affine;
layout(location = 2) smooth centroid out vec3 v_color_persp;
layout(location = 3) smooth centroid out vec2 v_uv_persp;
layout(location = 4) smooth centroid out float v_z;
layout(location = 5) flat out uvec4 v_state; // flags | material variant << 8, tpage, clut, effect | halved << 8 | emissive scope bits << 16
layout(location = 6) out vec3 v_normal; // interpolated: a polygon whose vertices carry their own normals (render_polygon.vnormal) is shaded smooth; the rest have one normal at all its corners
layout(location = 7) flat out uvec4 v_bounds;
layout(location = 8) smooth centroid out vec3 v_view; // view space, rows' scales divided out (cutaway)
layout(location = 9) flat out int v_cut; // bit 0: the polygon stands between the eye and the cutaway focus;
                                         // bits 1-3: the triangle's real edges (opposite corner 0, 1, 2);
                                         // bits 4-7: occlusion subjects the polygon stands in front of
layout(location = 10) noperspective out vec3 v_bary; // the corner weights (a cutaway ghost's edges)
layout(location = 11) flat out uint v_order;
layout(location = 12) smooth centroid out vec3 v_local; // model space of the vertex's bone (material detail) // room polygons: PS1 draw order key (bucket << 10 | sequence; smaller paints later); objects: their bucket
layout(location = 13) flat out uint v_image; // a room polygon's image (image_cells.h; emissive.glsl plane_cell), 0: its keys read at the page in the space
vec3 p[4];
vec3 lcl[4]; // each corner in model space
vec2 uv[4];
vec3 col[4];
vec2 s[4];
uint tpage, clut, pcode;
uint effect = 0u, halved = 0u;
vec3 n;
bool corner_normals = false;
vec3 vertex_normal[4]; // each corner's normal (the polygon's own at all four unless it is smooth)
float z_near = 0.0; // sprites: tested and written at their nearest point
int cut = 0, occl_bits = 0;
int tri_edges = 7, corner = 0; // a quad's diagonal is no edge
uint order_key = 0u;
vec2 screen(vec3 q) { return vec2(u.offset.x + u.projection.x * q.x / q.z, u.offset.y + u.projection.y * q.y / q.z); }
float nclip(vec2 a, vec2 b, vec2 c) { return (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y); }
void emit(int i) {
    vec3 q = p[i];
    // Vulkan clip depth: 0 at the near plane, w at the far plane (the
    // fragment stage writes the real depth).
    gl_Position = vec4((u.projection.z * q.z + u.projection.x * q.x) / 512.0 - q.z,
                       (u.projection.w * q.z + u.projection.y * q.y) / 256.0 - q.z,
                       u.clip_z.y * (q.z - u.clip_z.x) / (u.clip_z.y - u.clip_z.x), q.z);
    v_color_affine = v_color_persp = col[i] / 255.0;
    v_uv_affine = v_uv_persp = uv[i];
    v_z = q.z - z_near;
    v_state = uvec4((pcode & 7u) | (g_variant[0] << 8), tpage, clut, effect | (halved << 8) | (g_scope[0] << 16));
    v_normal = corner_normals ? vertex_normal[i] : n;
    v_view = q * u.cut_scale.xyz;
    v_cut = cut | (tri_edges << 1) | (occl_bits << 4);
    v_bary = vec3(corner == 0 ? 1.0 : 0.0, corner == 1 ? 1.0 : 0.0, corner == 2 ? 1.0 : 0.0);
    v_order = order_key;
    v_local = lcl[i];
    // (halved UVs read the page before, an instance's texture another: neither is the polygon's image)
    v_image = halved == 0u && u.override_texture.z == 0 ? g_image[0] : 0u;
    EmitVertex();
}
void triangle(int a, int b, int c) {
    vec2 lo = min(min(uv[a], uv[b]), uv[c]), hi = max(max(uv[a], uv[b]), uv[c]);
    v_bounds = uvec4(clamp(lo, 0.0, 255.0), clamp(hi, 0.0, 255.0));
    corner = 0; emit(a); corner = 1; emit(b); corner = 2; emit(c);
    EndPrimitive();
}
// Facing of triangle a, b, c: NCLIP on the GTE's whole-pixel screen
// positions; behind the camera, the sign of det(p0, p1, p2).
float facing(int a, int b, int c, float zmin) {
    return zmin > 0.0 ? nclip(s[a], s[b], s[c]) : dot(cross(p[b] - p[a], p[c] - p[a]), p[a]);
}
// The same on the unrounded screen positions the polygon is drawn at:
// objects keep a polygon the PS1 culls when it faces the camera here (a
// sliver whose whole-pixel NCLIP is 0, a hole at higher internal
// resolutions; it covers no pixel on the PS1). render.c the same.
float facing_exact(int a, int b, int c, float zmin) {
    return zmin > 0.0 ? nclip(screen(p[a]), screen(p[b]), screen(p[c])) : facing(a, b, c, zmin);
}
// The editor's cutaway (room lists, free camera): a polygon whose plane
// separates the eye from the focus stands between them; the fragment
// stage cuts it inside the cone from the eye to the focus. Floors
// under the focus and walls behind it never separate the two.
void cutaway_test(bool quad) {
    if (u.cut_focus.w <= 0.0) return;
    vec3 k = u.cut_scale.xyz;
    vec3 a = p[0] * k, b = p[1] * k, c = p[2] * k;
    vec3 pn = cross(b - a, c - a);
    if (quad && dot(pn, pn) < 1e-3) pn = cross(p[3] * k - b, c - b);
    float l = length(pn);
    if (l < 1e-6) return;
    pn /= l;
    float eye = dot(pn, -a), focus = dot(pn, u.cut_focus.xyz - a);
    if (eye * focus < 0.0 && abs(focus) > 8.0) cut = 1;
}
// Occlusion in play (render.c occlusion_params): a polygon whose plane
// separates the eye from a subject stands between them (bit 4 + i);
// floors under it and walls behind it never do.
void occlusion_test(bool quad) {
    if (u.occl_params.z <= 0.0) return;
    vec3 k = u.cut_scale.xyz;
    vec3 a = p[0] * k, b = p[1] * k, c = p[2] * k;
    vec3 pn = cross(b - a, c - a);
    if (quad && dot(pn, pn) < 1e-3) pn = cross(p[3] * k - b, c - b);
    float l = length(pn);
    if (l < 1e-6) return;
    pn /= l;
    float eye = dot(pn, -a);
    for (int i = 0; i < 4; i++) {
        if (float(i) >= u.occl_params.z || u.occl_subject[i].w <= 0.0) continue;
        float s = dot(pn, u.occl_subject[i].xyz - a);
        if (eye * s < 0.0 && abs(s) > 8.0) occl_bits |= 1 << i;
    }
}
int sz(int i) { return int(clamp(p[i].z, 0.0, 65535.0)); }
// Object rules (BATTLE/4B16C.s func_800B3CF0/func_800B4594).
void object_triangle(int a, int b, int c, float zmin, int bias) {
    if (facing(a, b, c, zmin) <= 0.0 && facing_exact(a, b, c, zmin) <= 0.0) return;
    int bucket = ((u.zsf3 * (sz(a) + sz(b) + sz(c))) >> 12) + bias;
    if (bucket >= u.rules.y) return;
    order_key = uint(clamp(bucket, 0, 16383)); // its ordering-table bucket (the fragment stage's room test)
    triangle(a, b, c);
}
void objects_main(uint flags, bool quad, bool twosided) {
    if (u.override_color.w == 1) for (int i = 0; i < 4; i++) col[i] = vec3(u.override_color.rgb);
    if (u.override_color.w == 2) for (int i = 0; i < 4; i++) col[i] = min(col[i] * vec3(u.override_color.rgb) / 128.0, vec3(255.0));
    float zmin = min(min(p[0].z, p[1].z), min(p[2].z, quad ? p[3].z : p[2].z));
    for (int i = 0; i < 4; i++) s[i] = zmin > 0.0 ? floor(screen(p[i])) : vec2(0.0);
    // Normal: Newell's over the unrounded view positions (0, 1, 3, 2).
    vec3 q[4] = vec3[4](g_pos[0], g_pos[1], quad ? g_pos[3] : g_pos[2], g_pos[2]);
    int count = quad ? 4 : 3;
    n = vec3(0.0);
    for (int i = 0; i < count; i++) {
        vec3 a = q[i], b = q[(i + 1) % count];
        n += vec3((a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y));
    }
    float length_ = length(n);
    n = length_ > 1e-6 ? n / length_ : vec3(0.0, 0.0, -1.0);
    if (dot(n, p[0]) > 0.0) n = -n;
    int bias = int(g_bias[0]);
    if ((flags & 4u) != 0u) {
        // The PS1 picks the diagonal from the GTE's OP of the corners' screen
        // positions and depths: (v3 - v0) . ((v2 - v0) x (v1 - v0)).
        vec3 c0 = vec3(s[0], float(sz(0)));
        float d = dot(vec3(s[3], float(sz(3))) - c0, cross(vec3(s[2], float(sz(2))) - c0, vec3(s[1], float(sz(1))) - c0));
        if (d < 0.0) { object_triangle(0, 1, 2, zmin, bias); object_triangle(1, 3, 2, zmin, bias); }
        else { object_triangle(0, 1, 3, zmin, bias); object_triangle(0, 3, 2, zmin, bias); }
        return;
    }
    bool kept = twosided || facing(0, 1, 2, zmin) > 0.0;
    bool first = kept || facing_exact(0, 1, 2, zmin) > 0.0, second = quad && (kept || facing_exact(1, 3, 2, zmin) > 0.0);
    if (!first && !second) return;
    int depth = quad ? (sz(0) + sz(1) + sz(2) + sz(3)) >> 4 : (u.zsf3 * (sz(0) + sz(1) + sz(2))) >> 12;
    if (depth + bias >= u.rules.y) return;
    order_key = uint(clamp(depth + bias, 0, 16383)); // its ordering-table bucket (the fragment stage's room test)
    if (first) triangle(0, 1, 2);
    if (second) triangle(1, 3, 2);
}
// A screen-aligned sprite (RENDER_POLY_SPRITE): the centre projected as the
// GTE projects it, the corners at their screen offsets scaled by the depth
// they were measured at over the centre's depth, all at the centre's depth;
// tested against the surfaces at the sprite's nearest point.
void sprite_main() {
    vec3 c = u.vertex_snap != 0 ? floor(g_pos[0]) : g_pos[0];
    if (c.z < 1.0) return;
    vec2 sc = u.vertex_snap != 0 ? floor(screen(c)) : screen(c);
    float k = g_normal[0].z > 0.0 ? g_normal[0].z / c.z : 1.0, r = 0.0;
    for (int i = 0; i < 4; i++) {
        vec2 d = g_normal[i].xy * k;
        r = max(r, length(d));
        d.x *= u.projection.x / u.projection.y;
        vec2 q = sc + d;
        p[i] = vec3((q.x - u.offset.x) * c.z / u.projection.x, (q.y - u.offset.y) * c.z / u.projection.y, c.z);
    }
    z_near = min(r * c.z / u.projection.y, c.z - 1.0);
    n = vec3(0.0, 0.0, -1.0);
    triangle(0, 1, 2);
    triangle(1, 3, 2);
}
// A ribbon's quad (RENDER_POLY_RIBBON: effect trails, the particles' ribbons, lines; render.c ribbon_corners is the same on the CPU): vertices 0 and 1
// are the segment's two samples, 2 and 3 the samples before and after it. A sample's centre is its point projected as the GTE projects it, moved by
// the game frame's jitter (g_normal.xy, pixels of the game's screen); the quad's edge at sample 0 or 1 is g_normal.z pixels each side of the centre,
// across the ribbon's direction on the screen there: the game's angle (the segment's atan2 less a quarter turn), or where a neighbour sample joins
// (g_normal[2].z, draw_items.h PC_RIBBON_*: bit 2 before, bit 3 after) the mean of the two segments' angles, the shorter way round (bit 0) or plain
// (bit 1); bit 4: the offsets in whole pixels, rounded down. Corners 0 and 2 are the first sample's plus and minus edge, 1 and 3 the second's, each at
// its sample's depth: the ribbon faces the camera whichever way it looks, keeps its width in pixels and bends with its samples between game frames.
const float RIBBON_PI = 3.14159265358979;
float ribbon_angle(vec2 a, vec2 b, float k) {
    vec2 d = round(vec2((b.x - a.x) / k, b.y - a.y) * 256.0) / 256.0; // (to 1/256 of the game's pixel: the same row, column or pixel keeps its exact angle)
    return (d.y == 0.0 ? (d.x < 0.0 ? RIBBON_PI : 0.0) : atan(d.y, d.x)) - RIBBON_PI * 0.5; // (one row going left: a half turn, as the game's, whatever the sign of the zero)
}
float ribbon_join(float first, float second, uint bits) {
    if ((bits & 16u) != 0u) { // (whole: the game's fixed point, 4096ths of a turn, the mean rounded toward zero)
        float a = round(first * 2048.0 / RIBBON_PI), b = round(second * 2048.0 / RIBBON_PI), m = trunc((a + b) * 0.5);
        if ((bits & 1u) != 0u && abs(b - a) >= 2048.0) m += 2048.0;
        return m * RIBBON_PI / 2048.0;
    }
    float mean = (first + second) * 0.5, turn = second - first;
    if ((bits & 1u) != 0u && abs(turn) >= RIBBON_PI * 2047.5 / 2048.0) mean += RIBBON_PI; // (the game's: a turn of 2048 4096ths or more, either way)
    return mean;
}
vec2 ribbon_offset(float at, float width, uint bits) {
    if ((bits & 16u) == 0u) return vec2(cos(at), sin(at)) * width;
    float units = round(at * 2048.0 / RIBBON_PI) * RIBBON_PI / 2048.0; // (the game's fixed point: 4096ths of a turn, its table's 1/4096 sine and cosine, rounded down)
    return floor(round(vec2(cos(units), sin(units)) * 4096.0) * width / 4096.0);
}
void ribbon_main() {
    float k = u.projection.x / u.projection.y;
    uint bits = uint(g_normal[2].z);
    vec3 c[4];
    vec2 sc[4];
    bool on[4];
    for (int i = 0; i < 4; i++) {
        c[i] = u.vertex_snap != 0 ? floor(g_pos[i]) : g_pos[i];
        on[i] = c[i].z >= 1.0;
        sc[i] = on[i] ? (u.vertex_snap != 0 ? floor(screen(c[i])) : screen(c[i])) + g_normal[i].xy * vec2(k, 1.0) : vec2(0.0);
    }
    if (!on[0] || !on[1]) return;
    float segment = ribbon_angle(sc[0], sc[1], k);
    float at0 = segment, at1 = segment;
    if ((bits & 3u) != 0u && (bits & 4u) != 0u && on[2]) at0 = ribbon_join(ribbon_angle(sc[2], sc[0], k), segment, bits);
    if ((bits & 3u) != 0u && (bits & 8u) != 0u && on[3]) at1 = ribbon_join(segment, ribbon_angle(sc[1], sc[3], k), bits);
    vec2 e0 = ribbon_offset(at0, g_normal[0].z, bits), e1 = ribbon_offset(at1, g_normal[1].z, bits);
    e0.x *= k;
    e1.x *= k;
    vec2 q[4] = vec2[4](sc[0] + e0, sc[1] + e1, sc[0] - e0, sc[1] - e1);
    for (int i = 0; i < 4; i++) {
        float z = c[i & 1].z;
        p[i] = vec3((q[i].x - u.offset.x) * z / u.projection.x, (q[i].y - u.offset.y) * z / u.projection.y, z);
    }
    float zmin = min(c[0].z, c[1].z), r = max(length(e0), length(e1));
    z_near = min(r * zmin / u.projection.y, zmin - 1.0);
    n = vec3(0.0, 0.0, -1.0);
    triangle(0, 1, 2);
    triangle(1, 3, 2);
}
void main() {
    uint code = g_color[0].a, flags = g_uvf[0].z;
    // A blended instance: textured, modulated, semi-transparent.
    if (u.instance_blend.x != 0) code = (code | 6u) & ~1u;
    // Semi-transparent polygons draw at their translucent markers.
    if (u.translucent != 2 && ((code & 2u) != 0u) != (u.translucent != 0)) return;
    pcode = code;
    bool quad = (flags & 1u) != 0u, twosided = (flags & 2u) != 0u;
    for (int i = 0; i < 4; i++) {
        p[i] = u.vertex_snap != 0 ? floor(g_pos[i]) : g_pos[i]; // smooth: sub-unit positions end to end
        lcl[i] = g_local[i];
        uv[i] = vec2(g_uvf[i].xy);
        col[i] = vec3(g_color[i].rgb);
    }
    // An animated material: the offset the game's effect writes into the
    // polygon's UV bytes this frame, added per vertex with the bytes' wrap.
    effect = g_effect[0];
    if (effect != 0u && int(effect) < u.uv_count) {
        for (int i = 0; i < 4; i++) uv[i] = vec2((g_uvf[i].xy + uvec2(uv_effects[effect].offset.xy)) & 255u);
    } else effect = 0u;
    tpage = g_page[0].x;
    clut = g_page[0].y;
    // A blended instance's mode replaces the polygon's own bits.
    if (u.instance_blend.x != 0) tpage = (tpage & ~0x60u) | uint(u.instance_blend.y);
    if (u.override_texture.z != 0) { tpage |= uint(u.override_texture.x); clut = (uint(u.override_texture.y) + clut) & 0xffffu; }
    if ((flags & 8u) != 0u) { sprite_main(); return; }
    if ((flags & 32u) != 0u) { ribbon_main(); return; }
    if (u.objects != 0) { objects_main(flags, quad, twosided); return; }
    // An instance in one colour (render.h RENDER_OVERRIDE_COLOR: the floor trigger marker's shade).
    if (u.override_color.w != 0) for (int i = 0; i < 4; i++) col[i] = vec3(u.override_color.rgb);
    // Sort depth: the largest vertex SZ (the GTE saturates to 0..65535).
    float zmax = max(max(p[0].z, p[1].z), p[2].z);
    if (quad) zmax = max(zmax, p[3].z);
    int sz = int(clamp(floor(zmax), 0.0, 65535.0));
    float zmin = min(min(p[0].z, p[1].z), min(p[2].z, quad ? p[3].z : p[2].z));
    for (int i = 0; i < 4; i++) s[i] = zmin > 0.0 ? floor(screen(p[i])) : vec2(0.0);
    // Translucent room polygons the game already kept (its back-face and
    // ordering-table tests, its UV halving decision).
    if (u.forced.x != 0) {
        if (u.forced.y != 0) {
            for (int i = 0; i < 4; i++) uv[i] = floor(uv[i] * 0.5);
            tpage = (tpage - 1u) & 0xffffu;
            halved = 1u;
        }
    } else {
        // A wall the game's mask cuts, drawn all the same (RENDER_SEE_SOLID) or see-through: its black outside (not a raw
        // texture, every vertex colour at most the shade in see.w's bits 8-15, gameplay_walls_outside_shade) is never
        // drawn; drawn solid, its back faces are (its inside, where the outside faced the camera).
        if (u.see.w != 0 && (code & 1u) == 0u) {
            vec3 m = max(max(col[0], col[1]), max(col[2], quad ? col[3] : col[2]));
            if (max(max(m.r, m.g), m.b) <= float((uint(u.see.w) >> 8) & 255u)) return;
        }
        if ((u.see.w & 255) == 3) twosided = true;
        float a0 = facing(0, 1, 2, zmin);
        float a1 = !quad ? a0 : facing(3, 2, 1, zmin);
        // Such a wall's faces seen from behind: their baked light is their front's (a doorway's pool on a reveal, a
        // lamp's on a lintel), which the game never shows from here; capped at the room's wall shade (see.w's bits
        // 16-23, gameplay_walls.c pc_gameplay_walls_back) they read as the wall's unlit inside, not a pale slab.
        if (u.see.w != 0 && !(a0 > 0.0 || (quad && a1 > 0.0))) {
            float back = float((uint(u.see.w) >> 16) & 255u);
            for (int i = 0; i < 4; i++) col[i] = min(col[i], vec3(back));
        }
        // See-through cut walls: a wall the game cuts shows both faces (its inside is a back face from out here); of one
        // the cutaway angle keeps only the back faces (the room list drew the rest).
        if (u.see.x != 0) {
            bool front = a0 > 0.0 || (quad && a1 > 0.0);
            if ((u.see.w & 255) == 2 && (front || twosided)) return;
            twosided = true;
        }
        // (Smooth: a polygon that faces the camera at the positions it is drawn at stays, so the sliver the PS1's whole-pixel NCLIP of 0 keeps
        // is kept without snapping anything.)
        if (!twosided && a0 < 0.0 && (!quad || a1 < 0.0)
            && (u.vertex_snap != 0 || (facing_exact(0, 1, 2, zmin) < 0.0 && (!quad || facing_exact(3, 2, 1, zmin) < 0.0)))) return;
        // Ordering-table range.
        int bucket = sz >> 2;
        if (bucket < u.rules.x) return;
        bucket += u.rules.w;
        if (bucket < u.rules.x || bucket >= u.rules.y) return;
        // The PS1 paints the room back to front by bucket; within a bucket
        // the polygon linked first paints last (linking at the bucket's head).
        order_key = (uint(clamp(bucket, 0, 16383)) << 10)
            | min(uint(((u.order & 0xffffff) + gl_PrimitiveIDIn) >> (u.order >> 24)), 1023u);
        // Distance UV halving, except for polygons the PS1 subdivides.
        bool subdivided = false;
        if (u.split.x != 0 && u.split.y - (sz >> 9) > 0 && zmin > 0.0) {
            float area = a0;
            if (!quad && area < 0.0) area = -area;
            if (quad && area < 0.0 && !twosided) area = a1;
            subdivided = area < 0.0 || area >= 512.0;
        }
        if (!subdivided && bucket >= u.rules.z) {
            for (int i = 0; i < 4; i++) uv[i] = floor(uv[i] * 0.5);
            tpage = (tpage - 1u) & 0xffffu;
            halved = 1u;
        }
    }
    if (u.tint != vec4(0.0)) {
        for (int i = 0; i < 4; i++) {
            vec3 c = col[i];
            if (u.tint.w != 0.0) {
                float grey = (c.r * 5.0 + c.g * 9.0 + c.b * 2.0) / 16.0;
                c = clamp(floor(c + (grey - c) * u.tint.w / 4096.0), 0.0, 255.0);
            }
            col[i] = clamp(c + u.tint.xyz, 0.0, 255.0);
        }
    }
    // The room dim changes the texture palettes at x=768 in CLUT slots 0–2.
    uint clut_row = (clut >> 6) & 511u;
    if (u.gain.xyz != vec3(1.0) && (pcode & 5u) == 4u && ((tpage >> 7) & 3u) < 2u
        && clut_row >= 224u && clut_row < 227u && (clut & 63u) >= 48u) {
        for (int i = 0; i < 4; i++)
            col[i] = clamp(col[i] * u.gain.xyz, 0.0, 255.0);
    }
    // View-space normal facing the camera, as gpu_hw.c reconstructs it.
    n = u.normal_matrix * g_normal[0];
    float length_ = length(n);
    n = length_ > 1e-6 ? n / length_ : vec3(0.0, 0.0, -1.0);
    bool flip = dot(n, p[0]) > 0.0;
    if (flip) n = -n;
    for (int i = 0; i < 4; i++) { // (the same for all four where the polygon has one normal: g_normal[i] is g_normal[0])
        vec3 t = u.normal_matrix * g_normal[i];
        float l = length(t);
        t = l > 1e-6 ? t / l : vec3(0.0, 0.0, -1.0);
        vertex_normal[i] = flip ? -t : t;
    }
    corner_normals = true;
    cutaway_test(quad);
    occlusion_test(quad);
    tri_edges = quad ? 6 : 7;
    triangle(0, 1, 2);
    tri_edges = 5;
    if (quad) triangle(1, 3, 2);
}
