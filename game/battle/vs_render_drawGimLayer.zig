//! Draws one of the loaded GIM images (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");
const image = common.image;
const gim_images = @import("gim_images.zig");

/// orig: vs_render_drawGimLayer (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Image `index` of vs_render_gimLayers, unless hidden (brightness 0, mode other than 2): its CLUT from its palette and flags, drawn by its mode's drawer (vs_render_gimLayerDrawRoutines) into the front or the menu OT. ROOD_PC: the classic-site record around the draw, and the opening's ready hook.
pub fn vs_render_drawGimLayer(index: c_int) callconv(.c) void {
    const Drawer = *const fn (?*v.gim_t, c_int, [*c]c_uint) callconv(.c) void;
    const Site = *const fn (c_int, ?*anyopaque, c_int, c_int, ?*anyopaque, ?*anyopaque) callconv(.c) void;
    const gim = psx.at(v.g.vs_render_gimLayers().*.?, index);
    var clut: c_int = undefined;
    if (gim.brightness == 0 and psx.getBits(gim, "drawMode") != 2) {
        return;
    }
    // ROOD_PC: the CLUT is the picture's palette row's (gim_images.zig), by handle: its own 256 colours, or the layer's 16 (4-bit); a
    // layer of 8 bits without a CLUT of its own reads the palette bank's slot 3 (vs_main_loadClut).
    if (psx.getBits(gim, "is8Bit") != 0) {
        if (psx.getBits(gim, "slotClut") != 0) {
            clut = image.pc_image_palette_word(gim_images.palette(gim.id), 0, 0);
        } else {
            clut = (227 << 6) | ((768 >> 4) & 0x3F);
        }
    } else {
        clut = image.pc_image_palette_word(gim_images.palette(gim.id), index *% 16, 0);
    }
    v.g.vs_render_gimBlendSelect().* = 0;
    // ROOD_PC: PC_CLASSIC (classic_hook.h) around the draw: the image, its drawer, CLUT and slot.
    const scratch = v.g.vs_scratch();
    const ot: [*c]c_uint = if ((gim.scale & 0x4000) != 0)
        psx.at(@as([*]u32, @ptrCast(@alignCast(psx.get(scratch.depthOt).?))), 0x7FE - @as(isize, index))
    else
        psx.at(@as([*]u32, @ptrCast(@alignCast(psx.get(scratch.frontOt).?))), 6 - @as(isize, index) * 2);
    var record = c.pc_classic_image{
        .image = index,
        .mode = psx.getBits(gim, "drawMode"),
        .clut = clut << 16,
        .slot = @truncate(@as(isize, @bitCast(@intFromPtr(ot) -% @intFromPtr(psx.get(scratch.depthOt).?)))),
        .gim = gim,
    };
    const first: ?*anyopaque = v.g.vs_scratch().nextPrim;
    const drawer: ?Drawer = @ptrCast(psx.at(v.g.vs_render_gimLayerDrawRoutines(), psx.getBits(gim, "drawMode")).*); // vs_render_gimLayerDrawRoutines[4]: the 3-bit mode is not checked
    drawer.?(gim, clut << 16, ot);
    if (psx.weak(Site, "pc_classic_site")) |site| site(19, &record, index, 0, first, v.g.vs_scratch().nextPrim); // PC_CLASSIC_SITE_IMAGE
    // ROOD_PC: the opening's first image is ready.
    if (index == 0 and gim.brightness == 0x80) {
        c.pc_opening_image_ready(gim.id);
    }
}
