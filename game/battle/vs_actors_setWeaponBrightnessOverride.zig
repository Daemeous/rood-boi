//! Stores two per-model fields for the weapon model in slot arg0 (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const weapon_records = @import("weapon_records.zig");

/// orig: vs_actors_setWeaponBrightnessOverride (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Sets brightness and the brightnessOverride bit of the weapon model in slot arg0 (indexed as arg0 * 2), if present.
pub fn vs_actors_setWeaponBrightnessOverride(arg0: c_int, arg1: c_int, arg2: c_int) callconv(.c) void {
    const model = weapon_records.of(v.g.vs_battle_wepModels(), arg0, 0);

    if (model) |m| {
        m.brightness = psx.conv(u8, arg2);
        psx.setBits(m, "brightnessOverride", psx.conv(u1, arg1));
    }
}
