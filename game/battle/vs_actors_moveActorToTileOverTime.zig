//! Sets a battle slot's tile and facing from a position record, and its state
//! (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");
const c = @import("c_40564");

/// orig: vs_actors_moveActorToTileOverTime (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Stores arg2 as the slot's state and moves the slot to the tile and facing in `fields`.
pub fn vs_actors_moveActorToTileOverTime(arg0: c_int, arg1: ?*v.func_8006EBF8_t_fields, arg2: c_int, arg3: c_int) callconv(.c) void {
    const temp_s0 = psx.at(v.g.vs_actors_actorRecords(), arg0).*;

    if (temp_s0) |s| {
        s.routeMoveRate = psx.conv(u16, arg2);

        if (arg2 == 0 and arg3 == 0) {
            c.vs_actors_setActorTileTranslation(arg0, @ptrCast(arg1), -1, 0);

            var temp_a1: c_int = @as(c_int, psx.getBits(arg1.?, "unk0_24"));
            temp_a1 *%= 0x10;
            temp_a1 = @rem(temp_a1, 0x1000);
            temp_a1 -%= @as(c_int, s.instance.facing);

            c.vs_actors_setActorYawTurn(arg0, psx.conv(c_short, temp_a1), 0);
            psx.setBits(s, "routePhase", 0);
        } else {
            c.vs_actors_setActorTileTurn(arg0, @ptrCast(arg1), arg3, @as(c_int, s.turnRate));
            psx.setBits(s, "routePhase", 1);
        }

        s.instance.currentTileX = psx.getBits(arg1.?, "unk0_0");
        s.instance.currentTileLayer = psx.getBits(arg1.?, "unk0_8");
        s.instance.currentTileZ = psx.getBits(arg1.?, "unk0_16");
        psx.setBits(s, "routeUsesDuration", 1);
    }
}
