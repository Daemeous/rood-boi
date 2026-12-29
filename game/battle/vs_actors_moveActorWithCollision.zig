//! Moves one battle actor a step towards a heading: tilts, falls, stops and
//! animation choices from the actor's flags and the terrain probe
//! (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const objectInfo = @import("gimmick_object_info.zig").objectInfo;
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const psx = common.psx;
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

/// The actor's body: its model instance, the record's first field.
inline fn body(actor: *v.D_800F4538_t) @TypeOf(&actor.instance) {
    return &actor.instance;
}

/// The actor's status word: the u32 at byte 8.
inline fn statusWord(actor: *v.D_800F4538_t) c_uint {
    return psx.bitsAt(c_uint, &body(actor)._bits_skip, 0).*;
}

/// The actor's movement flags word: the u32 at byte 0x5AC.
inline fn flagsWord(actor: *v.D_800F4538_t) c_uint {
    return psx.bitsAt(c_uint, &actor._bits_routePhase, 0).*;
}

/// The support layer recorded in the model's movement flags.
inline fn supportLayer(actor: *v.D_800F4538_t) u4 {
    return @intCast(psx.getBits(body(actor), "supportLayer"));
}

const RemainderFn = *const fn (c_int) callconv(.c) ?[*]c_int;
/// PC (analog_move.c): a carried step landed whole at (x, y, z); the actor's remainder is then where it truly is past its position.
const AppliedFn = *const fn (c_int, c_int, c_int, c_int) callconv(.c) void;

/// Label `fall` of vs_actors_moveActorWithCollision: the actor starts to fall; always returns 3.
fn fall(actor: *v.D_800F4538_t) c_int {
    body(actor).rootMotion.vy = 3;
    actor.animationSet = 0xFF;
    psx.setBits(body(actor), "movementMode", 3);
    psx.setBits(body(actor), "locomotionState", 0);
    psx.setBits(body(actor), "movementPending", 0);
    psx.setBits(body(actor), "supportLayer", 0);
    psx.setBits(actor, "supportGimmick", 0);
    return 3;
}

/// Label `done` of vs_actors_moveActorWithCollision: queues the walk animation unless the actor is in a 0x70000 state.
fn done(actor: *v.D_800F4538_t, distance: c_int, direction: c_int, status: c_int) c_int {
    if ((statusWord(actor) & 0x70000) == 0) {
        _ = c.vs_actors_updateActorLocomotionAnimation(@ptrCast(actor), distance, direction);
    }
    return status;
}

/// Label `reject` of vs_actors_moveActorWithCollision: the step is refused; the actor keeps its old area.
fn reject(actor: *v.D_800F4538_t, turning: c_int, previousArea: c_int, direction: c_int) c_int {
    body(actor).rootMotion.vx = 0;
    body(actor).rootMotion.vz = 0;
    if (turning != 0) {
        body(actor).rootMotion.vy = 0;
        psx.setBits(body(actor), "movementMode", 3);
        return 3;
    }
    psx.setBits(body(actor), "supportLayer", psx.getBits(body(actor), "placementLayer"));
    psx.setBits(actor, "supportGimmick", psx.conv(u4, previousArea));
    return done(actor, 0, direction, 3);
}

/// Whether the floor last probed slows a walker (its cell's bit 5). An actor outside the map leaves no probed cell: no such floor.
fn onSlowFloor() bool {
    const tile = v.g.vs_field_collisionProbeTile().* orelse return false;
    return ((tile[0] >> 5) & 1) != 0;
}

/// Label `blocked` of vs_actors_moveActorWithCollision: refused at once in the 0x180000 states, else rejected.
fn blocked(actor: *v.D_800F4538_t, turning: c_int, previousArea: c_int, direction: c_int) c_int {
    if ((statusWord(actor) & 0x180000) != 0) {
        return 3;
    }
    return reject(actor, turning, previousArea, direction);
}

/// Label `fallStep` of vs_actors_moveActorWithCollision: a falling actor's step (no sideways motion when the 0x1000 flag is set).
fn fallStep(index: c_int, actor: *v.D_800F4538_t, motion: *v.SVECTOR) void {
    if ((flagsWord(actor) & 0x1000) != 0) {
        motion.vx = 0;
        motion.vz = 0;
    }
    c.vs_actors_setActorMotion(index, psx.cptr(c.SVECTOR, motion), 0x18);
    actor.ledgeHeight = 0;
}

/// orig: vs_actors_moveActorWithCollision (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Moves actor `index` one step towards `direction` by `distance` (-1: by the stick vector in `input`),
/// handling falls, slopes, blocking terrain and the walk or fall animation; returns the probe status
/// (3 when the step is refused or handled elsewhere).
pub fn vs_actors_moveActorWithCollision(index: c_int, direction_in: c_int, distance_in: c_int, input: ?*v.SVECTOR) callconv(.c) c_int {
    // Uninitialised in the original on some paths (the GCC object's value is not known here): the locals
    // `motion` (vy, pad), `facing` and `status` (returned by the `goto done` paths before vs_field_resolveActorTerrainMotion
    // ran) and `speed` (on the `goto stop` path) start at 0; `previousArea` below.
    var motion: v.SVECTOR = .{ .vx = 0, .vy = 0, .vz = 0, .pad = 0 };
    var saved: v.SVECTOR = .{ .vx = 0, .vy = 0, .vz = 0, .pad = 0 };
    var result: c_int = 0;
    var speed: c_int = 0;
    var facing: c_int = 0;
    var status: c_int = 0;
    var direction: c_int = direction_in;
    var distance: c_int = distance_in;
    var turning: c_int = 0;
    var animation: c_int = 0;
    var i: c_int = 0;
    var carry: ?[*]c_int = null;
    // PC: the whole-unit step a carried step truncated to (so that the remainder is known to be what it lost), or none.
    var carried: ?[2]c_int = null;

    if (index >= 17) {
        return 3;
    }
    const actor: *v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), index).* orelse return 3;
    // Uninitialised in the original where the area is not read (statuses with bits 16-20): the unchanged
    // field makes reject's store a no-op.
    var previousArea: c_int = @as(c_int, psx.getBits(actor, "supportGimmick"));
    if (psx.getBits(actor, "routePhase") != 0) {
        return 3;
    }
    if ((statusWord(actor) & 0x0F000000) != 0) {
        return 3;
    }
    if ((flagsWord(actor) & 0x100000) != 0) {
        return 3;
    }
    if (@as(i8, @bitCast(body(actor).jumpCountdown)) > 0) {
        return 3;
    }
    if ((statusWord(actor) & 0x180000) == 0x100000) {
        if (supportLayer(actor) != 0) {
            c.vs_actors_saveActorGroundedTransform(@ptrCast(actor));
            if (psx.at(v.g.vs_field_areMovingPlatformsPaused(), psx.getBits(body(actor), "supportLayer")).* == 7 and
                c.vs_field_sampleActorSupportHeight(psx.cptr(c.SVECTOR, &body(actor).position), 0, 0, 1) <= @as(c_int, body(actor).position.vy))
            {
                return fall(actor);
            }
        }
        if (distance == 0) {
            return 3;
        }
        i = (direction -% @as(c_int, psx.conv(u16, actor.moveFacing))) & 0xFFF;
        if (psx.conv(c_uint, i -% 0x400) <= 0x800) {
            return fall(actor);
        }
        if (body(actor).translationFrames != 0) {
            return 3;
        }
        direction = @as(c_int, psx.conv(u16, actor.moveFacing));
        if (distance >= @as(c_int, actor.runSpeed) << 12) {
            distance = @as(c_int, actor.walkSpeed) << 12;
        }
    } else if ((statusWord(actor) & 0x180000) != 0) {
        i = (direction -% @as(c_int, psx.conv(u16, actor.moveFacing))) & 0xFFF;
        if (distance == 0) {
            return 3;
        }
        if (i <= 0x400) {
            return 3;
        }
        if (i >= 0xC00) {
            return 3;
        }
        turning = 1;
        psx.setBits(body(actor), "locomotionState", 0);
        psx.setBits(body(actor), "movementPending", 0);
        body(actor).translationFrames = 0;
        body(actor).rootMotion.vx = 0;
        body(actor).rootMotion.vy = 0;
        body(actor).rootMotion.vz = 0;
        actor.ledgeHeight = 0;
        _ = c.vs_actors_playActorAnimation(index, 1, 0, 10);
    }

    // Forward gotos of the C: `move`, `scale`, `coast`, `stop`, `halt`, each a labelled block whose
    // end is the label's code; `done`, `reject`, `blocked`, `fall` are the functions above.
    move: {
        scale: {
            coast: {
                stop: {
                    halt: {
                        if ((statusWord(actor) & 0x70000) != 0) {
                            if (index != 0) {
                                return 3;
                            }
                            const jump_flags = psx.getBits(actor, "jumpProfileAndStarted");
                            if (@divTrunc(distance, 4096) >= @as(c_int, actor.runSpeed)) {
                                if ((jump_flags & 4) == 0) {
                                    distance = @as(c_int, actor.walkSpeed) << 12;
                                }
                            } else {
                                psx.setBits(actor, "jumpProfileAndStarted", jump_flags & 3);
                            }
                            const moveType: c_int = @as(c_int, psx.getBits(body(actor), "movementMode"));
                            if (moveType != 0) {
                                if (moveType < 4) {
                                    if (distance == 0) {
                                        break :stop;
                                    }
                                } else if (moveType == 4) {
                                    return 3;
                                }
                            }
                        }

                        if (distance == -1) {
                            if (input.?.vx == 0 and input.?.vz == 0) {
                                animation = actor.animationId;
                                if (animation >= 100) {
                                    animation -= 100;
                                }
                                if (animation == 1) {
                                    break :halt;
                                }
                                if (psx.conv(c_uint, animation -% 13) >= 14) {
                                    return 3;
                                }
                            }
                            motion.vx = input.?.vx;
                            motion.vz = input.?.vz;
                            speed = @as(c_int, actor.walkSpeed) << 12;
                            break :move;
                        }
                        if (distance == 0) {
                            if ((flagsWord(actor) & 0x8000) != 0 and input.?.pad == 0) {
                                break :coast;
                            }
                            if (@as(c_int, actor.momentumDistance) >= @as(c_int, actor.runSpeed)) {
                                if (@as(c_int, actor.runFrames) >= 20 and @as(c_int, actor.slowTicks) < 9) {
                                    actor.runFrames = 0;
                                    psx.setBits(actor, "isRunning", 1);
                                    if (input.?.pad == 0) {
                                        break :coast;
                                    }
                                    return done(actor, distance, direction, status);
                                }
                                actor.runFrames = 0;
                            }
                            if (actor.contactKind == 0) {
                                if (actor.momentumDistance != 0 or supportLayer(actor) != 0) {
                                    actor.momentumDistance = 0;
                                } else if ((flagsWord(actor) & 0x1000) == 0) {
                                    animation = actor.animationId;
                                    if (animation >= 100) {
                                        animation -= 100;
                                    }
                                    if (animation != 0x54) {
                                        if (animation == 1) {
                                            return 3;
                                        }
                                        if (psx.conv(c_uint, animation -% 13) >= 14) {
                                            return 3;
                                        }
                                    }
                                }
                            }
                            break :halt;
                        }

                        psx.setBits(actor, "isRunning", 0);
                        actor.momentumDistance = psx.conv(i16, @divTrunc(distance, 4096));
                        if (distance >= @as(c_int, actor.runSpeed) << 12) {
                            i = @as(c_int, actor.runFrames);
                            i +%= @divTrunc(v.g.vs_gametime_tickspeed().*, 2);
                            actor.momentumDirection = psx.conv(i16, direction);
                            if (i >= 0x100) {
                                i = 0xFF;
                            }
                            actor.runFrames = psx.conv(u8, i);
                            actor.slowTicks = 0;
                        } else {
                            i = @as(c_int, actor.slowTicks);
                            i +%= @divTrunc(v.g.vs_gametime_tickspeed().*, 2);
                            if (i >= 0x100) {
                                i = 0xFF;
                            }
                            actor.slowTicks = psx.conv(u8, i);
                        }
                        facing = direction;
                        if (input.?.pad == 1) {
                            facing = @as(c_int, input.?.vx);
                        }
                        facing &= 0xFFF;
                        if (distance != 0 and (statusWord(actor) & 0x180000) == 0) {
                            c.vs_actors_updateActorSteering(@ptrCast(actor), facing, @ptrCast(input.?));
                        }
                        break :scale;
                    }
                    // halt:
                    speed = 0;
                }
                // stop:
                body(actor).rootMotion.vx = 0;
                body(actor).rootMotion.vz = 0;
                motion.vx = 0;
                motion.vz = 0;
                break :move;
            }
            // coast:
            distance = @as(c_int, actor.momentumDistance);
            direction = @as(c_int, actor.momentumDirection);
            distance -%= v.g.vs_gametime_tickspeed().*;
            actor.momentumDistance = psx.conv(i16, distance);
            if (distance <= 0) {
                psx.setBits(actor, "isRunning", 0);
                distance = 0;
            }
            distance <<= 12;
        }
        // scale:
        speed = distance;
        if (@as(c_int, actor.speedQuarters) != 4) {
            speed = @divTrunc(distance *% @as(c_int, actor.speedQuarters), 4);
            if (input.?.pad == 0 and speed > 0x1EFFF) {
                speed = 0x1F000;
            }
        }
        if (speed <= 0) {
            return done(actor, distance, direction, status);
        }
        const angle: c_int = 0xC00 -% direction;
        var stepX: c_int = fixed_angle.cosineQ12(angle) *% speed;
        var stepZ: c_int = fixed_angle.sineQ12(angle) *% speed;
        // PC: the step's lost fraction carried to the next frame (analog_move.c: Ashley under analog movement, the
        // enemies under enemy_free_angle), so the heading is not bent by the truncation to whole units.
        carry = if (psx.weak(RemainderFn, "pc_analog_step_remainder")) |f| f(index) else null;
        if (carry) |rem| {
            stepX +%= rem[0];
            stepZ +%= rem[1];
            rem[0] = stepX -% @divTrunc(stepX, 0x1000000) *% 0x1000000;
            rem[1] = stepZ -% @divTrunc(stepZ, 0x1000000) *% 0x1000000;
        }
        motion.vx = psx.conv(i16, @divTrunc(stepX, 0x1000000));
        motion.vz = psx.conv(i16, @divTrunc(stepZ, 0x1000000));
        if (carry != null) carried = .{ motion.vx, motion.vz };
    }

    // move:
    if ((statusWord(actor) & 0x70000) == 0x30000) {
        if (body(actor).position.vy > 0) {
            actor.platformOffsetX = 0;
            actor.platformOffsetZ = 0;
        }
        motion.vx = psx.conv(i16, @as(c_int, motion.vx) +% @as(c_int, @as(i8, @bitCast(actor.platformOffsetX))));
        motion.vz = psx.conv(i16, @as(c_int, motion.vz) +% @as(c_int, @as(i8, @bitCast(actor.platformOffsetZ))));
    }
    if ((flagsWord(actor) & 0x1000) != 0) {
        motion.vx = psx.conv(i16, @divTrunc(@as(c_int, motion.vx), 4));
        motion.vz = psx.conv(i16, @divTrunc(@as(c_int, motion.vz), 4));
    }
    v.g.vs_actors_motionResultResetWord().* = 0;
    const askedX: c_int = motion.vx;
    const askedZ: c_int = motion.vz;
    status = c.vs_field_resolveActorTerrainMotion(@ptrCast(actor), psx.cptr(c.SVECTOR, &motion), &result, @as(c_int, input.?.pad));
    if (carry != null and status != 3 and (statusWord(actor) & 0x70000) == 0) {
        // PC (a stick's free-angle step on the ground): the wall contacts' repulsion only pushes an actor off a wall; it
        // must not turn a slide the other way. A slide along a stair-stepped wall into a notch met the contact push (8 to
        // 16 units a frame, against a slide of 2 or 3) and was carried back out, to run in again: a ratchet. Where the
        // push on an axis reverses what the step asked on that axis, the actor rests there (the step is stopped at the
        // contact, as the D-pad's whole-unit slide stops at a corner) instead of being pushed back; a push along the
        // step, or on an axis the step did not ask for, is the original's. Not in the air (a jump or a fall, states
        // 1-4): there the push is how a jump reaches a ledge. A jump that meets a wall below the ledge's top is pushed
        // back and comes in again, and the step that comes in finds the ledge (result 2 or 4: he pulls himself up or
        // hangs); held at the wall he slid down it into the river below Forest River's ledges (issue 80).
        const outX: c_int = motion.vx;
        const outZ: c_int = motion.vz;
        if (askedX != 0 and outX != 0 and (askedX < 0) != (outX < 0)) motion.vx = 0;
        if (askedZ != 0 and outZ != 0 and (askedZ < 0) != (outZ < 0)) motion.vz = 0;
    }
    if (status != 0) {
        if (carry) |rem| { // a step the terrain changed or refused: its fraction is no longer owed
            rem[0] = 0;
            rem[1] = 0;
        }
    }
    switch (status) {
        0 => {
            distance = @divTrunc(speed, 4096);
        },
        1 => {
            distance = @as(c_int, motion.vx);
            if (distance < 0) {
                distance = -%distance;
            }
        },
        2 => {
            distance = @as(c_int, motion.vz);
            if (distance < 0) {
                distance = -%distance;
            }
        },
        3 => {
            distance = 0;
            if ((statusWord(actor) & 0x180000) == 0x100000) {
                return 3;
            }
            if (turning != 0) {
                psx.setBits(body(actor), "movementMode", 3);
            }
            if ((statusWord(actor) & 0x70000) != 0) {
                body(actor).rootMotion.vx = 0;
                body(actor).rootMotion.vz = 0;
                if ((statusWord(actor) & 0x70000) == 0x10000) {
                    _ = c.vs_actors_playActorAnimation(index, 0x30, 0, 2);
                    psx.setBits(body(actor), "movementMode", 2);
                }
                return 3;
            }
            motion.vx = 0;
            motion.vz = 0;
        },
        else => {},
    }

    motion.vy = psx.conv(i16, c.vs_field_sampleActorSupportHeight(psx.cptr(c.SVECTOR, &body(actor).position), @as(c_int, motion.vx), @as(c_int, motion.vz), 1));
    const noFloor = motion.vy == -3000;
    motion.vy = psx.conv(i16, @as(c_int, motion.vy) -% @as(c_int, body(actor).position.vy));
    if ((statusWord(actor) & 0x1F0000) == 0) {
        previousArea = @as(c_int, psx.getBits(actor, "supportGimmick"));
        psx.setBits(actor, "supportGimmick", psx.conv(u4, v.g.vs_actors_supportingGimmickIndex().*));
        psx.setBits(body(actor), "supportLayer", psx.conv(u4, v.g.vs_actors_platformContactId().*));
    }
    // An enemy outside the map, where nothing stopped the step: it is refused as onto a wall (Ashley's is below, by its height). The
    // original raised him to -3000, far above the room.
    if (noFloor and input.?.pad != 0) return blocked(actor, turning, previousArea, direction);
    if (input.?.pad == 0) {
        if (@as(c_int, motion.vy) < -0x20 or status == 3) {
            i = -%@divTrunc(@as(c_int, motion.vy), 64);
            if ((@as(c_int, motion.vy) & 0x3F) != 0) {
                i +%= 1;
            }
            if (result < i) {
                result = i;
            }
        } else if (result == 4) {
            motion.vy = psx.conv(i16, @as(c_int, motion.vy) +% @as(c_int, body(actor).position.vy));
            motion.vy = psx.conv(i16, @as(c_int, v.g.vs_field_collisionProbeHeight().*) -% @as(c_int, motion.vy));
            if (@as(c_int, motion.vy) >= -0xEC) {
                result = 3;
            }
        } else if (@as(c_int, v.g.vs_field_collisionProbeHeight().*) -% @as(c_int, body(actor).position.vy) < -0x5F and body(actor).position.vy < 0) {
            result = 2;
        }
        if (status == 3 and result >= 0) {
            result = 5;
        }
    }

    if ((flagsWord(actor) & 0x1000) != 0 and speed == 0) {
        if (@as(c_int, actor.previousTargetX) == @as(c_int, body(actor).position.vx) +% @as(c_int, motion.vx) and
            @as(c_int, actor.previousTargetZ) == @as(c_int, body(actor).position.vz) +% @as(c_int, motion.vz))
        {
            distance = 0;
            return done(actor, distance, direction, status);
        }
        actor.previousTargetX = actor.pendingTargetX;
        actor.previousTargetZ = actor.pendingTargetZ;
        actor.pendingTargetX = psx.conv(i16, @as(c_int, body(actor).position.vx) +% @as(c_int, motion.vx));
        actor.pendingTargetZ = psx.conv(i16, @as(c_int, body(actor).position.vz) +% @as(c_int, motion.vz));
    } else {
        const previousX: c_int = @as(c_int, actor.pendingTargetX);
        const previousZ: c_int = @as(c_int, actor.pendingTargetZ);
        actor.pendingTargetX = 0;
        actor.pendingTargetZ = 0;
        actor.previousTargetX = psx.conv(i16, previousX);
        actor.previousTargetZ = psx.conv(i16, previousZ);
    }

    actor.speedQuarters = 4;
    const state: c_uint = statusWord(actor) & 0x70000;
    if (state != 0) {
        if (state == 0x10000) {
            body(actor).rootMotion.vx = motion.vx;
            body(actor).rootMotion.vz = motion.vz;
            _ = c.vs_actors_playActorAnimation(index, 0x30, 0, 4);
            psx.setBits(body(actor), "movementMode", 2);
            return 3;
        }
        if (result < 2) {
            if (motion.vy > 0) {
                body(actor).rootMotion.vx = motion.vx;
                body(actor).rootMotion.vz = motion.vz;
                return 3;
            }
            body(actor).rootMotion.vx = 0;
            body(actor).rootMotion.vz = 0;
            return 3;
        }
        if (result != 2) {
            if (result != 3) {
                if (result != 4) {
                    body(actor).rootMotion.vx = 0;
                    body(actor).rootMotion.vz = 0;
                    return 3;
                }
            }
        }
    }

    if (result > 0) {
        if (result == 1 and onSlowFloor()) {
            actor.speedQuarters = 2;
            c.vs_actors_setActorTranslation(index, psx.cptr(c.SVECTOR, &motion), 0);
            return done(actor, distance, direction, status);
        }
        if (result >= 5) {
            actor.ledgeAttempts = 0;
            return blocked(actor, turning, previousArea, direction);
        }
        if (result >= 2 and ((statusWord(actor) & 0x800000) != 0 or psx.getBits(actor, "isCarrying") != 0)) {
            return blocked(actor, turning, previousArea, direction);
        }
        if ((statusWord(actor) & 0x70000) == 0 and input.?.pad == 0 and result != 1 and actor.ledgeAttempts < 8) {
            actor.ledgeAttempts +%= 1;
            if ((statusWord(actor) & 0x180000) != 0x100000) {
                return blocked(actor, turning, previousArea, direction);
            }
            return 3;
        }
        saved = motion;
        const probe = v.g.vs_field_collisionProbePosition();
        motion.vx = psx.conv(i16, @as(c_int, probe.vx) -% @as(c_int, body(actor).position.vx));
        motion.vy = psx.conv(i16, @as(c_int, probe.vy) -% @as(c_int, body(actor).position.vy));
        motion.vz = psx.conv(i16, @as(c_int, probe.vz) -% @as(c_int, body(actor).position.vz));
        psx.setBits(body(actor), "supportLayer", psx.conv(u4, probe.pad));
        if (result == 4) {
            if ((statusWord(actor) & 0x180000) == 0x100000) {
                fallStep(index, actor, &motion);
            } else {
                if (c.vs_field_canActorHangFromLedge(@ptrCast(actor), psx.cptr(c.SVECTOR, &motion), psx.cptr(c.SVECTOR, &saved)) == 0) {
                    return reject(actor, turning, previousArea, direction);
                }
                psx.setBits(actor, "supportGimmick", psx.conv(u4, @as(c_int, psx.conv(u16, probe.pad)) >> 8));
                actor.ledgeHeight = probe.vy;
                if ((flagsWord(actor) & 0xF0000000) != 0) {
                    const object: *v.D_800F45E0_t = v.g.vs_field_gimmickInstances()[flagsWord(actor) >> 28].?;
                    if (object.mode == 0xFD) {
                        i = @as(c_int, objectInfo(object).motionFrame);
                        while (i < 15) : (i +%= 1) {
                            const step: c_int = @as(c_int, @as(i8, @bitCast(psx.at(v.g.vs_field_gimmickSpinHeightSteps(), i).*)));
                            motion.vy = psx.conv(i16, @as(c_int, motion.vy) +% step);
                            actor.ledgeHeight = psx.conv(i16, @as(c_int, actor.ledgeHeight) +% step);
                        }
                    }
                }
                if (c.vs_field_calcActorLedgeOffset(@ptrCast(actor), psx.cptr(c.SVECTOR, &motion)) == 0) {
                    return reject(actor, turning, previousArea, direction);
                }
                c.vs_actors_setActorMotion(index, psx.cptr(c.SVECTOR, &motion), 4);
                c.vs_actors_turnActorToOverTime(index, psx.conv(c_short, @as(c_int, v.g.vs_field_collisionProbeDirection().*) << 9), 4);
                actor.ledgeAttempts = 0;
                body(actor).currentTileX = psx.conv(u8, @divTrunc(@as(c_int, body(actor).position.vx), 128));
                body(actor).currentTileZ = psx.conv(u8, @divTrunc(@as(c_int, body(actor).position.vz), 128));
                if (body(actor).lastTouchedTileX != body(actor).currentTileX or body(actor).lastTouchedTileZ != body(actor).currentTileZ or
                    @as(c_int, body(actor).previousTileLayer) != @as(c_int, psx.getBits(body(actor), "supportLayer")))
                {
                    body(actor).lastTouchedTileX = psx.conv(u8, @divTrunc(@as(c_int, probe.vx), 128));
                    body(actor).lastTouchedTileZ = psx.conv(u8, @divTrunc(@as(c_int, probe.vz), 128));
                    body(actor).previousTileLayer = psx.conv(u8, psx.getBits(body(actor), "supportLayer"));
                }
            }
        } else if ((statusWord(actor) & 0x180000) == 0x100000) {
            fallStep(index, actor, &motion);
        } else {
            if (input.?.pad == 0) {
                if (psx.conv(u16, @as(c_int, motion.vy) +% 0xFF) >= 0x100) {
                    return blocked(actor, turning, previousArea, direction);
                }
                if (distance == 0) {
                    return blocked(actor, turning, previousArea, direction);
                }
            }
            if (result >= 2) {
                if ((statusWord(actor) & 0x70000) != 0 and (flagsWord(actor) & 0x1000) != 0) {
                    return reject(actor, turning, previousArea, direction);
                }
                if (c.vs_field_hasActorLedgeSideSupport(@ptrCast(actor)) == 0) {
                    return reject(actor, turning, previousArea, direction);
                }
            }
            c.vs_actors_setActorMotion(index, psx.cptr(c.SVECTOR, &motion), result *% 8);
        }
        if (result == 1) {
            animation = actor.animationId;
            if (animation >= 100) {
                animation -= 100;
            }
            if (psx.conv(c_uint, animation -% 13) >= 2 and animation != 0x13 and animation != 0x14 and animation != 0x54) {
                _ = c.vs_actors_playActorAnimation(index, @as(c_int, v.g.vs_actors_motionResultOneAnimationId().*), 0, 4);
            }
            psx.setBits(body(actor), "locomotionState", 1);
            actor.moveFacing = psx.conv(i16, (@as(c_int, body(actor).facing) +% @as(c_int, body(actor).facingDelta)) & 0xFFF);
            psx.setBits(body(actor), "movementPending", 1);
        } else if ((statusWord(actor) & 0x180000) == 0x100000) {
            _ = c.vs_actors_playActorAnimation(index, @as(c_int, v.g.vs_actors_hangMotionAnimationId().*), 0, 4);
            if (index == 0) {
                c.vs_audio_playActorSoundPair(@ptrCast(actor), 0x2A, 0x2B);
            } else {
                c.vs_audio_playActorModelSound(@ptrCast(body(actor)), 0xC);
            }
            c.vs_actors_updateActorSteering(@ptrCast(actor), facing, @ptrCast(input.?));
        } else {
            if (result == 4) {
                psx.setBits(body(actor), "locomotionState", 2);
            }
            _ = c.vs_actors_playActorAnimation(index, @as(c_int, psx.at(v.g.vs_actors_motionResultAnimations(), result).*), 0, 4);
            actor.moveFacing = psx.conv(i16, (@as(c_int, body(actor).facing) +% @as(c_int, body(actor).facingDelta)) & 0xFFF);
            if (index == 0) {
                c.vs_audio_playActorSoundPair(@ptrCast(actor), 0x29, 0);
            } else {
                c.vs_audio_playActorModelSound(@ptrCast(body(actor)), 0xC);
            }
        }
        body(actor).jumpCountdown = 0;
        actor.platformOffsetX = 0;
        actor.platformOffsetZ = 0;
        psx.setBits(body(actor), "movementMode", 0);
        return 3;
    }

    if (motion.vy > 0) {
        if ((statusWord(actor) & 0x180000) == 0x100000) {
            motion.vx = 0;
            motion.vz = 0;
            return fall(actor);
        }
        if (supportLayer(actor) != 0) {
            _ = c.vs_field_movingPlatformContactHeight(@as(c_int, body(actor).position.vx), @as(c_int, body(actor).position.vy), @as(c_int, body(actor).position.vz), 0);
            psx.setBits(body(actor), "supportLayer", psx.conv(u4, v.g.vs_actors_platformContactId().*));
        }
        if (motion.vy >= 0x40) {
            if (input.?.pad == 0) {
                if (motion.vy >= 0x100) {
                    if ((statusWord(actor) & 0x180000) != 0x100000 and actor.ledgeAttempts < 8) {
                        actor.ledgeAttempts +%= 1;
                        return blocked(actor, turning, previousArea, direction);
                    }
                    body(actor).jumpCountdown = 0;
                }
            } else {
                c.vs_actors_setActorFallDestination(@ptrCast(actor), @ptrCast(&motion));
            }
            body(actor).rootMotion.vx = motion.vx;
            body(actor).rootMotion.vz = motion.vz;
            body(actor).rootMotion.vy = 0;
            _ = c.vs_actors_playActorAnimation(index, 0x2F, 0, 4);
            psx.setBits(body(actor), "movementMode", 3);
            const fast = distance >= @as(c_int, actor.runSpeed);
            const jump_profile: u3 = if (fast) 2 else 1;
            const jump_started: u3 = @intFromBool(fast);
            psx.setBits(actor, "jumpProfileAndStarted", jump_profile | (jump_started << 2));
            psx.setBits(body(actor), "supportLayer", 0);
            return 3;
        }
        actor.ledgeAttempts = 0;
        if (!onSlowFloor()) {
            actor.speedQuarters = 5;
        }
    } else {
        actor.ledgeHeight = 0;
        psx.setBits(body(actor), "locomotionState", 0);
        psx.setBits(body(actor), "movementPending", 0);
        if (motion.vy < -2) {
            actor.speedQuarters = 2;
        }
        actor.ledgeAttempts = 0;
    }
    // land:
    c.vs_actors_setActorTranslation(index, psx.cptr(c.SVECTOR, &motion), 0);
    if (carried) |step| {
        // the step landed as the carry truncated it (no platform drift, no slow flag, no terrain slide): the remainder is what the
        // actor is past its position by
        if (status == 0 and motion.vx == step[0] and motion.vz == step[1])
            if (psx.weak(AppliedFn, "pc_actor_step_applied")) |f| f(index, @as(c_int, body(actor).position.vx), @as(c_int, body(actor).position.vy), @as(c_int, body(actor).position.vz));
    }
    return done(actor, distance, direction, status);
}
