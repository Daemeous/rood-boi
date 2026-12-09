//! Forwards two arguments to vs_fadeOutTrails (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const c = @import("c_146C");

/// orig: func_8006C4A4 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Forwards its two arguments unchanged to vs_fadeOutTrails.
pub fn func_8006C4A4(arg0: c_int, arg1: c_int) callconv(.c) void {
    c.vs_fadeOutTrails(arg0, arg1);
}
