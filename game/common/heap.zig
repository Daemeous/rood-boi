//! Heap blocks with a kind (pc/src/game_heap.h): what a block holds, in its header. The kind of a block holding a type
//! is that type's own entry in pc/src/game_heap_kinds.h, found by the type's name, so a type with no entry fails the
//! build and a site cannot name another kind than what it allocates. `c` is the unit's C module (its VS_HEAP_KIND_*).
const std = @import("std");

extern fn vs_main_allocHeapKind(size: c_uint, kind: c_uint) callconv(.c) ?*anyopaque;
extern fn vs_main_allocHeapKindR(size: c_uint, kind: c_uint) callconv(.c) ?*anyopaque;

fn typeName(comptime T: type) []const u8 {
    const full = @typeName(T);
    const dot = comptime std.mem.lastIndexOfScalar(u8, full, '.');
    return if (dot) |at| full[at + 1 ..] else full;
}

fn kindNamed(comptime c: type, comptime name: []const u8) c_uint {
    if (!@hasDecl(c, "VS_HEAP_KIND_" ++ name))
        @compileError("heap kind " ++ name ++ ": no entry in pc/src/game_heap_kinds.h");
    return @intCast(@field(c, "VS_HEAP_KIND_" ++ name));
}

/// A block holding one T, from the heap's start (or its end: newR).
pub fn new(comptime c: type, comptime T: type) ?*T {
    return @ptrCast(@alignCast(vs_main_allocHeapKind(@sizeOf(T), kindNamed(c, typeName(T)))));
}
pub fn newR(comptime c: type, comptime T: type) ?*T {
    return @ptrCast(@alignCast(vs_main_allocHeapKindR(@sizeOf(T), kindNamed(c, typeName(T)))));
}

/// A block holding n T.
pub fn array(comptime c: type, comptime T: type, n: c_uint) ?[*]T {
    return @ptrCast(@alignCast(vs_main_allocHeapKind(n *% @as(c_uint, @sizeOf(T)), kindNamed(c, typeName(T)))));
}
pub fn arrayR(comptime c: type, comptime T: type, n: c_uint) ?[*]T {
    return @ptrCast(@alignCast(vs_main_allocHeapKindR(n *% @as(c_uint, @sizeOf(T)), kindNamed(c, typeName(T)))));
}

/// A T whose block is longer than the type (a record with its trailing room).
pub fn sized(comptime c: type, comptime T: type, size: c_uint) ?*T {
    return @ptrCast(@alignCast(vs_main_allocHeapKind(size, kindNamed(c, typeName(T)))));
}
pub fn sizedR(comptime c: type, comptime T: type, size: c_uint) ?*T {
    return @ptrCast(@alignCast(vs_main_allocHeapKindR(size, kindNamed(c, typeName(T)))));
}

/// Bytes of a named kind with no type of their own (a file, a text buffer).
pub fn bytes(comptime c: type, comptime kind: []const u8, size: c_uint) ?*anyopaque {
    return vs_main_allocHeapKind(size, kindNamed(c, kind));
}
pub fn bytesR(comptime c: type, comptime kind: []const u8, size: c_uint) ?*anyopaque {
    return vs_main_allocHeapKindR(size, kindNamed(c, kind));
}
