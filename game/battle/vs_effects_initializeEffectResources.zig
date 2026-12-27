//! Resets the battle file pointers and curve data, then runs the two setup calls
//! (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const psx = @import("common").psx;
const v = @import("views_6F014");
const c = @import("c_6F014");

/// orig: vs_effects_initializeEffectResources (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Clears the battle file pointers and counters, points the curve data and vs_effects_actionPackage's pointer field at their tables, then runs the two setup calls.
pub fn vs_effects_initializeEffectResources() callconv(.c) void {
    v.g.vs_effects_resourceReadSlot().* = 0;
    v.g.vs_effects_moduleLoadPending().* = 0;
    v.g.vs_battle_pfileBuf().* = null;
    v.g.vs_effects_textureLoadBuffer().* = null;
    v.g.vs_effects_loadedTextureSlots().* = 0;
    v.g.vs_effects_purgeOverlayLoaded().* = 0;
    psx.put(&v.g.vs_effects_secondaryPackage().curveBlock, @as(?*v.pFileCurveBlock, null));
    psx.put(&v.g.vs_effects_secondaryPackage().targetData.request, v.g.vs_effects_secondaryRequest());
    // ROOD_PC branch: vs_effects_actionRequestPointer is vs_effects_actionPackage.targetData.request, stored as a guest pointer in the struct.
    psx.put(&v.g.vs_effects_actionPackage().targetData.request, v.g.vs_effects_actionRequest());
    c.vs_effects_selectEffectResourceContext(0);
    c.vs_effects_bindEffectPackageBlocks(@ptrCast(@alignCast(v.g.vs_effects_emptyPackage())));
}
