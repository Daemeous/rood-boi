//! Clears the battle flags and the scratch block of every live actor slot (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_actors_resetAllActorMovement (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Resets the flags and the scratch block of every non-empty actor slot.
pub fn vs_actors_resetAllActorMovement() callconv(.c) void {
    const actors = v.g.vs_actors_actorRecords();
    var i: c_int = 0;
    while (i < 17) : (i +%= 1) {
        const actor = actors[@intCast(i)] orelse continue;

        if (psx.getBits(actor, "isCarrying") != 0) {
            psx.setBits(actor, "isCarrying", 0);
        }

        actor.instance.jumpCountdown = 0;
        psx.setBits(actor, "actionLocked", 0);
        psx.setBits(&actor.instance, "supportLayer", 0);
        psx.setBits(&actor.instance, "placementLayer", 0);
        psx.setBits(&actor.instance, "locomotionState", 0);
        psx.setBits(&actor.instance, "movementPending", 0);
        psx.setBits(actor, "isRunning", 0);
        psx.setBits(&actor.instance, "movementMode", 0);

        _ = c.memset(
            @as(?*anyopaque, @ptrCast(&actor.turnState)),
            @as(c_int, 0),
            @as(usize, @sizeOf(v.D_800F4538_unk1848)),
        );
    }
}
