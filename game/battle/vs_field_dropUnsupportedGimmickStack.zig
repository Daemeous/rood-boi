//! Battle slot bookkeeping: marks a slot's partner and walks the slot's object list (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const objectInfo = @import("gimmick_object_info.zig").objectInfo;
const psx = @import("common").psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_field_dropUnsupportedGimmickStack (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Flags slot `slot`, finds its partner slot and updates the candidates, then clears the objects listed under the slot.
pub fn vs_field_dropUnsupportedGimmickStack(slot: c_int) callconv(.c) void {
    const owner: *v.D_800F45E0_t = psx.at(v.g.vs_field_gimmickInstances(), slot).*.?;
    objectInfo(owner).flags.isFalling = true;
    const listSlot: c_int = c.vs_field_findTopGimmickAtTile(@as(c_int, owner.unk5C), @as(c_int, owner.unk5E), 0);
    const partner: c_int = c.vs_field_findGimmickBelow(@ptrCast(owner));

    if (partner != -1) {
        const target: *v.D_800F45E0_t = psx.at(v.g.vs_field_gimmickInstances(), partner).*.?;
        target.unk36 = 0;
        target.unk1A = 0xFC;
        c.vs_battle_aiRemoveAiTileOccupant(@ptrCast(target));

        if (objectInfo(target).flags.interaction == 2) {
            c.vs_battle_aiRemoveAiTileOccupant(@ptrCast(target));
        }

        var k: c_int = 0;
        while (k < 16) : (k +%= 1) {
            // k < 16: the slot count.
            if (psx.at(v.g.vs_field_gimmickInstances(), k).*) |other| {
                if (other != target and psx.getBits(other, "unk8_0") == 0) {
                    objectInfo(other).carrier = 0xFF;
                    if (other.unk1A == 0 and
                        !objectInfo(other).flags.isFalling and
                        other.unk12 == 0xFF and
                        other.unk5C == target.unk5C and
                        other.unk5D == target.unk5D and
                        other.unk5E == target.unk5E and
                        other.positionY <= target.positionY)
                    {
                        objectInfo(other).carrier = psx.conv(u8, partner);
                    }
                }
            }
        }
    }

    var i: c_int = 0;
    while (true) {
        const found_raw = c.vs_field_findActorAboveGimmick(@ptrCast(psx.at(v.g.vs_field_gimmickInstances(), listSlot).*), psx.conv(c_uint, i));
        const found: ?*v.D_800F4538_t = @ptrCast(@alignCast(found_raw));
        const entry = found orelse break;

        if (psx.getBits(&entry.unk0, "unkA_0") != 3) {
            @as(*align(1) c_int, @ptrCast(&entry.unk0.unk34)).* = 0;
            @as(*align(1) c_int, @ptrCast(&entry.unk0.unk34.vz)).* = 0;
            psx.setBits(&entry.unk0, "unkA_0", 3);
            if (entry.unk0.slot != 0) {
                entry.destinationMode = 1;
                entry.destinationX = psx.conv(i16, entry.unk0.currentTileX);
                entry.destinationZ = psx.conv(i16, entry.unk0.currentTileZ);
            }
            entry.unk0.unk11 = 4;
        }

        i = @as(c_int, entry.unk0.slot) +% 1;
        psx.setBits(&entry.unk0, "unkA_3", 0);
        psx.setBits(&entry.unk0, "unk9_6", 0);
        psx.setBits(entry, "unk5AC_28", 0);

        if (i == 1) {
            i = 2;
        }
    }
}
