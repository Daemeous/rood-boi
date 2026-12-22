//! Sets the 0x5AC bit 18 flag on the battle actor in slot `arg0` (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");

/// orig: vs_actors_requestActorAnimationAdvance (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Sets flag advanceRequested on the battle actor in slot `arg0`, if the slot is occupied.
/// orig: vs_effects_signalActorEffectAnimation (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// vs_effects_signalActorEffectAnimation is the same code: the original's wrapper of it (the same body once inlined).
pub fn vs_actors_requestActorAnimationAdvance(arg0: c_int) callconv(.c) void {
    // arg0 is not checked against the 17 slots: the C does not check it either.
    const slot = psx.at(v.g.vs_actors_actorRecords(), arg0);
    if (slot.*) |actor| {
        psx.setBits(actor, "advanceRequested", 1);
    }
}
