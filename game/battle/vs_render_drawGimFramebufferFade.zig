//! Draws the two frame sprites of a gim image (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");
const sprite_item = @import("common").sprite_item;
const frames = @import("common").frames;

const Count = *const fn () callconv(.c) c_int;
const Layer = *const fn (c_int, c_int) callconv(.c) void;

/// orig: vs_render_drawGimFramebufferFade (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Draws the image's two frame sprites, offset by the frame buffer's x position.
pub fn vs_render_drawGimFramebufferFade(gim: ?*v.gim_t, arg1: c_int, prims: [*c]c_uint) callconv(.c) void {
    const temp_s0: c_int = @as(c_int, gim.?.brightness);

    if (temp_s0 == 0x80) {
        c.vs_render_drawGimTiles(@ptrCast(gim), arg1, prims);
        return;
    }

    v.g.vs_render_gimBlendSelect().* = 1;

    c.vs_render_drawGimTiles(@ptrCast(gim), arg1, prims);

    // the frame shown (the other buffer)
    const shown = frames.buffer(if (v.g.vs_main_frameBuf().* == 0) 1 else 0);

    // The pair shows the held picture across the viewport.
    const pair_start = psx.weak(Count, "pc_frame_count").?();
    // (no texel word: the packets' was whatever the buffer held; they copy the frame buffer in 15-bit colour, its own rows: the original's
    // 240 read past a 224-row frame into the texels below it)
    const rows: c_int = @min(frames.size(shown)[1], 0xF0);
    _ = sprite_item.sprite(prims, 0x80 -% temp_s0, 0, rows << 16 | 0x100, sprite_item.pageMode(@bitCast(frames.page(shown, 0, 0, 1))), 0);
    _ = sprite_item.sprite(prims, 0x80 -% temp_s0, 0x100, rows << 16 | 0x40, sprite_item.pageMode(@bitCast(frames.page(shown, 0x100, 0, 1))), 0);
    psx.weak(Layer, "pc_frame_view_layer").?(pair_start, c.PC_LAYER_VIEW_PIXELS);
}
