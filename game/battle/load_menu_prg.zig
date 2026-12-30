//! Opens the battle menu sub-program's module (its code is linked natively) and unpacks the menu background
//! (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_battle_loadMenuPrg (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Opens menu sub-program `request & 0x1F` (the main menu with its background read) and sets up the menu background.
pub fn loadMenuPrg(request: c_int) callconv(.c) c_int {
    const state = v.g.vs_battle_menuState();
    const subMenu: c_int = request & 0x1F;

    if (subMenu == 31) {
        return 1;
    }

    if (subMenu == 0 and @as(c_int, v.g._loadedSubMenu().*) > 0) {
        return 1;
    }

    if (@as(c_int, v.g._loadedSubMenu().*) != subMenu) {
        v.g._loadedSubMenu().* = psx.conv(i8, subMenu);
        state.loading = 1;

        // The sub-program's code is linked natively: its module opens below, where the original found its read done (in this
        // same call: a read finishes when it is queued). The main menu's load brought its background (MENUBG.BIN) with it,
        // but for an item shortcut's.
        if (subMenu == 0 and v.g.vs_battle_shortcutInvoked().* != 5) {
            c.vs_main_loadMenuBackground();
        }
    }

    if (state.loading == 0) {
        if (v.g._menuBgUnpackedBuf().* != null) {
            c.vs_main_freeHeapR(@ptrCast(v.g._menuBgUnpackedBuf().*.?));

            v.g._menuBgUnpackedBuf().* = null;

            c.vs_mainMenu_initInventory();
        }

        return 1;
    }

    // The load is in: its module opens. (_loadedSubMenu is 0..30 here: the call that started the load set it.)
    {
        c.vs_main_openOverlay(v.g._menuFiles()[@intCast(v.g._loadedSubMenu().*)]);
        c.vs_main_wait();

        state.loading = 0;

        if (v.g.vs_menu_frameworkStateOpened_without_main_menu().* != 0) {
            if (v.g.vs_battle_shortcutInvoked().* == 5) {
                c.vs_mainMenu_miscItemsShortcutMenu(1);
                return 0;
            }
            return 1;
        }

        if (subMenu == 0) {
            // The heap returns 16-byte aligned blocks, so the u32 view is aligned.
            const buf: ?[*]u32 = @ptrCast(@alignCast(common.heap.bytesR(c, "menu_prg_file", 0xB400)));
            v.g._menuBgUnpackedBuf().* = buf;
            c.vs_mainMenu_unpackMenubg(@ptrCast(buf));
        }
    }

    return 0;
}
