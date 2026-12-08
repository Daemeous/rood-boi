//! Menu item table lookup (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");

/// orig: vs_battle_getMenuItem (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Returns menu item slot `id` of the menu item table, with no bounds check.
pub fn getMenuItem(id: c_int) callconv(.c) ?*v.vs_battle_menuItem_t {
    const items: [*c]v.vs_battle_menuItem_t = @ptrCast(v.g.vs_battle_menuItems().*);
    return @ptrCast(items + @as(usize, @bitCast(@as(isize, id))));
}
