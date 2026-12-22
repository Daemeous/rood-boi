//! The actors' queued commands (pc/src/actor_commands.inc, compiled into pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const fixed_angle = @import("common").fixed_angle;
const native_math = @import("c_boot_sdk");
const std = @import("std");
const actor_command = @import("actor_command.zig");
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// Pack the control bytes in the order the queued command stores them.
fn header(cmd: *const actor_command.ActorCommand) u32 {
    return @bitCast([4]u8{ cmd.state, cmd.opcode, cmd.target, cmd.flags });
}

/// `ratan2(target - position)` plus a half turn: the angle toward the target actor.
fn angleToTarget(target: *v.func_8006EBF8_t, position: *v.func_8006EBF8_t) c_int {
    return fixed_angle.atan2Angle(@as(c_int, target.location.position.vx) -% position.location.position.vx, @as(c_int, target.location.position.vz) -% position.location.position.vz) +% 0x800;
}

/// orig: vs_actors_executeQueuedActorCommands (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Runs the queued command of each actor: a command in progress (state 0x40) ends when its movement or animation is done; a new one (state 0x80) starts the camera and effect bits, then moves, turns or animates the actor as its command says. A nonzero result of vs_field_checkActorTrapAndFallTriggers ends the pass with it.
pub fn vs_actors_executeQueuedActorCommands() callconv(.c) c_int {
    // uninitialised in the original where a command leaves a field unset: zeroed
    var vector = std.mem.zeroes(v.SVECTOR);
    var position = std.mem.zeroes(v.func_8006EBF8_t);
    var target = std.mem.zeroes(v.func_8006EBF8_t);
    var state: c_int = undefined;
    var angle: c_int = undefined;
    var speed: c_int = undefined;

    var i: c_int = 0;
    while (i < 16) : (i +%= 1) {
        const actor = v.g.vs_battle_actors()[@intCast(i)] orelse continue; // i < 16
        if ((c.vs_actors_actorStateFlags(i) & 0x1000000) != 0) continue;
        if (actor.allegiance != 4 and actor.allegiance != 2 and v.g.vs_battle_execMode().* != 3) continue;

        const cmd = actor_command.of(actor);
        if (cmd.state == 0x40) {
            state = cmd.state;
            switch (cmd.opcode) {
                9, 10, 11, 12, 14, 15, 18 => {
                    if ((c.vs_actors_actorStateFlags(i) & 0x4000) == 0) state = 0;
                },
                13 => {
                    c.vs_actors_consumeActorMovementOffset(@ptrCast(actor), psx.cptr(c.SVECTOR, &vector));
                    c.vs_actors_queueGroundOffset(i, psx.cptr(c.SVECTOR, &vector));
                    const busy = @as(c_uint, @bitCast(cmd.arg0.signed | cmd.arg1.signed)) | (c.vs_actors_actorStateFlags(i) & 0x4000);
                    state = @as(c_int, @intFromBool(busy != 0)) << 6;
                },
                23 => {
                    if ((c.vs_actors_actorStateFlags(i) & 0x12000000) == 0) state = 0;
                },
                20, 21, 22 => {
                    if ((c.vs_actors_actorStateFlags(i) & 0x4000000) == 0) state = 0;
                },
                else => c.vs_main_nop9(0xC1, 0),
            }
            cmd.state = psx.conv(u8, state);
            if (v.g.vs_battle_execMode().* == 3) c.vs_actors_updateActorMovement(i);
            continue;
        }

        if (cmd.state != 0x80) continue;

        _ = c.vs_actors_actorPlacement(i, &position);
        const flags = header(cmd);
        if ((flags & 0x3000000) != 0) {
            c.vs_audio_playActorModelSound(@ptrCast(psx.get(actor.model)), psx.conv(c_int, (flags >> 24) & 3));
        }
        switch ((header(cmd) >> 26) & 3) {
            1 => c.vs_effects_tintActionActorRed(i),
            2 => c.vs_effects_restoreActionActorTint(),
            else => {},
        }
        cmd.flags &= 0xF3; // camera = 0

        switch (cmd.opcode) {
            2 => {
                if (cmd.target >= 16) {
                    c.vs_actors_restoreActorNeutralPose(i);
                } else {
                    c.vs_actors_restoreActorIdlePose(i);
                }
                state = 0;
            },
            3 => {
                _ = c.vs_actors_startHeadTracking(i, -4, null, 0);
                c.vs_actors_turnNavigationActor(i, cmd.arg0.signedHalves[0]);
                state = 0;
            },
            4 => {
                vector.vx = 0;
                vector.vy = cmd.arg0.signedHalves[0];
                _ = c.vs_actors_startHeadTracking(i, -3, psx.cptr(c.SVECTOR, &vector), -1);
                state = 0;
                c.vs_actors_turnActorAtSpeed(i, cmd.arg0.signedHalves[0], cmd.arg0.signedHalves[1]);
            },
            15 => {
                _ = c.vs_actors_startHeadTracking(i, -2, null, -1);
                if (cmd.target >= 16) {
                    c.vs_actors_queueDirectionalMovement(i, cmd.arg0.signedHalves[0], @as(c_int, cmd.arg0.signedHalves[1]) << 12, cmd.arg0.signedHalves[0]);
                } else {
                    _ = c.vs_actors_actorPlacement(cmd.target, &target);
                    c.vs_actors_queueDirectionalMovement(i, cmd.arg0.signedHalves[0], @as(c_int, cmd.arg0.signedHalves[1]) << 12, angleToTarget(&target, &position));
                }
                state = @as(c_int, @intFromBool((c.vs_actors_actorStateFlags(i) & 0x4000) != 0)) << 6;
            },
            9 => {
                _ = c.vs_actors_startHeadTracking(i, -2, null, -1);
                const stats = psx.get(actor.stats).?;
                if (stats.gaitClass == 2) {
                    speed = @as(c_int, stats.runSpeed) << 12;
                } else if (stats.gaitClass == 0x40) {
                    speed = @as(c_int, stats.runSpeed) << 12;
                } else {
                    speed = @as(c_int, stats.walkSpeed) << 12;
                }
                if (cmd.target < 16) {
                    _ = c.vs_actors_actorPlacement(cmd.target, &target);
                    c.vs_actors_queueDirectionalMovement(i, cmd.arg0.signedHalves[0], speed, angleToTarget(&target, &position));
                } else {
                    c.vs_actors_queueDirectionalMovement(i, cmd.arg0.signedHalves[0], speed, cmd.arg0.signedHalves[0]);
                }
                state = @as(c_int, @intFromBool((c.vs_actors_actorStateFlags(i) & 0x4000) != 0)) << 6;
            },
            10 => {
                _ = c.vs_actors_startHeadTracking(i, -2, null, -1);
                const stats = psx.get(actor.stats).?;
                if (stats.gaitClass == 4) {
                    speed = @as(c_int, stats.runSpeed) << 12;
                } else if (stats.gaitClass == 0x80) {
                    speed = @as(c_int, stats.runSpeed) << 12;
                } else {
                    speed = @as(c_int, stats.walkSpeed) << 12;
                }
                c.vs_actors_queueDirectionalMovement(i, cmd.arg0.signedHalves[0], speed, cmd.arg0.signedHalves[0]);
                state = @as(c_int, @intFromBool((c.vs_actors_actorStateFlags(i) & 0x4000) != 0)) << 6;
            },
            11, 12, 14, 18 => {
                _ = c.vs_actors_startHeadTracking(i, -2, null, -1);
                target.location.position.vx = psx.conv(i16, (@as(c_int, cmd.arg0.bytes[0]) << 7) +% 0x40);
                target.location.position.vz = psx.conv(i16, (@as(c_int, cmd.arg0.bytes[2]) << 7) +% 0x40);
                angle = angleToTarget(&target, &position);
                switch (cmd.opcode) {
                    11, 12 => c.vs_actors_beginTileJump(i, &cmd.arg0.signed, cmd.arg1.signed, angle),
                    18 => c.vs_actors_beginNavigationJump(i, &cmd.arg0.signed, cmd.arg1.signed, angle),
                    14 => c.vs_actors_beginAirborneTileJump(i, &cmd.arg0.signed, cmd.arg1.signed, angle),
                    else => {},
                }
                state = 0x40;
            },
            13 => {
                c.vs_actors_consumeActorMovementOffset(@ptrCast(actor), psx.cptr(c.SVECTOR, &vector));
                c.vs_actors_queueGroundOffset(i, psx.cptr(c.SVECTOR, &vector));
                const busy = @as(c_uint, @bitCast(cmd.arg0.signed | cmd.arg1.signed)) | (c.vs_actors_actorStateFlags(i) & 0x4000);
                state = @as(c_int, @intFromBool(busy != 0)) << 6;
            },
            23 => {
                _ = c.vs_actors_startHeadTracking(i, -2, null, -1);
                if (cmd.target >= 16) {
                    angle = position.location.position.pad;
                } else {
                    _ = c.vs_actors_actorPlacement(cmd.target, &target);
                    angle = fixed_angle.atan2Angle(
                        (@as(c_int, psx.getBits(&target.location.packedTile.fields, "tileX")) -% cmd.arg0.bytes[0]) << 12,
                        (@as(c_int, psx.getBits(&target.location.packedTile.fields, "tileZ")) -% cmd.arg0.bytes[2]) << 12,
                    ) +% 0x800;
                }
                c.vs_actors_beginTeleport(i, &cmd.arg0.signed, angle);
                state = 0x40;
            },
            16 => {
                _ = c.vs_actors_startHeadTracking(i, -2, null, -1);
                if (psx.get(actor.stats).?.gaitClass == 0x10) {
                    speed = @as(c_int, psx.get(actor.stats).?.runSpeed) << 12;
                } else {
                    speed = @as(c_int, psx.get(actor.stats).?.walkSpeed) << 12;
                }
                _ = native_math.vs_core_mathNormalizeShortVectorQ12(@ptrCast(&cmd.arg0.signed), @ptrCast(&vector));
                if (cmd.target >= 16) {
                    angle = fixed_angle.atan2Angle(vector.vx, vector.vz) +% 0x800;
                } else {
                    _ = c.vs_actors_actorPlacement(cmd.target, &target);
                    angle = angleToTarget(&target, &position);
                }
                c.vs_actors_queueFlightMovement(i, psx.cptr(c.SVECTOR, &vector), speed, angle);
                state = 0;
            },
            17 => {
                _ = c.vs_actors_startHeadTracking(i, -2, null, -1);
                if (psx.get(actor.stats).?.gaitClass == 0x20) {
                    speed = @as(c_int, psx.get(actor.stats).?.runSpeed) << 12;
                } else {
                    speed = @as(c_int, psx.get(actor.stats).?.walkSpeed) << 12;
                }
                _ = native_math.vs_core_mathNormalizeShortVectorQ12(@ptrCast(&cmd.arg0.signed), @ptrCast(&vector));
                if (cmd.target >= 16) {
                    angle = fixed_angle.atan2Angle(vector.vx, vector.vz) +% 0x800;
                } else {
                    _ = c.vs_actors_actorPlacement(cmd.target, &target);
                    angle = angleToTarget(&target, &position);
                }
                c.vs_actors_queueFlightMovement(i, psx.cptr(c.SVECTOR, &vector), speed, angle);
                state = 0;
            },
            19 => {
                vector.vx = psx.conv(i16, @divTrunc(cmd.arg0.signed, 4096) -% position.location.position.vx);
                vector.vy = psx.conv(i16, @divTrunc(cmd.arg2.signed, 4096) -% position.location.position.vy);
                vector.vz = psx.conv(i16, @divTrunc(cmd.arg1.signed, 4096) -% position.location.position.vz);
                if (cmd.target >= 16) {
                    angle = fixed_angle.atan2Angle(vector.vx, vector.vz) +% 0x800;
                } else {
                    _ = c.vs_actors_actorPlacement(cmd.target, &target);
                    angle = angleToTarget(&target, &position);
                }
                state = 0;
                c.vs_actors_queueMovementVector(i, psx.cptr(c.SVECTOR, &vector), angle);
            },
            6 => {
                c.vs_actors_queueDirectionalMovement(i, position.location.position.pad, 0, position.location.position.pad);
                state = 0;
                vector.vy = cmd.arg0.signedHalves[0];
                vector.vx = 0;
                _ = c.vs_actors_startHeadTracking(i, -4, psx.cptr(c.SVECTOR, &vector), cmd.arg0.signedHalves[1]);
            },
            7 => {
                c.vs_actors_queueDirectionalMovement(i, position.location.position.pad, 0, position.location.position.pad);
                state = 0;
                vector.vy = cmd.arg0.signedHalves[0];
                vector.vx = 0;
                _ = c.vs_actors_startHeadTracking(i, -4, psx.cptr(c.SVECTOR, &vector), 0x1000);
            },
            22 => {
                if (cmd.target >= 16) {
                    vector.vx = psx.conv(i16, @divTrunc(@as(c_int, cmd.arg0.signedHalves[0]), 4096) -% position.location.position.vx);
                    vector.vy = psx.conv(i16, @divTrunc(@as(c_int, cmd.arg0.signedHalves[1]), 4096) -% position.location.position.vy);
                    vector.vz = psx.conv(i16, @divTrunc(@as(c_int, cmd.arg1.signedHalves[0]), 4096) -% position.location.position.vz);
                    angle = fixed_angle.atan2Angle(vector.vx, vector.vz) +% 0x800;
                } else {
                    _ = c.vs_actors_actorPlacement(cmd.target, &target);
                    angle = angleToTarget(&target, &position);
                }
                state = 0x40;
                c.vs_actors_queueFastLookAtPosition(i, &cmd.arg0.signed, angle);
            },
            21 => {
                if (cmd.target >= 16) {
                    vector.vx = psx.conv(i16, @divTrunc(@as(c_int, cmd.arg0.bytes[0]), 4096) -% psx.getBits(&position.location.packedTile.fields, "tileX"));
                    vector.vy = psx.conv(i16, @divTrunc(@as(c_int, cmd.arg0.bytes[1]), 4096) -% psx.getBits(&position.location.packedTile.fields, "tileLayer"));
                    vector.vz = psx.conv(i16, @divTrunc(@as(c_int, cmd.arg0.bytes[2]), 4096) -% psx.getBits(&position.location.packedTile.fields, "tileZ"));
                    angle = fixed_angle.atan2Angle(vector.vx, vector.vz) +% 0x800;
                } else {
                    _ = c.vs_actors_actorPlacement(cmd.target, &target);
                    angle = angleToTarget(&target, &position);
                }
                state = 0x40;
                c.vs_actors_queueLookAtPosition(i, &cmd.arg0.signed, angle);
            },
            20 => {
                c.vs_battle_finishEnemyCombatPose(i, position.location.position.pad);
                state = 0x40;
            },
            8 => {
                if ((c.vs_actors_actorStateFlags(i) & 0x200000) == 0) {
                    vector.vx = 0;
                    vector.vy = 0;
                    vector.vz = 0;
                    c.vs_actors_queueGroundOffset(i, psx.cptr(c.SVECTOR, &vector));
                }
                state = 0;
            },
            24 => {
                _ = c.vs_actors_startHeadTracking(i, -2, null, -1);
                // armor[a][b] with the shorts of unkC as unchecked indexes: the rows are 4 entries long
                const armor: [*]v.vs_battle_actor_unk8C0 = @ptrCast(&psx.get(actor.stats).?.armor);
                const shorts = cmd.arg0.halves;
                state = psx.conv(u16, psx.at(armor, @as(c_uint, shorts[0]) *% 4 +% shorts[1]).id);
                if (state == 0) state = 1;
                c.vs_battle_beginActorActionSelection(actor.id, psx.conv(u16, state));
                state = @as(c_int, @intFromBool(v.g.vs_battle_actionState().*.?.selectedTargetPreviewIndex == 0xFF)) << 3;
            },
            else => state = 0, // case 1 and the rest
        }

        cmd.state = psx.conv(u8, state);
        if (v.g.vs_battle_execMode().* == 3) {
            c.vs_actors_updateActorMovement(i);
        } else {
            const result = c.vs_field_checkActorTrapAndFallTriggers(i, @ptrCast(&position.location));
            if (result != 0) return result;
        }
    }
    return 0;
}
