//! Clears the per-slot fields of a battle actor slot (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");

/// orig: vs_actors_resetActorRunMomentum (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Clears the timer, the counter and one flag of battle slot `arg0`, if the slot is occupied.
pub fn vs_actors_resetActorRunMomentum(arg0: c_int) callconv(.c) void {
    // No bounds check: the C indexes vs_actors_actorRecords with arg0 unchecked.
    const temp_a0 = psx.at(v.g.vs_actors_actorRecords(), arg0).*;
    if (temp_a0) |a| {
        a.momentumDistance = 0;
        a.runFrames = 0;
        psx.setBits(a, "isRunning", 0);
    }
}
