//! Battle overlay setup: resets the enemy-class counters and sets vs_field_isInteractionPaused (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const c = @import("c_146C");
const v = @import("views_146C");

/// orig: vs_field_pauseFieldForObjectInteraction (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Calls vs_actors_restoreActorIdlePose for classes 1..15, then vs_battle_setActorMarkersHidden(1), and sets vs_field_isInteractionPaused to 1.
pub fn vs_field_pauseFieldForObjectInteraction() callconv(.c) void {
    var i: c_int = 1;
    while (i < 16) : (i +%= 1) {
        c.vs_actors_restoreActorIdlePose(i);
    }

    c.vs_battle_setActorMarkersHidden(1);

    v.g.vs_field_isInteractionPaused().* = 1;
}
