//! Selects which data block set the 6F014 overlay uses (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_6F014");

/// orig: vs_effects_selectEffectResourceContext (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Points vs_effects_package at vs_effects_secondaryPackage when `which` is 0, else at vs_effects_actionPackage.
pub fn vs_effects_selectEffectResourceContext(which: c_int) callconv(.c) void {
    if (which == 0) {
        psx.put(v.g.vs_effects_package(), v.g.vs_effects_secondaryPackage());
    } else {
        psx.put(v.g.vs_effects_package(), v.g.vs_effects_actionPackage());
    }
}
