//! Sets up a room door section from the script bytes at `arg0`
//! (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const std = @import("std");
const common = @import("common");
const psx = common.psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_scriptChangeRoomThroughDoor (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Builds a room door section from its script bytes and runs the door setup; returns 0 once the state completes, else 1.
pub fn vs_event_scriptChangeRoomThroughDoor(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    // uninitialised in the original (stack); zeroed here.
    var sp10: v._mpdRoomDoorSection_t = std.mem.zeroes(v._mpdRoomDoorSection_t);
    const state = v.g.vs_event_roomChangeState();

    if (state.* == 0) {
        sp10.zndId = arg0[1];
        sp10.mpdId = arg0[2];
        psx.setBits(&sp10, "entryTileX", psx.conv(u5, arg0[3]));
        psx.setBits(&sp10.tileLocation, "entrySurface", psx.conv(u3, arg0[4]));
        psx.setBits(&sp10.entryWord.entry, "entryTileZ", psx.conv(u5, arg0[5]));
        psx.setBits(&sp10, "entryFacing", psx.conv(u2, arg0[6]));
        psx.setBits(&sp10, "hasEntryStep", psx.conv(u1, arg0[7]));
        psx.setBits(&sp10.entryWord.entry, "walksIn", psx.conv(u1, @as(c_int, arg0[7]) >> 1));

        if (arg0[1] == 0) {
            c.vs_field_beginScriptedRoomTransition(@ptrCast(&sp10), @as(c_int, arg0[8]), @as(c_int, arg0[9]));
        } else {
            _ = c.vs_audio_setZoneMusicSwitchEnabled((@as(c_int, arg0[7]) >> 3) & 1);
            c.vs_field_beginScriptedZoneTransition(@ptrCast(&sp10), @as(c_int, arg0[8]), @as(c_int, arg0[9]));
        }
        state.* = if ((@as(c_int, arg0[7]) & 4) != 0) 1 else 3;
    }

    if (state.* == 2) {
        state.* = 0;
        return 0;
    }
    return 1;
}
