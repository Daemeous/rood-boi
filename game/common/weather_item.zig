//! The room's weather particles as the renderer's: the game says where each sparkle is, the renderer makes the tiles (pc/src/weather_native.inc).
const psx = @import("psx.zig");

const Sparkle = *const fn (c_int, c_int, c_int, c_int, c_int, c_int) callconv(.c) void;
const Finish = *const fn (?*anyopaque, c_int) callconv(.c) c_int;

/// One sparkle: its screen place, its depth, its place a frame before and whether its slot is odd.
pub fn sparkle(x: c_int, y: c_int, z: c_int, prev_x: c_int, prev_y: c_int, odd: bool) void {
    psx.weak(Sparkle, "vs_battle_weatherSparkle").?(x, y, z, prev_x, prev_y, @intFromBool(odd));
}

const View = *const fn (?*const anyopaque) callconv(.c) void;
const Drop = *const fn (?*anyopaque, c_int, c_int, c_int, c_int, c_int, c_int, c_int) callconv(.c) c_int;
const Splash = *const fn (?*anyopaque, c_int, c_int, c_int, c_int, c_int) callconv(.c) c_int;

/// The camera view (a vs_gte_view, the game's projection included) the frame's rain is projected through.
pub fn view(v: ?*const anyopaque) void {
    psx.weak(View, "vs_battle_weatherView").?(v);
}

/// A falling drop at `ot`: its world place and the place a wind step back; `hidden` leaves it out of the hardware picture.
pub fn drop(ot: ?*anyopaque, pos: [3]c_int, back: [3]c_int, hidden: bool) void {
    _ = psx.weak(Drop, "vs_battle_weatherDropItem").?(ot, pos[0], pos[1], pos[2], back[0], back[1], back[2], @intFromBool(hidden));
}

/// A landed drop's splash at `ot`: its world place and the frame of the strip.
pub fn splash(ot: ?*anyopaque, pos: [3]c_int, frame: c_int, hidden: bool) void {
    _ = psx.weak(Splash, "vs_battle_weatherSplashItem").?(ot, pos[0], pos[1], pos[2], frame, @intFromBool(hidden));
}

/// The sparkles staged so far, as one item at `ot`, with the room's fade.
pub fn sparklesEnd(ot: ?*anyopaque, fade: c_int) void {
    _ = psx.weak(Finish, "vs_battle_weatherSparklesItem").?(ot, fade);
}
