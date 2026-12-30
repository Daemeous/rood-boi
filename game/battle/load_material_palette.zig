//! Loads a weapon model's material palette into its CLUT slot (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const weapon_records = @import("weapon_records.zig");
const c = @import("c_30DB0");

/// orig: _loadMaterialPalette (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Sets a weapon model's material and copies its palette into the model's CLUT slot.
pub fn loadMaterialPalette(index: c_int, material: c_int) callconv(.c) void {
    const model = weapon_records.at(v.g.vs_battle_wepModels(), index).?;

    var offset: c_int = 32;
    psx.setBits(model, "material", psx.conv(u4, material));
    const palette: c_int = @as(c_int, psx.at(v.g._weaponMaterialPaletteMap(), material).*);

    const double = psx.getBits(model, "isDoubleClut") != 0;
    if (!double) {
        offset = 16;
    }
    const count: c_int = if (double) 64 else 32;

    c.vs_main_memcpy(
        psx.at(&model.workingPalette, offset),
        psx.at(&model.palettes, palette),
        psx.conv(c_uint, count *% 2),
    );
    c.vs_main_memcpy(&model.uploadPalette, &model.workingPalette, @as(c_uint, @sizeOf(@TypeOf(model.uploadPalette))));
    // the CLUT slot's row and column: native_model's (the weapon's palette place)
    var slot: c_int = undefined;
    var colorOffset: c_int = undefined;
    c.pc_nm_weapon_palette_clut(model.clutSlotOffset, &slot, &colorOffset);
    c.vs_main_loadClut(
        &model.uploadPalette,
        psx.conv(c_uint, slot),
        psx.conv(c_uint, colorOffset),
        psx.conv(c_uint, offset +% count),
    );
}
