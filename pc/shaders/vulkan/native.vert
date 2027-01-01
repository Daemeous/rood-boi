#version 450
#extension GL_GOOGLE_include_directive : require
// Native lists (render.c): each vertex into GTE view space, through its
// bone's model-to-world transform and then the camera; the geometry stage
// applies the PS1 rules. World first (not one composed model-view matrix):
// coincident vertices of different groups (a room's groups, integer world
// positions) come out bit-identical, so no seam opens between them.
#include "native_common.glsl"
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in uvec4 a_color; // r, g, b, GPU code
layout(location = 3) in uvec4 a_uvf; // u, v, polygon flags, bone
layout(location = 4) in uvec2 a_page; // tpage, clut
layout(location = 5) in uint a_bias; // ordering-table bias (objects)
layout(location = 6) in uint a_effect; // animated material (uv_effects entry, 0: none)
layout(location = 7) in uint a_scope; // emissive scope bits (render_mesh_emissive_scope)
layout(location = 8) in uint a_variant; // material variant (materials by object: render_mesh_variants)
layout(location = 9) in uint a_image; // the image its key cells are read by (render_polygon.image; 0 none)
// Model -> world per bone: three rotation columns, then the translation.
layout(std430, binding = 1) readonly buffer Bones {
    vec4 bones[];
};
layout(location = 0) out vec3 g_pos;
layout(location = 1) out vec3 g_normal;
layout(location = 2) flat out uvec4 g_color;
layout(location = 3) flat out uvec4 g_uvf;
layout(location = 4) flat out uvec2 g_page;
layout(location = 5) flat out uint g_bias;
layout(location = 6) flat out uint g_effect;
layout(location = 7) flat out uint g_scope;
layout(location = 8) flat out uint g_variant;
layout(location = 9) out vec3 g_local; // the vertex in its bone's model space (material detail's object-local projection)
layout(location = 10) flat out uint g_image;
void main() {
    uint b = min(a_uvf.w, 63u);
    mat3 rotation = mat3(bones[b * 4u].xyz, bones[b * 4u + 1u].xyz, bones[b * 4u + 2u].xyz);
    vec3 world = rotation * a_pos + bones[b * 4u + 3u].xyz;
    g_pos = vec3(dot(u.cam_rows[0].xyz, world) + u.cam_rows[0].w, dot(u.cam_rows[1].xyz, world) + u.cam_rows[1].w,
                 dot(u.cam_rows[2].xyz, world) + u.cam_rows[2].w);
    g_normal = a_normal;
    g_color = a_color;
    g_uvf = a_uvf;
    g_page = a_page;
    g_bias = a_bias;
    g_effect = a_effect;
    g_scope = a_scope;
    g_variant = a_variant;
    g_image = a_image;
    // The bind pose's frame where the instance has one (u.detail.w: its first vec4): one frame across the bones' seams.
    g_local = u.detail.w > 0.0 ? a_pos + bones[uint(u.detail.w) + b].xyz : a_pos;
}
