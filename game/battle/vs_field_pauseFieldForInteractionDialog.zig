//! Battle setup: resets the enemy-class entries and the battle flag (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_pauseFieldForInteractionDialog (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Runs the per-class setup for classes 1..15, then the two battle-state calls, and sets vs_field_isInteractionPaused.
pub fn vs_field_pauseFieldForInteractionDialog() callconv(.c) void {
    var i: c_int = 1;
    while (i < 16) : (i +%= 1) {
        c.vs_actors_restoreActorIdlePose(i);
    }

    _ = c.vs_field_setMinimapVisible(0);
    c.vs_battle_setActorMarkersHidden(1);

    v.g.vs_field_isInteractionPaused().* = 1;
}
