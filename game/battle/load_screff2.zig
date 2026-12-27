//! Marks the SCREFF2 screen effect loading, or ends its load (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: _loadScreff2 (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Nonzero: marks SCREFF2 loading; zero: ends the load (clears the mark and waits). SCREFF2's code is linked natively, so no file
/// is read: the end comes where the original found its read done, the next screen-effect draw (a read finished when queued).
pub fn loadScreff2(load: c_int) callconv(.c) void {
    const p = v.g.vs_effects_screenEffectOverlay().*.?;
    if (load != 0) {
        p.loading = 1;
        return;
    }
    p.loading = 0;
    c.vs_main_wait();
}
