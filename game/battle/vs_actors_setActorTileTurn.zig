//! Turns a battle actor toward a tile (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");
const c = @import("c_40564");

/// orig: vs_actors_setActorTileTurn (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Sets actor `slot`'s turn toward the tile `target` names: at once (mode 0), over a turn count (mode -1, scaled by rate), or with a fixed count (other modes).
pub fn vs_actors_setActorTileTurn(slot: c_int, target: ?*v.func_8006EBF8_t_fields, mode: c_int, rate: c_int) callconv(.c) void {
    const actor = psx.at(v.g.vs_actors_actorRecords(), slot).* orelse return;
    const t = target.?;

    var angle: c_int = @as(c_int, psx.getBits(t, "unk0_0")) -% @as(c_int, actor.instance.currentTileX);
    const dz: c_int = @as(c_int, psx.getBits(t, "unk0_16")) -% @as(c_int, actor.instance.currentTileZ);

    if (angle == 0 and dz == 0) {
        angle = @as(c_int, psx.getBits(t, "unk0_24")) *% 16;
    } else {
        angle = 0xC00 -% fixed_angle.atan2Angle(dz, angle);
        angle = @rem(angle, 4096);
    }

    angle -%= @as(c_int, actor.instance.facing);

    if (angle >= 4096 / 2) {
        angle -%= 4096;
    }
    if (angle < -4096 / 2) {
        angle +%= 4096;
    }

    actor.instance.facingDelta = psx.conv(i16, angle);
    actor.instance.rotationStepX = 0;
    actor.instance.rotationStepZ = 0;

    if (angle == 0) return;

    turn: {
        if (mode == 0) {
            actor.instance.turnFrames = 0;
            break :turn;
        }
        if (mode == -1) {
            if (angle < 0) {
                angle = -%angle;
            }
            angle *%= rate;
            actor.instance.turnFrames = psx.conv(u16, @divTrunc(angle, 4096));
            if ((angle & 0xFFF) != 0) {
                actor.instance.turnFrames = psx.conv(u16, @divTrunc(angle, 4096) +% 1);
            }
            if (actor.instance.turnFrames == 0) {
                break :turn;
            }
            return;
        }
        actor.instance.turnFrames = psx.conv(u16, mode);
        return;
    }

    actor.instance.facing = psx.conv(i16, (@as(c_int, actor.instance.facing) +% @as(c_int, actor.instance.facingDelta)) & 0xFFF);
}
