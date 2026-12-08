//! Battle's one-time setup of vs_effects_screenEffectOverlay and its screen effect (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_screenDistortionAcquireScreenOverlay (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Points vs_effects_screenEffectOverlay at vs_effects_screenOverlayState when it is still NULL, then runs vs_content_acquireOverlayWorkspace(6) and _loadScreff2(1).
pub fn vs_effects_screenDistortionAcquireScreenOverlay() callconv(.c) void {
    if (psx.get(v.g.vs_effects_screenEffectOverlay().*) == null) {
        const table: *v.D_800EB9B4_t = @ptrCast(@alignCast(v.g.vs_effects_screenOverlayState()));
        psx.put(v.g.vs_effects_screenEffectOverlay(), table);
        _ = c.vs_content_acquireOverlayWorkspace(6);
        _ = c._loadScreff2(1);
    }
}
