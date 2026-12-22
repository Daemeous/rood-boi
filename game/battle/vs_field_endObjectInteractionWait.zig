//! Three calls in turn (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const c = @import("c_146C");

/// orig: vs_field_endObjectInteractionWait (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Calls vs_menu_closeSceneMessage, vs_field_resumeFieldAfterMenu and vs_field_enterFieldExplorationMode.
pub fn vs_field_endObjectInteractionWait() callconv(.c) void {
    c.vs_menu_closeSceneMessage();
    c.vs_field_resumeFieldAfterMenu();
    c.vs_field_enterFieldExplorationMode();
}
