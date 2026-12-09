//! Applies or clears the groups of the battle entry block (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_battle_updateTargetSelectionHighlight (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Applies or clears the group of each entry of the battle entry block, as `mode` selects.
pub fn vs_battle_updateTargetSelectionHighlight(mode: c_int) callconv(.c) void {
    const entries = v.g.vs_battle_targetSphere().*.?.targetList0;
    if (v.g.vs_battle_targetSphere().*.?.highlightsAllTargets != 0) {
        if (mode != 3) {
            var i: c_int = 0;
            while (i < @as(c_int, v.g.vs_battle_targetSphere().*.?.targetCount)) : (i +%= 1) {
                const entry = psx.at(entries.?, i);
                const group: c_int = entry.actorId;
                if ((group >> 4) == 0) {
                    var data: ?*anyopaque = null;
                    if (mode == 1) {
                        _ = c.vs_battle_clearTargetActorHighlight(group, psx.conv(i8, entry.limb));
                    } else {
                        _ = c.vs_battle_setTargetActorHighlight(group, 0, psx.conv(i8, entry.limb));
                        data = @ptrCast(&v.g.vs_battle_targetSphere().*.?.highlightTint);
                    }
                    _ = c.vs_battle_setTargetActorColorOverride(group, data);
                }
            }
        }
    } else {
        const i: c_int = v.g.vs_battle_targetSphere().*.?.selectedTarget;
        if (i != 255) {
            if ((mode & 1) != 0) {
                const group: c_int = v.g.vs_battle_targetSphere().*.?.highlightedActor;
                if ((group >> 4) == 0) {
                    _ = c.vs_battle_clearTargetActorHighlight(group, psx.conv(i8, v.g.vs_battle_targetSphere().*.?.highlightedPulseSlot));
                    _ = c.vs_battle_setTargetActorColorOverride(group, null);
                }
            }
            if ((mode & 2) != 0) {
                const entry = psx.at(entries.?, i);
                v.g.vs_battle_targetSphere().*.?.highlightedActor = entry.actorId;
                v.g.vs_battle_targetSphere().*.?.highlightedPulseSlot = entry.limb;
                const group: c_int = v.g.vs_battle_targetSphere().*.?.highlightedActor;
                if ((group >> 4) == 0) {
                    _ = c.vs_battle_setTargetActorHighlight(group, 0, psx.conv(i8, v.g.vs_battle_targetSphere().*.?.highlightedPulseSlot));
                    _ = c.vs_battle_setTargetActorColorOverride(group, @ptrCast(&v.g.vs_battle_targetSphere().*.?.highlightTint));
                }
            }
        }
    }
}
