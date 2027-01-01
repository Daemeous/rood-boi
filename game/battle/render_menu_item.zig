//! The battle menu item renderer: its label, its gradient background quad and its sub text
//! (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");
const sprite_item = @import("common").sprite_item;

const Count = *const fn () callconv(.c) c_int;
const ViewLayer = *const fn (c_int, c_int) callconv(.c) void;
const RowEdge = *const fn (c_int, ?*const anyopaque) callconv(.c) c_int;
const LineAlign = *const fn (c_int) callconv(.c) void;
const TextList = *const fn (c_int) callconv(.c) c_int;

/// Says to ui_text (ui_text.h pc_text_line_align) how the label being printed is set: PC_TEXT_ALIGN_LEFT (1) while the row prints it (a
/// row's label always starts 6 pixels, or 22 past its icon, from the row's left), 0 when it is done. Without it, line layout guessed the
/// alignment from the label's gaps to the rectangles drawn about it, and a label nearly as wide as its row was set centred on some frames.
fn lineAlign(how: c_int) void {
    if (psx.weak(LineAlign, "pc_text_line_align")) |set| set(how);
}

/// Says to ui_text which of the menu's lists the label is a row of (ui_text.h pc_text_list, PC_TEXT_LIST_ROWS and the row's tens); what was said
/// before is returned, to be given back. A copy of a row (`index` -1) is of the list its caller named.
fn textList(list: c_int) c_int {
    return if (psx.weak(TextList, "pc_text_list")) |set| set(list) else 0;
}

/// orig: vs_battle_renderMenuItem (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Draws a menu item's label, gradient background and sub text into the packet at the scratchpad cursor.
pub fn renderMenuItem(menuItem: ?*v.vs_battle_menuItem_t) callconv(.c) void {
    const m = menuItem.?;
    // ROOD_PC: the items this row draws are anchored as a slide while it slides (in, or out: states 2 to 5, away from its target), placed by the
    // producer, not left to gpu_hw.c's clip at the 4:3 screen's edge; a row parked at its target past the edge stays clipped there.
    const first: c_int = if (psx.weak(Count, "pc_frame_count")) |count| count() else 0;
    // menu_edges (pc/src/menu_edges.h): a row that holds an edge slides in anchored to it (from the view's edge, as it rests), not as the weaker slide
    // anchor, which the classic look's drawing and the game's own would place differently.
    const base: usize = if (v.g.vs_battle_menuItems().*) |b| @intFromPtr(b) else 0;
    const at: usize = @intFromPtr(m);
    const size: usize = @sizeOf(v.vs_battle_menuItem_t);
    const index: c_int = if (at >= base and at < base + 40 * size and (at - base) % size == 0) @intCast((at - base) / size) else -1;
    const holds: bool = if (psx.weak(RowEdge, "pc_menu_row_edge")) |edge_of| edge_of(index, m) != 0 else false;
    defer if (!holds and m.state >= 2 and (m.x != m.targetPosition0 or m.y != m.targetPosition1)) {
        if (psx.weak(ViewLayer, "pc_frame_view_layer")) |place| place(first, c.PC_LAYER_SLIDING_MENU);
    };
    var y: c_int = m.gradientState;
    const table: [*c]u32 = @ptrCast(@alignCast(v.g.vs_scratch().frontOt));
    const scratch = table + 2;
    const w: c_int = m.w;
    const bgWidth: c_int = m.backgroundWidth;
    const text: [*]u8 = &m.text;

    if (m.state != 0) {
        if ((m.selected | m.invertGradient) != 0 and m.unselectable == 0) {
            y = 8;
        }

        var color: c_int = m.fontColor;
        if (color == 0) {
            color = @as(c_int, m.unselectable) * 3;
        }

        c.vs_battle_setFontStyle(color +% 4);

        const tempX: c_int = m.x;
        var penX: c_int = tempX +% 6;
        if (psx.conv(c_uint, @as(c_int, m.rowIcon) -% 1) < 23) {
            penX = tempX +% 22;
        }

        var ch: c_int = text[0];
        var pText: [*]u8 = text + 1;
        lineAlign(1); // ui_text.h PC_TEXT_ALIGN_LEFT
        const list_before: c_int = if (index >= 0) textList(1 + @divTrunc(index, 10)) else 0;
        while (ch != 0xFF) {
            if (ch == c.vs_char_spacing) {
                penX +%= @as(c_int, pText[0]);
                pText += 1;
            } else {
                penX = c.vs_battle_printVariableWidthFontChar(psx.conv(c_uint, ch), penX, m.y, scratch - 3);
            }
            ch = @as(c_int, pText[0]);
            pText += 1;
        }
        lineAlign(0);
        if (index >= 0) _ = textList(list_before);

        const topColor: c_int = c.vs_battle_uiGradientStop(psx.conv(c_uint, 8 -% y), psx.conv(c_uint, bgWidth), 128);
        const bottomColor: c_int = c.vs_battle_uiGradientStop(psx.conv(c_uint, y), psx.conv(c_uint, bgWidth), 128);

        if ((bgWidth & 7) != 0) {
            m.backgroundWidth = psx.conv(u8, (bgWidth +% 1) & 0xF);
        }

        if (y != 0) {
            m.gradientState = psx.conv(u8, y -% 1);
        }

        // The C reads x and y as one int: x is the low half (zero-extended), y the high half (sign-extended).
        const x: c_int = @as(u16, @bitCast(m.x));
        y = m.y;

        sprite_item.tileFlat(
            scratch + 1,
            false,
            0,
            @bitCast((bits(x +% 2) & 0xFFFF) | (bits(y +% 2) << 16)),
            w | 0xC0000,
        );

        // The row's gradient: a shaded quad, dithered on for it and off after, as a draw item at the row's slot.
        const rgb = [4]c_int{ topColor & 0xFFFFFF, bottomColor & 0xFFFFFF, topColor & 0xFFFFFF, bottomColor & 0xFFFFFF };
        const corners = [4]c_int{
            @bitCast(bits(x) | (bits(y) << 16)),
            @bitCast(bits((x +% w) & 0xFFFF) | (bits(y) << 16)),
            @bitCast(bits(x) | (bits(y +% 12) << 16)),
            @bitCast(bits((x +% w) & 0xFFFF) | (bits(y +% 12) << 16)),
        };
        sprite_item.g4After(scratch, @bitCast(tpage(c.ditheringOn)), @bitCast(tpage(c.ditheringOff)), &rgb, &corners);

        if (psx.get(m.subText)) |subText| {
            c.vs_battle_renderTextRaw(
                subText,
                @bitCast(bits(x -% 10) | (bits(y +% 1) << 16)),
                @ptrCast(scratch),
            );
        }
    }
}

/// The bit pattern of a C int.
fn bits(value: c_int) c_uint {
    return @bitCast(value);
}

/// getTpage(0, 0, clut4Bit, semiTransparencyHalf, dithering): the macro's x and y terms are zero (the draw mode's bits; the item
/// takes those and no GP0 code).
fn tpage(dithering: c_int) c_uint {
    return (@as(c_uint, @intCast(dithering & 1)) << 9) |
        ((@as(c_uint, @intCast(c.clut4Bit)) & 3) << 7) |
        ((@as(c_uint, @intCast(c.semiTransparencyHalf)) & 3) << 5);
}
