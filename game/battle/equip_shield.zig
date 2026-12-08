//! Equips a shield on the character in `vs_battle_characterState` (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_equipShield (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Applies `shield` to the character's stats block, then runs the two follow-up calls.
pub fn equipShield(shield: ?*v.vs_main_inventoryShield) callconv(.c) void {
    const actor = v.g.vs_battle_characterState().*.?;
    const stats = psx.get(actor.stats);
    const equipment: *allowzero v.vs_battle_actor2 = @ptrCast(stats);
    const shieldSlot = &equipment.shield;

    c.vs_battle_applyShield(@ptrCast(shieldSlot), @ptrCast(shield));
    c.vs_battle_nop0(@ptrCast(stats));
    c.vs_items_removeEquipmentBoostOnEquip();
    c.vs_items_removeArmorEnchantmentOnEquip();
}
