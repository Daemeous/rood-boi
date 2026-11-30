//! Stores the PLG load context (asset id, size) and the entry point count
//! (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_6F014");

/// orig: vs_battle_configurePlg (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Records the file (asset id) and size of the PLG being loaded and its entry point count.
pub fn configurePlg(asset: c_int, size: c_int, entryPointCount: c_int) callconv(.c) void {
    v.g._plgLoadContext().asset = psx.conv(u16, asset);
    v.g._plgLoadContext().size = psx.conv(u16, size);
    v.g._plgEntryPointCount().* = entryPointCount;
}
