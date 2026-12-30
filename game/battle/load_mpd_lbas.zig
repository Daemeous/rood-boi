//! Copies a zone's MPD table into a fresh heap block (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: _loadMpdLbas (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Allocates the zone's MPD file table on the heap and copies the `size` bytes of records at `arg0` into it: spans of the rooms' files
/// (the reader turned the disc's sectors into files when it read the ZND, asset_catalog.c pc_asset_spans).
pub fn loadMpdLbas(arg0: ?*anyopaque, size: c_int) callconv(.c) void {
    if (size == 0) {
        c.vs_main_nop9(0x8B, 0);
    }
    psx.put(&v.g._zoneContext().mpdFiles, common.heap.bytes(c, "mpd_file_table", psx.conv(c_uint, size)));
    c.vs_main_memcpy(@ptrCast(psx.get(v.g._zoneContext().mpdFiles)), arg0, psx.conv(c_uint, size));
}
