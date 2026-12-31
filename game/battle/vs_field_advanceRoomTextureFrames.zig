//! Advances an animated texture's tick and frame (pc/src/game/BATTLE/BATTLE.PRG/2842C.c). The room's renderer draws the frame on the
//! polygon's base UVs (pc/src/room_effects.c); the polygon is not written.
const common = @import("common");
const psx = common.psx;
const v = @import("views_2842C");

/// orig: vs_field_advanceRoomTextureFrames (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// orig: pc_cb_80091C6C (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Steps an animated quad's tick and frame; from its first step the renderer draws that frame.
pub fn vs_field_advanceRoomTextureFrames(arg0: ?*v.vs_field_TextureFrameEffect) callconv(.c) c_int {
    const anim = arg0.?;
    anim.tick +%= 1;
    if (@as(c_int, anim.tick) > @as(c_int, anim.delay)) {
        anim.tick = 0;
        anim.frame +%= 1;
        if (@as(c_int, anim.frame) >= @as(c_int, anim.frameCount)) {
            anim.frame = 0;
        }
        anim.unstepped = 0;
    }
    return 1;
}
