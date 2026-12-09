//! Projecting an object's bone vertices (D2: 4B16C.s; oracle pc/src/actor_vertices.c).
const c = @import("c_actor_vertices");
const v = @import("views_actor_vertices");
const actors = @import("views_30DB0");
const psx = @import("common").psx;

const NativeMatrices = *const fn (?*const anyopaque, ?*const anyopaque, ?*const anyopaque) callconv(.c) void;

const ModelRenderContext = extern struct {
    projectedVertices: [768]u32,
    vertexDepths: [768]u32,
};
/// orig: vs_render_projectModelVertices (pc/src/actor_vertices.c)
/// Gives the native renderer the object's matrices, then projects its vertex
/// groups to screen positions and depths and returns the visibility word.
pub fn projectObjectVertices(object: [*]u8, matrices: [*c]c.MATRIX, near_clip: c_int, model: [*]u8) callconv(.c) c_int {
    _ = near_clip;
    if (psx.weak(NativeMatrices, "pc_object_native_matrices")) |hook| hook(object, matrices, model);
    const instance: *align(1) const actors.vs_actors_ModelInstance = @ptrCast(object);
    const header: *align(1) const actors.vs_actors_ShpModel = @ptrCast(model);
    const groups: [*c]const c_uint = @ptrCast(@alignCast(model + header.groupOffset));
    const vertices: [*c]const c.SVECTOR = @ptrCast(@alignCast(model + header.vertexOffset));
    const context: *ModelRenderContext = @ptrCast(v.g.vs_actors_modelRenderContext());
    return @bitCast(c.pc_project_bone_vertices(
        instance.nVertexGroups,
        groups,
        vertices,
        matrices,
        &context.projectedVertices,
        &context.vertexDepths,
    ));
}
