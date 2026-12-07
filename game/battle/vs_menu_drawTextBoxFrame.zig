//! Draws a text box's speech-bubble frame (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const pad = @import("common").pad;
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");
const sprite_item = common.sprite_item;
const bubble_item = common.bubble_item;

const ItemCount = *const fn () callconv(.c) c_int;
const DialogueFrame = *const fn (c_int, [*]const u8, c_int, c_int, c_int, c_int, *const [4]c_int, c_int) callconv(.c) void;
const BubbleFrame = *const fn (c_int, *const c_uint, *const [4]i16, ?*const anyopaque, ?*const anyopaque, ?*const anyopaque) callconv(.c) void;

/// The bubble's projected points: 16-bit x, y pairs in the scratchpad, read back as words.
const points: [*]c_int = @ptrCast(pad.ptr(c_int, 0x88));

/// orig: vs_menu_drawTextBoxFrame (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Box `index`'s bubble shape (vs_event_textBoxFrameStyles, by its shape number): its outline points scaled into the box (the
/// tail part's points relative to its anchor), the outline as edges (through the tail when shown), and its
/// textured faces with their shadows. ROOD_PC: the talk bubble's frame hook.
pub fn vs_menu_drawTextBoxFrame(index: c_int) callconv(.c) void {
    const first = if (psx.weak(ItemCount, "pc_frame_count")) |count| count() else 0;
    const scratch = v.g.vs_scratch();
    const frame_start = psx.get(scratch.unk0);
    const box = psx.at(v.g.textBoxes(), index);
    const x: c_int = box.unk24;
    const y: c_int = box.unk26;
    const rect = [4]c_int{ x, y, box.unk28, box.unk2A };
    var w = rect[2];
    var h = rect[3];
    var verts: ?[*]align(1) u16 = @ptrCast(psx.at(v.g.vs_event_textBoxFrameStyles(), psx.getBits(&box.flags, "unk0_8")).*);
    // vs_menu_activeTextBoxOrderingTable + index * 4: computed before the shape test, read only after it.
    const ot_base: usize = if (v.g.vs_menu_activeTextBoxOrderingTable().*) |p| @intFromPtr(p) else 0;
    const ot: [*c]c_uint = @ptrFromInt(ot_base +% @as(usize, @bitCast(@as(isize, index) * 16)));
    if (verts == null) {
        return;
    }
    var out: [*]i16 = pad.many(i16, 0x88);
    const shape_flip: c_int = psx.getBits(&box.flags, "unk0_6");
    var flip = shape_flip;
    const shape: [*]u8 = @ptrCast(verts.?);
    const tail: c_int = psx.getBits(&box.flags, "unk0_12");
    var part: c_uint = @bitCast(psx.at(@as([*]align(1) const c_int, @ptrCast(shape)), tail).*);
    verts = @ptrCast(shape + (@as(usize, shape[1]) + 1) * 4);
    const count: u8 = shape[2];
    const header: c_int = @as(*align(1) const c_int, @ptrCast(shape)).*;
    var i: c_int = 0;
    var v_: c_int = undefined;
    var n: c_int = undefined;
    var k: c_int = undefined;
    while (i < count) : (i += 1) {
        v_ = c.func_800CD3A0(verts.?[@intCast(i)], flip);
        out[0] = psx.conv(i16, x +% (((v_ & 0xFF) *% w) >> 8));
        out[1] = psx.conv(i16, y +% (((v_ >> 8) *% h) >> 8));
        out += 2;
    }
    if (psx.conv(c_uint, tail - 1) < @as(c_uint, @bitCast((header >> 8) & 0xFF))) {
        v_ = c.func_800CD3A0(verts.?[part & 0xFF], flip);
        while (i < (header & 0xFF)) : (i += 1) {
            n = c.func_800CD3A0(verts.?[@intCast(i)], flip);
            k = n >> 8;
            n &= 0xFF;
            if (n >= 0x80) {
                n -= 0x100;
            }
            if (k >= 0x80) {
                k -= 0x100;
            }
            out[0] = psx.conv(i16, x +% (((n +% (v_ & 0xFF)) *% w) >> 8));
            out[1] = psx.conv(i16, y +% (((k +% (v_ >> 8)) *% h) >> 8));
            out += 2;
        }
    } else {
        part = 0xFFFF;
    }
    verts = verts.? + @as(usize, @intCast(header & 0xFF));
    i = (header >> 16) & 0xFF;
    n = 0;
    while (n < i) {
        if (n == (part & 0xFF)) {
            v_ = 0;
            k = 0;
            while (k < tail) : (k += 1) {
                v_ += shape[@intCast(k * 4 + 2)];
            }
            k = 0;
            while (k < shape[@intCast(tail * 4 + 2)]) : (k += 1) {
                bubble_item.edge(psx.at(points, n).*, psx.at(points, v_ + k).*);
                n = v_ + k;
            }
            v_ = n;
            n = @intCast((part >> 8) & 0xFF);
            bubble_item.edge(psx.at(points, n).*, psx.at(points, v_).*);
        }
        v_ = @rem(n + 1, i);
        bubble_item.edge(psx.at(points, n).*, psx.at(points, v_).*);
        n = n + 1;
    }
    sprite_item.drawModeWindow(ot + 2, -1, 0); // the texture window reset (GP0 E2) alone
    flip = box.brightness;
    flip = flip | (flip << 8) | (flip << 16);
    n = 0;
    while (n <= shape[1]) : (n += 1) {
        k = 0;
        while (k < shape[@intCast(n * 4 + 3)]) : (k += 1) {
            const face: [*]const u8 = @ptrCast(verts.?);
            if (n != 0 and n != tail) {
                verts = verts.? + 2;
                continue;
            }
            v_ = face[0];
            i = face[1];
            w = face[2];
            h = face[3];
            verts = verts.? + 2;
            const quad: c_int = @as(c_int, @intFromBool(h != 0xFF)) * 2;
            if (quad == 0) h = 0;
            // The face cell's corners (its texels, its shadow and their outline are the renderer's: bubble_native.inc).
            const corners = [4]c_int{ v_, i, w, h };
            var xy: [4]c_int = undefined;
            var m: usize = 0;
            while (m < 4) : (m += 1) {
                xy[m] = psx.at(points, corners[m]).*;
            }
            bubble_item.cell(if (quad != 0) 4 else 3, &xy);
        }
    }
    bubble_item.items(ot + 2, ot + 1, flip); // the box's faces (slot 2) and shadows (slot 1) as two items
    sprite_item.drawModeWindow(ot + 2, 0x17, 0x318); // the draw mode (GP0 E1) and the 64-texel tile window (E2) the frame leaves set
    if (psx.weak(DialogueFrame, "pc_dialogue_frame")) |publish| {
        var size: c_int = (@as(c_int, shape[1]) + 1) * 4 + @as(c_int, shape[0]) * 2;
        for (0..@as(usize, shape[1]) + 1) |j| size += @as(c_int, shape[j * 4 + 3]) * 4;
        publish(index, shape, size, tail, shape_flip, flip, &rect, first);
    }
    // ROOD_PC: the talk bubble's frame.
    if (psx.weak(BubbleFrame, "pc_bubble_frame")) |hook| hook(index, @ptrCast(&box.flags), @ptrCast(&box.unk24), shape, frame_start, psx.get(scratch.unk0));
}
