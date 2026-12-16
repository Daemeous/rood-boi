//! Matches the camera's tile and facing against the MPD view triggers.
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");
/// ROOD_PC: the right stick's free view's yaw from the game's (pc/src/camera_stick.c), 4096 to the turn; 0 when none.
const StickViewYaw = *const fn () callconv(.c) c_int;

const MpdViewTrigger = extern struct {
    tile: packed struct(u16) {
        tileX: u5,
        tileZ: u5,
        floorLayer: u1,
        viewDirection: u3,
        mode: u1,
        reserved: u1,
    },
    effectCount: u16,
    effectIds: [0]u8,

    comptime {
        if (@sizeOf(@This()) != @sizeOf(v._mpdRoomSection11) or
            @offsetOf(@This(), "effectIds") != @offsetOf(v._mpdRoomSection11, "effectIds"))
            @compileError("MPD view trigger layout changed");
    }
};

/// orig: vs_field_applyCameraGeometryOcclusion (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
pub fn vs_field_applyCameraGeometryOcclusion(tileX: c_int, tileZ: c_int, floorLayer: c_int, mode: c_int) callconv(.c) c_int {
    const room = v.g.vs_battle_roomData();
    const start = psx.get(room.section11) orelse return 0;
    c.vs_field_clearGeometryOcclusion();
    // ROOD_PC: the view triggers hide what the view drawn would see through: the right stick's free view turns it.
    const free: c_int = if (psx.weak(StickViewYaw, "pc_camera_stick_view_yaw")) |yaw| yaw() else 0;
    const facing: c_int = ((v.g.vs_view().camera.angles.vy +% free +% 0x900) & 0xFFF) >> 9;
    const length: c_int = psx.conv(c_int, room.header.section11Len);
    const bytes: [*]u8 = @ptrCast(start);
    var offset: c_int = 0;
    while (offset < length) {
        const trigger: *align(1) const MpdViewTrigger = @ptrCast(psx.at(bytes, offset));
        const ids: [*]const u8 = &trigger.effectIds;
        if (trigger.tile.tileX == tileX and trigger.tile.tileZ == tileZ and
            trigger.tile.floorLayer == floorLayer and trigger.tile.mode == mode and
            trigger.tile.viewDirection == facing)
        {
            for (ids[0..trigger.effectCount]) |id| c.vs_field_disableRoomGeometryGroup(id);
            return 1;
        }
        offset +%= @sizeOf(MpdViewTrigger) + ((@as(c_int, trigger.effectCount) + 3) & ~@as(c_int, 3));
    }
    return 0;
}
