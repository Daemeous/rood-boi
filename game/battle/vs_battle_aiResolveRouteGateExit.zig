//! Looks up a pair in the vs_battle_roomNavigationRouteGates table and reports its partner entry, or copies arg0 when no entry matches (pc/src/game/BATTLE/BATTLE.PRG/771A8.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_771A8");

/// orig: vs_battle_aiResolveRouteGateExit (pc/src/game/BATTLE/BATTLE.PRG/771A8.c)
/// Finds arg0's entry in the vs_battle_roomNavigationRouteGates pairs and writes the partner entry to arg1; with no match, copies arg0 to arg1 as a 32-bit word.
pub fn vs_battle_aiResolveRouteGateExit(arg0: ?*v.func_800DFA54_t, arg1: ?*v.func_800DFA54_t) callconv(.c) void {
    const table = v.g.vs_battle_roomNavigationRouteGates().*.?;
    const src = arg0.?;

    var i: c_int = 0;
    while (i < 8) : (i += 1) {
        const entry = psx.at(table, i * 2);
        if (@as(c_int, psx.getBits(entry, "tileX")) == @as(c_int, src.tileX) and
            @as(c_int, psx.getBits(entry, "tileZ")) == @as(c_int, src.tileZ))
        {
            // Odd entries pair with the even entry below them, even with the one above.
            if ((i & 1) != 0) {
                i -= 1;
            } else {
                i += 1;
            }
            const partner = psx.at(table, i * 2 + 1);
            const dst = arg1.?;
            dst.tileX = psx.conv(u8, psx.getBits(partner, "tileX"));
            dst.tileZ = psx.conv(u8, psx.getBits(partner, "tileZ"));
            dst.pairIndex = psx.conv(u8, i >> 1);
            return;
        }
    }

    // No match: the C copies the whole 4 bytes at arg0 (the struct is 3 bytes).
    const dst32: *align(1) u32 = @ptrCast(arg1.?);
    dst32.* = @as(*align(1) const u32, @ptrCast(src)).*;
}
