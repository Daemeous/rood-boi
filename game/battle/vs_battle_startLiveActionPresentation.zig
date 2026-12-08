//! The action's phase 8: the re-cast (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const c = @import("c_146C");

/// orig: vs_battle_startLiveActionPresentation (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Starts the cast again (vs_battle_startActionPresentation).
pub fn vs_battle_startLiveActionPresentation() callconv(.c) void {
    c.vs_battle_startActionPresentation();
}
