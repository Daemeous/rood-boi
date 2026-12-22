//! The action's phase 5: waiting for the cast to be ready (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const c = @import("c_146C");
const v = @import("views_146C");

/// orig: vs_battle_waitForActionEffectReady (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Enters the flash phase (vs_battle_advanceActionEffectPhase) once vs_menu_pollSceneMessage is clear, the target has flags 0x08000100, no object
/// data slot is busy and vs_effects_canStartTrack reports ready; each test only after the one before passed.
pub fn vs_battle_waitForActionEffectReady() callconv(.c) void {
    const state = v.g.vs_battle_actionState().*.?;
    const slot = &state.queue[state.queueIndex & 3];
    if (c.vs_menu_pollSceneMessage() == 0 and
        (c.vs_actors_actorStateFlags(@as(c_int, slot.primaryTarget.target.targetActor)) & 0x08000100) == 0x08000100 and
        c.vs_battle_getEmptyObjectDataSlot() == 0 and c.vs_effects_canStartTrack() != 0)
    {
        c.vs_battle_advanceActionEffectPhase();
    }
}
