//! Starts an actor's move over a distance in a direction, or stops it when the distance is zero (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const psx = @import("common").psx;
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

/// orig: vs_actors_beginActorJumpMovement (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Sets actor `index` moving over `distance` in `direction` (zero stops it), unless it is busy or already in a sequence.
pub fn vs_actors_beginActorJumpMovement(index: c_int, direction: c_int, distance: c_int) callconv(.c) void {
    // The C indexes vs_actors_actorRecords without a bounds check and dereferences the entry unguarded.
    const actor = psx.at(v.g.vs_actors_actorRecords(), index).*.?;

    if (psx.getBits(actor, "routePhase") != 0) return;
    if (psx.getBits(&actor.instance, "locomotionState") != 0) return;
    if (psx.getBits(&actor.instance, "movementMode") != 0) {
        c.vs_actors_setDirectMovement(index, direction, distance);
        return;
    }

    if (distance == 0) {
        psx.setBits(actor, "jumpProfileAndStarted", 0); // stopped
        _ = c.vs_actors_playActorAnimation(index, 0x2F, 0, 4);
        actor.instance.jumpCountdown = 6;
        psx.setBits(&actor.instance, "movementMode", 2);
    } else {
        const fast = @divTrunc(distance, 4096) >= @as(c_int, actor.runSpeed);
        const mode: u3 = if (fast) 2 else 1;
        psx.setBits(actor, "jumpProfileAndStarted", mode | (@as(u3, @intFromBool(fast)) << 2));
        actor.instance.jumpCountdown = 0;
        psx.setBits(&actor.instance, "movementMode", 1);
    }

    actor.turnState.mode = 7;
    actor.turnState.direction = psx.conv(u16, direction);
    actor.turnState.distance = psx.conv(u32, distance);
}
