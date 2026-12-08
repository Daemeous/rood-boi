//! Forwards a CLUT transition to the VRAM loader (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const c = @import("c_146C");

/// orig: vs_render_startSharedPaletteTransition (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Loads a CLUT transition, with its second argument offset by 4.
pub fn vs_render_startSharedPaletteTransition(arg0: c_int, arg1: c_int, arg2: [*c]c_ushort, arg3: c_int) callconv(.c) void {
    c.vs_main_loadClutTransition(arg0, arg1 +% 4, arg2, arg3);
}
