//! Stores a byte to the battle global vs_event_skipNextFieldCameraRestore (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const psx = @import("common").psx;
const v = @import("views_4A0A8");

/// orig: vs_event_eventFieldCameraOverride (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Sets vs_event_skipNextFieldCameraRestore to the low byte of `arg0`.
pub fn vs_event_eventFieldCameraOverride(arg0: c_int) callconv(.c) void {
    v.g.vs_event_skipNextFieldCameraRestore().* = psx.conv(u8, arg0);
}
