//! Room section 9 lookup for the battle room (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");

/// orig: vs_field_activeRoomTriggers (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Returns the battle room's section 9 and stores its entry count (section9Len / 12) in `arg0`, or 0 and null.
pub fn vs_field_activeRoomTriggers(arg0: [*c]c_int) callconv(.c) ?*v._mpdRoomSection9 {
    const flags = v.g.vs_main_stateFlags();
    if (flags.floorTrapsDisabled20 != 0 or flags.floorTrapsDisabled40 != 0) {
        arg0.?.* = 0;
        return null;
    }
    const room = v.g.vs_battle_roomData();
    if (psx.get(room.section9)) |triggers| {
        arg0.?.* = psx.conv(c_int, room.header.section9Len / 12);
        // The caller receives the stored pointer, even when it is not aligned.
        @setRuntimeSafety(false);
        return @ptrCast(@alignCast(triggers));
    }
    arg0.?.* = 0;
    return null;
}
