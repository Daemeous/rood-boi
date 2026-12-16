//! The battle camera's scene draw: the background tile layout, the full-screen
//! flash quad, and the view matrices (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");
const sky_item = common.sky_item;
/// ROOD_PC: the right stick's free view's yaw from the game's (pc/src/camera_stick.c), 0 when none.
const ViewYaw = *const fn () callconv(.c) c_int;

/// orig: vs_field_drawRoomBackground (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Draws the scene: the background layout when one is loaded, else the flash quad when set, else the camera's view matrices.
pub fn vs_field_drawRoomBackground(arg0: ?*v.VECTOR) callconv(.c) void {
    if (v.g.vs_field_isTiledBackgroundEnabled().* != 0 and v.g.vs_field_loadedBackgroundLayout().* != null) {
        const layout = v.g.vs_field_loadedBackgroundLayout().*.?;
        if (psx.conv(c_uint, layout.width -% 1) < 31 and psx.conv(c_uint, layout.height -% 1) < 31) {
            // ROOD_PC: the sky scrolls with the view drawn (the right stick's free view during an action).
            const yaw: c_int = v.g.vs_view().camera.angles.vy +% if (psx.weak(ViewYaw, "pc_camera_stick_view_yaw")) |free| free() else 0;
            const x: c_int = @divTrunc(yaw *% @as(c_int, v.g.vs_field_backgroundParallaxScaleXFixed12().*), 4096) -% @as(c_int, v.g.vs_field_backgroundOffsetX().*);
            const y: c_int = @as(c_int, v.g.vs_field_backgroundOffsetY().*) -% @divTrunc(v.g.vs_view().camera.angles.vx *% @as(c_int, v.g.vs_field_backgroundParallaxScaleYFixed12().*), 4096);

            // The sky is the renderer's: the layout, its page and CLUT, the scroll and the camera's roll (the tiles' places are made there).
            sky_item.panorama(@ptrCast(layout), @as(c_int, v.g.vs_field_legacyBackgroundTexturePage().*), 0x3BB0, x, y, fixed_angle.cosineQ12(v.g.vs_view().camera.angles.vz), fixed_angle.sineQ12(v.g.vs_view().camera.angles.vz));
        }
    } else if (v.g.vs_field_isSolidBackground().* != 0) {
        // The full-screen flash: one texel of the page, stretched over the view and tinted by the flash colour (the renderer makes the quad).
        var rgb: c_int = undefined;
        const b = v.g.vs_field_roomTintState();
        if (b.isActive != 0) {
            var red: c_int = 128 +% (@as(c_int, b.red) *% 4);
            var green: c_int = 128 +% (@as(c_int, b.green) *% 4);
            var blue: c_int = 128 +% (@as(c_int, b.blue) *% 4);
            red = @as(c_int, psx.conv(i16, c.vs_battle_clamp(psx.conv(i16, red), 0, 255)));
            green = @as(c_int, psx.conv(i16, c.vs_battle_clamp(psx.conv(i16, green), 0, 255)));
            blue = @as(c_int, psx.conv(i16, c.vs_battle_clamp(psx.conv(i16, blue), 0, 255)));
            rgb = (red & 0xFF) | ((green & 0xFF) << 8) | ((blue & 0xFF) << 16);
        } else {
            rgb = 0x808080;
        }
        sky_item.flat(rgb, 0x11, 0x38B1, 248, 248);
    } else {
        var angles: *v.VECTOR = undefined;
        if (arg0) |given| {
            angles = given;
        } else if (psx.get(v.g.vs_battle_roomData().sectionB)) |room| {
            angles = &room.backgroundRotation;
        } else {
            angles = @ptrCast(v.g.vs_field_backgroundReferenceVectors());
        }

        var position: v.VECTOR = undefined;
        position.vx = @divTrunc(v.g.vs_view().camera.position.vx, 4096);
        position.vy = @divTrunc(v.g.vs_view().camera.position.vy, 4096);
        position.vz = @divTrunc(v.g.vs_view().camera.position.vz, 4096);
        position.vx *%= v.g.vs_view().camera.farClip;
        position.vy *%= v.g.vs_view().camera.farClip;
        position.vz *%= v.g.vs_view().camera.farClip;
        position.vx = @divTrunc(position.vx, 4096);
        position.vy = @divTrunc(position.vy, 4096);
        position.vz = @divTrunc(position.vz, 4096);

        common.gte.setFrame(&v.g.vs_view().viewMatrix); // vs_render_buildScaleCompensatedRoomView and vs_render_buildRoomGeometryViewMatrix take the frame's translation

        var matrix: v.MATRIX = undefined;
        if (v.g.vs_view().camera.farClip != 4096) {
            c.vs_render_buildScaleCompensatedRoomView(psx.cptr(c.VECTOR, &position), psx.cptr(c.VECTOR, angles), psx.cptr(c.MATRIX, &matrix));
        } else {
            c.vs_render_buildRoomGeometryViewMatrix(psx.cptr(c.VECTOR, &position), psx.cptr(c.VECTOR, angles), psx.cptr(c.MATRIX, &matrix));
        }
        const background = common.gte.viewOf(&matrix, common.gte.no_screen);
        sky_item.sphere(@ptrCast(v.g.vs_field_backgroundGradientColors()), @ptrCast(&background));
    }
}
