//! A talk bubble's face cells as the renderer's: the game says where each cell is, the renderer makes the textured faces and the shadows (pc/src/bubble_native.inc).
const psx = @import("psx.zig");

const Cell = *const fn (c_int, [*]const c_int) callconv(.c) void;
const Edge = *const fn (c_int, c_int) callconv(.c) void;
const Items = *const fn (?*anyopaque, ?*anyopaque, c_int) callconv(.c) void;

/// One face cell: a triangle (3) or quad (4), its corners' points as x low, y high words.
pub fn cell(verts: c_int, xy: *const [4]c_int) void {
    psx.weak(Cell, "vs_battle_bubbleCell").?(verts, xy);
}

/// One outline edge between two points (x low, y high words), the frame's line round the bubble.
pub fn edge(from: c_int, to: c_int) void {
    psx.weak(Edge, "vs_battle_bubbleEdge").?(from, to);
}

/// The cells staged so far, as the box's two items: the outline's edges and the faces at the table entry `face` (`rgb` their brightness) and their shadows at `shadow`.
pub fn items(face: ?*anyopaque, shadow: ?*anyopaque, rgb: c_int) void {
    psx.weak(Items, "vs_battle_bubbleItems").?(face, shadow, rgb);
}
