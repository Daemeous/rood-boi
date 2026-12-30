//! Resets the weapon-model flags for a battle actor's two weapon models (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const v = @import("views_30DB0");
const weapon_records = @import("weapon_records.zig");

/// orig: vs_actors_resetActorWeaponVisibilityBlend (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Sets the two weapon models of entry arg0's weapon slot to their flag-dependent values (0x40 or 0) and clears their byte 13.
pub fn vs_actors_resetActorWeaponVisibilityBlend(arg0: c_int) callconv(.c) void {
    // The C does not bound arg0 against the 17-entry table: psx.at does not check either.
    const temp = psx.at(v.g.vs_actors_actorRecords(), arg0).* orelse return;

    var i: c_int = 0;
    while (i < 2) : (i += 1) {
        const model = weapon_records.of(v.g.vs_battle_wepModels(), temp.instance.slot, i);
        if (model) |m| {
            if (m.attachmentBone != 0) {
                if (psx.getBits(m, "shown") != 0) {
                    m.scale = 0x40;
                    m.scaleTarget = 0x40;
                } else {
                    m.scale = 0;
                    m.scaleTarget = 0;
                }
                m.scaleSteps = 0;
            }
        }
    }
}
