//! Battle overlay unit 30DB0: stores a value in vs_actors_forceTransitionBlend (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const v = @import("views_30DB0");

/// orig: vs_actors_setActorTransitionMode (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Stores its argument in vs_actors_forceTransitionBlend, truncated to the global's width.
pub fn vs_actors_setActorTransitionMode(arg0: c_int) callconv(.c) void {
    v.g.vs_actors_forceTransitionBlend().* = psx.conv(u8, arg0);
}
