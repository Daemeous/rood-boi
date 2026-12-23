//! Frees the battle menu item list and clears its pointers (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_menu_frameworkReleaseMenuRows (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Releases the battle menu items, if any, after the menu call for 6, and clears the pointers into them.
pub fn vs_menu_frameworkReleaseMenuRows() callconv(.c) void {
    if (v.g.vs_battle_menuItems().* != null) {
        _ = c.vs_content_releaseOverlayWorkspace(6);
        c.vs_main_freeHeapR(v.g.vs_battle_menuItems().*);
        v.g.vs_battle_menuItems().* = null;
        // (the strings and row types lie in the same block: their places go with it, so none is left past a heap's
        // end after vs_main_initHeap; vs_menu_frameworkOpenGameMenu sets all three again)
        v.g.vs_battle_stringBuf().* = null;
        v.g.vs_battle_rowTypeBuf().* = null;
    }
}
