//! Walks an array of 24-byte entries and dispatches each entry with a zero high
//! nibble in its type byte (pc/src/game/BATTLE/BATTLE.PRG/5BE50.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BE50");
const c = @import("c_5BE50");

/// orig: vs_battle_updateSphereTargetHighlights (pc/src/game/BATTLE/BATTLE.PRG/5BE50.c)
/// Runs the entries of an array whose type byte has a zero high nibble, through one of two handlers chosen by a lookup.
pub fn vs_battle_updateSphereTargetHighlights(arg0: ?*v.func_800C4650_t, arg1: c_int) callconv(.c) void {
    var i: c_int = 0;
    while (i < arg1) : (i += 1) {
        // C advances arg0 once per iteration; indexing the array is the same address.
        const entry: *v.func_800C4650_t = &@as([*]v.func_800C4650_t, @ptrCast(arg0.?))[@intCast(i)];
        const kind: u8 = entry.actorId;
        if (kind >> 4 == 0) {
            const ability: *v.func_800C1564_t = &v.g.vs_battle_targetSphere().*.?.volumes[1];
            if (c.vs_battle_isPointInTargetVolume(@ptrCast(ability), @ptrCast(&entry.position)) != 0) {
                _ = c.vs_actors_enableModelPalettePulse(@as(c_int, kind), 0, @as(c_int, entry.limb));
            } else {
                _ = c.vs_actors_disableModelPalettePulse(@as(c_int, kind), @as(c_int, entry.limb));
            }
        }
    }
}
