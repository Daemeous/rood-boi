//! Returns the battle global D_800F18A8 (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");

/// orig: vs_field_getZoneSoundFileId (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Returns the battle global D_800F18A8.
pub fn vs_field_getZoneSoundFileId() callconv(.c) c_int {
    return v.g._zoneContext().musicId;
}
