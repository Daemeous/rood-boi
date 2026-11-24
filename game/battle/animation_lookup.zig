//! An actor's animation tables (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");
const c = @import("c_40564");

const Table = v.func_800AD494_t;

/// A table pointer from a `void*` field: word-aligned (the PS1 code loads its words with lw).
fn table(p: ?*anyopaque) ?*Table {
    return @ptrCast(@alignCast(p));
}

/// orig: vs_actors_findActorAnimationHeader (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Finds animation `animation` of `actor`: its table (the return value; null when absent) and its frames (`frames`, NULL for an empty entry).
pub fn findAnimation(actor_: ?*anyopaque, requested: c_int, frames: [*c][*c]u16) callconv(.c) ?*anyopaque {
    // Merlose's own jump/landing poses (mod/merlose.h, hooks.h)
    const animation = if (comptime @hasDecl(c, "vs_mod_animSlot")) c.vs_mod_animSlot(actor_, requested) else requested;
    const actor: *align(1) v.D_800F4538_t = @ptrCast(actor_.?);
    var p: ?*Table = undefined;
    var idx: c_int = undefined;

    frames.* = null;

    if (animation == 0) {
        p = table(psx.get(actor.ownedSequence));
        idx = 0;
    } else if (animation == 0xFF) {
        p = table(psx.get(actor.sharedSequences[3]));
        if (actor.instance.slot == 0 or actor.modelId == 2) {
            idx = v.g.vs_battle_specialActionPitch().*;
        } else {
            if (actor.sequenceModelId == 0) {
                return null;
            }
            idx = @as(c_int, actor.sequenceModelId) - 1; // a u8 above 0
            idx = idx *% 3 +% v.g.vs_battle_specialActionPitch().*;
        }
        if (idx >= actor.battleAnimationCount) {
            return null;
        }
    } else if (animation == 0xFE) {
        p = table(psx.get(actor.sharedSequences[3]));
        if (actor.sequenceModelId == 0) {
            return null;
        }
        idx = @as(c_int, actor.sequenceModelId) - 1; // a u8 above 0
        idx = idx *% 3 +% 31;
        if (idx >= actor.battleAnimationCount) {
            return null;
        }
    } else if (animation >= 0xDC) {
        // sharedSequences[vs_actors_sharedSequenceBankIndex]: the C does not check the index.
        p = table(psx.get(psx.at(&actor.sharedSequences, v.g.vs_actors_sharedSequenceBankIndex().*).*));
        idx = animation -% 0xDC;
    } else if (animation >= 0xCA) {
        p = table(v.g.vs_actors_sequenceWorkBuffer().*);
        idx = animation -% 0xCA;
    } else if (animation >= 100) {
        p = table(psx.get(actor.battleSequence));
        idx = animation -% 100;
        if (idx >= actor.commonAnimationCount) {
            return null;
        }
    } else {
        p = table(psx.get(actor.commonSequence));
        idx = animation;
        if (idx >= actor.commonEntryCount) {
            return null;
        }
    }

    if (p == null) {
        return null;
    }

    // the animation's record in the table (native_model's pc_nm_table_record: a negative animation below 100 reads before the table, as the C does)
    var record: c_int = undefined;
    const at = c.pc_nm_table_record(@ptrCast(p.?), @as(c_int, actor.instance.nBones), idx, &record);
    v.g.vs_actors_lastResolvedSequenceIndex().* = psx.conv(u8, record);

    if (record == 0xFF) {
        frames.* = null;
    } else {
        frames.* = @ptrCast(@alignCast(@as([*]u8, @ptrCast(p.?)) + @as(usize, @intCast(at))));
    }
    return @ptrCast(p.?);
}
