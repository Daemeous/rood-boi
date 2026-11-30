//! Stores one effect file load's asset id, size, frame buffer slot and CLUT flag in the load table (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const psx = @import("common").psx;
const v = @import("views_6F014");

/// orig: vs_battle_configureEffectFbLoad (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Records load context `index`: its file (asset id), size, frame buffer slot and whether it is a CLUT.
pub fn configureEffectFbLoad(asset: c_int, size: c_int, slot: c_int, isClut: c_int, index: c_int) callconv(.c) void {
    const table = v.g.vs_effects_textureLoads();
    // index is not checked against the array bounds, as in the original.
    const ctx = psx.at(&table.loadContexts, index);
    ctx.asset = psx.conv(u16, asset);
    ctx.size = psx.conv(u16, size);
    psx.at(&table.slots, index).* = psx.conv(u16, slot);
    psx.at(&table.isClut, index).* = psx.conv(u16, isClut);
}
