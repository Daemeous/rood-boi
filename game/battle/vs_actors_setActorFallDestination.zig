//! Places an actor's position record at a signed offset from its position, with the offsets' signs from the input record (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const psx = @import("common").psx;
const v = @import("views_3A1A0");

/// orig: vs_actors_setActorFallDestination (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Sets the actor's secondary position to its position moved by 63 on each axis, negated where the input's component is negative.
pub fn vs_actors_setActorFallDestination(arg0: ?*v.D_800F4538_t, arg1: ?*v.vs_actors_FallDirection) callconv(.c) void {
    const actor = arg0.?;
    const offsets = arg1.?;

    var var_a2: c_int = 0x3F;
    var var_a3: c_int = 0x3F;
    if (offsets.directionX < 0) {
        var_a2 = -0x3F;
    }
    if (offsets.directionZ < 0) {
        var_a3 = -0x3F;
    }

    actor.destinationMode = 1;
    // (u_short) cast of the position component: zero-extended before the int addition.
    actor.destinationX = psx.conv(i16, @as(c_int, psx.conv(u16, actor.instance.position.vx)) +% var_a2);
    actor.destinationZ = psx.conv(i16, @as(c_int, psx.conv(u16, actor.instance.position.vz)) +% var_a3);
}
