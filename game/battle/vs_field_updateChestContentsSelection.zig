//! Battle state step: the key-or-sigil gate, then the state flag or the room callback (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const ActionSelection = @import("action_selection.zig").ActionSelection;
const c = @import("c_146C");

/// orig: vs_field_updateChestContentsSelection (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Advances the battle state one step; returns 1 while the step is not finished, 0 when it is.
pub fn vs_field_updateChestContentsSelection() callconv(.c) c_int {
    if (psx.get(v.g.vs_field_interactionFocus().triggerRecord).?.keyOrSigil != 0) {
        if (c.vs_menu_pollSceneMessage() != 0) return 1;
        c.vs_field_resumeFieldAfterMenu();
        return 0;
    }
    c.vs_menu_frameworkUpdateMenuOverlay();
    const temp: *align(1) const ActionSelection = @ptrCast(c.vs_menu_frameworkActionSelectionState().?);
    if (temp.menuStatus == 1) return 1;
    if (temp.selectionKind != 0) {
        c.vs_battle_setStateFlag(
            psx.conv(c_short, @as(c_int, psx.get(v.g.vs_field_interactionFocus().triggerRecord).?.linkedLockIndex) +% 0x3C0),
            1,
        );
    } else {
        c.vs_field_operateRoomLock(psx.cptr(c._mpdRoomSectionA, psx.get(v.g.vs_field_interactionFocus().triggerRecord).?));
    }
    c.vs_menu_frameworkReleaseMenuRows();
    c.vs_field_resumeFieldAfterMenu();
    return 0;
}
