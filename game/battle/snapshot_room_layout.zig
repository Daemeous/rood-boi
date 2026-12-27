const v = @import("views_146C");

fn isPointer(comptime T: type) bool {
    return switch (@typeInfo(T)) {
        .pointer => true,
        .optional => |optional| @typeInfo(optional.child) == .pointer,
        else => false,
    };
}

fn linkOffsets(comptime T: type, comptime count: usize) [count]usize {
    var offsets: [count]usize = undefined;
    var i: usize = 0;
    for (@typeInfo(T).@"struct".field_names) |name| {
        if (isPointer(@FieldType(T, name))) {
            offsets[i] = @offsetOf(T, name);
            i += 1;
        }
    }
    if (i != count) @compileError("room snapshot pointer count changed");
    return offsets;
}

/// Room sections are views into the parsed room payload. Zone fields name
/// their temporary payload buffers (their disc reads are handles, not pointers).
pub export const pc_snapshot_room_layout: extern struct {
    room_bytes: usize,
    zone_bytes: usize,
    room_links: [24]usize,
    zone_links: [7]usize,
} = .{
    .room_bytes = @sizeOf(v._mpdRoomSection),
    .zone_bytes = @sizeOf(v._zoneContext_t),
    .room_links = linkOffsets(v._mpdRoomSection, 24),
    .zone_links = linkOffsets(v._zoneContext_t, 7),
};
