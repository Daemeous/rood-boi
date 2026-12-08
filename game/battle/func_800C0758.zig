//! Builds the curve vertices from the scratchpad basis and trig tables (pc/src/game/BATTLE/BATTLE.PRG/573B8.c).
const psx = @import("common").psx;
const pad = @import("common").pad;
const v = @import("views_573B8");

/// orig: func_800C0758 (pc/src/game/BATTLE/BATTLE.PRG/573B8.c)
/// Writes segments + 1 curve vertices from `index` on, from the basis and trig tables in the scratchpad; returns the next index.
pub fn func_800C0758(phase: c_int, segments: c_int, index: c_int) callconv(.c) c_int {
    const trig: [*]i16 = pad.many(i16, 0x3B0);
    const basis: [*][4]i16 = pad.many([4]i16, 0x398);
    var idx = index;
    const sphere = v.g.vs_battle_targetSphere().*;
    var i: c_int = 0;
    while (i <= segments) : ({
        idx +%= 1;
        i +%= 1;
    }) {
        const vertex = psx.at(&sphere.?.points, idx);
        const idx1: usize = @intCast((i +% phase +% 8) & 31);
        const idx2: usize = @intCast((i +% phase) & 31);
        var component: usize = 0;
        while (component < 3) : (component += 1) {
            const b0: c_int = basis[0][component];
            const t1: c_int = @as(c_int, basis[1][component]) *% @as(c_int, trig[idx1]);
            const t2: c_int = @as(c_int, basis[2][component]) *% @as(c_int, trig[idx2]);
            const sum: c_int = b0 +% (t1 >> 12) +% (t2 >> 12);
            vertex.xyz[component] = psx.conv(i16, sum);
        }
        var flags: c_int = @intFromBool(i != 0);
        if (flags != 0 and segments != 32) {
            flags +%= @as(c_int, @intFromBool(segments -% i < 2));
        }
        vertex.flags = psx.conv(i16, flags);
    }
    return idx;
}
