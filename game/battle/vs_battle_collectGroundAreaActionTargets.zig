//! An action's targeting: its area and the actors (or their limbs) in reach (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const actionDefinition = @import("action_definition.zig");
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// The 8 bytes from the actor's commandArg1 (a SVECTOR of its last target position).
fn unk10Vector(actor: ?*v.vs_battle_actor) v.SVECTOR {
    const base: [*]const u8 = @ptrCast(actor.?);
    return @as(*const v.SVECTOR, @ptrCast(@alignCast(base + @offsetOf(v.vs_battle_actor, "commandArg1")))).*;
}

/// vs_battle_actionState, read at each use as the C does.
fn state() *v.vs_battle_ActionState {
    return v.g.vs_battle_actionState().*.?;
}

/// orig: vs_battle_collectGroundAreaActionTargets (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Records the current action's shape, range, angle and area of effect and the attacker's facing; lists the
/// actors 0..9 the action may target (alive and targetable, the attacker only when its kind allows, of an
/// allegiance it reaches, not untargetable 0x8000): every limb with a part for limb-targeting kinds, else the
/// body; then the attacker's own point and position, the area preview (vs_battle_setSphereVolumes) for the player, and
/// camera mode 2.
pub fn vs_battle_collectGroundAreaActionTargets(arg0: c_int) callconv(.c) void {
    var actorState: v.func_8006EBF8_t = undefined;
    const actors = v.g.vs_battle_actors();
    const attacker = psx.get(actors[state().selection.primaryTarget.target.targetActor].?.stats);
    const action: c_int = state().selection.actionIndex;
    state().sourceActorId = arg0;
    // vs_main_actions has 256 entries in the views; actionIndex is a u16 the C does not bound: psx.at.
    const spec = psx.at(v.g.actions(), action);
    const targeting = actionDefinition.targeting(spec);
    state().rangeShape = targeting.rangeShape.shape;
    state().rangeKind = 2;
    _ = c.vs_actors_actorPlacement(state().selection.primaryTarget.target.targetActor, &actorState);
    state().rangeFacing = actorState.location.position.pad;
    var count: c_int = 0;
    // The C tests the whole range word's top 5 bits against 0xFF: never true.
    if (@as(u32, targeting.rangeShape.angle) == 0xFF) {
        state().rangeX = psx.getBits(attacker.?, "currentRange");
        state().rangeY = psx.getBits(attacker.?, "currentRangeY");
        state().rangeZ = psx.getBits(attacker.?, "currentRangeZ");
        state().rangeAngle = @as(u8, psx.getBits(attacker.?, "currentAttackShapeAngle")) << 3;
    } else {
        state().rangeX = spec.rangeX;
        state().rangeY = spec.rangeY;
        state().rangeZ = spec.rangeZ;
        state().rangeAngle = @as(u8, targeting.rangeShape.angle) << 3;
        state().areaFacing = 0;
        state().areaShape = spec.aoe_24 & 7;
        state().areaX = spec.aoe_0;
        state().areaY = spec.aoe_8;
        state().areaZ = spec.aoe_16;
        state().areaAngle = spec.aoe_24 & 0xF8;
        const kind = targeting.flags.category;
        var i: c_int = 0;
        while (i < 10) : (i += 1) { // i < 10
            // Merlose (mod/hooks.h): her targeting status
        const status = if (comptime @hasDecl(c, "vs_mod_targetStatus"))
            @as(@TypeOf(c.vs_actors_actorStateFlags(i)), @bitCast(c.vs_mod_targetStatus(i)))
        else
            c.vs_actors_actorStateFlags(i);
            const actor = actors[@intCast(i)];
            if (actor != null and (status & 0x3000001) == 1 and
                (i != state().selection.primaryTarget.target.targetActor or actionDefinition.categoryIncludesActingActor(kind)) and
                (@as(c_int, actor.?.allegiance) & actionDefinition.categoryTargetActorMask(kind)) != 0 and
                (actor.?.allegiance & 0x8000) == 0)
            {
                // unk29C0 has 23 entries: the C does not bound the count (the views' targets alias them).
                if (v.g.vs_battle_categoryTargetsBodyParts()[kind] != 0) {
                    var limb: c_int = 0;
                    while (limb < 6) : (limb += 1) { // limb < 6
                        const part = c.vs_actors_findBoneIndex(i, limb, 2);
                        if (part >= 0) {
                            _ = c.vs_actors_getBoneEndpointByLimb(i, limb, @ptrCast(psx.at(&state().previews, count)), 0);
                            psx.at(&state().previews, count).kind = psx.conv(u8, c.vs_actors_boneTagValue(i, part, 0));
                            psx.at(&state().previews, count).limb = psx.conv(u8, limb);
                            psx.at(&state().previews, count).actorId = psx.conv(u8, i);
                            count += 1; // at most 60
                        }
                    }
                } else {
                    c.vs_actors_anchorPoint(i, 255, psx.at(&state().previews, count), 0);
                    psx.at(&@as(*v.actionTargetContextView, @ptrCast(state())).targets, count).limb = -1;
                    psx.at(&state().previews, count).actorId = psx.conv(u8, i);
                    count += 1; // at most 60
                }
            }
        }
    }
    state().previewCount = psx.conv(u16, count);
    c.vs_actors_anchorPoint(state().selection.primaryTarget.target.targetActor, 250, &state().rangeOrigin, 0);
    if (state().selection.primaryTarget.target.targetActor != 0) {
        state().pendingAreaTargetCenter = unk10Vector(actors[state().selection.primaryTarget.target.targetActor]);
        state().pendingAreaTargetCenter.pad = 0;
    }
    if (state().isPlayerAction != 0) {
        c.vs_battle_setSphereVolumes(&state().rangeShape, &state().areaShape, count, &state().previews);
    }
    v.g._cameraMode().* = 2;
}
