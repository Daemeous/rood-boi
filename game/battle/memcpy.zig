//! Byte copy of whole 8-byte blocks for battle (pc/src/game/BATTLE/BATTLE.PRG/573B8.c).
const psx = @import("common").psx;
const c = @import("c_573B8");

/// orig: vs_battle_memcpy (pc/src/game/BATTLE/BATTLE.PRG/573B8.c)
/// Copies numBytes (a positive multiple of 8) from src to dst, four shorts at a time.
pub fn memcpy(dst: ?*anyopaque, src: ?*const anyopaque, numBytes: c_int) callconv(.c) void {
    if (numBytes <= 0 or (numBytes & 7) != 0) {
        c.pc_unimplemented("vs_battle_memcpy size not a positive multiple of 8");
    }
    var to: [*]align(1) i16 = @ptrCast(dst.?);
    var from: [*]align(1) const i16 = @ptrCast(src.?);
    const end: [*]align(1) const i16 = @ptrCast(psx.at(from, @divExact(numBytes, 2)));
    // do { ... } while (from != end): the first block is always copied.
    while (true) {
        to[0] = from[0];
        to[1] = from[1];
        to[2] = from[2];
        to[3] = from[3];
        from += 4;
        to += 4;
        if (from == end) break;
    }
}
