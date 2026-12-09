//! Actor movement/action commands (D2: 766FC.s; oracle pc/src/battle_movement.c).
const fixed_angle = @import("common").fixed_angle;
const ai = @import("views_71618");
const actor_command = @import("../actor_command.zig");
const ActorCommand = actor_command.ActorCommand;
const nav_grid = @import("../nav_grid.zig");
const actor_words = @import("../actor_words.zig");
const psx = @import("common").psx;
const pad = @import("common").pad;
const c = @import("c_battle_movement");
const v = @import("views_battle_movement");

const LookRotation = extern struct {
    yaw: i16,
    pitch: i16,
};

const Locomotion = extern struct {
    walkFlags: u8,
    runFlags: u8,
    walkStep: u8,
    runStep: u8,
};

comptime {
    const std = @import("std");
    std.debug.assert(@sizeOf(Locomotion) == @offsetOf(ai.vs_battle_aiState, "counter") - @offsetOf(ai.vs_battle_aiState, "field224"));
}

/// orig: gait_speed (pc/src/battle_movement.c)
/// Select walk or run speed from the actor locomotion flags and step sizes.
/// Returns 0 with *command set, or -1 to stand.
fn gaitSpeed(state: *ai.vs_battle_aiState, secondary_walk_uses_flags: bool, speed: *c_uint, command: *c_int) c_int {
    const gait: *const Locomotion = @ptrCast(&state.field224);
    if (state.flags0.b[1] != 0) {
        if ((gait.walkFlags & 0x84) != 0) {
            speed.* = gait.walkStep;
            command.* = 10;
            return 0;
        }
        if ((gait.runFlags & 0x84) != 0) {
            speed.* = gait.runStep;
            command.* = 10;
            return 0;
        }
    }
    if ((gait.walkFlags & 0x42) != 0) {
        speed.* = gait.walkStep;
        command.* = 9;
        return 0;
    }
    // The short step path tests the primary step byte here.
    const secondary_walk = if (secondary_walk_uses_flags) gait.runFlags else gait.walkStep;
    if ((secondary_walk & 0x42) != 0) {
        speed.* = gait.runStep;
        command.* = 9;
        return 0;
    }
    return -1;
}

/// orig: move_toward (pc/src/battle_movement.c)
/// The shared move: faces `angle_in`, picks the gait and steps; if a corner
/// of the actor's square (half-size 0x92) would enter a blocked neighbour,
/// slides to the tile edge instead (command 0x0D).
fn moveToward(state: *ai.vs_battle_aiState, cmd: *ActorCommand, angle_in: c_int) void {
    const size: c_int = state.radius;
    const tile = state.tile.raw;
    const tile_x: c_int = @intCast(tile & 0xff); // a byte
    const tile_z: c_int = @intCast((tile >> 16) & 0xff);
    const angle = angle_in & 0xfff;
    cmd.arg0.halves[0] = @intCast(angle); // masked to 12 bits
    const turned = (0xc00 -% angle) & 0xfff;
    const x: c_int = state.position.xyz[0];
    var speed: c_uint = undefined;
    var kind: c_int = undefined;
    if (gaitSpeed(state, false, &speed, &kind) < 0) {
        cmd.opcode = 2;
        return;
    }
    cmd.opcode = @intCast(kind); // 9 or 10
    const step_x = fixed_angle.cosineQ12(turned) *% @as(c_int, @bitCast(speed));
    const step_z = fixed_angle.sineQ12(turned) *% @as(c_int, @bitCast(speed));
    const z: c_int = state.position.xyz[2];
    const new_x = x +% (step_x >> 12);
    const new_z = z +% (step_z >> 12);
    const moved: c_uint = @as(c_uint, @bitCast(new_x)) | (@as(c_uint, @bitCast(new_z)) << 16);
    const lo_x = (((new_x -% size) >> 7) -% tile_x) +% 1;
    const lo_z = (((new_z -% size) >> 7) -% tile_z) +% 1;
    const hi_x = (((new_x +% size) >> 7) -% tile_x) +% 1;
    const hi_z = (((new_z +% size) >> 7) -% tile_z) +% 1;
    const corners = [4][2]c_int{ .{ lo_x, lo_z }, .{ lo_x, hi_z }, .{ hi_x, lo_z }, .{ hi_x, hi_z } };
    var blocked: c_int = 0;
    var i: usize = 0;
    while (i < 4 and blocked == 0) : (i += 1) { // i < 4: the corner count
        const dir: c_int = @as(i8, @bitCast(pad.lookupAt(corners[i][1] *% 4 +% corners[i][0]).*));
        if (dir < 0) continue;
        if (pad.nav.exits != null) {
            const floors = pad.nav.floors.?;
            const bitmap = pad.nav.bitmap.?;
            const here_cell = nav_grid.cell(floors, tile_x, tile_z);
            const here: c_int = (@as(c_int, here_cell.*) >> 10) & 7;
            const there_z = (tile_z +% corners[i][1]) -% 1;
            const there_x = (tile_x +% corners[i][0]) -% 1;
            const there_cell = nav_grid.cell(floors, there_x, there_z);
            const there: c_int = (@as(c_int, there_cell.*) >> 10) & 7;
            const index: isize = @as(c_int, pad.move.width) *% tile_z +% tile_x;
            const byte = psx.at(bitmap, index);
            // dir is 0..127 here; the C shifts by it (x86 masks the amount to 5 bits).
            blocked = ((@as(c_int, byte.*) >> @truncate(@as(c_uint, @bitCast(dir)))) & 1) | @intFromBool(here < there);
        } else {
            blocked = c.vs_battle_aiIsAdjacentTileStepBlocked(tile, dir);
        }
    }
    if (blocked == 0) return;
    const centre_x = tile_x *% 128 +% 64;
    const centre_z = tile_z *% 128 +% 64;
    const slide_x = (if (@as(c_int, @bitCast(moved & 0xffff)) < centre_x) centre_x -% 0x40 +% size else centre_x +% 0x3f -% size) -% x;
    const slide_z = (if (@as(c_int, @bitCast(moved >> 16)) < centre_z) centre_z -% 0x40 +% size else centre_z +% 0x3f -% size) -% z;
    if ((slide_x | slide_z) == 0) return;
    const packed_tile: c_uint = (@as(c_uint, @bitCast(tile_z)) << 16) | @as(c_uint, @bitCast(tile_x));
    if ((state.field9C & 0xff00ff) == packed_tile) return;
    state.field9C = @bitCast(packed_tile);
    cmd.opcode = 0xd;
    cmd.arg0.signed = slide_x << 12;
    cmd.arg1.signed = slide_z << 12;
}

/// orig: walk_to_tile (pc/src/battle_movement.c)
/// Entry 13: walks to the stored tile 0x170.
fn walkToTile(state: *ai.vs_battle_aiState, cmd: *ActorCommand) void {
    const tile = state.next.movementPosition.raw;
    cmd.opcode = 0x17;
    cmd.arg0.word = tile;
    const x: c_int = @bitCast((tile & 0xff) *% 128 +% 64);
    const z: c_int = @as(c_int, @bitCast((tile << 8) >> 17)) +% 64;
    state.destinationZ = psx.conv(u16, z);
    state.destinationXY = (@as(c_uint, @bitCast(c.vs_field_groundHeightAtWorldPosition(x, z))) << 16) | @as(c_uint, @bitCast(x));
    const own_x: c_int = state.position.xyz[0];
    const own_z: c_int = state.position.xyz[2];
    const heading = fixed_angle.atan2Angle(own_x -% x, own_z -% z);
    cmd.arg1.signed = heading;
    c.vs_battle_aiReserveAiDestinationTile(@intCast(tile & 0xff), @intCast((tile >> 16) & 0xff)); // bytes
}

/// orig: vs_battle_aiIssueActorCommand (pc/src/battle_movement.c)
/// Queues a movement or action command, sets its target and writes the
/// arguments for the selected opcode.
pub fn issueCommand(state: *ai.vs_battle_aiState, action: c_int) callconv(.c) void {
    const actor = state.actor.?;
    const cmd = actor_command.of(actor);
    pad.move.command = action;
    cmd.state = 0x80;
    cmd.target = state.movementTargetId;
    switch (action) {
        0 => cmd.opcode = 2,
        1 => cmd.opcode = 1,
        2 => cmd.opcode = 0x14,
        3 => {
            cmd.opcode = 3;
            cmd.arg0.word = (@as(c_uint, state.delay) << 16) | (@as(u16, @bitCast(state.heading)) & 0xfff);
        },
        4 => {
            const model: *align(1) const ai.vs_actors_ModelInstance = @ptrCast(state.object.actorObject.?);
            const target: c_int = state.angle18A & 0xfff;
            const heading: c_int = model.facing;
            const look: *align(1) const LookRotation = @ptrCast(&model.lookYaw);
            const turn: c_int = look.yaw;
            const offset: c_int = (target -% (turn +% heading)) & 0xfff;
            var sign: c_int = undefined;
            var limit_ok: c_int = undefined;
            if (offset < 0x800) {
                limit_ok = @intFromBool(turn < 0x320);
                sign = 1;
            } else {
                limit_ok = @intFromBool(-0x320 < turn);
                sign = -1;
            }
            const code: u8 = if ((@as(c_int, state.field2A) & limit_ok) != 0) 7 else 3;
            const rate: c_uint = state.timer13A;
            cmd.opcode = code;
            var value: c_int = undefined;
            if ((0x1000 -% offset) < @as(c_int, @bitCast(rate)) or offset < @as(c_int, @bitCast(rate)) or offset < 1) {
                cmd.opcode = 4;
                value = target;
            } else {
                value = sign *% @as(c_int, @bitCast(rate)) +% (if (code == 3) heading else turn);
            }
            cmd.arg0.word = (@as(c_uint, @bitCast(value)) & 0xffff) | (rate << 16);
        },
        5 => moveToward(state, cmd, @as(c_int, state.heading) << 9),
        6 => {
            const tile = state.tile.raw;
            const target = state.destination168.destination;
            moveToward(state, cmd, fixed_angle.atan2Angle(
                @as(c_int, @intCast(tile & 0xff)) - @as(c_int, @intCast(target & 0xff)), // bytes
                @bitCast(((tile >> 8) << 24) -% ((target >> 8) << 24)),
            ));
        },
        7 => moveToward(state, cmd, state.heading),
        8 => {
            cmd.opcode = 0x13;
            cmd.arg0.word = @bitCast(state.moveX);
            cmd.arg2.word = @bitCast(state.moveY);
            cmd.arg1.word = @bitCast(state.moveZ);
        },
        9, 10 => {
            cmd.opcode = if (action == 9) 0x10 else 0x11;
            cmd.arg0.word = @bitCast((state.moveY << 16) | (state.moveX & 0xffff));
            cmd.arg1.halves[0] = @truncate(@as(u32, @bitCast(state.moveZ)));
        },
        11 => {
            const tile = state.next.movementPosition.raw;
            cmd.arg0.word = tile;
            cmd.opcode = 0x15;
            c.vs_battle_aiReserveAiDestinationTile(@intCast(tile & 0xff), @intCast((tile >> 16) & 0xff)); // bytes
        },
        12 => {
            const tile = state.next.movementPosition.raw;
            const lift: c_int = state.heightBE;
            cmd.opcode = 0x16;
            const x: c_int = @as(c_int, @intCast(tile & 0xff)) << 7; // a byte
            const z: c_int = @as(c_int, @bitCast((tile << 8) >> 17)) +% 0x40;
            cmd.arg1.halves[0] = psx.conv(u16, z);
            const height = c.vs_field_groundHeightAtWorldPosition(x, z);
            cmd.arg0.word = (@as(c_uint, @bitCast(height +% lift)) << 16) | @as(c_uint, @bitCast(x +% 0x40));
        },
        13 => walkToTile(state, cmd),
        14 => {
            const here = c.vs_field_groundHeightAtPackedTile(state.tile.raw);
            const tile = state.next.movementPosition.raw;
            var rise = c.vs_field_groundHeightAtPackedTile(tile) -% here;
            const flags: c_uint = state.flags;
            var code: u8 = undefined;
            if (rise < 0) rise = -%rise;
            if (rise < @as(c_int, state.fB0)) {
                code = 0xb;
            } else if ((flags & 8) != 0) {
                walkToTile(state, cmd);
                return;
            } else if ((flags & 0x30) != 0) {
                code = 0x12;
            } else if ((flags & 0xc0) != 0) {
                code = 0xe;
            } else {
                code = 0xb;
            }
            cmd.opcode = code;
            cmd.arg0.word = tile;
            const tile_x: c_int = @intCast(tile & 0xff); // a byte
            const tile_z: c_int = @intCast((tile >> 16) & 0xff);
            const x = tile_x *% 128 +% 64;
            const z = tile_z *% 128 +% 64;
            state.destinationZ = psx.conv(u16, z);
            state.destinationXY = (@as(c_uint, @bitCast(c.vs_field_groundHeightAtWorldPosition(x, z))) << 16) | @as(c_uint, @bitCast(x));
            var speed: c_uint = undefined;
            var kind: c_int = undefined;
            if (gaitSpeed(state, true, &speed, &kind) < 0) {
                cmd.opcode = 2;
                return;
            }
            cmd.arg1.word = speed;
            if (actor.id != 0 and (tile & 0xff00) == 0) c.vs_battle_aiReserveAiDestinationTile(tile_x, tile_z);
        },
        15 => {
            const candidate = state.candidate.?;
            const row: u32 = @intCast(psx.getBits(candidate, "row"));
            const column: u32 = @intCast(psx.getBits(candidate, "column"));
            const target_id: u32 = @intCast(psx.getBits(candidate, "targetId"));
            cmd.arg0.word = (column << 16) | row;
            const slots: [*]const ai.actionSlotConfig = @ptrCast(&state.configs.actionSlotConfig);
            const mode = psx.getBits(psx.at(slots, row * 4 + column), "mode");
            if (mode != 1 and mode != 2) {
                const model = actor_words.body(v.g.vs_actors_actorRecords()[target_id].?);
                const position_xy = actor_words.positionWord(model);
                const heading: u32 = @intCast(psx.getBits(candidate, "heading"));
                cmd.arg1.word = position_xy -% (heading << 16);
                cmd.arg2.halves[0] = @bitCast(model.position.vz);
            } else {
                const part: u32 = @intCast(psx.getBits(candidate, "part"));
                cmd.arg1.word = (part << 16) | target_id;
            }
            cmd.opcode = 0x18;
        },
        16 => {
            cmd.opcode = 6;
            cmd.arg0.word = @as(u16, @bitCast(state.heading)) | (@as(c_uint, state.timer13A) << 16);
        },
        17 => cmd.opcode = 8,
        else => c.pc_unimplemented("actor command beyond jtbl_800F16F8"),
    }
}
