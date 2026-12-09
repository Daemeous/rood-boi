//! Works out which status changes a hit applies to its target
//! (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const rules = @import("status_rules.zig");
const v = @import("views_146C");

/// orig: _setApplicableStatuses (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Adds the status changes of effect arg0 that the target can take to the hit's remove and inflict masks, and returns both.
pub fn setApplicableStatuses(arg0: c_int, entity: ?*v._hitEntity_t) callconv(.c) c_int {
    var inflict: c_int = 0;
    var remove: c_int = 0;
    const params = rules.rule(arg0);
    const e = entity.?;
    const temp_a2 = psx.get(v.g.vs_battle_actors()[e.target.targetActor].?.stats).?;

    if (temp_a2.actorId != 128) {
        const temp_t0: c_int = temp_a2.statuses;

        if ((temp_t0 & params.blocking_mask) == 0) {
            remove = params.subject_mask & ~temp_a2.statusImmunities & (~temp_t0 | params.replacement_mask);
            e.removeStatuses |= remove;
            inflict = params.replacement_mask & temp_a2.statuses;
            e.inflictStatuses |= inflict;
        }
    }

    return remove | inflict;
}
