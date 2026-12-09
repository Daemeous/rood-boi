//! Passes two script bytes to vs_event_restoreEventFieldCamera and sets vs_event_isFieldCameraRestoreScripted (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_scriptRestoreFieldCamera (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Calls vs_event_restoreEventFieldCamera with the two script bytes (-1 where unset) and sets vs_event_isFieldCameraRestoreScripted.
pub fn vs_event_scriptRestoreFieldCamera(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    const first: c_int = if (arg0[1] != 0xFF) (@as(c_int, arg0[1]) +% 4) & 7 else -1;
    const second: c_int = if (arg0[2] != 0) @as(c_int, arg0[2]) else -1;
    c.vs_event_restoreEventFieldCamera(psx.conv(c_short, first), second);
    v.g.vs_event_isFieldCameraRestoreScripted().* = 1;
    return 0;
}
