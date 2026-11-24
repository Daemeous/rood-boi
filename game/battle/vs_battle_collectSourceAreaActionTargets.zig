//! A ranged action's targeting preview (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const actionDefinition = @import("action_definition.zig");
const fixed_angle = @import("common").fixed_angle;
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

/// orig: vs_battle_collectSourceAreaActionTargets (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Aims the current action's range from its user (vs_actors_getBoneEndpointByIndex) at the targeted actor (level when it targets
/// the user itself), previews it (vs_battle_setSecondarySphereVolume) for the player, then lists every actor 0..15 the action may
/// target and the range covers (vs_battle_isPointInTargetVolume): each limb with a part for limb-targeting kinds, else the body,
/// with its hit preview (vs_battle_previewActionAgainstLimb into vs_battle_populateActionTargetPreview). Then the list (vs_battle_setSphereTargets), unk298C 240, camera 3.
pub fn vs_battle_collectSourceAreaActionTargets(_: c_int) callconv(.c) void {
    var origin: v.SVECTOR = undefined;
    var result: v.vs_battle_ActionRequest = undefined;
    const actors = v.g.vs_battle_actors();
    const action: c_int = state().selection.actionIndex;
    c.vs_actors_getBoneEndpointByIndex(state().selection.primaryTarget.target.targetActor, 0, @ptrCast(&origin), 0);
    // vs_main_actions has 256 entries in the views; actionIndex is a u16 the C does not bound: psx.at.
    const spec = psx.at(v.g.actions(), action);
    const targeting = actionDefinition.targeting(spec);
    const category = targeting.flags.category;
    state().areaShape = targeting.rangeShape.shape;
    state().areaKind = 1;
    state().areaX = spec.rangeX;
    state().areaY = spec.rangeY;
    state().areaZ = spec.rangeZ;
    if (state().selection.primaryTarget.target.targetActor != 0) {
        state().selection.focusPosition = unk10Vector(actors[state().selection.primaryTarget.target.targetActor]);
        const dx = psx.conv(i16, @as(c_int, state().selection.focusPosition.vx) - origin.vx);
        const dz = psx.conv(i16, @as(c_int, state().selection.focusPosition.vz) - origin.vz);
        state().areaFacing = psx.conv(i16, fixed_angle.atan2Angle(dx, dz));
        const dy = psx.conv(i16, @as(c_int, state().selection.focusPosition.vy) - origin.vy);
        const distance = c.vs_gte_rsqrt(@as(c_int, dx) *% dx +% @as(c_int, dz) *% dz); // two -0x8000s sum to 2^31: wraps
        state().areaAngle = psx.conv(u8, @divTrunc(fixed_angle.atan2Angle(dy, distance), 16) +% 64);
        state().areaOrigin = unk10Vector(actors[state().selection.primaryTarget.target.targetActor]);
    } else {
        state().areaAngle = 64;
        state().areaFacing = 0;
    }
    state().areaOrigin = origin;
    if (state().isPlayerAction != 0) {
        c.vs_battle_setSecondarySphereVolume(&state().areaShape);
    }
    var count: c_int = 0;
    var i: c_int = 0;
    while (i < 16) : (i += 1) { // i < 16
        // Merlose (mod/hooks.h): her targeting status
        const status = if (comptime @hasDecl(c, "vs_mod_targetStatus"))
            @as(@TypeOf(c.vs_actors_actorStateFlags(i)), @bitCast(c.vs_mod_targetStatus(i)))
        else
            c.vs_actors_actorStateFlags(i);
        const actor = actors[@intCast(i)];
        if (actor != null and
            (i != state().selection.primaryTarget.target.targetActor or actionDefinition.categoryIncludesActingActor(category)) and
            (status & 0x3000001) == 1 and
            (@as(c_int, actor.?.allegiance) & actionDefinition.categoryTargetActorMask(category)) != 0 and
            (actor.?.allegiance & 0x8000) == 0)
        {
            // unk29C0 has 23 entries: the C does not bound the count (the views' targets alias them).
            if (v.g.vs_battle_categoryTargetsBodyParts()[category] != 0) {
                var limb: c_int = 0;
                while (limb < 6) : (limb += 1) { // limb < 6
                    const part = c.vs_actors_findBoneIndex(i, limb, 2);
                    if (part >= 0) {
                        _ = c.vs_actors_getBoneEndpointByLimb(i, limb, @ptrCast(psx.at(&state().previews, count)), 0);
                        if (c.vs_battle_isPointInTargetVolume(@ptrCast(&state().areaShape), @ptrCast(psx.at(&state().previews, count))) != 0) {
                            psx.at(&state().previews, count).kind = psx.conv(u8, c.vs_actors_boneTagValue(i, part, 0));
                            psx.at(&state().previews, count).limb = psx.conv(u8, limb);
                            psx.at(&state().previews, count).actorId = psx.conv(u8, i);
                            _ = c.vs_battle_previewActionAgainstLimb(action, state().selection.primaryTarget.target.targetActor, i, limb, &result);
                            c.vs_battle_populateActionTargetPreview(@ptrCast(psx.at(&state().previews, count)), @ptrCast(&result), @ptrCast(&result.targets[0]));
                            count += 1; // at most 96
                        }
                    }
                }
            } else {
                c.vs_actors_anchorPoint(i, 255, psx.at(&state().previews, count), 0);
                if (c.vs_battle_isPointInTargetVolume(@ptrCast(&state().areaShape), @ptrCast(psx.at(&state().previews, count))) != 0) {
                    psx.at(&state().previews, count).kind = 16;
                    psx.at(&@as(*v.actionTargetContextView, @ptrCast(state())).targets, count).limb = -1;
                    psx.at(&state().previews, count).actorId = psx.conv(u8, i);
                    _ = c.vs_battle_previewActionAgainstLimb(action, state().selection.primaryTarget.target.targetActor, i,
                        psx.getBits(psx.get(actors[@intCast(i)].?.stats).?, "defaultTargetLimb"), &result);
                    c.vs_battle_populateActionTargetPreview(@ptrCast(psx.at(&state().previews, count)), @ptrCast(&result), @ptrCast(&result.targets[0]));
                    count += 1; // at most 96
                }
            }
        }
    }
    state().previewCount = psx.conv(u16, count);
    c.vs_battle_setSphereTargets(count, &state().previews, 1);
    state().selectedTargetPreviewIndex = 240;
    v.g._cameraMode().* = 3;
}
