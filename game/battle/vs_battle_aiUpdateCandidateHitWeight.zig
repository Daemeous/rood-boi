//! Derives a threshold from the table entry matching an id, and stores it in arg0's bitfield (pc/src/game/BATTLE/BATTLE.PRG/74088.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_74088");

/// orig: vs_battle_aiUpdateCandidateHitWeight (pc/src/game/BATTLE/BATTLE.PRG/74088.c)
/// Takes the threshold of the first entry with id targetId and no kill flag, and stores it scaled by 1.25 in weight.
pub fn vs_battle_aiUpdateCandidateHitWeight(arg0: ?*v.func_800DCAA0_t) callconv(.c) void {
    const a = arg0.?;
    var i: c_int = 0;
    var threshold: c_int = 0;
    const id: c_int = @as(c_int, psx.getBits(a, "targetId"));
    const table = v.g.vs_battle_aiPlanningWorkspace().*.?;

    while (i < @as(c_int, table.targetCount)) : (i +%= 1) {
        const entry = psx.at(&table.targets, i);
        if (entry.unk40 == 0 and id == @as(c_int, entry.targetActor)) {
            threshold = @as(c_int, entry.hitThreshold);
            break;
        }
    }

    const scaled: c_int = threshold +% (threshold >> 2) +% (threshold >> 5);
    psx.setBits(a, "weight", psx.conv(u8, scaled));
}
