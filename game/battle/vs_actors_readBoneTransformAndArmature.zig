//! Bone matrix and armature lookup for a battle model (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const v = @import("views_30DB0");

/// orig: vs_actors_readBoneTransformAndArmature (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Copies bone `bone` of model `index` to `out_matrix` and its armature's first word to `out_armature`.
pub fn vs_actors_readBoneTransformAndArmature(index: c_int, bone: c_int, out_matrix: ?*v.MATRIX, out_armature: [*c]c_uint) callconv(.c) void {
    var model: ?*v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), index).*;
    if (model == null) {
        const alt: ?*v.D_800F45E0_t = psx.at(v.g.vs_field_gimmickInstances(), index).*;
        if (alt == null) return;
        model = @ptrCast(alt);
    }
    const m = model.?;
    out_matrix.?.* = psx.at(&m.bones, bone).*;
    const shape = psx.get(m.instance.model).?;
    out_armature[0] = psx.conv(c_uint, psx.at(&shape.armatures, bone).length);
}
