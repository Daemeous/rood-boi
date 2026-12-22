//! Screen geometry and the display and draw environments for a frame buffer (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const gte = common.gte;
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_render_configureFieldDisplay (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets the geometry and both frame buffers' display and draw environments for a width and height, with their background colour, then puts the current frame's environments.
pub fn vs_render_configureFieldDisplay(arg0: c_int, arg1: c_int, arg2: c_int, arg3: c_int, arg4: c_int, arg5: c_int) callconv(.c) void {
    const temp_s3: c_uint = psx.conv(c_uint, arg1 -% 16);
    const half: c_int = psx.conv(c_int, temp_s3 +% (temp_s3 >> 31)) >> 1;

    gte.setProjectionOrigin(@divTrunc(arg0, 2), half +% 0x10);
    gte.setProjectionDistance(arg2);

    c.vs_main_setFrames(arg0, arg1, 0, arg3, arg4, arg5);

    v.g.vs_render_legacyViewportLeft().* = 0;
    v.g.vs_render_legacyViewportTop().* = 0;
    v.g.vs_render_viewportWidth().* = psx.conv(i16, arg0);
    v.g.vs_render_viewportHeight().* = psx.conv(u16, temp_s3);

    c.vs_main_showFrame(v.g.vs_main_frameBuf().*);
}
