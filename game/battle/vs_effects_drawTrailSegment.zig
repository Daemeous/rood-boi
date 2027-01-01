//! Draws one segment of an effect trail (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const std = @import("std");
const common = @import("common");
const psx = common.psx;
const gte = common.gte;
const v = @import("views_5BF94");
const c = @import("c_5BF94");
const sprite_item = common.sprite_item;

/// orig: vs_effects_drawTrailSegment (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Projects the segment's four points (RotAverage4) and, inside the depth range, adds a quad: Gouraud from table vs_effects_trailColors (config 6, through vs_effects_mapTrailFramebufferTexture), else textured from vs_effects_trailAdditiveColors, the head and tail brightnesses scaling the colours.
pub fn vs_effects_drawTrailSegment(trail: ?*v.effectTrailState, head: c_int, tail: c_int) callconv(.c) void {
    drawSegment(trail, head, tail, false);
}

const Segment = *const fn () callconv(.c) void;
const Stage = *const fn (*const gte.View, *const [4]*const v.SVECTOR, c_int, *const [4][2]u8, *const [4]c_int, c_int, c_int, c_int, c_int) callconv(.c) c_int;
const look: c_int = 1 | 4 | 8 | 16; // pc/src/draw_items.h: PC_ITEM_SEMI, _TEXTURED, _SHADED, _BRACKET

/// `swept`: the textured quad is drawn from the trail's own curve (pc/src/trail_native.c), at the slot and with the colours the game gives it here.
pub fn drawSegment(trail: ?*v.effectTrailState, head: c_int, tail: c_int, swept: bool) void {
    const t = trail.?;
    const frame = gte.frame();
    const projected = gte.average4(&frame, &t.previousFirst, &t.currentFirst, &t.previousSecond, &t.currentSecond);
    const xy: [4]c_int = projected.sxy;
    const depth: c_int = @intCast(projected.otz);
    t.projectionDepth = projected.ir0;
    t.projectionFlags = @bitCast(projected.flag);
    if (psx.conv(c_uint, depth -% 17) >= 2031) {
        return;
    }
    const color: usize = psx.getBits(&t.config.bits, "color");
    var rgb: [4]c_int = undefined;
    var uv: [4]c_int = undefined;
    if ((t.config.value & 0xF00000) == 0x600000) {
        // Gouraud, opaque, from the frame buffer: its texels are where the corners are (vs_effects_mapTrailFramebufferTexture sets them and the page).
        const table = v.g.vs_effects_trailColors();
        var record: v.func_800CF988_t = std.mem.zeroes(v.func_800CF988_t);
        const head_c = [3]u8{ psx.conv(u8, @as(c_int, table[color].r) *% head -% 128), psx.conv(u8, @as(c_int, table[color].@"g") *% head -% 128), psx.conv(u8, @as(c_int, table[color].b) *% head -% 128) };
        const tail_c = [3]u8{ psx.conv(u8, @as(c_int, table[color].r) *% tail -% 128), psx.conv(u8, @as(c_int, table[color].@"g") *% tail -% 128), psx.conv(u8, @as(c_int, table[color].b) *% tail -% 128) };
        for (0..4) |k| {
            record.vertices[k].x = psx.conv(i16, xy[k]);
            record.vertices[k].y = psx.conv(i16, xy[k] >> 16);
            const c3 = if (k < 2) head_c else tail_c;
            rgb[k] = @as(c_int, c3[0]) | (@as(c_int, c3[1]) << 8) | (@as(c_int, c3[2]) << 16);
        }
        c.vs_effects_mapTrailFramebufferTexture(@ptrCast(&record), head, head, 0);
        for (0..4) |k| uv[k] = @as(c_int, @as(u16, @bitCast(record.vertices[k].uv)));
        sprite_item.gt4(depth, false, @as(c_int, @as(u16, @bitCast(record.vertices[1].textureWord))), 0, &rgb, &xy, &uv);
    } else {
        // Semi-transparent, textured from vs_effects_trailAdditiveColors's page 0x38 (0x58 for config 7) and CLUT 0x3C30, the head's and tail's brightness scaling the colour.
        const page: c_int = if ((t.config.value & 0xF0000) != 0x70000) 0x38 else 0x58;
        const texture: c_uint = psx.getBits(&t.config.bits, "texture");
        const column = psx.conv(u8, texture % 3);
        const row = psx.conv(u8, texture / 3);
        const base: u16 = psx.conv(u16, @as(c_int, column) * 2560 + @as(c_int, row) * 40);
        uv = .{ @as(c_int, base +% 0x4868), @as(c_int, base +% 0x4F68), @as(c_int, base +% 0x4887), @as(c_int, base +% 0x4F87) };
        const table = v.g.vs_effects_trailAdditiveColors();
        for (0..4) |k| {
            const weight: c_int = if (k < 2) head else tail;
            const r = psx.conv(u8, @divTrunc(@as(c_int, table[color].r) *% weight, 8));
            const g = psx.conv(u8, @divTrunc(@as(c_int, table[color].@"g") *% weight, 8));
            const b = psx.conv(u8, @divTrunc(@as(c_int, table[color].b) *% weight, 8));
            rgb[k] = @as(c_int, r) | (@as(c_int, g) << 8) | (@as(c_int, b) << 16);
        }
        if (swept) {
            var texels: [4][2]u8 = undefined;
            for (0..4) |k| texels[k] = .{ @truncate(@as(c_uint, @bitCast(uv[k]))), @truncate(@as(c_uint, @bitCast(uv[k])) >> 8) };
            const corners = [4]*const v.SVECTOR{ &t.previousFirst, &t.currentFirst, &t.previousSecond, &t.currentSecond };
            if (psx.weak(Stage, "pc_prim_stage_polygon").?(&frame, &corners, 4, &texels, &rgb, look, page, 0x3C30, depth) != 0) {
                psx.weak(Segment, "pc_trail_segment").?();
            }
        } else {
            sprite_item.gt4(depth, true, page, 0x3C30, &rgb, &xy, &uv);
        }
    }
}
