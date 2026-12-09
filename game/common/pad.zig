//! Typed workspaces shared by the actor update and movement routines.
const psx = @import("psx.zig");

/// The navigation pointers the battle AI reads (pc/src/game/include/scratch.h vs_nav_t): real pointers, filled each actor
/// update by pc_actor_scratch; they were 4-byte guest words in the pad (0x37C, 0x3BC, 0x3C0, 0x3C4, 0x3F4).
pub const Nav = extern struct {
    aiStates: [17]?*anyopaque, // vs_battle_aiState*, by actor id
    floors: ?[*][32]u16, // the floor grid (vs_battle_roomNavigationFloorHeights)
    cells: ?[*][32]u16, // the navigation cells (vs_battle_aiTileFlagMap)
    bitmap: ?[*]u8, // the occupancy bitmap (vs_battle_roomNavigationOccupancy)
    exits: ?[*]u8, // the room's exit table (vs_battle_roomExitLinks); non-null when the bitmap is active
};
/// The AI state of actor `id`, unchecked as the pad's table was (a slot past the 17 reads on).
pub inline fn aiState(id: anytype) ?*anyopaque {
    const index: isize = @intCast(id);
    return psx.at(&nav.aiStates, index).*;
}
pub const nav: *Nav = if (psx.library or psx.host)
    @extern(*Nav, .{ .name = "vs_nav" })
else
    @extern(*Nav, .{ .name = "vs_nav", .visibility = .hidden });

/// The actor transform block (scratch.h vs_xform): the registers the actor transform functions hand one another, a T over its
/// start (the views are in the lifetime table, pc/docs/memory_layouts/s3b-pad-overlays.tsv).
pub inline fn xform(comptime T: type) *T {
    comptime if (@sizeOf(T) > 0xA4) @compileError("pad.xform: the view is larger than the block");
    return @ptrCast(@alignCast(xform_block));
}
const xform_block: *align(16) [0xA4]u8 = if (psx.library or psx.host)
    @extern(*align(16) [0xA4]u8, .{ .name = "vs_xform" })
else
    @extern(*align(16) [0xA4]u8, .{ .name = "vs_xform", .visibility = .hidden });
/// The actor collision workspace (scratch.h vs_collision), a T over its start.
pub inline fn collision(comptime T: type) *T {
    comptime if (@sizeOf(T) > 0x4C) @compileError("pad.collision: the view is larger than the block");
    return @ptrCast(@alignCast(collision_block));
}
const collision_block: *align(16) [0x4C]u8 = if (psx.library or psx.host)
    @extern(*align(16) [0x4C]u8, .{ .name = "vs_collision" })
else
    @extern(*align(16) [0x4C]u8, .{ .name = "vs_collision", .visibility = .hidden });

/// The AI movement frame (pc/src/game/include/scratch.h vs_move_t): the movement code's own struct, filled each actor update by
/// pc_actor_scratch (the pad's bytes 0x3C8..0x3FF held it, shared with the collision and animation overlays).
pub const Move = extern struct {
    command: c_int, // the action vs_battle_aiIssueActorCommand is carrying out
    gap3CC: [4]u8,
    cache: extern union {
        word: u32, // the three caches below, cleared together
        bits: extern struct {
            flyTested: u8, // per direction: whether it is known to be passable (vs_battle_aiCanFlyInDirection)
            flyPassable: u8, // and what it is
            blockTested: u8, // per direction: its blocking actor is known
            gap3D3: u8,
        },
    },
    blocker: [8]u8, // that actor's id + 1, by direction
    width: u8, // the room's navigation grid size
    depth: u8,
    gap3DE: [2]u8,
    lookup: [12]i8, // the 3x3 neighbourhood's step directions
    directions: [8]u8, // a direction's packed step (D_800F16EC_t)
    gap3F4: [4]u8,
    randomState: u32, // the movement random step's seed (its low half) ...
    randomIncrement: u32, // ... and increment
    comptime {
        if (@sizeOf(Move) != 0x38 or @offsetOf(Move, "blocker") != 0xC or @offsetOf(Move, "width") != 0x14 or @offsetOf(Move, "directions") != 0x24 or @offsetOf(Move, "randomState") != 0x30)
            @compileError("Move does not match vs_move_t");
    }
};
pub const move: *Move = if (psx.library or psx.host)
    @extern(*Move, .{ .name = "vs_move" })
else
    @extern(*Move, .{ .name = "vs_move", .visibility = .hidden });
/// The packed direction steps as the caller's view of them (D_800F16EC_t, one byte each).
pub inline fn directions(comptime T: type) [*]align(1) T {
    comptime if (@sizeOf(T) != 1) @compileError("pad.directions: a direction is one byte");
    return @ptrCast(&move.directions);
}
/// A byte of the movement frame's tables by index, unchecked as the pad's bytes were (the index is a direction, 0..7, or a
/// neighbour cell, 0..11): the actor's blocking-actor cache, packed direction steps and neighbourhood lookup.
pub inline fn blockerAt(index: anytype) *u8 {
    const blocker: [*]u8 = &move.blocker;
    return &blocker[@intCast(index)];
}
pub inline fn directionAt(index: anytype) *u8 {
    const direction: [*]u8 = &move.directions;
    return &direction[@intCast(index)];
}
pub inline fn lookupAt(index: anytype) *u8 {
    const lookup: [*]i8 = &move.lookup;
    return @ptrCast(&lookup[@intCast(index)]);
}
