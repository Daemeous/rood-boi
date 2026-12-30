#include "common.h"
#include "../../SLUS_010.40/main.h"
#include "../BATTLE.PRG/4A0A8.h"
#include "../BATTLE.PRG/573B8.h"

static int (*const vs_event_skipOpcodeHandlers[])(u_char*, short) = { vs_battle_invalidOpcode,
    vs_battle_invalidOpcode, vs_battle_invalidOpcode, vs_battle_invalidOpcode,
    vs_battle_invalidOpcode, vs_battle_invalidOpcode, vs_battle_invalidOpcode,
    vs_battle_invalidOpcode, vs_battle_invalidOpcode, vs_battle_invalidOpcode,
    vs_event_scriptWaitForEventFile, vs_battle_invalidOpcode, vs_battle_script_0C_waitGimLoad, vs_event_scriptBeginSkippableCutscene, vs_event_scriptEndCutsceneAndJump,
    vs_event_scriptEndCutscene, vs_battle_script_43_44_nop, vs_battle_script_43_44_nop, vs_battle_script_dismissTextBox,
    vs_battle_script_43_44_nop, vs_event_scriptYieldFrame, vs_event_scriptYieldFrame, vs_battle_script_loadGim, vs_event_scriptSetGimLayerTransform,
    vs_event_scriptStartGimLayerTween, vs_event_scriptReleaseGimImageSet, vs_event_scriptYieldFrame, vs_battle_script_setStringContextInt,
    vs_battle_invalidOpcode, vs_event_scriptSetDialogTransitionDuration, vs_battle_script_1E_actorDeath, vs_event_scriptStoreActorTile, vs_event_scriptSpawnActor,
    vs_event_scriptNavigateActorToTile, vs_battle_script_43_44_nop, vs_event_scriptSetActorGroupFlags, vs_event_scriptSetActorSoundMix, vs_event_scriptWalkActorToTile,
    vs_event_scriptWalkActorToWorldPos, vs_event_scriptSlideActorToTile, vs_event_scriptSlideActorToWorldPos, vs_event_scriptSetActorAttachment, vs_event_scriptNavigateActorToWorldPos,
    vs_event_scriptTurnActorToFacing, vs_event_scriptFaceOtherActor, vs_event_scriptFaceTile, vs_event_scriptScaleActor, vs_event_scriptRemoveActorGroup,
    vs_event_scriptYieldFrame, vs_event_scriptSetActorTint, vs_battle_script_43_44_nop, vs_event_scriptRotateActorAxes, vs_event_scriptTrackHeadByAngles,
    vs_battle_script_43_44_nop, vs_battle_script_43_44_nop, vs_event_scriptSetActorIdleAnimation, vs_event_scriptTrackHeadTowardActor, vs_event_scriptTrackHeadTowardPoint,
    vs_event_scriptLoadObjectModel, vs_event_scriptWaitForObjectLoad, vs_event_scriptReleaseObjectModel, vs_event_scriptSelectObjectTextureBank, vs_battle_script_3E_setActorEdgeHighlight,
    vs_event_scriptSetActorWeaponDrawn, vs_battle_script_jumpFwdIfFlag, vs_battle_script_jumpFwdIfFlags,
    vs_battle_script_jumpFwd, vs_battle_script_43_44_nop, vs_battle_script_43_44_nop, vs_battle_script_jumpFwd2,
    vs_battle_script_setFlagImmContext, vs_battle_script_jumpFwdIfFlagContext,
    vs_battle_script_43_44_nop, vs_event_scriptSetLoopCounter, vs_battle_script_jumpBackIf, vs_battle_script_jumpFwd4,
    vs_battle_script_jumpFwd3, vs_battle_invalidOpcode, vs_battle_invalidOpcode,
    vs_battle_invalidOpcode, vs_battle_script_setFlagImm, vs_battle_script_setFlag,
    vs_battle_script_setFlagIfItemInInventory, vs_battle_script_53_forgetZoneEnemies, vs_battle_script_43_44_nop,
    vs_event_scriptSetNpcUpdatesEnabled, vs_battle_script_setFlagIfButton, vs_event_scriptRestoreActorVitals, vs_battle_script_58_setUiVisible,
    vs_event_scriptRunScreenTransitionOrMenu, vs_event_scriptConfigureTimer, vs_event_scriptSetDialogSpeaker, vs_event_scriptSetActorEquipmentModels, vs_event_scriptSetActorYawOscillation,
    vs_event_scriptYieldFrame, vs_event_scriptConfigureEasingCurve, vs_event_scriptSetMovingPlatformVisibility, vs_event_scriptSetBackdropAndTextureDepth, vs_event_scriptSetRoomGeometryDrawMode,
    vs_event_scriptClearAshleyStatusEffects, vs_event_scriptShowRoomGeometryGroup, vs_event_scriptHideRoomGeometryGroup, vs_event_scriptSwapRoomGeometryGroupFlags, vs_battle_script_67_setTileBlocked,
    vs_event_scriptChangeRoomThroughDoor, vs_battle_script_43_44_nop, vs_battle_script_43_44_nop, vs_event_scriptSetTransitionWipeAngle, vs_event_scriptConfigureScreenTransition,
    vs_battle_script_43_44_nop, vs_event_scriptYieldFrame, vs_battle_script_6F_setUnk, vs_battle_script_70_transformColors, vs_event_scriptStartActorAppearanceTransition,
    vs_event_scriptSetAshleyBattleMode, vs_event_scriptSetTiledBackgroundEnabled, vs_event_scriptQueueTiledBackground, vs_event_scriptWaitForTiledBackground, vs_event_scriptReleaseTiledBackground,
    vs_event_scriptSetRoomWeatherTween, vs_event_scriptSetWeatherVariation, vs_event_scriptControlRoomEffect, vs_battle_script_7A_setParticleEffectSoundScripted, vs_event_scriptSetRoomBackgroundOffset,
    vs_event_scriptSetFirstPersonViewDisabled, vs_event_scriptAddRoomGeometryDepthBias, vs_event_scriptSetBackgroundParallaxScale, vs_battle_invalidOpcode, vs_battle_script_43_44_nop,
    vs_battle_script_43_44_nop, vs_battle_script_43_44_nop, vs_event_commandStopAllSfx, vs_event_commandStopSfx,
    vs_battle_script_loadSfxSlot, vs_battle_script_freeSfxSlot, vs_battle_script_freeSfx,
    vs_battle_script_setCurrentSfx, vs_battle_script_loadSoundFile,
    vs_battle_invalidOpcode, vs_battle_invalidOpcode, vs_battle_invalidOpcode,
    vs_battle_invalidOpcode, vs_battle_invalidOpcode, vs_battle_script_43_44_nop,
    vs_battle_script_loadMusicSlot, vs_battle_script_freeMusic, vs_battle_script_43_44_nop,
    vs_battle_script_43_44_nop, vs_battle_script_43_44_nop, vs_battle_script_43_44_nop, vs_battle_script_43_44_nop, vs_battle_script_43_44_nop,
    vs_battle_script_43_44_nop, vs_battle_script_clearMusicLoadSlot, vs_event_scriptYieldFrame, vs_battle_script_43_44_nop,
    vs_battle_script_43_44_nop, vs_battle_script_loadSoundFile2, vs_battle_script_processSoundQueue,
    vs_battle_script_43_44_nop, vs_event_commandPlayActorEffect, vs_event_scriptReleaseEffectTrigger, vs_event_commandWaitEffectState, vs_event_commandYieldEffectRelease,
    vs_event_commandWaitEffectContinuation, vs_event_commandWaitEffectRelease, vs_event_commandMarkEffectStageReady, vs_battle_invalidOpcode, vs_event_commandSetMusicJumpThreshold,
    vs_battle_script_43_44_nop, vs_event_commandSetActorTrail, vs_battle_invalidOpcode, vs_battle_invalidOpcode,
    vs_battle_invalidOpcode, vs_battle_invalidOpcode, vs_battle_invalidOpcode,
    vs_battle_invalidOpcode, vs_event_commandSetEnteredDoor, vs_event_commandStoreActorRangeBearing, vs_event_scriptSetSelectedActorsLogic,
    vs_battle_invalidOpcode, vs_event_commandConsumeMiscItem, vs_event_commandStoreActorDistance, vs_battle_script_specialOp,
    vs_event_commandWaitScreenEffectLoad, vs_event_scriptSetFramebufferEffect, vs_event_scriptSetFramebufferEffect, vs_battle_script_43_44_nop, vs_event_commandLoadScreenEffects,
    vs_battle_script_BD_nop, vs_event_commandFreeScreenEffects, vs_event_scriptSetFramebufferEffect, vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack,
    vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack, vs_battle_invalidOpcode,
    vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack,
    vs_battle_invalidOpcode, vs_battle_invalidOpcode, vs_battle_invalidOpcode,
    vs_battle_invalidOpcode, vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack,
    vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack, vs_battle_invalidOpcode, vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack,
    vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack, vs_event_scriptMoveCameraTrack, vs_battle_invalidOpcode,
    vs_battle_invalidOpcode, vs_event_scriptStopCameraMotion, vs_event_scriptSetCameraFollowing, vs_event_scriptYieldFrame, vs_event_scriptSetFramebufferEffectEnabled,
    vs_event_scriptSetCameraAngleTrack, vs_event_scriptSetCameraAngleTrack, vs_event_scriptSetFramebufferEffect, vs_event_scriptSetFramebufferEffect, vs_event_scriptSetFramebufferEffect,
    vs_event_scriptSetFramebufferEffect, vs_event_scriptSetCameraOriginActor, vs_event_scriptRestoreFieldCamera, vs_event_scriptSetCameraProjectionAndShake, vs_event_scriptSetCameraProjectionAndShake,
    vs_event_scriptSetCameraProjectionAndShake, vs_event_scriptSetFramebufferEffect, vs_event_scriptSetCameraProjectionAndShake, vs_event_scriptSetCameraProjectionAndShake, vs_event_scriptYieldFrame,
    vs_event_commandSetTickSpeed, vs_battle_script_playMenuSelectSfx, vs_event_commandSetScanlineOverlay, vs_event_commandWaitScriptContext,
    vs_event_commandStartScriptContext, vs_event_commandStopScriptContext, vs_event_commandLoadNextEvent, vs_battle_invalidOpcode,
    vs_battle_invalidOpcode, vs_battle_invalidOpcode, vs_battle_invalidOpcode,
    vs_battle_invalidOpcode, vs_battle_invalidOpcode, vs_event_commandFinishEvent, vs_event_commandFinishEvent };

#ifdef ROOD_PC
_Static_assert(sizeof(vs_event_skipOpcodeHandlers) / sizeof(*vs_event_skipOpcodeHandlers) == 256,
    "skip table covers all opcodes");

int (*const* pc_snapshot_skip_opcode_handlers(void))(u_char*, short)
{
    return vs_event_skipOpcodeHandlers;
}
#endif

void _initScriptFunctionTable(void)
{
    vs_event_isAmbientSoundSuspended = 0;
    vs_event_roomChangeState = 0;
    vs_event_scriptBuffer = VS_HEAP_BYTES(event_script, 0x1800);
    vs_event_vibrationPatternBuffer = VS_HEAP_BYTES(vibration_patterns, 0x80);
    vs_event_legacySkipHandlerCopy = VS_HEAP_BYTES(event_skip_handlers, PSX_SIZE(__typeof__(vs_event_skipOpcodeHandlers), 0x400));
    vs_main_memcpy(vs_event_legacySkipHandlerCopy, vs_event_skipOpcodeHandlers, PSX_SIZE(__typeof__(vs_event_skipOpcodeHandlers), 0x400));
}
