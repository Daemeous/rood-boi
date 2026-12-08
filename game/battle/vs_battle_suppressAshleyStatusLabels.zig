//! Sets the battle flag vs_battle_ashleyStatusLabelsSuppressed (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const v = @import("views_2842C");

/// orig: vs_battle_suppressAshleyStatusLabels (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Sets the flag vs_battle_ashleyStatusLabelsSuppressed to 1.
pub fn vs_battle_suppressAshleyStatusLabels() callconv(.c) void {
    v.g.vs_battle_ashleyStatusLabelsSuppressed().* = 1;
}
