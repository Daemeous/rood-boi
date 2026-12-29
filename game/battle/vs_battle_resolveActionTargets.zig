//! Resolves the hits of one battle action into its result record
//! (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

const BlowStopped = *const fn (chosen: c_int, spot: ?*const v.SVECTOR) callconv(.c) void;
const BlowBegins = *const fn () callconv(.c) void;

/// orig: vs_battle_resolveActionTargets (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Resolves action `action`'s hits against its targets into `result`; with `arg3` set, it also commits the result to `source` and charges the action.
pub fn vs_battle_resolveActionTargets(action: c_int, result: ?*v.vs_battle_ActionRequest, source: ?*v.vs_battle_ActionRequest, arg3: c_int) callconv(.c) void {
    const spec = psx.at(v.g.actions(), action);
    // ROOD_PC: the view during the action keeps whom a stopped blow was aimed at (camera_stick.c); a chain's blows are still that action's.
    if (arg3 != 0 and v.g.vs_battle_actionState().*.?.queueIndex == 0) {
        if (psx.weak(BlowBegins, "pc_camera_blow_begins")) |begins| begins();
    }
    c.vs_battle_clearActionRequest(result);
    const res = result.?;
    res.actionIndex = psx.conv(u16, action);
    c.vs_battle_initializeActionHit(@ptrCast(&res.primaryTarget));
    const src = source.?;
    res.primaryTarget.kind = src.primaryTarget.kind;

    // origin is read in the original even when unk40 != 0 (uninitialised there): zeroed here.
    var origin: v.SVECTOR = .{ .vx = 0, .vy = 0, .vz = 0, .pad = 0 };
    var position: v.SVECTOR = .{ .vx = 0, .vy = 0, .vz = 0, .pad = 0 };
    var impact: v.SVECTOR = .{ .vx = 0, .vy = 0, .vz = 0, .pad = 0 };
    var attacker: ?*v.vs_battle_actor2 = null;
    var target: c_int = 0;
    var limb: c_int = 0;
    var i: c_int = 0;

    if (res.primaryTarget.kind == 0) {
        res.primaryTarget.target.targetActor = src.primaryTarget.target.targetActor;
        res.primaryTarget.target.targetLimb = src.primaryTarget.target.targetLimb;
        attacker = psx.get(v.g.vs_battle_actors()[res.primaryTarget.target.targetActor].?.stats);
        c.vs_actors_getBoneEndpointByIndex(@as(c_int, res.primaryTarget.target.targetActor), 0, psx.cptr(c.SVECTOR, &origin), 0);
    } else {
        attacker = null;
    }

    res.targetCount = src.targetCount;
    while (i < src.targetCount) : (i +%= 1) {
        const dst = psx.at(&res.targets, i);
        const from = psx.at(&src.targets, i);
        c.vs_battle_initializeActionHit(@ptrCast(dst));
        dst.kind = from.kind;
        if (dst.kind == 0) {
            dst.target.targetActor = from.target.targetActor;
            dst.target.targetLimb = from.target.targetLimb;
        } else if (psx.conv(c_uint, dst.kind) < 6) {
            const dstVec: *v.SVECTOR = @ptrCast(&dst.target);
            dstVec.* = @as(*v.SVECTOR, @ptrCast(&from.target)).*;
        }
    }
    res.focusPosition = src.focusPosition;

    var best: c_int = 0;
    var max: i16 = 0;
    if (psx.getBits(&spec.hitParams[0], "affinity") != 0) {
        best = @as(c_int, psx.getBits(&spec.hitParams[0], "affinity")) -% 1;
    } else if (attacker != null) {
        const att = attacker.?;
        if ((v.g.vs_battle_actors()[att.actorId].?.weaponDrawn & 1) != 0 and att.weapon.blade.id != 0) {
            var k: c_int = 0;
            while (k < 7) : (k += 1) {
                const aff = att.weapon.classAffinityCurrent.affinity[0][@intCast(k)];
                if (max < aff) {
                    max = aff;
                    best = k;
                }
            }
        }
    } else {
        best = 0;
    }
    res.affinity = psx.conv(u8, best);

    var params = spec.hitParams[0];
    const calc = psx.getBits(&params, "statCalculator");
    const ty = psx.getBits(&params, "type");
    if (calc == 2 or calc == 25) {
        if (ty == 0) {
            if (attacker.?.weapon.blade.id != 0) {
                res.damageType = attacker.?.weapon.damageType;
            } else {
                res.damageType = 1;
            }
        } else {
            res.damageType = psx.conv(u8, ty);
        }
    } else {
        res.damageType = psx.conv(u8, ty);
    }

    var hit: c_int = 0;
    const user: *v._hitEntity_t = &res.primaryTarget;
    v.g._lastValue().* = 0;
    v.g.vs_battle_actionTargetHitResult().* = 0;
    v.g.vs_battle_hitPrerequisiteResult().* = 0;
    while (hit < 2) : (hit += 1) {
        sw: switch (psx.getBits(&spec.hitParams[@intCast(hit)], "prerequisiteFunction")) {
            6, 7, 8 => {
                c.vs_battle_applyActionHitEffect(@ptrCast(spec), @ptrCast(&res.primaryTarget), @ptrCast(&res.targets[0]), arg3, hit);
            },
            3 => {
                if (res.primaryTarget.kind != 0) break :sw;
                const entry: *v._hitEntity_t = &res.primaryTarget;
                const stats = psx.get(v.g.vs_battle_actors()[res.primaryTarget.target.targetActor].?.stats);
                v.g.vs_battle_hitPrerequisiteResult().* = 1;
                v.g.vs_battle_actionTargetHitResult().* = psx.conv(u32, c._doesAttackHit(@ptrCast(spec), @ptrCast(entry), @ptrCast(entry), hit, arg3));
                if (v.g.vs_battle_actionTargetHitResult().* != 0 or arg3 == 0) {
                    c.vs_battle_applyActionHitEffect(@ptrCast(spec), @ptrCast(entry), @ptrCast(entry), arg3, hit);
                    if (arg3 != 0 and psx.getBits(stats.?, "cancelsHitResults") != 0) {
                        c.vs_battle_initializeActionHit(@ptrCast(entry));
                        entry.target.impactKind = 4;
                    }
                    c.vs_battle_deriveLimbInjuryStatuses(@ptrCast(entry));
                }
            },
            0 => {},
            else => {
                i = 0;
                while (i < res.targetCount) : (i +%= 1) {
                    const entry = psx.at(&res.targets, i);
                    var redirected: c_int = 0;
                    if (arg3 != 0 and psx.getBits(spec, "flagsD_6") != 0) {
                        if (entry.kind == 0) {
                            c.vs_battle_actionTargetLimbPosition(entry.target.targetActor, entry.target.targetLimb, psx.cptr(c.SVECTOR, &position));
                        } else {
                            position = @as(*v.SVECTOR, @ptrCast(&entry.target)).*;
                        }
                        redirected = c.vs_field_traceActorAndTerrainCollision(
                            psx.cptr(c.SVECTOR, &origin),
                            psx.cptr(c.SVECTOR, &position),
                            psx.cptr(c.SVECTOR, &impact),
                            @as(c_int, res.primaryTarget.target.targetActor),
                        );
                        if (redirected != 0) {
                            if (psx.weak(BlowStopped, "pc_camera_blow_stopped")) |stopped| {
                                stopped(if (entry.kind == 0) entry.target.targetActor else -1, if (impact.pad == 0) &impact else null);
                            }
                            if (impact.pad == 0) {
                                entry.kind = 1;
                                @as(*v.SVECTOR, @ptrCast(&entry.target)).* = impact;
                                entry.target.mp = 0x80;
                                res.targetRedirected = 1;
                            } else {
                                if (psx.conv(u16, impact.pad) < 17) {
                                    target = impact.pad;
                                    if (target -% 1 != @as(c_int, entry.target.targetActor)) {
                                        entry.target.targetActor = psx.conv(u8, target -% 1);
                                        entry.target.targetLimb = psx.conv(i8, psx.getBits(psx.get(v.g.vs_battle_actors()[entry.target.targetActor].?.stats).?, "defaultTargetLimb"));
                                        res.targetRedirected = 1;
                                    }
                                }
                                redirected = 0;
                            }
                        }
                    }
                    if (redirected != 0) continue;
                    if (entry.kind != 0) continue;
                    const stats = psx.get(v.g.vs_battle_actors()[entry.target.targetActor].?.stats);
                    v.g.vs_battle_hitPrerequisiteResult().* = psx.conv(u32, c._canPerformAttack(@ptrCast(spec), @ptrCast(entry), hit));
                    if (v.g.vs_battle_hitPrerequisiteResult().* != 0) {
                        v.g.vs_battle_actionTargetHitResult().* = psx.conv(u32, c._doesAttackHit(@ptrCast(spec), @ptrCast(user), @ptrCast(entry), hit, arg3));
                        if (v.g.vs_battle_actionTargetHitResult().* != 0 or arg3 == 0) {
                            c.vs_battle_applyActionHitEffect(@ptrCast(spec), @ptrCast(user), @ptrCast(entry), arg3, hit);
                            target = entry.target.targetActor;
                            if (v.g.vs_battle_actors()[@intCast(target)].?.roomSpawnIndex == 0x80 and target != 0 and psx.getBits(stats.?, "cancelsHitResults") != 0) {
                                limb = psx.conv(u8, entry.target.targetLimb);
                                c.vs_battle_initializeActionHit(@ptrCast(entry));
                                entry.target.targetActor = psx.conv(u8, target);
                                entry.target.impactKind = 4;
                                entry.target.targetLimb = psx.conv(i8, limb);
                            }
                            if (arg3 != 0 and psx.getBits(stats.?, "cancelsHitResults") != 0) {
                                limb = psx.conv(u8, entry.target.targetLimb);
                                target = entry.target.targetActor;
                                c.vs_battle_initializeActionHit(@ptrCast(entry));
                                entry.target.impactKind = 4;
                                entry.target.targetActor = psx.conv(u8, target);
                                entry.target.targetLimb = psx.conv(i8, limb);
                            }
                            c.vs_battle_deriveLimbInjuryStatuses(@ptrCast(entry));
                        }
                    } else if (hit == 0) {
                        entry.target.hitThreshold = 0xFF;
                    }
                }
            },
        }
    }

    c.vs_battle_finalizeActionHit(@ptrCast(&res.primaryTarget));
    i = 0;
    while (i < res.targetCount) : (i +%= 1) {
        c.vs_battle_finalizeActionHit(@ptrCast(psx.at(&res.targets, i)));
    }
    if (v.g.vs_battle_actionState().*.?.queueIndex == 0 and arg3 != 0) {
        src.* = res.*;
    }
    if (arg3 != 0 and attacker != null) {
        c.vs_battle_addActionRecoveryDelay(psx.conv(c_uint, action), @ptrCast(attacker), 1);
        _ = c._getActionCost(psx.conv(c_uint, action), @ptrCast(attacker), 1);
    }
}
