//! Whether a tile can be entered (D2: 70D4C.s; oracle pc/src/battle_movement.c).
const ai = @import("views_71618");
const c = @import("c_battle_movement");
const nav_grid = @import("../nav_grid.zig");
const v = @import("views_battle_movement");
const psx = @import("common").psx;
const pad = @import("common").pad;

/// orig: nav_cell (pc/src/battle_movement.c)
/// The navigation cell of tile (x, z) in the grid cached at scratchpad 0x3C0.
fn navCell(x: c_int, z: c_int) *u16 {
    return nav_grid.cell(pad.nav.cells.?, x, z);
}

/// orig: vs_battle_aiDestinationOccupancy (pc/src/battle_movement.c)
/// Whether `tile` can be entered: 0 for the reserved tile (0x38, compared on
/// its low 24 bits against tile with byte 1 cleared), outside the grid, or
/// blocked cell flags (0x80B0 plus the actor's mask 0x32 in bits 8-15); -1
/// when another actor's bounds overlap the tile centre; else 1.
pub fn tileEnterable(state: *ai.vs_battle_aiState, tile: c_uint) callconv(.c) c_int {
    if (state.previous.stuckMovementPosition.raw << 8 == (tile & 0xffff00ff) << 8) return 0;
    const x: c_int = @intCast(tile & 0xff);
    const z: c_int = @intCast((tile >> 16) & 0xff);
    const height = c.vs_field_groundHeightAtTile(x, z);
    const point_x = x *% 128 +% 64;
    const point_z = z *% 128 +% 64;
    if (!(x < pad.move.width and z < pad.move.depth)) return 0;
    if (@as(c_int, navCell(x, z).*) & ((@as(c_int, state.f32) << 8) | 0x80b0) != 0) return 0;
    const self_size: c_int = state.collisionRadius;
    var node: ?*ai.vs_battle_actor = if (v.g.vs_battle_actors()[0]) |first| @ptrCast(@alignCast(first)) else null;
    while (node) |n| : (node = @ptrCast(n.next)) {
        const id = n.id;
        if (id == state.id) continue;
        const model: *v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), id).*.?;
        // An actor without an AI state has a null slot: the PC C then reads
        // zeroes (the original read PS1 address 0).
        const other: *align(4) ai.vs_battle_aiState = if (pad.aiState(id)) |w| @ptrCast(@alignCast(w)) else @alignCast(@ptrCast(psx.absent(ai.vs_battle_aiState, @src())));
        var position: c_uint = undefined;
        var depth: c_uint = undefined;
        if (id != 0 and (psx.getBits(&model.instance, "movementMode") != 0 or psx.getBits(&model.instance, "locomotionState") != 0)) {
            position = other.destinationXY;
            depth = other.destinationZ;
        } else {
            const at = &model.instance.position;
            position = @bitCast([2]i16{ at.vx, at.vy });
            depth = @as(u16, @bitCast(at.vz));
        }
        var dx: c_int = @as(c_int, @intCast(position & 0xffff)) -% point_x;
        var dy: c_int = (@as(c_int, @bitCast(position)) >> 16) -% height;
        var dz: c_int = @as(c_int, @intCast(depth)) -% point_z;
        const reach: c_int = @as(c_int, other.collisionRadius) +% self_size;
        if (dx < 0) dx = -%dx;
        if (dy < 0) dy = -%dy;
        if (dz < 0) dz = -%dz;
        if (!(reach < dx) and !(0x80 < dy) and !(reach < dz)) return -1;
    }
    return 1;
}
