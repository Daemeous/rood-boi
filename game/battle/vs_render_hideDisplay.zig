//! Display-mask stub from the battle overlay (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const c = @import("c_146C");

/// orig: vs_render_hideDisplay (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Turns the display off by clearing the display mask.
/// orig: vs_event_hideFieldDisplay (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// vs_event_hideFieldDisplay is the same code: the original's wrapper of it (the same body once inlined).
pub fn vs_render_hideDisplay() callconv(.c) void {
    c.vs_main_setDisplayOn(0);
}
