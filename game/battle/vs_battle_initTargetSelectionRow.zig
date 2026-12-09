//! Fills one battle item's limb-name entry from its source row (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_battle_initTargetSelectionRow (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Clears battle item `arg0` and sets its kind, timing and limb name from source row `arg0`.
pub fn vs_battle_initTargetSelectionRow(arg0: c_int, arg1: c_int, arg2: c_int) callconv(.c) ?*v.D_800EB9B8_unk990 {
    const base = v.g.vs_battle_targetSphere().*.?;
    const item = psx.at(&base.labels, arg0);
    const src = psx.at(base.targetList0.?, arg0);

    c.vs_battle_rMemzero(item, @sizeOf(v.D_800EB9B8_unk990));
    item.state = psx.conv(u8, arg1);
    item.offsetY = psx.conv(u8, @as(c_int, arg2) *% 11 +% 32);
    const temp_v1: i32 = src.positionZAndPad;
    item.worldPosition.words[0] = src.positionXY;
    item.worldPosition.words[1] = temp_v1;

    if (arg1 == 2) {
        item.screenX = 320;
        // Skip the limb name's first byte.
        const limb: [*c]u8 = @ptrCast(v.g.vs_battle_limbNames()[src.kind]);
        item.limbName = @ptrCast(limb + 1);
    } else {
        item.screenX = -72;
        item.limbName = v.g.vs_battle_limbNames()[src.kind];
        item.fade = 1;
    }
    return item;
}
