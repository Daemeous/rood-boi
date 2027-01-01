//! Draws the text boxes (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");
const Splice = *const fn (?*const anyopaque, ?*const anyopaque, ?*const anyopaque) callconv(.c) void;

const Site = *const fn (c_int, ?*anyopaque, c_int, c_int, ?*anyopaque, ?*anyopaque) callconv(.c) void;
const BubbleRect = *const fn (c_int, c_int, c_int, c_int, c_int) callconv(.c) void;
const BubbleTerminal = *const fn (c_int, ?*anyopaque, ?*anyopaque) callconv(.c) ?*anyopaque;
const DialogueBox = *const fn (c_int, c_int, c_uint, c_int, c_int, c_int, c_int, c_int) callconv(.c) void;
const TextList = *const fn (c_int) callconv(.c) c_int;
const DialogueBegin = *const fn (c_int, c_int, c_int) callconv(.c) void;
const ItemCount = *const fn () callconv(.c) c_int;
const DialogueEnd = *const fn (c_int) callconv(.c) void;
const DialogueTerminal = *const fn (c_int, c_int, c_int) callconv(.c) void;
const TextBegin = *const fn () callconv(.c) void;
const InfoEdge = *const fn (c_int) callconv(.c) c_int;
const BodyX = *const fn (c_int) callconv(.c) c_int;
const BodyY = *const fn (c_int, c_int, c_int) callconv(.c) c_int;
const ViewLayer = *const fn (c_int, c_int) callconv(.c) void;
const MenuTag = *const fn () callconv(.c) void;
const MenuBox = *const fn (c_int) callconv(.c) c_int;

/// The packet cursor (PC_CLASSIC's first and end).
fn cursor() *?*anyopaque {
    return &v.g.vs_scratch().nextPrim;
}

/// PC_CLASSIC (classic_hook.h) around a draw: the classic-site record of what it drew.
fn classic(kind: c_int, record: ?*anyopaque, x: c_int, y: c_int, first: ?*anyopaque) void {
    if (psx.weak(Site, "pc_classic_site")) |site| site(kind, record, x, y, first, cursor().*);
}

/// An information box's text holds the viewport's left edge with its header. Its temporary position comes from the box's inset.
fn text(box: *v.vs_battle_textBox, id: c_int, state: c_int, duration: c_int, scale: c_int) void {
    // A band box's first line sits where the layout puts it (pc_info_box_body_y: the box's settled top and the body's offset), as its header does.
    const was_y = box.yIndent;
    defer box.yIndent = was_y;
    if (psx.getBits(&box.flags.frame, "kind") == 4) if (psx.weak(BodyY, "pc_info_box_body_y")) |body_y| {
        box.yIndent = psx.conv(i16, body_y(was_y, box.lineCount, @intFromBool(box.y == 0)));
    };
    const edge: c_int = if (psx.weak(InfoEdge, "pc_menu_info_edge")) |e| e(id) else 0;
    if (edge != 0) if (psx.weak(ViewLayer, "pc_frame_view_layer")) |place| {
        if (psx.weak(ItemCount, "pc_frame_count")) |count| {
            const first = count();
            const was = box.xIndent;
            defer box.xIndent = was;
            if (psx.weak(BodyX, "pc_info_box_body_x")) |body_x| box.xIndent = psx.conv(i16, body_x(was));
            textDraw(box, id, state, duration, scale);
            place(first, c.PC_LAYER_MENU_LEFT);
            return;
        }
    };
    textDraw(box, id, state, duration, scale);
}

/// The text: the typewriter once the box has opened, the fixed-width font while it closes.
fn textDraw(box: *v.vs_battle_textBox, id: c_int, state: c_int, duration: c_int, scale: c_int) void {
    if (state != duration + 1 and state >= 0) return;
    if (psx.weak(DialogueBegin, "pc_dialogue_text_begin")) |begin| {
        const edge: c_int = if (psx.weak(InfoEdge, "pc_menu_info_edge")) |get_edge| get_edge(id) else 0;
        begin(id, @intFromBool(state < 0), edge);
    }
    if (state == duration + 1) {
        if (psx.weak(TextBegin, "pc_classic_text_begin")) |begin| begin();
        const first = cursor().*;
        c._printVariableWidthFont(@ptrCast(box));
        if (psx.weak(DialogueEnd, "pc_dialogue_text_end")) |end| end(0x10000);
        classic(18, box, id, 0, first); // PC_CLASSIC_SITE_TEXT
    } else if (state < 0) {
        c._printFixedWidthFont(@ptrCast(box), scale);
        if (psx.weak(DialogueEnd, "pc_dialogue_text_end")) |end| end(0x10000);
    }
}

/// orig: vs_menu_updateTextBoxes (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Opens, draws and closes the eight text boxes (back to front: their scale from their state and kind, their
/// frame and text by their kind), then links the text OT in, flips to the next of three, draws the puzzle
/// timer when shown and the rest of the overlay.
pub fn vs_menu_updateTextBoxes() callconv(.c) void {
    var id: c_int = 7;
    while (id != -1) : (id -= 1) {
        const box = &v.g.textBoxes()[@intCast(id)];
        var state: c_int = box.state;
        if (state == 0) {
            continue;
        }
        const flags: c_int = @as(*align(4) const c_int, @ptrCast(&box.flags)).*;
        v.g.vs_render_activeTextBoxIndex().* = @intCast(id);
        if (flags < 0) {
            continue;
        }
        const duration: c_int = box.animationDuration;
        const kind = psx.getBits(&box.flags.frame, "kind");
        var scale: c_int = v.g.vs_gametime_tickspeed().* >> 1;
        if (state < 0) {
            state -%= scale;
            if (state < -duration) {
                const opacity = kind == 0 or kind == 6;
                if (opacity or kind == 2 or kind == 7) if (psx.weak(BubbleTerminal, "pc_bubble_terminal")) |record| {
                    if (v.g.vs_menu_activeTextBoxOrderingTable().*) |table| {
                        const slot = psx.at(table, id * 4 + 3);
                        const mark = cursor();
                        const first = if (psx.weak(ItemCount, "pc_frame_count")) |count| count() else -1;
                        mark.* = record(id, mark.*, slot);
                        if (psx.weak(DialogueTerminal, "pc_dialogue_terminal")) |terminal| {
                            terminal(id, @intFromBool(opacity), first);
                        }
                    }
                };
                box.state = 0;
                continue;
            }
            scale = @divTrunc((duration +% state +% 1) << 16, duration);
        } else {
            state +%= scale;
            if (duration < state) {
                state = duration + 1;
            }
            scale = state -% 1;
            var settle = false; // the C's `goto settle`
            switch ((@as(c_uint, @bitCast(flags)) >> 4) & 3) {
                0, 1 => scale = fixed_angle.sineQ12(@divTrunc(scale << 10, duration)) *% 16,
                2 => {
                    if (scale < duration - 1) {
                        scale = @divTrunc(scale << 16, duration - 2);
                    } else {
                        settle = true;
                    }
                },
                3 => {
                    if (duration >= 3) {
                        if (scale < duration - 1) {
                            scale = @divTrunc(scale *% 0xC000, duration - 2) +% 0x6000;
                        } else {
                            settle = true;
                        }
                    }
                },
                else => unreachable, // masked to 0..3
            }
            if (settle) {
                scale = if (scale == duration) 0x10000 else 0x11000;
            }
        }
        const x: c_int = @as(c_int, box.x) *% scale;
        const reverse: c_int = 0x10000 -% scale;
        const center_x: c_int = box.centerX;
        const center_y: c_int = box.centerY;
        const cx: c_int = center_x *% reverse;
        const y: c_int = @as(c_int, box.y) *% scale;
        const cy: c_int = center_y *% reverse;
        const width: c_int = (@as(c_int, box.charsPerLine) * 12 + 10) *% scale;
        const height: c_int = (@as(c_int, box.lineCount) * 13 + 4) *% scale;
        box.state = psx.conv(i16, state);
        box.frameX = psx.conv(i16, (x +% cx) >> 16);
        box.frameY = psx.conv(i16, (y +% cy) >> 16);
        box.frameWidth = psx.conv(i16, width >> 16);
        box.frameHeight = psx.conv(i16, height >> 16);
        if (psx.weak(DialogueBox, "pc_dialogue_box")) |publish| {
            publish(id, state, @as(c_uint, @bitCast(flags)) & 0x0000FFCF,
                (x +% cx) >> 16, (y +% cy) >> 16, center_x, center_y, scale);
        }
        // A menu's information box is the menu's draw (classic_bridge.c pc_draw_menu_begin: the menus hidden, it goes too).
        const menu_box = if (psx.weak(MenuBox, "pc_text_box_menu")) |is| is(id) != 0 else false;
        if (menu_box) if (psx.weak(MenuTag, "pc_draw_menu_begin")) |begin| begin();
        defer if (menu_box) if (psx.weak(MenuTag, "pc_draw_menu_end")) |end| end();
        // The box's words are its own text, no list's rows (ui_text.h pc_text_list, PC_TEXT_LIST_BOX and the box).
        const list_before: c_int = if (psx.weak(TextList, "pc_text_list")) |set| set(8 + id) else 0;
        defer if (psx.weak(TextList, "pc_text_list")) |set| {
            _ = set(list_before);
        };
        switch (kind) {
            0 => {
                if (state < 0) {
                    c._renderTextImmediate(@ptrCast(box), scale);
                } else {
                    text(box, id, state, duration, scale);
                }
            },
            4 => {
                const first = cursor().*;
                c.vs_menu_drawInformationBoxBackdrop(id);
                classic(17, box, id, 0, first); // PC_CLASSIC_SITE_FADE_EDGE
                if (state >= 0) {
                    text(box, id, state, duration, scale);
                }
            },
            6 => c._renderTextImmediate(@ptrCast(box), scale),
            2, 7 => {
                const first = cursor().*;
                if (psx.weak(BubbleRect, "pc_bubble_rect")) |rect| {
                    rect(id, x +% cx, y +% cy, width, height);
                }
                c.vs_menu_drawTextBoxFrame(id);
                classic(16, box, id, 0, first); // PC_CLASSIC_SITE_WINDOW
                text(box, id, state, duration, scale);
            },
            3 => {},
            else => text(box, id, state, duration, scale),
        }
    }
    const ot_base = v.g.vs_menu_activeTextBoxOrderingTable();
    const textSlots: [*c]u32 = @ptrCast(ot_base.*);
    const frameSlots: [*c]u32 = @ptrCast(@alignCast(psx.get(v.g.vs_scratch().depthOt)));
    // The page of the text boxes' table is walked after the frame's slot (unk4 - 6 words) and then that slot's own link: the
    // table's packets are not linked into the frame's (the frame's walk, boot_runtime.c, follows the splice).
    psx.weak(Splice, "pc_frame_table_after").?(@ptrCast(frameSlots - 6), @ptrCast(textSlots), @ptrCast(textSlots + 33));
    const page = v.g.vs_menu_textBoxBufferIndex();
    page.* = if (page.* == 2) 0 else page.* +% 1;
    ot_base.* = @as([*]u32, @ptrCast(v.g.vs_menu_textBoxOrderingTables())) + @as(usize, page.*) * 34;
    c.pc_frame_table_clear(@ptrCast(ot_base.*), 34, 0);
    if (v.g.vs_battle_lowerScreenUiState().* == 1) {
        const first = cursor().*;
        c._renderTimer(v.g.vs_battle_puzzleTimer());
        classic(14, @ptrCast(v.g.vs_battle_puzzleTimerTextPointer().*), 128, 200, first); // PC_CLASSIC_SITE_TIMER
    }
    c.vs_effects_screenDistortionDrawScreenOverlay();
    _ = c.vs_battle_keystreamBits(0);
}
