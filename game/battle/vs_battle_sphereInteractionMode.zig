//! Battle record state query: 0 when the record is absent or closed, 1 when input is idle or held, else 2 (pc/src/game/BATTLE/BATTLE.PRG/5BE50.c).
const v = @import("views_5BE50");

/// orig: vs_battle_sphereInteractionMode (pc/src/game/BATTLE/BATTLE.PRG/5BE50.c)
/// Reports whether the battle record is open and whether its input is idle or held.
pub fn vs_battle_sphereInteractionMode() callconv(.c) c_int {
    const rec = v.g.vs_battle_targetSphere().* orelse return 0;
    if (rec.wireShape != 0) return 0;
    if (rec.cursorOffset.vec.pad == 0 or (v.g.vs_main_buttonsState().* & btn.square) != 0) return 1;
    return 2;
}

const btn = @import("common").buttons;
