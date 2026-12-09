//! Battle action setup: the action's display routine, or the party layout for action 0 (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const actionDefinition = @import("action_definition.zig");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_initializeActionTargeting (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets up battle action `action`: action 0 lays out the party rows and limb list, other actions pick their display routine.
pub fn vs_battle_initializeActionTargeting(action: c_int) callconv(.c) void {
    v.g.vs_battle_actionState().*.?.selection.actionIndex = psx.conv(u16, action);
    _ = c.vs_battle_clearSphereTargetCount();
    _ = c.vs_battle_clearPrimarySphereVolume();
    _ = c.vs_battle_clearSecondarySphereVolume();

    if (action == 0) {
        var state: v.func_8006EBF8_t = undefined;

        v.g.vs_battle_actionState().*.?.rangeShape = 1;
        v.g.vs_battle_actionState().*.?.rangeKind = 3;
        _ = c.vs_actors_actorPlacement(0, @ptrCast(&state));
        v.g.vs_battle_actionState().*.?.rangeFacing = state.location.position.pad;
        v.g.vs_battle_actionState().*.?.rangeX = 4;
        v.g.vs_battle_actionState().*.?.rangeY = 4;
        v.g.vs_battle_actionState().*.?.rangeZ = 4;
        v.g.vs_battle_actionState().*.?.rangeAngle = 0;
        _ = c.vs_actors_anchorPoint(0, 250, @ptrCast(&v.g.vs_battle_actionState().*.?.rangeOrigin), 0);
        _ = c.vs_battle_setSphereVolumes(@ptrCast(&v.g.vs_battle_actionState().*.?.rangeShape), null, 0, null);

        v.g.vs_battle_actionState().*.?.areaShape = 2;
        v.g.vs_battle_actionState().*.?.areaKind = 3;
        _ = c.vs_actors_actorPlacement(1, @ptrCast(&state));
        v.g.vs_battle_actionState().*.?.areaFacing = state.location.position.pad;
        v.g.vs_battle_actionState().*.?.areaX = 4;
        v.g.vs_battle_actionState().*.?.areaY = 4;
        v.g.vs_battle_actionState().*.?.areaZ = 4;
        v.g.vs_battle_actionState().*.?.areaAngle = 0;
        _ = c.vs_actors_anchorPoint(1, 250, @ptrCast(&v.g.vs_battle_actionState().*.?.areaOrigin), 0);
        c.vs_battle_setSecondarySphereVolume(@ptrCast(&v.g.vs_battle_actionState().*.?.areaShape));

        var limb: c_int = 0;
        var count: c_int = 0;
        while (limb < 6) : (limb +%= 1) {
            const part = c.vs_actors_findBoneIndex(1, limb, 2);
            if (part >= 0) {
                // count <= limb < 6: below the 23 slots of unk29C0.
                const slot: usize = @intCast(count);
                const el = &v.g.vs_battle_actionState().*.?.previews[slot];
                _ = c.vs_actors_getBoneEndpointByLimb(1, limb, @ptrCast(el), 0);
                el.kind = psx.conv(u8, c.vs_actors_boneTagValue(1, part, 0));
                el.limb = psx.conv(u8, limb);
                el.actorId = 1;
                count +%= 1;
            }
        }
        v.g.vs_battle_actionState().*.?.previewCount = psx.conv(u16, count);
        c.vs_battle_setSphereTargets(count, &v.g.vs_battle_actionState().*.?.previews[0], 0);
        v.g._cameraMode().* = 1;
        return;
    }

    const category: u8 = actionDefinition.targeting(psx.at(v.g.actions(), action)).flags.category;
    if (v.g.vs_battle_actionCategoryUsesTargeting()[category] != 0) {
        if (v.g.vs_battle_actionCategoryUsesAreaTargeting()[category] != 0) {
            if (v.g.vs_battle_categoryTargetsBodyParts()[category] == 0) {
                _ = c.vs_battle_collectGroundAreaActionTargets(0);
            } else {
                _ = c.vs_battle_collectGroundAreaActionTargets(1);
            }
        } else if (v.g.vs_battle_categoryTargetsBodyParts()[category] == 0) {
            _ = c.vs_battle_collectDirectActionTargets(2);
        } else {
            _ = c.vs_battle_collectDirectActionTargets(3);
        }
    } else if (v.g.vs_battle_actionCategoryUsesAreaTargeting()[category] != 0) {
        _ = c.vs_battle_collectSourceAreaActionTargets(4);
    } else {
        c.vs_battle_commitLiveSelectedAction(6);
    }
}
