//! Draws a text box's fading edge (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");
const sprite_item = @import("common").sprite_item;

const Smooth = *const fn () callconv(.c) c_int;
const InfoEdge = *const fn (c_int) callconv(.c) c_int;
const EdgeCall = *const fn (c_int, *const fn (?*anyopaque) callconv(.c) void, ?*anyopaque) callconv(.c) void;
const Header = extern struct { y: c_int, flags: c_uint };
fn drawHeader(arg: ?*anyopaque) callconv(.c) void {
    const h: *const Header = @ptrCast(@alignCast(arg.?));
    c.func_800CD0FC(h.y, h.flags);
}

/// The fade's `count` lines as two textured Gouraud quads (the sprites' two pieces: the screen's first 256 columns and last 64, a page
/// apart), their brightness running down them: line i of the game's is (count - i) / (count + 1) of the screen copy, so it is
/// (count + 0.5) / (count + 1) at the box's edge and 0.5 / (count + 1) at the last line's far side. `y` is the first line (the box's edge:
/// the lines go up from it above the screen's middle, down below).
fn smoothBand(ot: [*c]c_uint, offset: c_int, y: c_int, count: c_int) void {
    const above = y < 128;
    const top: c_int = @max(0, if (above) y + 1 - count else y);
    const bottom: c_int = @min(240, if (above) y + 1 else y + count);
    if (bottom <= top) return;
    const n: f32 = @floatFromInt(count);
    const edge: c_int = if (above) y + 1 else y;
    var rgb: [2]c_int = undefined;
    for ([2]c_int{ top, bottom }, 0..) |line, k| {
        const d: f32 = @floatFromInt(if (above) edge - line else line - edge);
        const level: f32 = @max(0.0, 128.0 * (n + 0.5 - d) / (n + 1.0));
        const b: c_int = @intFromFloat(level + 0.5);
        rgb[k] = b | (b << 8) | (b << 16);
    }
    const colours = [4]c_int{ rgb[0], rgb[0], rgb[1], rgb[1] };
    const pieces = [2]struct { x: c_int, w: c_int, page: c_int }{
        .{ .x = 0, .w = 256, .page = offset },
        .{ .x = 256, .w = 64, .page = offset + 256 },
    };
    for (pieces) |piece| {
        const tpage: c_int = (piece.page >> 6) | 0x100;
        const x1: c_int = piece.x + piece.w;
        const right_u: c_int = @min(255, piece.w);
        const corners = [4]c_int{ (top << 16) | piece.x, (top << 16) | x1, (bottom << 16) | piece.x, (bottom << 16) | x1 };
        const texels = [4]c_int{ (top << 8), (top << 8) | right_u, (bottom << 8), (bottom << 8) | right_u };
        _ = sprite_item.gt4Plain(ot, false, tpage, 0, &colours, &corners, &texels);
    }
}

/// orig: func_800CD158 (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// The 4..16 lines above a top box (below a bottom one) as two sprites each, fading out line by line; the rest of the screen past them a dark tile; a bottom box at its last state also draws its arrow (func_800CD0FC).
pub fn func_800CD158(id: c_int) callconv(.c) void {
    const box = psx.at(v.g.textBoxes(), id);
    var y: c_int = box.y;
    const ot: [*c]c_uint = @ptrCast(psx.at(v.g.vs_menu_activeTextBoxOrderingTable().*.?, id *% 4 +% 1));
    const edge: c_int = box.unk2A;
    const offset: c_int = if (v.g.vs_main_frameBuf().* != 0) 0 else 320;
    if (y == 0) {
        y = edge;
    } else {
        y = 240 -% edge;
    }
    var count: c_uint = @bitCast(@as(c_int, box.lineCount) * 13 + 4 -% edge);
    if (count > 16) {
        count = 16;
    } else if (count < 4) {
        count = 4;
    }
    // ROOD_PC: setting menu_gradient smooth: the lines are drawn as one quad whose brightness runs down it (smoothBand), not one step to
    // a line, which at a higher resolution is a stair of bands. Same ends and extent: line i of the game's is (count - i) / (count + 1).
    const smooth: bool = if (psx.weak(Smooth, "pc_menu_gradient_smooth")) |on| on() != 0 else false;
    if (smooth) smoothBand(ot, offset, y, @intCast(count));
    var i: c_uint = 0;
    while (i < count) : (i += 1) { // i < count <= 16
        var brightness: c_uint = if (smooth) 128 else ((count - i) * 128) / (count + 1);
        const page: c_uint = (@as(c_uint, @bitCast(offset + 256)) >> 6) | 0x100;
        const page2: c_uint = (@as(c_uint, @bitCast(offset)) >> 6) | 0x100;
        if (!smooth) {
            _ = sprite_item.sprite(ot, @bitCast(brightness), (y << 16) | 256, 0x10040, sprite_item.pageMode(page), y << 8);
            _ = sprite_item.sprite(ot, @bitCast(brightness), y << 16, 0x10100, sprite_item.pageMode(page2), y << 8);
        }
        brightness = page2;
        if (y < 128) {
            y -%= 1;
            if (y < 0) {
                break;
            }
        } else {
            y +%= 1;
            if (y >= 240) {
                break;
            }
        }
    }
    if (y < 128) {
        if (y >= 0) {
            sprite_item.tileFlat(ot, false, 0, 0, ((y +% 1) << 16) | 320);
        }
    } else {
        if (y < 240) {
            sprite_item.tileFlat(ot, false, 0, y << 16, (0xF00000 -% (y << 16)) | 320);
        }
        if (box.state == @as(c_int, box.unk22) + 1) {
            // menu_edges: a menu's information box (box 7) holds the screen's left edge with its header (pc_menu_info_edge, 5BF94.c).
            const header = Header{ .y = y -% 7, .flags = @bitCast(@as(c_int, psx.getBits(&box.flags, "unk0_8")) - 1) };
            const infoEdge: c_int = if (psx.weak(InfoEdge, "pc_menu_info_edge")) |e| e(id) else 0;
            if (infoEdge != 0 and psx.weak(EdgeCall, "pc_menu_edge_call") != null) {
                psx.weak(EdgeCall, "pc_menu_edge_call").?(infoEdge, &drawHeader, @constCast(&header));
            } else {
                drawHeader(@constCast(&header));
            }
        }
    }
}
