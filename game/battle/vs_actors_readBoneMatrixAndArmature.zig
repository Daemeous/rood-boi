//! Matrix and armature lookup for an actor part (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c).
const psx = @import("common").psx;
const v = @import("views_38C1C");
const weapon_records = @import("weapon_records.zig");
const c = @import("c_38C1C");

/// orig: vs_actors_readBoneMatrixAndArmature (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c)
/// Copies an actor part's matrix to `outMatrix` and its armature's first value to `outArmature`.
pub fn vs_actors_readBoneMatrixAndArmature(actorSlot: c_int, armatureIndex: c_int, outMatrix: ?*anyopaque, outArmature: [*c]c_int) callconv(.c) c_int {
    // ROOD_PC: an empty actor slot gives NULL here; the PS1 copies the matrix from address 0 (zeroes).
    const matrix = c.vs_actors_resolveBoneMatrix(actorSlot, armatureIndex, psx.cptr(c.MATRIX, v.g.vs_actors_boneMatrixScratch()));
    const src: *align(1) const v.MATRIX = if (matrix != null) @ptrCast(matrix) else psx.absent(v.MATRIX, @src());
    const m = src.*;
    const dst: *align(1) v.MATRIX = @ptrCast(outMatrix.?);
    dst.* = m;

    const actor = psx.at(v.g.vs_actors_actorRecords(), actorSlot).*;
    if (actor == null) {
        const objSlot = psx.at(v.g.vs_field_gimmickInstances(), actorSlot).*;
        if (objSlot == null) return 0;
        const obj: *v.D_800F4538_t = @ptrCast(objSlot.?);
        outArmature.* = psx.at(&psx.get(obj.instance.model).?.armatures, armatureIndex).length;
        return 0;
    }

    if (armatureIndex == 0xFF) {
        outArmature.* = 0;
    } else if ((armatureIndex & 0xF0) == 0x40) {
        const model = weapon_records.of(v.g.vs_battle_wepModels(), actorSlot, 0);
        if (model == null) return 0;
        const offsets: *v.vs_actors_ShpModel = @ptrCast(psx.get(model.?.offsets).?);
        outArmature.* = psx.at(&offsets.armatures, armatureIndex -% 0x3F).length;
    } else {
        outArmature.* = psx.at(&psx.get(actor.?.instance.model).?.armatures, armatureIndex).length;
    }
    return 0;
}
