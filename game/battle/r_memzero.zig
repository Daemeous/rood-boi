//! Zeroes memory from the end (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;

/// orig: vs_battle_rMemzero (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Zeroes the words below base + size, from the top down, until base (size a positive multiple of 4: the C loops past base otherwise).
pub fn rMemzero(base: ?*anyopaque, size: c_int) callconv(.c) void {
    const words: [*]align(1) c_int = @ptrCast(base.?);
    var index = @divExact(size, @sizeOf(c_int));
    while (true) {
        index -%= 1;
        psx.at(words, index).* = 0;
        if (index == 0) break;
    }
}
