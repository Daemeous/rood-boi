//! Battle object-sequence and slot bookkeeping: frees a actor's sequence or a
//! shared slot (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_battleFindSharedSequence (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Finds another actor slot whose sequence can be shared with `data`, and records its index in `data.dataAddr`.
fn findSharedSequence(data: *v.vs_battle_objectData) bool {
    const actors = v.g.vs_actors_actorRecords();
    const t1: c_int = @as(c_int, psx.at(actors, data.index).*.?.modelId);
    const start: c_int = if (@as(c_int, data.index) >= 2) 2 else 0;
    var a: c_int = start;
    while (a < 17) : (a += 1) {
        if (a == @as(c_int, data.index)) continue;
        const temp = actors[@intCast(a)] orelse continue;
        if (@as(c_int, temp.modelId) != t1) continue;
        const sameModel = @as(c_int, data.modelId) == 0 and psx.get(temp.commonSequence) != null;
        const sameId = @as(c_int, data.modelId) != 0 and @as(c_int, temp.sequenceModelId) == @as(c_int, data.modelId);
        if (sameModel or sameId) {
            data.dataAddr = psx.conv(u32, a);
            return true;
        }
    }
    return false;
}

/// orig: vs_content_releaseActorSequence (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Frees a slot's object sequence (op 0), a per-slot sequence pointer across actors (ops 1, 2), or an actor's fourth sequence (ops 4, 5).
pub fn vs_content_releaseActorSequence(slot: c_int, op: c_int) callconv(.c) c_int {
    switch (op) {
        0 => {
            if (slot >= 17) return -1;
            const actor = psx.at(v.g.vs_actors_actorRecords(), slot).* orelse return -1;
            if (psx.get(actor.battleSequence) == null) return 0;
            if (slot != 0) {
                var objectData: v.vs_battle_objectData = undefined;
                objectData.index = psx.conv(i8, slot);
                objectData.modelId = psx.conv(i16, @as(c_int, actor.sequenceModelId));
                if (slot == 1 and actor.modelId == 0) {
                    c.vs_main_freeHeap(psx.get(actor.battleSequence));
                } else if (!findSharedSequence(&objectData)) {
                    c.vs_main_freeHeap(psx.get(actor.battleSequence));
                }
            }
            psx.put(&actor.battleSequence, null);
            actor.sequenceModelId = 0;
            actor.commonAnimationCount = 0;
        },
        1, 2 => {
            // The C decrements the parameter (wrapping); the index is unchecked, as the C is.
            const index = slot -% 1;
            var i: usize = 0;
            while (i < 17) : (i += 1) {
                if (v.g.vs_actors_actorRecords()[i]) |actor| {
                    psx.put(psx.at(&actor.sharedSequences, index), null);
                }
            }
            const ret = c.vs_content_releaseSequenceEffectTexture(index +% 1);
            if (ret < 0) return ret;
            const slotPtr = psx.at(v.g.vs_actors_sharedSequenceData(), index);
            if (slotPtr.* != null) c.vs_main_freeHeap(slotPtr.*);
            slotPtr.* = null;
        },
        4, 5 => {
            const actor = psx.at(v.g.vs_actors_actorRecords(), slot).* orelse return -1;
            if (psx.get(actor.sharedSequences[3]) == null) return 0;
            c.vs_main_freeHeap(psx.get(actor.sharedSequences[3]));
            psx.put(&actor.sharedSequences[3], null);
            actor.battleAnimationCount = 0;
        },
        else => {},
    }
    return 0;
}
