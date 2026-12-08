//! Equips an armor piece on one body part of the character (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_equipArmor (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Applies `armor` to the character's limb `bodyPart`, then refreshes the battle state.
pub fn equipArmor(bodyPart: c_int, armor: ?*v.vs_main_inventoryArmor) callconv(.c) void {
    const character = v.g.vs_battle_characterState().*.?;
    // A missing stats block still contributes its field offset, as in the C address expression.
    const stats: *allowzero v.vs_battle_actor2 = @ptrCast(psx.get(character.stats));
    const limbArmor = &psx.at(&stats.limbs, bodyPart).armor;
    c.vs_battle_applyArmor(@ptrCast(limbArmor), if (armor) |a| psx.cptr(c.vs_main_inventoryArmor, a) else null);
    c.vs_battle_nop0(@ptrCast(psx.get(character.stats)));
    c.vs_items_removeEquipmentBoostOnEquip();
    c.vs_items_removeArmorEnchantmentOnEquip();
}
