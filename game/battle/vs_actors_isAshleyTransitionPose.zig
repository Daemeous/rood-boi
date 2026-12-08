//! Checks whether the first battle actor's animation is one of the two special animation ids (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const v = @import("views_30DB0");

/// orig: vs_actors_isAshleyTransitionPose (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Returns 1 when the first actor's animationId is 0x63 or 0xC7, else 0.
pub fn vs_actors_isAshleyTransitionPose() callconv(.c) c_int {
    const actor = v.g.vs_actors_actorRecords().*[0].?;
    const id: c_int = actor.animationId;
    if (id == 0x63) return 1;
    return @intFromBool(id == 0xC7);
}
