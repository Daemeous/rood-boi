//! Opens the battle menu on a shortcut or menu change, setting up its item buffers and menu flags once (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");
const block = @import("menu_block.zig");
const std = @import("std");

const MenuHeap = extern struct {
    menuItems: [40]v.vs_battle_menuItem_t,
    stringBuf: [0x60]u8,
    rowTypeBuf: [0xC4 / @sizeOf(i32)]i32,

    comptime {
        std.debug.assert(@offsetOf(MenuHeap, "stringBuf") == block.strings_at);
        std.debug.assert(@offsetOf(MenuHeap, "rowTypeBuf") == block.row_types_at);
        std.debug.assert(@offsetOf(MenuHeap, "rowTypeBuf") + @sizeOf(@FieldType(MenuHeap, "rowTypeBuf")) == block.total);
    }
};

const ActionSelection = extern struct {
    menuStatus: i16,
    selectionKind: i16,
    executeAbility: @FieldType(v.D_800F18EC_t, "executeAbility"),

    comptime {
        std.debug.assert(@offsetOf(ActionSelection, "menuStatus") == 0);
        std.debug.assert(@offsetOf(ActionSelection, "selectionKind") == 2);
        std.debug.assert(@offsetOf(ActionSelection, "executeAbility") == 4);
        std.debug.assert(@sizeOf(ActionSelection) == @sizeOf(v.D_800F18EC_t));
        std.debug.assert(@alignOf(ActionSelection) == @alignOf(v.D_800F18EC_t));
    }
};

/// orig: vs_menu_frameworkOpenGameMenu (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Opens the battle menu into `menuState` when the menu is idle; otherwise plays the invalid sound.
pub fn vs_menu_frameworkOpenGameMenu(menuState: c_int, arg1: c_int) callconv(.c) c_int {
    if (v.g.vs_battle_menuState().currentMenu == 0x3F) {
        v.g.vs_battle_shortcutInvoked().* = 0;
        const openedWithoutMainMenu = v.g.D_800F4FDB();
        openedWithoutMainMenu.* = 0;
        v.g.vs_menu_frameworkActionRestrictions().* = c.vs_menu_frameworkActionRestrictionFlags(arg1);
        const actionSelection: *ActionSelection = @ptrCast(v.g.vs_menu_frameworkActionSelection());
        actionSelection.selectionKind = 0;
        v.g.vs_battle_menuState().currentMenu = psx.conv(u8, menuState);
        actionSelection.menuStatus = 1;

        if (arg1 == 0) c.vs_battle_playSfx10();

        if (v.g.vs_battle_menuItems().* == null) {
            v.g._loadedSubMenu().* = -1;

            _ = c.func_8007E180(6);

            const menuHeap: *MenuHeap = @ptrCast(@alignCast(c.vs_main_allocHeapR(@intCast(block.total)).?));
            var var_a1: u16 = v.g.vs_main_settings().menuFlags;
            v.g.vs_battle_stringBuf().* = &menuHeap.stringBuf;
            v.g.vs_battle_menuItems().* = &menuHeap.menuItems[0];
            v.g.vs_battle_rowTypeBuf().* = &menuHeap.rowTypeBuf;

            const abilityGroupActionRanges = v.g.D_800EBD68();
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

            if (v.g.vs_main_stateFlags().unkB5 != 0) {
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
