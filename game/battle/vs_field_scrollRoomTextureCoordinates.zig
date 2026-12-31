//! Scrolls a textured quad's UV window (pc/src/game/BATTLE/BATTLE.PRG/2842C.c). The room's renderer draws the window's position on
//! the polygon's base UVs (pc/src/room_effects.c); the polygon is not written.
const psx = @import("common").psx;
const v = @import("views_2842C");

/// orig: vs_field_scrollRoomTextureCoordinates (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// orig: pc_cb_80091E10 (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Advances a scrolling UV window every `delay` ticks; from its first step the renderer draws the window's position.
pub fn vs_field_scrollRoomTextureCoordinates(arg0: ?*v.vs_field_TextureScrollEffect) callconv(.c) c_int {
    const quad = arg0.?;

    // ++tick is a u8 increment: the stored (wrapped) value is what the comparison sees.
    quad.tick +%= 1;
    if (@as(c_int, quad.tick) > @as(c_int, quad.delay)) {
        const baseU: c_int = quad.baseU;
        const baseV: c_int = quad.baseV;
        const width: c_int = quad.width;
        const height: c_int = quad.height;
        const windowWidth: c_int = quad.windowWidth;
        const windowHeight: c_int = quad.windowHeight;

        var uPos: c_int = @as(c_int, quad.currentU) +% @as(c_int, quad.stepU);
        var vPos: c_int = @as(c_int, quad.currentV) +% @as(c_int, quad.stepV);
        quad.tick = 0;

        if (uPos < baseU) {
            uPos = baseU +% width -% windowWidth;
        }
        if (vPos < baseV) {
            vPos = baseV +% height -% windowHeight;
        }
        if (baseU +% width < uPos +% windowWidth) {
            uPos = baseU;
        }
        if (baseV +% height < vPos +% windowHeight) {
            vPos = baseV;
        }

        quad.currentU = psx.conv(u8, uPos);
        quad.currentV = psx.conv(u8, vPos);

        quad.unstepped = 0;
    }
    return 1;
}
