//! The battle target row and its leader line: the row's plate, text and
//! sweep (pc/src/game/BATTLE/BATTLE.PRG/58578.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_58578");
const c = @import("c_58578");
const sprite_item = common.sprite_item;

const target_row = @import("target_row.zig");

/// orig: vs_battle_drawSphereTargetLabel (pc/src/game/BATTLE/BATTLE.PRG/58578.c)
/// Draws target row `arg0`: its gradient plate and text, then its leader line to the projected point when selected.
pub fn vs_battle_drawSphereTargetLabel(arg0: ?*target_row.Row) callconv(.c) void {
    const row = arg0.?;
    const selected = target_row.selection(row);
    const SiteFn = *const fn (c_int, ?*anyopaque, c_int, c_int, ?*anyopaque, ?*anyopaque) callconv(.c) void;

    var sxy: c_int = undefined;
    var gradient: c_int = @as(c_int, row.gradient);
    var color0: c_int = undefined;
    var color1: c_int = undefined;
    var x: c_int = undefined;
    var y: c_int = undefined;
    var xy: c_int = undefined;
    var ringXy: c_int = undefined;
    var textXy: c_int = undefined;
    var color: c_int = undefined;
    var pcRowFirst: ?*anyopaque = undefined;

    const table: [*]align(1) c_uint = @ptrCast(psx.get(v.g.vs_scratch().frontOt).?);
    const np: [*]align(1) c_uint = @ptrCast(psx.at(table, 2 -% @as(c_int, selected)));

    if (selected != 0) gradient = 8;
    color0 = 8 -% gradient;
    const colorIndex: c_uint = psx.conv(c_uint, @as(c_int, row.fade) *% 8);
    color0 = c.vs_battle_uiGradientStop(psx.conv(c_uint, color0), colorIndex, 0x80);
    color1 = c.vs_battle_uiGradientStop(psx.conv(c_uint, gradient), colorIndex, 0x80);

    xy = @as(c_int, row.screenX);
    const isLeft = xy < 160;
    if (isLeft) {
        y = color0;
        color0 = color1;
        color1 = y;
    }
    y = @as(c_int, row.offsetY) +% @as(c_int, v.g.vs_battle_targetColumnTopOffset().*);
    x = xy;
    if (isLeft) {
        x +%= 0x42;
    } else {
        x +%= 6;
    }
    color = 0x404040;
    textXy = (x & 0xFFFF) | ((y -% 1) << 16);
    if (selected != 0) color = 0x808080;

    var pcRow: v.pc_classic_target_row = undefined;
    pcRow.row = arg0;
    pcRow.text = row.limbName;
    pcRow.x = @as(c_int, row.screenX);
    pcRow.y = y;
    pcRow.selected = @as(c_int, selected);
    pcRow.fade = @as(c_int, row.gradient);
    pcRow.bank = @as(c_int, row.fade);
    pcRow.slot = @truncate(@as(isize, @bitCast(@intFromPtr(np) -% @intFromPtr(psx.get(v.g.vs_scratch().depthOt).?))));
    pcRowFirst = v.g.vs_scratch().nextPrim;

    c.vs_battle_renderTextRawColor(row.limbName, textXy, color, @ptrCast(np));

    if (gradient != 0) row.gradient = psx.conv(u8, gradient -% 1);
    x = @as(c_int, row.screenX) & 0xFFFF;
    gradient = @as(c_int, @intFromBool(@as(c_int, row.screenX) < 160)) *% 2;

    // The row's plate as draw items at its slot: a black tile (the draw mode the GPU is in), then in the dithered mode a gradient quad
    // that leaves mode 0 set (the packet's four parts, in the order they draw: the last added draws first).
    sprite_item.drawMode(@ptrCast(np), @bitCast(@as(c_uint, 0xE1000000)));
    sprite_item.shaded(@ptrCast(np), 4, false, &[4]c_int{ color0, color1, color0, color1 }, &[4]c_int{
        x | (y << 16),
        ((x +% 0x48) & 0xFFFF) | (y << 16),
        x | ((y +% 8) << 16),
        ((x +% 0x48) & 0xFFFF) | ((y +% 8) << 16),
    });
    sprite_item.drawMode(@ptrCast(np), @bitCast(@as(c_uint, 0xE1000200)));
    sprite_item.tileFlat(@ptrCast(np), false, 0, ((x +% 2 -% gradient) & 0xFFFF) | ((y +% 2) << 16), (gradient +% 0x48) | 0x80000);

    if (psx.weak(SiteFn, "pc_classic_site")) |site| {
        site(20, &pcRow, pcRow.x, pcRow.y, pcRowFirst, v.g.vs_scratch().nextPrim);
    }

    if (selected != 0) {
        y +%= 4;
        c.vs_render_loadFrameViewMatrix();
        const frame = common.gte.frame();

        // PC_GTE_UNNARROWED: the projection is anchored while it runs.
        v.g.pc_gte_anchored().* +%= 1;
        const projected = common.gte.project(&frame, &row.worldPosition);
        v.g.pc_gte_anchored().* -%= 1;

        sxy = projected.sxy;

        var pcLine: v.pc_classic_target_line = undefined;
        pcLine.row = arg0;
        pcLine.x = @as(c_int, psx.conv(i16, sxy));
        pcLine.y = sxy >> 16;
        pcLine.row_x = @as(c_int, row.screenX);
        pcLine.row_y = y -% 4;
        pcLine.age = @as(c_int, row.pulsePhase);
        pcRowFirst = v.g.vs_scratch().nextPrim;

        if (@as(c_int, row.screenX) < 160) {
            x = (x +% 0x47) & 0xFFFF;
            ringXy = x | (y << 16);
            c.vs_battle_drawLeftTargetLabelLink(sxy, ringXy, @as(c_int, row.pulsePhase) -% 2);
            if (@as(c_int, row.pulsePhase) >= 18) {
                c.vs_battle_drawLeftTargetLabelLink(sxy, ringXy, (@as(c_int, row.pulsePhase) +% 14) & 0x1F);
            }
        } else {
            ringXy = x | (y << 16);
            c.vs_battle_drawRightTargetLabelLink(sxy, ringXy, @as(c_int, row.pulsePhase) -% 2);
            if (@as(c_int, row.pulsePhase) >= 18) {
                c.vs_battle_drawRightTargetLabelLink(sxy, ringXy, (@as(c_int, row.pulsePhase) +% 14) & 0x1F);
            }
        }

        if (psx.weak(SiteFn, "pc_classic_site")) |site| {
            site(21, &pcLine, pcLine.x, pcLine.y, pcRowFirst, v.g.vs_scratch().nextPrim);
        }
    }
}
