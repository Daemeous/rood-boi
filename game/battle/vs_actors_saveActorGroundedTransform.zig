//! Copies a battle actor's words at 0x1C and 0x5C into their shadow fields and
//! its 0x26 halfword into 0x52 (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");

/// orig: vs_actors_saveActorGroundedTransform (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Copies the words at 0x5C and 0x1C into 0x60 and 0x4C, the word at 0x5C into 0x1868 unless bit C_0 is set, and 0x26 into 0x52.
pub fn vs_actors_saveActorGroundedTransform(arg0: ?*v.D_800F45E0_t) callconv(.c) void {
    const a = arg0.?;
    const tile: i32 = @bitCast([4]u8{ a.tileX, a.tileLayer, a.tileZ, a.tileExtra });
    a.savedTile = tile;
    // The words at 0x1C and 0x20 land at 0x4C and 0x50 (the halfword at 0x52 is then taken from 0x26 below).
    a.lastPositionXY = @bitCast([2]i16{ a.positionX, a.positionY });
    a.lastPositionZ = a.positionZ;
    if (psx.getBits(a, "unkC_0") == 0) {
        a.savedPlacement = tile;
    }
    a.savedRotationY = a.rotationY;
}
