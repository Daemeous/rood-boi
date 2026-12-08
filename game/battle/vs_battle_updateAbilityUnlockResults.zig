//! Battle frame step: runs the per-frame updates unless the battle state at
//! vs_menu_frameworkActionSelectionState() is already in state 1 or vs_menu_pollSceneMessage() reports nonzero
//! (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const ActionSelection = @import("action_selection.zig").ActionSelection;
const c = @import("c_146C");

/// orig: vs_battle_updateAbilityUnlockResults (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Runs the frame's update steps when the battle state is not 1 and the check at vs_menu_pollSceneMessage is clear.
pub fn vs_battle_updateAbilityUnlockResults() callconv(.c) void {
    c.vs_menu_frameworkUpdateMenuOverlay();
    const ability: *const ActionSelection = @ptrCast(@alignCast(c.vs_menu_frameworkActionSelectionState().?));
    if (psx.conv(c_int, ability.menuStatus) != 1 and c.vs_menu_pollSceneMessage() == 0) {
        c.vs_field_resumeFieldAfterMenu();
        c.vs_menu_frameworkReleaseMenuRows();
        c.vs_menu_closeSceneMessage();
        c.vs_battle_beginPendingAbilityReward();
    }
}
