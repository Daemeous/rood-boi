//! Clears the state flags of a battle actor slot (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");

/// orig: vs_actors_clearActorMovementModes (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Clears the state flags of battle actor slot `arg0`, if the slot is filled.
pub fn vs_actors_clearActorMovementModes(arg0: c_int) callconv(.c) void {
    // The C indexes vs_actors_actorRecords without a bounds check: psx.at keeps that.
    const temp_a3 = psx.at(v.g.vs_actors_actorRecords(), arg0).*;
    const actor = temp_a3 orelse return;

    actor.instance.jumpCountdown = 0;
    psx.setBits(&actor.instance, "movementMode", 0);
    psx.setBits(actor, "actionLocked", 0);
    psx.setBits(&actor.instance, "poseState", 0);
    psx.setBits(&actor.instance, "locomotionState", 0);
    psx.setBits(&actor.instance, "movementPending", 0);
}
