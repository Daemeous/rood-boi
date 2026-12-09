//! Room section flag: stores a byte into the battle room data's unk1 when its unk0 is set (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");

/// orig: vs_field_setRoomRenderingEnabled (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Stores arg0 (truncated to a byte) into vs_battle_roomData.isDisplayed when its isLoaded flag is set.
pub fn vs_field_setRoomRenderingEnabled(arg0: c_int) callconv(.c) void {
    const room = v.g.vs_battle_roomData();
    if (room.isLoaded != 0) {
        room.isDisplayed = psx.conv(u8, arg0);
    }
}
