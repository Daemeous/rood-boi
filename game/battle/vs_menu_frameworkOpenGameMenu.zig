//! Opens the battle menu on a shortcut or menu change, setting up its item buffers and menu flags once (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");
const ActionSelection = @import("action_selection.zig").ActionSelection;
const block = @import("menu_block.zig");
const std = @import("std");

const MenuHeap = extern struct {
    menuItems: [40]v.vs_battle_menuItem_t,
    stringBuf: [0x60]u8,
    rowTypeBuf: [(block.total - block.row_types_at) / @sizeOf(i32)]i32, // 0xC4 bytes; more with the bigger bag (menu_block.zig)

    comptime {
        std.debug.assert(@offsetOf(MenuHeap, "stringBuf") == block.strings_at);
        std.debug.assert(@offsetOf(MenuHeap, "rowTypeBuf") == block.row_types_at);
        std.debug.assert(@offsetOf(MenuHeap, "rowTypeBuf") + @sizeOf(@FieldType(MenuHeap, "rowTypeBuf")) == block.total);
    }
};

// The snapshot's view of the menu's block (vs_battle_menuItems, the block's first item): its items and each one's
// subText, a vs_battle_limbNames text (MAINMENU's body-part rows) in the battle's data, a place.
export const pc_snapshot_menu_items_layout: extern struct { count: usize, size: usize, sub_text: usize } = .{
    .count = @typeInfo(@FieldType(MenuHeap, "menuItems")).array.len,
    .size = @sizeOf(v.vs_battle_menuItem_t),
    .sub_text = @offsetOf(v.vs_battle_menuItem_t, "subText"),
};

/// orig: vs_menu_frameworkOpenGameMenu (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Opens the battle menu into `menuState` when the menu is idle; otherwise plays the invalid sound.
pub fn vs_menu_frameworkOpenGameMenu(menuState: c_int, arg1: c_int) callconv(.c) c_int {
    comptime {
        _ = &pc_snapshot_menu_items_layout;
    }
    if (v.g.vs_battle_menuState().currentMenu == 0x3F) {
        v.g.vs_battle_shortcutInvoked().* = 0;
        const openedWithoutMainMenu = v.g.vs_menu_frameworkStateOpened_without_main_menu();
        openedWithoutMainMenu.* = 0;
        v.g.vs_menu_frameworkActionRestrictions().* = c.vs_menu_frameworkActionRestrictionFlags(arg1);
        const actionSelection: *ActionSelection = @ptrCast(v.g.vs_menu_frameworkActionSelection());
        actionSelection.selectionKind = 0;
        v.g.vs_battle_menuState().currentMenu = psx.conv(u8, menuState);
        actionSelection.menuStatus = 1;

        if (arg1 == 0) c.vs_battle_playSfx10();

        if (v.g.vs_battle_menuItems().* == null) {
            v.g._loadedSubMenu().* = -1;

            _ = c.vs_content_acquireOverlayWorkspace(6);

            const menuHeap: *MenuHeap = @ptrCast(@alignCast(@import("common").heap.sizedR(c, MenuHeap, @intCast(block.total)).?));
            var var_a1: u16 = v.g.vs_main_settings().menuFlags;
            v.g.vs_battle_stringBuf().* = &menuHeap.stringBuf;
            v.g.vs_battle_menuItems().* = &menuHeap.menuItems[0];
            v.g.vs_battle_rowTypeBuf().* = &menuHeap.rowTypeBuf;

            const abilityGroupActionRanges = v.g.vs_menu_frameworkAbilityGroupActionRanges();
            var i: c_int = 0;
            while (i < 3) : (i +%= 1) {
                var a0: c_int = abilityGroupActionRanges[@intCast(i * 2)];
                while (a0 < abilityGroupActionRanges[@intCast(i * 2 + 1)]) : (a0 +%= 1) {
                    const action = &v.g.actions()[@intCast(a0)];
                    if (psx.getBits(action, "unlocked") != 0) {
                        var_a1 = psx.conv(u16, @as(c_int, var_a1) | (@as(c_int, 1) << @as(u5, @intCast(i))));
                        break;
                    }
                }
            }

            if (v.g.vs_main_stateFlags().teleportationState != 0) {
                var_a1 |= 1;
            }
            if (v.g.vs_main_stateFlags().introState >= 3) {
                var_a1 |= 0x120;
            }
            v.g.vs_main_settings().menuFlags = var_a1;
            _ = c.vs_menu_frameworkUpdateMainMenuSelection(2);
        }
        return 1;
    }

    c.vs_battle_playInvalidSfx();
    return 0;
}
