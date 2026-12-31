//! The floor trigger marker at a tile, in its fade's shade (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");

// The record is the decomp's labels' bytes in one object (vs_battle_mapCompletionFlags[16..]): its members lie where the labels of the matrix (+0x24), the vertex block
// (+0x4c) and the texture source (+0x74) did.
comptime {
    if (@sizeOf(v.vs_field_triggerMarkerBlock_t) != 0x7c or @offsetOf(v.vs_field_triggerMarkerBlock_t, "matrix") != 0x24 or
        @offsetOf(v.vs_field_triggerMarkerBlock_t, "vertex") != 0x4c or @offsetOf(v.vs_field_triggerMarkerBlock_t, "textureSource") != 0x74)
        @compileError("the trigger marker record's layout is not the decomp's");
}

extern fn pc_room_trigger_marker(record: [*]u8, mode: c_uint, x: c_int, y: c_int, z: c_int, fill: c_uint) void;

/// orig: vs_field_drawRoomTriggerMarker (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Draws the marker's quad (the record at the tail of vs_battle_mapCompletionFlags) half a tile in from (arg0, arg2, arg1), every
/// vertex in the shade arg3's low byte (draw_room_groups.zig pc_room_trigger_marker). The game wrote the place and shade into the
/// record's quad and drew it as a room block; the record is not written now.
pub fn vs_field_drawRoomTriggerMarker(arg0: c_int, arg1: c_int, arg2: c_short, arg3: c_uint) callconv(.c) void {
    const record: [*]u8 = @ptrCast(&v.g.vs_battle_mapCompletionFlags()[16]);
    // The game's record held the place in 16-bit words and the shade in bytes.
    const x: c_int = @as(i16, @truncate(arg0 +% 0x80));
    const z: c_int = @as(i16, @truncate(arg1 +% 0x80));
    pc_room_trigger_marker(record, @bitCast(v.g.vs_field_roomGeometryDrawMode().*), x, arg2, z, arg3 & 0xff);
}
