//! Screen-effect follow-up: runs the pending screff2 steps (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");
const c = @import("c_5BF94");

const ScreenEffectState = extern struct {
    loadPending: u8,
    tilesInitialized: u8,
    tileEffectMode: u16,
    radialWarpScale: u16,
    radialWarpGrowth: i16,
    vignetteEnabled: i32,

    comptime {
        const Shared = v.D_800EB9B4_t;
        if (@offsetOf(@This(), "radialWarpScale") != @offsetOf(Shared, "lensZoom") or
            @offsetOf(@This(), "vignetteEnabled") != @offsetOf(Shared, "vignetteEnabled"))
            @compileError("screen-effect state prefix must match the shared overlay");
    }
};

/// orig: vs_effects_screenDistortionDrawScreenOverlay (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Runs the pending screen-effect steps of the screff2 state: the load, the warp, the tiles and the border.
pub fn vs_effects_screenDistortionDrawScreenOverlay() callconv(.c) void {
    if (v.g.vs_effects_screenEffectOverlay().*) |state| {
        const screen: *const ScreenEffectState = @ptrCast(state);
        if (screen.loadPending != 0) {
            _ = c._loadScreff2(0);
            return;
        }
        if (screen.radialWarpScale != 0x1000 or screen.radialWarpGrowth != 0) {
            c.pc_screff2_warp();
        }
        if (screen.tileEffectMode != 0) {
            c.pc_screff2_tiles();
        }
        if (screen.vignetteEnabled != 0) {
            c.pc_screff2_border();
        }
    }
}
