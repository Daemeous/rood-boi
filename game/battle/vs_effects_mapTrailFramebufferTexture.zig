//! Sets the shown frame's page on record 1 and draws the four records of a quad at their
//! left edge (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const frames = @import("common").frames;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_mapTrailFramebufferTexture (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Finds the leftmost of four records, sets record 1's page from the frame buffer and passes each record to vs_effects_clampTrailTexturePoint.
pub fn vs_effects_mapTrailFramebufferTexture(arg0: ?*v.func_800CF988_t, arg1: c_int, arg2: c_int, arg3: c_int) callconv(.c) void {
    const a = arg0.?;
    var left: c_int = 320;

    if (@as(c_int, a.vertices[0].x) < left) {
        left = a.vertices[0].x;
    }

    if (@as(c_int, a.vertices[1].x) < left) {
        left = a.vertices[1].x;
    }

    if (@as(c_int, a.vertices[2].x) < left) {
        left = a.vertices[2].x;
    }

    if (@as(c_int, a.vertices[3].x) < left) {
        left = a.vertices[3].x;
    }

    left &= ~@as(c_int, 0x3F);
    // the frame shown (the other buffer), from the strip's column on
    const shown = frames.buffer(1 - (v.g.vs_main_frameBuf().* & 1));
    a.vertices[1].textureWord = psx.conv(i16, frames.page(shown, left, 0, 0) | arg3);
    const offset: c_int = arg1 -% left;

    c.vs_effects_clampTrailTexturePoint(offset, arg2, @as(*align(1) c_int, @ptrCast(&a.vertices[0].x)).*, &a.vertices[0].uv);
    c.vs_effects_clampTrailTexturePoint(offset, arg2, @as(*align(1) c_int, @ptrCast(&a.vertices[1].x)).*, &a.vertices[1].uv);
    c.vs_effects_clampTrailTexturePoint(offset, arg2, @as(*align(1) c_int, @ptrCast(&a.vertices[2].x)).*, &a.vertices[2].uv);
    c.vs_effects_clampTrailTexturePoint(offset, arg2, @as(*align(1) c_int, @ptrCast(&a.vertices[3].x)).*, &a.vertices[3].uv);
}
