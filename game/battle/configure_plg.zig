//! Stores the PLG load's file (asset id) and the entry point count
//! (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const v = @import("views_6F014");

/// orig: vs_battle_configurePlg (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Records the file (asset id) of the PLG being loaded (its module is opened: the original's size went to a read) and its entry
/// point count.
pub fn configurePlg(asset: c_int, entryPointCount: c_int) callconv(.c) void {
    v.g._plgLoadAsset().* = asset;
    v.g._plgEntryPointCount().* = entryPointCount;
}
