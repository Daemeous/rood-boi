//! Splits an actor's pending X, Z and Y offsets into whole units for an SVECTOR
//! (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");

/// orig: vs_actors_consumeActorMovementOffset (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Moves whole units (4096 each) of the actor's pending X, Z and Y offsets into the vector, capping each step at 8 and carrying the rest.
pub fn vs_actors_consumeActorMovementOffset(arg0: ?*v.vs_battle_actor, arg1: ?*v.SVECTOR) callconv(.c) void {
    const actor = arg0.?;
    const vec = arg1.?;

    if (actor.commandArg0 < 0) {
        if (actor.commandArg0 >= -0x7FFF) {
            vec.vx = psx.conv(i16, @divTrunc(actor.commandArg0, 4096));
            actor.commandArg0 = 0;
        } else {
            vec.vx = -8;
            actor.commandArg0 +%= 0x8000;
        }
    } else if (actor.commandArg0 <= 0x7FFF) {
        vec.vx = psx.conv(i16, @divTrunc(actor.commandArg0, 4096));
        actor.commandArg0 = 0;
    } else {
        vec.vx = 8;
        actor.commandArg0 -%= 0x8000;
    }

    if (actor.commandArg1.s32 < 0) {
        if (actor.commandArg1.s32 >= -0x7FFF) {
            vec.vz = psx.conv(i16, @divTrunc(actor.commandArg1.s32, 4096));
            actor.commandArg1.s32 = 0;
        } else {
            vec.vz = -8;
            actor.commandArg1.s32 +%= 0x8000;
        }
    } else if (actor.commandArg1.s32 <= 0x7FFF) {
        vec.vz = psx.conv(i16, @divTrunc(actor.commandArg1.s32, 4096));
        actor.commandArg1.s32 = 0;
    } else {
        vec.vz = 8;
        actor.commandArg1.s32 -%= 0x8000;
    }

    if (actor.commandArg2 < 0) {
        if (actor.commandArg2 >= -0x7FFF) {
            vec.vy = psx.conv(i16, @divTrunc(actor.commandArg2, 4096));
            actor.commandArg2 = 0;
        } else {
            vec.vy = -8;
            actor.commandArg2 +%= 0x8000;
        }
    } else if (actor.commandArg2 <= 0x7FFF) {
        vec.vy = psx.conv(i16, @divTrunc(actor.commandArg2, 4096));
        actor.commandArg2 = 0;
    } else {
        vec.vy = 8;
        actor.commandArg2 -%= 0x8000;
    }
}
