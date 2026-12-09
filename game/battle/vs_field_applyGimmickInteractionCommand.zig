//! Battle camera-object setup for the acting actor's tile: the mode 2 hold, the mode 1 step, and the normal move (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const objectInfo = @import("gimmick_object_info.zig").objectInfo;
const std = @import("std");
const common = @import("common");
const psx = common.psx;
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

/// orig: vs_field_applyGimmickInteractionCommand (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Sets up the object of the acting actor's tile: mode 2 holds it, mode 1 places it one tile over, otherwise it turns it one step.
pub fn vs_field_applyGimmickInteractionCommand(actor: ?*v.D_800F4538_t, mode: c_int) callconv(.c) void {
    // The C reads the object pointer before the mode tests; the element index is not bounded.
    const object: ?*v.D_800F45E0_t = psx.at(v.g.vs_field_gimmickInstances(), v.g.vs_field_interactingGimmickId().*).*;

    if (mode == 2) {
        const obj = object.?;
        switch (objectInfo(obj).flags.objectId) {
            0, 1 => obj.mode = 0xF9,
            2 => obj.mode = 0xFF,
            3 => obj.mode = 0xFE,
            else => {},
        }
        objectInfo(obj).supportIndex = 0;
        _ = c.vs_battle_aiRemoveAiTileOccupant(@ptrCast(obj));
        return;
    }

    if (mode == 1) {
        const act = actor.?;
        var step: c_int = 1;
        var x: c_int = @as(c_int, act.instance.currentTileX);
        var z: c_int = @as(c_int, act.instance.currentTileZ);
        if (v.g.vs_field_gimmickInteractionDirection().* < 2) {
            step = -1;
        }
        if ((v.g.vs_field_gimmickInteractionDirection().* & 1) != 0) {
            x +%= step;
        } else {
            z +%= step;
        }
        step = v.g.vs_field_gimmickInteractionDirection().*;
        const obj = object.?;
        obj.tileX = psx.conv(u8, x);
        obj.tileZ = psx.conv(u8, z);
        obj.positionX = psx.conv(i16, (x << 7) +% 0x40);
        obj.positionZ = psx.conv(i16, (z << 7) +% 0x40);
        obj.rotationY = psx.conv(i16, (@as(c_int, obj.rotationY) +% (step << 10)) & 0xFFF);
        // Uninitialised in the original; the callee fills both entries.
        var points = std.mem.zeroes([2]v.SVECTOR);
        _ = c.vs_actors_anchorPoint(@as(c_int, obj.parent), @as(c_int, 0xF0), psx.cptr(c.SVECTOR, &points[0]), @as(c_int, 1));
        _ = c.vs_actors_anchorPoint(@as(c_int, obj.parent), @as(c_int, 0xF1), psx.cptr(c.SVECTOR, &points[1]), @as(c_int, 1));
        obj.positionY = psx.conv(i16, @divTrunc(@as(c_int, points[0].vy) +% points[1].vy, 2) +% 0x3C);
        obj.mode = 0xFC;
        obj.velocityY = 0x18;
        obj.parent = 0xFF;
        psx.setBits(act, "isCarrying", 0);
        return;
    }

    // object == NULL short-circuits: the actor is only dereferenced here.
    if (object == null or psx.getBits(object.?, "unk9_0") != 0) {
        const act = actor.?;
        _ = c.vs_actors_playActorAnimation(@as(c_int, act.instance.slot), @as(c_int, 1), @as(c_int, 0), @as(c_int, 8));
        return;
    }

    const act = actor.?;
    const obj = object.?;
    _ = c.vs_battle_aiReleaseAiDestinationTile(@as(c_int, obj.tileX), @as(c_int, obj.tileZ));
    _ = c.vs_battle_aiRemoveAiTileOccupant(@ptrCast(obj));
    if (objectInfo(obj).flags.interaction == 2) {
        _ = c.vs_battle_aiRemoveAiTileOccupant(@ptrCast(obj));
    }

    var step: c_int = -0x80;
    if (v.g.vs_field_gimmickInteractionDirection().* < 2) {
        step = 0x80;
    }
    if ((v.g.vs_field_gimmickInteractionDirection().* & 1) != 0) {
        obj.slideX = psx.conv(i16, @as(c_int, obj.slideX) +% step);
    } else {
        obj.slideZ = psx.conv(i16, @as(c_int, obj.slideZ) +% step);
    }

    const facing: c_int = (@as(c_int, psx.conv(u16, obj.rotationY)) +% ((4 -% v.g.vs_field_gimmickInteractionDirection().*) << 10)) & 0xFFF;
    var direction: c_int = facing +% 0x200;
    direction &= 0xFFF;
    obj.rotationY = psx.conv(i16, facing);
    direction = @divTrunc(direction, 1024);
    obj.rotationY = psx.conv(i16, direction *% 1024);
    obj.tileX = 0xFF;
    obj.mode = 8;
    obj.parent = act.instance.slot;
    act.instance.attachment.interactingGimmickId = psx.conv(u8, v.g.vs_field_interactingGimmickId().*);
    psx.setBits(act, "isCarrying", 1);
}
