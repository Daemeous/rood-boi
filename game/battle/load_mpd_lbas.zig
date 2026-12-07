//! Reads a zone's MPD table into a fresh heap block as files of the catalog (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: _loadMpdLbas (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Allocates the zone's MPD file table on the heap and fills it from the `size` bytes of disc records at `arg0`: each record's sector
/// becomes the file it starts in and the sector in that file.
pub fn loadMpdLbas(arg0: ?*anyopaque, size: c_int) callconv(.c) void {
    if (size == 0) {
        c.vs_main_nop9(0x8B, 0);
    }
    const count: usize = @intCast(@divTrunc(size, @sizeOf(v.vs_main_CdFile)));
    psx.put(&v.g._zoneContext().mpdFiles, c.vs_main_allocHeap(@intCast(count * @sizeOf(v.vs_main_DataFile))));
    const records: [*]const v.vs_main_CdFile = @ptrCast(@alignCast(arg0));
    for (0..count) |i| {
        c.vs_main_dataFileOf(@ptrCast(&records[i]), psx.cptr(c.vs_main_DataFile, psx.at(psx.get(v.g._zoneContext().mpdFiles).?, @as(c_int, @intCast(i)))));
    }
}
