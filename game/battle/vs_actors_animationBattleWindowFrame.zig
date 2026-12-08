//! Calls vs_actors_runAnimationEvents on battle slot `arg0` and keeps the slot's nextEventFrame and eventScript across the call (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_actors_animationBattleWindowFrame (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Calls vs_actors_runAnimationEvents on slot `arg0` and restores its nextEventFrame and eventScript afterwards.
pub fn vs_actors_animationBattleWindowFrame(arg0: c_int) callconv(.c) c_int {
    const slot = psx.at(v.g.vs_actors_actorRecords(), arg0).*.?;
    const s0: *v.D_800F4538_unkC54 = &slot.pose;

    const temp_s1 = s0.nextEventFrame;
    const temp_s2 = psx.get(s0.eventScript);
    const temp_v0 = c.vs_actors_runAnimationEvents(@ptrCast(slot), @ptrCast(s0), 3);
    s0.nextEventFrame = temp_s1;
    psx.put(&s0.eventScript, temp_s2);
    return temp_v0;
}
