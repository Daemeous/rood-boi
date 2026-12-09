//! Moves an enemy actor to a tile, either keeping its facing or setting the tile's
//! position and a target angle (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");
const c = @import("c_40564");

/// orig: vs_actors_moveActorToTileAtRate (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Places enemy slot `arg0` on the tile described by `arg1`, turning it to face `arg1`'s angle when `arg2` and `arg3` are 0, else setting its move state.
pub fn vs_actors_moveActorToTileAtRate(arg0: c_int, arg1: ?*v.func_8006EBF8_t_fields, arg2: c_int, arg3: c_int) callconv(.c) void {
    // ROOD_PC: an empty enemy slot is skipped (the PS1 writes low RAM through NULL here).
    const actor: *v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), arg0).* orelse return;

    if (arg2 == 0 and arg3 == 0) {
        c.vs_actors_setActorTileTranslation(arg0, @ptrCast(arg1), -1, 0);

        var angle: c_int = @as(c_int, psx.getBits(arg1.?, "unk0_24"));
        angle <<= 4;
        angle = @rem(angle, 4096);
        angle -%= @as(c_int, actor.instance.facing);

        c.vs_actors_setActorYawTurn(arg0, psx.conv(i16, angle), 0);

        psx.setBits(actor, "routePhase", 0);
        actor.instance.currentTileX = psx.getBits(arg1.?, "unk0_0");
        actor.instance.currentTileLayer = psx.getBits(arg1.?, "unk0_8");
        actor.instance.currentTileZ = psx.getBits(arg1.?, "unk0_16");
    } else {
        if (arg3 == -1) {
            actor.routeTurnRate = actor.turnRate;
        } else {
            actor.routeTurnRate = psx.conv(u16, arg3);
        }

        if (arg2 == -1) {
            actor.routeMoveRate = actor.moveRate;
        } else {
            actor.routeMoveRate = psx.conv(u16, arg2);
        }

        c.vs_actors_setActorTileTurn(arg0, @ptrCast(arg1), -1, @as(c_int, actor.routeTurnRate));

        actor.routeTarget.vx = psx.conv(i16, @as(c_int, psx.getBits(arg1.?, "unk0_0")) *% 128 +% 64);
        actor.routeTarget.vz = psx.conv(i16, @as(c_int, psx.getBits(arg1.?, "unk0_16")) *% 128 +% 64);
        actor.routeTarget.vy = psx.conv(i16, c.vs_field_sampleActorSupportHeight(psx.cptr(c.SVECTOR, &actor.routeTarget), 0, 0, 1));

        if (psx.getBits(arg1.?, "unk0_24") == 0xFF) {
            actor.routeTarget.pad = -0x8000;
        } else {
            actor.routeTarget.pad = psx.conv(i16, @as(c_int, psx.getBits(arg1.?, "unk0_24")) *% 16);
        }

        psx.setBits(actor, "routePhase", 1);
        psx.setBits(actor, "routeUsesDuration", 0);
    }
}
