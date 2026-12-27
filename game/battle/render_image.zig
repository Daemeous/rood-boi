//! Uploads an image to VRAM (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const v = @import("views_5BF94");
const image = common.image;

/// orig: vs_battle_renderImage (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Uploads `buffer` to the rectangle whose x, y and w, h words are `xy` and `wh`, as a `kind` (common.image) named `name` (the image table).
/// (The PS1's upload ran after the call returned, so its RECT stayed in one of eight kept RECTs, vs_render_legacyUploadRects; ours is done
/// when the call returns, and its RECT is the call's own.)
pub fn renderImage(xy: c_int, buffer: ?*anyopaque, wh: c_int, kind: c_int, name: [*c]const u8) callconv(.c) void {
    var rect: v.RECT = undefined;
    @as(*align(2) c_int, @ptrCast(&rect.x)).* = xy;
    @as(*align(2) c_int, @ptrCast(&rect.w)).* = wh;
    image.upload(&rect, buffer, kind, name);
}
