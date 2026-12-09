//! Copies three state bytes of a battle entry out to the caller (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const v = @import("views_30DB0");

/// orig: vs_actors_actorFadeParameters (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Copies bytes 0x6F2, 0x6F1 and 0x6F0 of entry `slot` into `out`; returns -1 when the slot is empty.
pub fn vs_actors_actorFadeParameters(slot: c_int, out: ?*v.D_800F4538_unk58_2) callconv(.c) c_int {
    // The C indexes vs_actors_actorRecords without a bounds check: psx.at keeps that.
    const entry = psx.at(v.g.vs_actors_actorRecords(), slot).*;
    if (entry) |e| {
        const o = out.?;
        o.red = e.fadeRed;
        o.green = e.fadeGreen;
        o.blue = e.fadeBlue;
        return 0;
    }
    return -1;
}
