//! Display mask setter in the battle overlay's 146C.c unit.
const c = @import("c_146C");

/// orig: vs_render_showDisplay (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Turns the display on by setting the display mask to 1.
/// orig: vs_event_showFieldDisplay (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// vs_event_showFieldDisplay is the same code: the original's wrapper of it (the same body once inlined).
pub fn vs_render_showDisplay() callconv(.c) void {
    c.vs_main_setDisplayOn(1);
}
