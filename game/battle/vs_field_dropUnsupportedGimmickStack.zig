//! Battle slot bookkeeping: marks a slot's partner and walks the slot's object list (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const objectInfo = @import("gimmick_object_info.zig").objectInfo;
const psx = @import("common").psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_field_dropUnsupportedGimmickStack (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Flags slot `slot`, finds its partner slot and updates the candidates, then clears the objects listed under the slot.
pub fn vs_field_dropUnsupportedGimmickStack(slot: c_int) callconv(.c) void {
    // A crate that broke (vs_field_updateGimmickReactionAnimation, mode 0xF8) released its slot but kept its actor: when
    // that actor is removed (leaving the room) the slot is empty and nothing stands on it. The PS1 read low memory here.
    const owner: *v.D_800F45E0_t = psx.at(v.g.vs_field_gimmickInstances(), slot).* orelse return;
    objectInfo(owner).flags.isFalling = true;
    const listSlot: c_int = c.vs_field_findTopGimmickAtTile(@as(c_int, owner.tileX), @as(c_int, owner.tileZ), 0);
    const partner: c_int = c.vs_field_findGimmickBelow(@ptrCast(owner));

    if (partner != -1) {
        const target: *v.D_800F45E0_t = psx.at(v.g.vs_field_gimmickInstances(), partner).*.?;
        target.velocityY = 0;
        target.mode = 0xFC;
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
                    if (other.mode == 0 and
                        !objectInfo(other).flags.isFalling and
                        other.parent == 0xFF and
                        other.tileX == target.tileX and
                        other.tileLayer == target.tileLayer and
                        other.tileZ == target.tileZ and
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

        if (psx.getBits(&entry.instance, "movementMode") != 3) {
            @as(*align(1) c_int, @ptrCast(&entry.instance.rootMotion)).* = 0;
            @as(*align(1) c_int, @ptrCast(&entry.instance.rootMotion.vz)).* = 0;
            psx.setBits(&entry.instance, "movementMode", 3);
            if (entry.instance.slot != 0) {
                entry.destinationMode = 1;
                entry.destinationX = psx.conv(i16, entry.instance.currentTileX);
                entry.destinationZ = psx.conv(i16, entry.instance.currentTileZ);
            }
            entry.instance.jumpCountdown = 4;
        }

        i = @as(c_int, entry.instance.slot) +% 1;
        psx.setBits(&entry.instance, "locomotionState", 0);
        psx.setBits(&entry.instance, "movementPending", 0);
        psx.setBits(entry, "supportGimmick", 0);

        if (i == 1) {
            i = 2;
        }
    }
}
