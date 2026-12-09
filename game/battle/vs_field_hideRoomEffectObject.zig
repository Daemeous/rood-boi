//! Battle unit 2842C: a conditional store of 0x100 through a guest pointer
//! (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_2842C");

/// orig: vs_field_hideRoomEffectObject (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Stores 0x100 at the pointer in `arg0.sceneEntry` when `arg0.objectId` is non-negative; returns 0.
pub fn vs_field_hideRoomEffectObject(arg0: ?*v.func_80092F74_t, _: ?*v.vs_field_RoomEffectCommand) callconv(.c) c_int {
    if (arg0.?.objectId >= 0) {
        psx.get(arg0.?.sceneEntry).?.* = 0x100;
    }
    return 0;
}
