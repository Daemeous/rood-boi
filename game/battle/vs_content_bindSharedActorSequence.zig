//! Picks the sub-object pointer and the index for slot `arg1` from the id tables (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");

// The table stores one stream pointer per ID plus a zero end marker.
const SharedSequenceEntry = extern union {
    stream: ?*u8,
    endMarker: usize,
};

pub fn sharedSequenceEntries(bank: c_int) [*]SharedSequenceEntry {
    return @ptrCast(psx.at(v.g.vs_actors_sharedSequenceAnimationData(), bank));
}

/// orig: vs_content_bindSharedActorSequence (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Stores the table pointer for the actor's id in slot `arg1`, then the table index for that id.
pub fn vs_content_bindSharedActorSequence(arg0: ?*v.D_800F4538_t, arg1: c_int) callconv(.c) void {
    const s = arg0.?;
    const ids = psx.at(v.g.vs_actors_sharedSequenceAnimationIds(), arg1);
    const entries = sharedSequenceEntries(arg1);
    const values = psx.at(v.g.vs_actors_sharedSequenceEntryParams(), arg1);

    var i: c_int = 0;
    var p: ?*align(1) anyopaque = null;
    var hit = false;
    while (true) {
        const id: c_int = @as(c_int, psx.at(ids, i).*);
        if (id == -1) break;
        if (id == @as(c_int, psx.at(v.g.vs_actors_sharedSequenceIdsByKind(), s.modelId).*) or id == @as(c_int, s.modelId)) {
            const entry: [*c]u8 = @ptrCast(psx.at(entries, i).stream);
            p = @ptrCast(entry + 8);
            hit = true;
            break;
        }
        i +%= 1;
    }
    if (hit) psx.put(psx.at(&s.sharedSequences, arg1), p);

    // tail: the index of the id in this slot's table.
    i = 0;
    while (true) {
        const id: c_int = @as(c_int, psx.at(ids, i).*);
        if (id == -1) break;
        if (id == @as(c_int, s.modelId)) {
            psx.at(&s.textureRowOffsets, arg1).* = psx.conv(u8, psx.at(values, i).*);
            return;
        }
        i +%= 1;
    }
    psx.at(&s.textureRowOffsets, arg1).* = 0xFF;
}
