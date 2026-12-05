//! Copies the 20-byte scene data block of the room's background colours (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_setRoomBackgroundColors (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Copies the scene block into vs_field_backgroundGradientColors: the five ring colours of the gradient sky the renderer draws
/// (the game wrote them into its background mesh's vertices too; the mesh is the renderer's now).
pub fn vs_field_setRoomBackgroundColors(arg0: [*c]c_int) callconv(.c) void {
    _ = c.vs_main_memcpy(@ptrCast(v.g.vs_field_backgroundGradientColors()), @ptrCast(arg0), @as(c_uint, @sizeOf([5]c_int)));
}
