//! Reports whether the battle flag from vs_actors_actorStateFlags is set and vs_menu_pollSceneMessage returns 0 (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const c = @import("c_146C");

/// orig: vs_field_isChestAnimationReady (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Returns 1 when vs_actors_actorStateFlags(0) has bit 27 set and vs_menu_pollSceneMessage() returns 0, else 0.
pub fn vs_field_isChestAnimationReady() callconv(.c) c_int {
    var ret: c_int = 0;
    if ((c.vs_actors_actorStateFlags(0) & 0x08000000) != 0) {
        ret = @intFromBool(c.vs_menu_pollSceneMessage() == 0);
    }
    return ret;
}
