//! Loads the battle menu sub-program overlay from CD and unpacks the menu background
//! (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_battle_loadMenuPrg (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Starts loading menu sub-program `request & 0x1F` and, once it is in, finishes the load and sets up the menu background.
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
        var file: v.vs_main_AssetFile = undefined;

        v.g._loadedSubMenu().* = psx.conv(i8, subMenu);
        state.loading = 1;

        if (v.g.vs_battle_shortcutInvoked().* != 5) {
            // subMenu is 0..30 here (31 returned above), so the index is in range.
            file = v.g._menuFiles()[@intCast(subMenu)];
        } else {
            // the main menu's own file (MAINMENU.PRG, 36864 bytes: not its background after it)
            file = .{ .asset = v.g._menuFiles()[0].asset, .size = 36864 };
        }

        psx.put(&state.cdQueue, @as(?*v.vs_main_CdQueueSlot, @ptrCast(
            c.vs_main_allocateAssetSlot(file.asset, file.size),
        )));

        const overlaySlot: ?*anyopaque = if (subMenu == 0)
            v.g.vs_overlay_slots()[1]
        else
            v.g.vs_overlay_slots()[2];

        c.vs_main_cdEnqueue(@ptrCast(@alignCast(psx.get(state.cdQueue))), overlaySlot);
    }

    if (state.loading == 0) {
        if (v.g._menuBgUnpackedBuf().* != null) {
            c.vs_main_freeHeapR(@ptrCast(v.g._menuBgUnpackedBuf().*.?));

            v.g._menuBgUnpackedBuf().* = null;

            c.vs_mainMenu_initInventory();
        }

        return 1;
    }

    // The C dereferences the queue slot unconditionally.
    const slot = psx.get(state.cdQueue).?;
    if (c.vs_main_cdSlotLoaded(@ptrCast(slot)) != 0) {
        c.vs_main_openLoadedOverlay(@ptrCast(@alignCast(slot)));
        c.vs_main_freeCdQueueSlot(@ptrCast(@alignCast(slot)));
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
            const buf: ?[*]u32 = @ptrCast(@alignCast(c.vs_main_allocHeapR(0xB400)));
            v.g._menuBgUnpackedBuf().* = buf;
            c.vs_mainMenu_unpackMenubg(@ptrCast(buf));
        }
    }

    return 0;
}
