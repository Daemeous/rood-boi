//! Chooses the battle slot (vs_field_gimmickInstances) that best matches a given entry (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const objectInfo = @import("gimmick_object_info.zig").objectInfo;
const gimmickTile = @import("tile_target.zig").gimmickTile;
const psx = @import("common").psx;
const v = @import("views_30DB0");

/// orig: vs_field_findGimmickBelow (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Returns the index of the live slot with the same tag whose field 0x1E is the largest value not above arg0's, or -1.
pub fn vs_field_findGimmickBelow(arg0: ?*v.D_800F45E0_t) callconv(.c) c_int {
    var best: c_int = -0x7530;
    var result: c_int = -1;
    const tile: u32 = @bitCast(gimmickTile(arg0.?).*);

    var i: usize = 0;
    while (i < 16) : (i += 1) {
        const temp = v.g.vs_field_gimmickInstances()[i];
        if (temp != null and psx.getBits(temp.?, "unk8_0") == 0 and temp.?.mode == 0 and
            !objectInfo(temp.?).flags.isFalling and temp.?.parent == 0xFF and
            tile == @as(u32, @bitCast(gimmickTile(temp.?).*)))
        {
            const temp2: c_int = temp.?.positionY;
            if (@as(c_int, arg0.?.positionY) >= temp2 and best < temp2) {
                best = temp2;
                result = @intCast(i);
            }
        }
    }
    return result;
}
