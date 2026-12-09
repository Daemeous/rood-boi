//! Battle per-frame step: runs three update calls unless the state at vs_menu_frameworkActionSelectionState's menuStatus is 1
//! (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const ActionSelection = @import("action_selection.zig").ActionSelection;
const c = @import("c_146C");

/// orig: vs_battle_updateLootResults (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Runs the frame's first update, then the three follow-up steps unless the current state's first field is 1.
pub fn vs_battle_updateLootResults() callconv(.c) void {
    c.vs_menu_frameworkUpdateMenuOverlay();
    const state: *const ActionSelection = @ptrCast(@alignCast(c.vs_menu_frameworkActionSelectionState().?));
    if (state.menuStatus != 1) {
        c.vs_field_resumeFieldAfterMenu();
        c.vs_menu_frameworkReleaseMenuRows();
        c.vs_battle_beginPendingAbilityReward();
    }
}
