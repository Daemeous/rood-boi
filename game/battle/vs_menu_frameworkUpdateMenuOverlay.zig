//! Battle menu frame: opens the misc-items menu, runs the active menu and renders its rows (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

const RowEdge = *const fn (c_int, ?*const anyopaque) callconv(.c) c_int;
const ItemCount = *const fn () callconv(.c) c_int;
const ViewLayer = *const fn (c_int, c_int) callconv(.c) void;
const FrameSite = *const fn (c_int, c_int) callconv(.c) void;
const SiteFn = *const fn (c_int, ?*anyopaque, c_int, c_int, ?*anyopaque, ?*anyopaque) callconv(.c) void;

/// classic_hook.h PC_CLASSIC_SITE_MENU_ROW (a macro: not in `c`) and pc_classic_menu_row: the row, its id, a scroll state of none and a copy of its record.
const site_menu_row: c_int = 25;
const MenuRow = extern struct { row: ?*const anyopaque, id: c_int, scroll: c_int, first: c_int, slots: c_int, item: [0x48]u8 };

/// A row of the command menu the battle framework draws (while the main menu's overlay loads, and in the battle) holds the edge it holds in 4:3
/// (menu_edges, pc/src/menu_edges.h: the same call the main menu's rows make, so the rows do not jump when that overlay takes over).
fn renderRow(row: [*c]v.vs_battle_menuItem_t, id: c_int) void {
    const layer: c_int = if (psx.weak(RowEdge, "pc_menu_row_edge")) |edge_of| edge_of(id, row) else 0;
    const count = psx.weak(ItemCount, "pc_frame_count");
    const first = if (layer != c.PC_LAYER_DEFAULT and count != null) count.?() else -1;
    // PC_CLASSIC (classic_hook.h): the row's emit, as MAINMENU's (58EC.c) takes it, from a copy of its record before the emit steps its gradient; this is the same
    // row when MAINMENU's overlay is not the one drawing (the menu opening and closing, a battle's command list).
    var record = MenuRow{ .row = row, .id = id, .scroll = 0, .first = 0, .slots = 0, .item = undefined };
    @memcpy(&record.item, @as([*]const u8, @ptrCast(row))[0..record.item.len]);
    const packets = v.g.vs_scratch().nextPrim;
    const items = if (count != null) count.?() else 0;
    c.vs_battle_renderMenuItem(@ptrCast(row));
    if (first >= 0) if (psx.weak(ViewLayer, "pc_frame_view_layer")) |place| place(first, layer);
    if (psx.weak(SiteFn, "pc_classic_site")) |site| {
        if (psx.weak(FrameSite, "pc_frame_site")) |mark| mark(items, if (count != null) count.?() else 0);
        // (a row whose x is past the screen's edge draws nothing the screen shows: MAINMENU's emit leaves it out, `if (menuItem->x < 320)` in 58EC.c, and the
        // framework's emit does not; its packets are not reported, so both sides agree, while its cells still make the record the slide starts from)
        site(site_menu_row, &record, row.*.x, row.*.y, packets, if (row.*.x < 320) v.g.vs_scratch().nextPrim else packets);
    }
}

/// orig: vs_menu_frameworkUpdateMenuOverlay (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Runs the current battle menu and renders its ten item rows when they are shown.
pub fn vs_menu_frameworkUpdateMenuOverlay() callconv(.c) void {
    var s2: [*c]v.vs_battle_menuItem_t = v.g.vs_battle_menuItems().*;
    var s0: c_int = v.g.vs_battle_menuState().currentMenu;

    if (s0 == 0x7F) {
        v.g.vs_menu_frameworkActionSelection().menuStatus = 2;
        v.g.vs_battle_menuState().currentMenu = 0x3F;
    }

    // s0 is not updated by the 0x7F case: its low bits still select the 0x3F page.
    const temp_s1: c_int = s0 & 0x3F;

    if (temp_s1 != 0x3F) {
        if (c.vs_battle_loadMenuPrg(0) != 0) {
            if (v.g.vs_battle_shortcutInvoked().* == 5) {
                c.vs_mainMenu_miscItemsShortcutMenu(0);
                return;
            }

            c.vs_mainMenu_exec(s0);
            return;
        }

        if (temp_s1 == 0) {
            const miscIndex: c_int = c.vs_menu_frameworkUpdateMainMenuSelection(0);

            if (miscIndex != 0) {
                s0 = 0x1F;

                if (miscIndex > 0) {
                    s0 = miscIndex | 0x40;
                }

                v.g.vs_battle_menuState().currentMenu = psx.conv(u8, s0);
            }
        }

        if ((s0 >= 0x1F or temp_s1 == 0) and c.pc_ui_menu_hide_rows() == 0) {
            var i: c_int = 0;
            while (i < 10) : (i += 1) {
                renderRow(s2, i);
                s2 += 1;
            }
        }
    }
}
