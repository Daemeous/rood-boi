//! Moves a battle actor by its velocity, updates its tile, and selects its movement animation (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_38C1C");
const c = @import("c_38C1C");

/// orig: vs_actors_applyActorFlightMovement (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c)
/// Advances an actor by its velocity, sets its flag bit 21, and picks its movement animation.
pub fn vs_actors_applyActorFlightMovement(actor: ?*v.D_800F4538_t) callconv(.c) void {
    const a = actor.?;
    const speed: c_int = psx.conv(c_int, a.turnState.distance);

    const dvx: c_int = @divTrunc(@as(c_int, a.turnState.step.vx) *% speed, 0x1000000);
    const dvy: c_int = @divTrunc(@as(c_int, a.turnState.step.vy) *% speed, 0x1000000);
    const dvz: c_int = @divTrunc(@as(c_int, a.turnState.step.vz) *% speed, 0x1000000);

    a.instance.position.vx = psx.conv(i16, @as(c_int, a.instance.position.vx) +% dvx);
    a.instance.position.vy = psx.conv(i16, @as(c_int, a.instance.position.vy) +% dvy);
    a.instance.position.vz = psx.conv(i16, @as(c_int, a.instance.position.vz) +% dvz);

    a.instance.currentTileX = psx.conv(u8, @divTrunc(@as(c_int, a.instance.position.vx), 128));
    a.instance.currentTileZ = psx.conv(u8, @divTrunc(@as(c_int, a.instance.position.vz), 128));

    // *(u_int*)((char*)actor + 8) |= 0x200000: a 32-bit access at byte 8, unaligned as the C has it.
    const flags = psx.bitsAt(u32, &a.instance._bits_skip, 0);
    flags.* |= 0x200000;

    c.vs_actors_turnActorToOverTime(a.instance.slot, a.turnState.facing, 12);

    var animation: c_int = 1;
    if (speed > 0) {
        if (dvy < -2) {
            animation = 32;
        } else {
            animation = 31;
            if (dvy >= 3) animation = 34;
        }
        if (speed >= 12) animation +%= 6;
    }

    if (@as(c_int, a.animationId) != animation) {
        c.vs_actors_playActorAnimation(a.instance.slot, animation, 0, 4);
    }
}
