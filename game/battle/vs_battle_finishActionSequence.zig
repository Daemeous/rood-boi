//! After an action: the camera eases back, then the hits' reactions play (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const gte = @import("common").gte;
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// vs_battle_actionState, read at each use as the C does.
fn state() *v.vs_battle_ActionState {
    return v.g.vs_battle_actionState().*.?;
}

/// The chain link of `k` (`k % 4` as the C's decompiled signed form computes it).
fn link(k: c_int) *v.vs_battle_ActionRequest {
    var rounded = k;
    if (k < 0) {
        rounded = k +% 3;
    }
    return &state().queue[@intCast(k -% (rounded >> 2) *% 4)];
}

/// orig: vs_battle_finishActionSequence (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// While D_800F19EC is 1 or 3, eases the projection distance to 512 (by 64) and the camera distance to preferredCameraDistance (by
/// 192). Once both are there (D_800F19D8 too) and the look-at has arrived, and no hit actor of any chain link is
/// still busy (vs_actors_isActorActionAnimationBusy), plays every hit's reaction and every link user's own (vs_battle_resolveActorDefeat), then, unless
/// in battle state 3, ends the action (vs_event_enterQueuedOrPreparedCutscene when vs_event_evaluateRoomEventTriggers(0xC) answers 1, else vs_items_openPendingEnemyLoot).
pub fn vs_battle_finishActionSequence() callconv(.c) void {
    const spherical = v.g.vs_battle_cameraCurrentSpherical();
    // D_800F19EC and D_800F19D8 were this camera's delta.mode and values.distance (the labels sit inside the struct).
    const mode = spherical.delta.mode;
    const projection = v.g.vs_main_projectionDistance();
    const camera = &spherical.values;
    if (mode == 1 or mode == 3) {
        if (projection.* > 512) {
            projection.* -%= 64;
            if (projection.* <= 512) {
                projection.* = 512;
            }
            gte.setProjectionDistance(projection.*);
        } else if (projection.* < 512) {
            projection.* +%= 64;
            if (projection.* >= 512) {
                projection.* = 512;
            }
            gte.setProjectionDistance(projection.*);
        }
        if (camera.distance < state().preferredCameraDistance) {
            camera.distance +%= 192;
            if (camera.distance > state().preferredCameraDistance) {
                camera.distance = state().preferredCameraDistance;
            }
        } else if (camera.distance > state().preferredCameraDistance) {
            camera.distance -%= 192;
            if (camera.distance < state().preferredCameraDistance) {
                camera.distance = state().preferredCameraDistance;
            }
        }
    }
    if (projection.* == 0x200 and camera.distance == state().preferredCameraDistance and c._isLookAtAtDestination() != 0) {
        var idle = true;
        var k: c_int = 0;
        // unk4C has 30 entries; the hit count unk4A is not bounded by the C.
        if (state().chainStep != 0) {
            while (true) {
                const chain = link(k);
                var h: c_int = 0;
                if (chain.targetCount != 0) {
                    while (true) {
                        const hit = psx.at(&chain.targets, h);
                        if (hit.kind == 0 and c.vs_actors_isActorActionAnimationBusy(hit.target.targetActor) +% 1 >= 2) {
                            idle = false;
                        }
                        h += 1; // h < a u16
                        if (!(h < chain.targetCount)) break;
                    }
                }
                k += 1; // k < a u32
                if (!(psx.conv(c_uint, k) < state().chainStep)) break;
            }
        }
        if (idle) {
            c.vs_field_resumeFieldAfterMenu();
            c.vs_battle_setHudHidden(0);
            k = 0;
            c.vs_actors_restoreActorIdlePose(state().selection.primaryTarget.target.targetActor);
            if (state().chainStep != 0) {
                while (true) {
                    const chain = link(k);
                    var h: c_int = 0;
                    if (chain.targetCount != 0) {
                        while (true) {
                            if (psx.at(&chain.targets, h).kind == 0) {
                                _ = c.vs_battle_resolveActorDefeat(chain.primaryTarget.target.targetActor, psx.at(&chain.targets, h).target.targetActor, 1);
                            }
                            h += 1; // h < a u16
                            if (!(h < chain.targetCount)) break;
                        }
                    }
                    k += 1; // k < a u32
                    if (!(psx.conv(c_uint, k) < state().chainStep)) break;
                }
            }
            k = 0;
            if (state().chainStep != 0) {
                while (true) {
                    const chain = link(k);
                    if (chain.primaryTarget.kind == 0) {
                        const user = chain.primaryTarget.target.targetActor;
                        _ = c.vs_battle_resolveActorDefeat(user, user, 1);
                    }
                    k += 1; // k < a u32
                    if (!(psx.conv(c_uint, k) < state().chainStep)) break;
                }
            }
            if (v.g.vs_battle_execMode().* != 3) {
                if (c.vs_event_evaluateRoomEventTriggers(0xC, 0, 0, 0) == 1) {
                    c.vs_event_enterQueuedOrPreparedCutscene();
                    return;
                }
                c.vs_items_openPendingEnemyLoot();
            }
        }
    }
}
