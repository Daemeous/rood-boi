//! Loads the zone's ZND enemy tables into heap blocks (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: _loadZndEnemies (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Copies the zone's enemy count, zud file table and enemy records into heap blocks; clears both pointers when there are none.
pub fn loadZndEnemies(data: [*c]c_int, _: c_int) callconv(.c) void {
    const zc = v.g._zoneContext();
    zc.zndEnemyCount = data[0];

    if (zc.zndEnemyCount != 0) {
        // the ZUD files: the disc's records (sector, size) kept as files of the catalog
        psx.put(&zc.zudFiles, c.vs_main_allocHeap(psx.conv(c_uint, zc.zndEnemyCount) *% @sizeOf(v.vs_main_DataFile)));
        const records: [*]const v.vs_main_CdFile = @ptrCast(@alignCast(psx.at(data, 1)));
        for (0..@as(usize, @intCast(zc.zndEnemyCount))) |i| {
            c.vs_main_dataFileOf(@ptrCast(&records[i]), psx.cptr(c.vs_main_DataFile, psx.at(psx.get(zc.zudFiles).?, @as(c_int, @intCast(i)))));
        }
        psx.put(&zc.zndEnemies, c.vs_main_allocHeap(psx.conv(c_uint, zc.zndEnemyCount) *% @sizeOf(v._zndEnemy)));
        // data + (count * 2 + 1): int arithmetic, then the pointer offset.
        c.vs_main_memcpy(
            psx.get(zc.zndEnemies),
            @ptrCast(psx.at(data, (zc.zndEnemyCount *% 2) +% 1)),
            psx.conv(c_uint, zc.zndEnemyCount) *% @sizeOf(v._zndEnemy),
        );
        return;
    }

    psx.put(&zc.zudFiles, null);
    psx.put(&zc.zndEnemies, null);
}
