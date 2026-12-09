//! Stages a battle action request into the vs_battle_targetSphere block (pc/src/game/BATTLE/BATTLE.PRG/573B8.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_573B8");

/// orig: vs_battle_setSphereVolumes (pc/src/game/BATTLE/BATTLE.PRG/573B8.c)
/// Copies the request `arg0` into the block, then `arg1` (or clears it) with the flags and values given.
pub fn vs_battle_setSphereVolumes(arg0: ?*v.func_800C1564_t, arg1: ?*v.func_800C1564_t, arg2: u8, arg3: ?*anyopaque) callconv(.c) void {
    const block = v.g.vs_battle_targetSphere().*.?;

    block.volumes[0] = arg0.?.*;

    if (arg0.?.kind != 1) {
        block.wirePhaseA = 0;
        block.wirePhaseC = 0;
    }

    if (v.g.vs_battle_reuseSphereVolumes().* != 0) {
        block.volumes[0].kind |= 0x80;
        block.volumes[1].kind = arg1.?.kind;
        v.g.vs_battle_reuseSphereVolumes().* = 0;
        return;
    }

    block.cursorOffset.words = .{ 0, 0 };
    block.wireShape = 0xF;

    if (arg1) |src| {
        block.volumes[1] = src.*;
        block.volumes[1].kind |= 0x80;
        block.areaTargetCount = arg2;
        block.targetList1 = @ptrCast(@alignCast(arg3));
        return;
    }

    block.volumes[1].kind = 0;
}
