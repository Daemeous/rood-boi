//! Sets a scene actor's spin speed and the timer that recentres it (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");

/// orig: vs_actors_setActorRotation (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Sets slot's spin speed from speed; timer 0 recentres now, -1 derives the time from the speed, any other value is the timer.
pub fn vs_actors_setActorRotation(slot: c_int, speed: ?*v.SVECTOR, timer: c_int) callconv(.c) void {
    const a: *v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), slot).*.?;
    const src = speed.?;

    a.instance.rotationStepX = src.vx;
    a.instance.facingDelta = src.vy;
    a.instance.rotationStepZ = src.vz;

    if (timer != 0 and timer != -1) {
        a.instance.turnFrames = psx.conv(u16, timer);
        return;
    }

    if (timer == -1) {
        const ax: c_int = @as(c_int, a.instance.rotationStepX);
        const ay: c_int = @as(c_int, a.instance.facingDelta);
        const az: c_int = @as(c_int, a.instance.rotationStepZ);

        var m: c_int = if (ax >= 0) ax else -%ax;
        const my: c_int = if (ay >= 0) ay else -%ay;
        if (m < my) m = my;
        const mz: c_int = if (az >= 0) az else -%az;
        if (m < mz) m = mz;

        m *%= @as(c_int, a.turnRate);
        a.instance.turnFrames = psx.conv(u16, @divTrunc(m, 4096));
        if ((m & 0xFFF) != 0) {
            a.instance.turnFrames = psx.conv(u16, @divTrunc(m, 4096) +% 1);
        }

        // unk18 is read back after the u16 store, as the C reads it.
        if (a.instance.turnFrames != 0) return;
    } else {
        a.instance.turnFrames = 0;
    }

    // recenter:
    a.instance.pitch = psx.conv(i16, @as(c_int, a.instance.pitch) +% @as(c_int, a.instance.rotationStepX));
    a.instance.facing = psx.conv(i16, @as(c_int, a.instance.facing) +% @as(c_int, a.instance.facingDelta));
    a.instance.roll = psx.conv(i16, @as(c_int, a.instance.roll) +% @as(c_int, a.instance.rotationStepZ));

    a.instance.pitch = psx.conv(i16, @as(c_int, a.instance.pitch) & 0xFFF);
    a.instance.facing = psx.conv(i16, @as(c_int, a.instance.facing) & 0xFFF);
    a.instance.roll = psx.conv(i16, @as(c_int, a.instance.roll) & 0xFFF);
}
