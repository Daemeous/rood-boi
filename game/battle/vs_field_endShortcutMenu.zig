//! Sets vs_battle_execMode and calls the routine at vs_field_resumeFieldAfterMenu (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_endShortcutMenu (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Raises the vs_battle_execMode flag and runs vs_field_resumeFieldAfterMenu.
pub fn vs_field_endShortcutMenu() callconv(.c) void {
    v.g.vs_battle_execMode().* = 1;
    c.vs_field_resumeFieldAfterMenu();
}
