//! Battle room load: the MPD sections, scene state and the opening camera (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");
const roomScriptSetup = psx.Global(c_int, "vs_field_roomScriptSetup");

pub fn begin(id: c_int) void {
    if (psx.get(v.g._zoneContext().mpdCdFile) == null)
        c._loadMpd(id);
}

pub fn loaded() bool {
    return c.vs_main_cdSlotLoaded(@ptrCast(psx.get(v.g._zoneContext().mpdCdFile).?)) != 0;
}

/// orig: vs_field_finishRoomLoad (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Loads the battle room from its MPD and sets up the scene, the camera and the screen transition.
pub fn vs_field_finishRoomLoad(_: c_int) callconv(.c) void {
    const zone = v.g._zoneContext();

    c.vs_main_freeCdQueueSlot(psx.cptr(c.vs_main_CdQueueSlot, psx.get(zone.mpdCdFile).?));
    psx.put(&zone.mpdCdFile, null);

    v.g.vs_render_legacyPrimitiveBuffers()[0] = c.vs_main_allocHeap(0x20000);
    v.g.vs_render_legacyPrimitiveBuffers()[1] = c.vs_main_allocHeap(0x20000);

    c.vs_main_clutInit();

    const mpdHeader: *anyopaque = psx.get(zone.mpdData).?;
    var mpd: c.vs_mpd_file = undefined;
    c.vs_mpd_decode(&mpd, mpdHeader);

    _ = c._loadMpdRoomSection(0, mpd.room.data);

    zone.zndId = v.g.vs_field_pendingDestinationDoor().zndId;
    zone.mapId = v.g.vs_field_pendingDestinationDoor().mpdId;

    var a0 = c.vs_battle_getCurrentSceneId();

    if (a0 != zone.currentSceneId) {
        zone.currentSceneId = a0;
        c.vs_field_beginSceneActorTransition();
    }

    if (v.g.vs_state_sceneTimer().resetScope == 0) {
        c.vs_state_resetSceneTimer();
    }

    v.g.vs_field_isRoomVisitPending().* = 1;
    a0 = c._getCollisionMapDimensions(0);
    const lo: c_int = a0 & 0xFFFF;
    zone.tileColumns = psx.conv(i16, @divTrunc(lo, 16));

    if (a0 < 0) {
        a0 +%= 0xFFFFF;
    }
    zone.tileRows = psx.conv(i16, a0 >> 20);

    if (c._getMapBounds(0) != null) {
        zone.bounds = @as(*const v._zoneContextBounds, @ptrCast(c._getMapBounds(0))).*;
    } else {
        zone.bounds.minZ = 0;
        zone.bounds.minX = 0;
        zone.bounds.maxX = zone.tileColumns;
        zone.bounds.maxZ = zone.tileRows;
    }

    {
        // The zone's reserved words at offsets 0x48 through 0x54: the first and third cleared whole, the second's and fourth's low halves.
        zone.reserved48 = 0;
        zone.reserved4c = @bitCast(@as(u32, @bitCast(zone.reserved4c)) & 0xFFFF0000);
        zone.reserved50 = 0;
        zone.reserved54 = @bitCast(@as(u32, @bitCast(zone.reserved54)) & 0xFFFF0000);
    }

    c.vs_render_captureRoomBackgroundColors();

    if (mpd.loot.size != 0) {
        _ = c._loadMpdLootSection(mpd.loot.data);
    }

    roomScriptSetup.ptr().* = c._loadMpdClearedScriptDoorSections(
        mpd.cleared.data,
        @intCast(mpd.cleared.size),
        mpd.script.data,
        @intCast(mpd.script.size),
        mpd.door.data,
        @intCast(mpd.door.size),
        @as(c_int, @intFromBool(v.g.vs_main_startState().* == 1)),
    );

    if (v.g.vs_main_startState().* == 1) {
        v.g.vs_main_startState().* = 5;
    }

    _ = c._loadMpdEnemySection(mpd.enemy.data, psx.conv(c_uint, mpd.enemy.size));

    c.vs_main_freeHeapR(mpdHeader);

    psx.put(&zone.mpdData, null);

    c.vs_field_restoreRoomEnemyCache();
    c.vs_field_placeAshleyAtRoomEntrance();
}

pub fn finishAfterSpawns() void {
    var sp20: v.VECTOR = undefined;
    var lookAt: v.VECTOR = undefined;
    var sp40: v.func_8006EBF8_t = undefined;
    const zone = v.g._zoneContext();
    c.pc_room_warp_room_spawned();

    c.vs_field_snapRoomActorsToSupport();
    c.vs_battle_queueActorStatusLabels(
        0,
        0,
        psx.get(v.g.vs_battle_characterState().*.?.stats).?.statuses & 0x21000,
        1,
    );
    c.vs_battle_removeActorStatuses(0x21000, @ptrCast(psx.get(v.g.vs_battle_characterState().*.?.stats)));

    v.g.vs_field_roomGeometryDrawMode().* = 0;
    v.g._firstPersonViewEnabled().* = 0;
    v.g.vs_actors_ashleyMoveInput()[0] = 1;
    v.g.vs_effects_effectBusyFlags().* = 0;
    _ = c.vs_actors_setOtherActorLogicEnabled(1);
    v.g.vs_state_roomLoadResetWordTwo().* = 0;
    v.g.vs_state_roomLoadResetWordThree().* = 0;
    v.g.vs_state_roomLoadResetWordOne().* = 0;
    v.g.vs_main_buttonRepeat().* = 0;
    v.g.vs_main_buttonsReleased().* = 0;
    v.g.vs_main_buttonsPressed().all = 0;
    v.g.vs_main_buttonsPreviousState().* = 0;
    v.g.vs_main_buttonsState().* = 0;
    v.g.vs_view().camera.farClip = 4096;

    if (v.g.vs_battle_screenTransitionEffect().* == 3) {
        v.g.vs_battle_screenTransitionStep().* = 0;
        v.g.vs_battle_screenTransitionAlpha().* = 0;
    } else {
        v.g.vs_battle_screenTransitionStep().* = 3;
    }

    c.vs_battle_setNearClip(4096 / 64);
    c.vs_battle_setProjectionDistance(4096 / 8);

    const cam = v.g.vs_battle_cameraCurrentSpherical();
    cam.delta.yaw = 0;
    cam.delta.distance = 0;
    cam.values.yaw = cam.delta.pitch;
    cam.values.distance = cam.initialDistance;
    if (cam.initialDistance == (3 * 4096 / 8)) {
        cam.delta.mode = 1;
    } else {
        cam.delta.mode = 3;
    }

    cam.values.pitch = -384;
    cam.zoomVelocity = 0;

    if ((zone.zndId == 27) and (zone.mapId == 1)) {
        cam.values.pitch = -128;
    }

    v.g.vs_field_roomResetWord().* = 0;

    _ = c.vs_actors_actorPlacement(0, &sp40);

    sp20.vx = @as(c_int, sp40.location.position.vx) *% 4096;
    sp20.vy = @as(c_int, sp40.location.position.vy) *% 4096 -% 90 * 4096;
    sp20.vz = @as(c_int, sp40.location.position.vz) *% 4096;

    c._clampPositionToZoneBounds(psx.cptr(c.VECTOR, &sp20), psx.cptr(c.VECTOR, &lookAt));

    v.g.vs_view().camera.lookAt = lookAt;
    v.g.vs_view().camera.angles.vy = cam.values.yaw;

    c._setCameraPositionFromAngles(psx.cptr(c._sphericalValues, &cam.values));
    _ = c.vs_actors_actorPlacement(0, &sp40);
    c.vs_field_updateCameraTileConstraint(0, @ptrCast(&sp40.location.packedTile.fields));
    c.vs_render_resetFramebufferEffect();
    c.vs_main_commitClut();
    c.vs_render_configureFieldDisplay(0x140, 0xF0, v.g.vs_main_projectionDistance().*, 0, 0, 0);

    if ((roomScriptSetup.ptr().* << 16) != 0) {
        _ = c.vs_effects_initializeRoomWeather(1);
        c.vs_event_prepareCutsceneActors();
    } else {
        if (c.vs_event_evaluateRoomEventTriggers(1, 0, 0, 0) == 1) {
            _ = c.vs_event_requestEventStart();
            _ = c.vs_effects_initializeRoomWeather(1);
            c.vs_event_prepareCutsceneActors();
        } else {
            c.vs_field_showPrimaryRoomGeometry();
            c.vs_actors_enableAllActorModels();
            _ = c.vs_effects_initializeRoomWeather(0);
            c.vs_field_restoreRoomEffectSoundVolume();
            c.vs_field_enterFieldExplorationMode();
            c.vs_battle_setHudHidden(0);
            if (v.g._zoneContext().musicSlot != 0) {
                _ = c.vs_audio_playMusicSlot(v.g._zoneContext().musicSlot, 0x7F, 0);
            }
            v.g.vs_battle_screenTransitionStep().* = 4;
            c.vs_render_showDisplay();
        }
    }
    c.vs_main_padDisconnectAll();
}
