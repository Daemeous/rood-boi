//! The battle functions that do nothing: one body, routed under each of their names (game/ownership.toml).

/// orig: vs_battle_noOpForClearCommandFlag (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Does nothing.
/// orig: _nop1 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: vs_battle_noOpForSetCommandFlag (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: vs_effectNop (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: vs_actors_pollSharedSequenceBank (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: vs_field_emptyRoomUnloadHook (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: vs_actors_animationEvent40Nop (pc/src/game/BATTLE/BATTLE.PRG/44F14.c)
/// orig: vs_actors_animationEvent41Nop (pc/src/game/BATTLE/BATTLE.PRG/44F14.c)
/// orig: vs_field_finishRoomEffectSetup (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// orig: vs_field_afterAshleyPlacedHook (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// orig: vs_actors_afterActorPlacedHook (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// orig: vs_zoneUnloadNop (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// orig: vs_battle_aiInitializeActorAiExtensionHook (pc/src/battle_helpers.c)
/// _nop1 is the same code (Does nothing).
/// vs_battle_noOpForSetCommandFlag is the same code (Does nothing).
/// vs_effectNop is the same code (Does nothing: the original body is empty).
/// vs_actors_pollSharedSequenceBank is the same code (Calls vs_actors_sharedSequenceBankId and discards its result).
/// vs_field_emptyRoomUnloadHook is the same code (Does nothing: the original body is empty).
/// vs_actors_animationEvent40Nop is the same code (Does nothing).
/// vs_actors_animationEvent41Nop is the same code (Does nothing: the original body is empty).
/// vs_field_finishRoomEffectSetup is the same code (Does nothing).
/// vs_field_afterAshleyPlacedHook is the same code (Does nothing).
/// vs_actors_afterActorPlacedHook is the same code (Does nothing).
/// vs_zoneUnloadNop is the same code (Does nothing).
/// vs_battle_aiInitializeActorAiExtensionHook is the same code (Does nothing; its PS1 delay slot only wrote a caller-saved register).
pub fn doNothing() callconv(.c) void {}
