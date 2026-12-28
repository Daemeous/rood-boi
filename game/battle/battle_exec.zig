//! Battle's main loop (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");
const sprite_item = common.sprite_item;
const field_frame = @import("vs_render_presentFieldFrame.zig");
const zone_load = @import("finish_load_znd.zig");
const room_actors = @import("vs_field_spawnRoomActors.zig");
const room_load = @import("vs_field_finishRoomLoad.zig");
const room_unload = @import("vs_field_unloadCurrentRoom.zig");

const Site = *const fn (c_int, ?*anyopaque, c_int, c_int, ?*anyopaque, ?*anyopaque) callconv(.c) void;
const PrimFlush = *const fn (?*anyopaque, ?*anyopaque) callconv(.c) ?*anyopaque;
const MarkerCount = *const fn () callconv(.c) c_int;
const PlaceMarkers = *const fn (c_int, c_int) callconv(.c) void;
const StickMenu = *const fn (?*anyopaque, c_int, c_int, c_int) callconv(.c) c_int;
/// pc/src/camera_stick.c: the game's own view matrix while the right stick's free view is drawn, null otherwise.
const GameView = *const fn () callconv(.c) ?*const anyopaque;

/// The packet cursor (PC_CLASSIC's first and end).
fn cursor() ?*anyopaque {
    return v.g.vs_scratch().nextPrim;
}

fn setCursor(end: ?*anyopaque) void {
    psx.put(&v.g.vs_scratch().nextPrim, end);
}

/// The playable character's stats record (`psx_get(vs_battle_characterState->stats)`).
fn characterStats() *v.vs_battle_actor2 {
    return psx.get(v.g.vs_battle_characterState().*.?.stats).?;
}

fn characterWeaponDrawn() c_int {
    return v.g.vs_battle_characterState().*.?.weaponDrawn & 1;
}

fn buttonsPressed() c_uint {
    return v.g.vs_main_buttonsPressed().all;
}

/// The screen transition has covered the screen (the loops' exit test).
fn transitionFinished() bool {
    const step = v.g.vs_battle_screenTransitionStep().*;
    return (step == 1 or step == 2) and v.g.vs_battle_screenTransitionAlpha().* == 255;
}

fn setCameraPosition() void {
    c._setCameraPositionFromAngles(psx.cptr(c._sphericalValues, &v.g.vs_battle_cameraCurrentSpherical().values));
}

const Phase = enum(c_int) {
    boot,
    ashley_load_poll,
    ashley_load_wait,
    zone_load,
    zone_load_poll,
    zone_load_wait,
    zone_sound_poll,
    zone_sound_wait,
    room_load,
    room_load_poll,
    room_load_wait,
    room_story_poll,
    room_story_wait,
    room_actors_poll,
    room_actors_wait,
    frame,
    story_wait,
    field_wait,
    // (18 and 22 were the second controller's frame step: a phase in a save state keeps its number)
    room_unload = 19,
    room_fade,
    room_fade_wait,
    room_release_wait = 23,
};

const battlePhase = psx.Global(c_int, "vs_battle_execPhase");
const fieldsRemaining = psx.Global(c_int, "vs_battle_fieldsRemaining");
const roomFadeBuffers = psx.Global(c_int, "vs_field_unloadFadeBuffers");
const shortcutMenuSetting = psx.Global(c_int, "pc_shortcut_menu"); // ROOD_PC: setting shortcut_menu (0 hold, 1 tap)
const skipCameraUpdate = psx.Global(c_int, "vs_battle_skipCameraUpdate");
const lastActorPlacement = psx.Global(v.func_8006EBF8_t, "vs_battle_lastActorPlacement");
extern fn vs_boot_stepAshleyEquipment() c_int;
extern fn vs_main_beginGametimeFieldWait(c_int) c_int;
extern fn vs_main_endGametimeFieldWait() void;
extern fn pc_story_frame_waiting() c_int;
extern fn pc_story_room_load_step() c_int;

fn setPhase(phase: Phase) void {
    battlePhase.ptr().* = @intFromEnum(phase);
}

/// ROOD_PC: what pc_battle_attack_button asks of the frame (pc/src/battle_targeting.h PC_ATTACK_*; 3 holds ○ back).
const attack_game: c_int = 0;
const attack_screen: c_int = 1;
const attack_hidden: c_int = 2;

/// ROOD_PC: the L2 shortcut menu (setting shortcut_menu, project_settings.cpp): held, it opens while L2 is held (the
/// game's own); tapped, it opens on L2's press.
fn shortcutMenuOpens() bool {
    if (shortcutMenuSetting.ptr().* != 0) {
        return (buttonsPressed() & btn.l2) != 0;
    }
    return (v.g.vs_main_buttonsPreviousState().* & btn.l2) != 0;
}

/// ROOD_PC: the menu stays: held, while L2 is held (the game's own); tapped, until L2 is pressed again (a chosen shortcut
/// and ✕ with nothing on its slot close it too).
fn shortcutMenuStays() bool {
    if (shortcutMenuSetting.ptr().* != 0) {
        return (buttonsPressed() & btn.l2) == 0;
    }
    return (v.g.vs_main_buttonsPreviousState().* & btn.l2) != 0;
}

fn prepareFrame() bool {
    var i: c_int = undefined;
    // ROOD_PC: QoL weapon slots (pc/src/weapon_slots.c): the pad read, then the L2 + R2 swap.
    if (c.pc_weapon_slots_process_pad() == -1) {
        return false;
    }
    const ot: [*c]c.u_long = @ptrCast(@alignCast(v.g.vs_render_legacyOrderingTables()[psx.conv(usize, v.g.vs_main_frameBuf().*)]));
    psx.put(v.g.vs_render_legacyCurrentOrderingTable(), ot);
    psx.put(&v.g.vs_scratch().frontOt, ot + 2);
    psx.put(&v.g.vs_scratch().depthOt, ot + 18);
    c.pc_frame_table_clear(ot, 0x822, 1);
    // ROOD_PC: the frame's typed draw items (the effects') start empty with its table.
    c.pc_frame_begin();
    psx.put(&v.g.vs_scratch().nextPrim, v.g.vs_render_legacyPrimitiveBuffers()[psx.conv(usize, v.g.vs_main_frameBuf().*)]);
    sprite_item.mask(ot, false);
    if ((v.g.vs_main_startState().* == 3 or v.g.vs_main_startState().* == 4) and
        (buttonsPressed() & (btn.l2 | btn.r2 | btn.l1 | btn.r1 | btn.triangle | btn.circle | btn.cross | btn.square | btn.select | btn.start)) != 0)
    {
        c.vs_main_resetGame();
    }
    _ = c.vs_field_updateMovingPlatforms();
    const status: c_uint = c.vs_actors_actorStateFlags(0);
    _ = c.vs_actors_actorPlacement(0, &lastActorPlacement.ptr().*);
    // ROOD_PC: a held name window closed in time.
    c.pc_charge_skip_name(0);

    const step = v.g.vs_battle_screenTransitionStep().*;
    if (step != 1 and step != 2 and step != 4) {
        skipCameraUpdate.ptr().* = 0;
        // ROOD_PC: a ○ held for action mode (pc/src/battle_targeting.c) is the free field's only.
        if (v.g.vs_battle_execMode().* != 1) {
            c.pc_battle_attack_idle();
        }
        mode: switch (v.g.vs_battle_execMode().*) {
            0 => {},

            1 => {
                if ((status & 0x2000) != 0) {
                    break :mode;
                }
                if (c.vs_event_evaluateRoomEventTriggers(0x20, 0, 0, 0) == 1) {
                    c.vs_event_enterQueuedOrPreparedCutscene();
                    break :mode;
                }
                // ROOD_PC: the editor's Room Browser: a requested warp starts here, as a door would (pc/src/room_warp.c).
                if (c.pc_room_warp_poll() != 0) {
                    break :mode;
                }
                // ROOD_PC: the dev RPC action starts a player's action here (pc/src/action_driver.c).
                if (c.pc_action_poll() != 0) {
                    break :mode;
                }
                // ROOD_PC: a training spawn steps here, and passive ones are held (pc/src/enemy_spawn.c).
                _ = c.pc_enemy_spawn_poll();
                if (c.vs_field_checkAshleyTileTriggers(0, @ptrCast(&lastActorPlacement.ptr().*)) != 0) {
                    break :mode;
                }
                if (characterStats().actionRecoveryTimer == 0 and (status & 0x4000) == 0 and
                    v.g.vs_field_isMenuRequestQueued().* == 0 and shortcutMenuOpens())
                {
                    c.vs_field_beginShortcutMenu();
                    break :mode;
                }
                if (v.g.vs_field_isMenuRequestQueued().* != 0) {
                    if (characterStats().actionRecoveryTimer == 0 and (status & 0x4000) == 0 and
                        c.vs_menu_frameworkOpenGameMenu(0, 0) != 0)
                    {
                        c.vs_field_beginBattleActionMenu(0, 0);
                        v.g.vs_field_isMenuRequestQueued().* = 0;
                        break :mode;
                    }
                } else if ((buttonsPressed() & btn.triangle) != 0 and (v.g.vs_main_buttonsPreviousState().* & btn.l2) == 0) {
                    if (characterStats().actionRecoveryTimer == 0 and (status & 0x4000) == 0) {
                        if (c.vs_menu_frameworkOpenGameMenu(0, 0) != 0) {
                            c.vs_field_beginBattleActionMenu(0, 0);
                            break :mode;
                        }
                    } else {
                        v.g.vs_field_isMenuRequestQueued().* = 1;
                    }
                }
                if ((buttonsPressed() & btn.cross) != 0) {
                    if (c.vs_field_findInteractableGimmickAhead(0) >= 0) {
                        if (characterWeaponDrawn() == 0) {
                            _ = c.vs_field_beginGimmickInteraction(0);
                            break :mode;
                        }
                    } else if ((status & 0x3F4000) == 0) {
                        i = c.vs_actors_findNearestActorAhead(0, 0xA0, 0x80);
                        if (i >= 0 and psx.at(v.g.vs_battle_actors(), i).*.?.interactionFlags == 4 and
                            c.vs_event_evaluateRoomEventTriggers(4, 0, i, 0) == 1)
                        {
                            c.vs_event_enterQueuedOrPreparedCutscene();
                            break :mode;
                        }
                        if (c.vs_field_tryTriggerFacingTileEvent(0) != 0) {
                            c.vs_event_enterQueuedOrPreparedCutscene();
                            break :mode;
                        }
                        const room_object = c.vs_field_findFacingRoomObject(0);
                        if (room_object != null) {
                            if (c.vs_field_interactWithLockedRoomObject(room_object) == 0) {
                                c.vs_field_beginObjectInteractionWait();
                                break :mode;
                            }
                        } else {
                            const chest = c.vs_field_findFacingUnlootedChest(0);
                            if (chest != null) {
                                c.vs_field_beginChestInteraction(@ptrCast(@alignCast(chest)), 0);
                                break :mode;
                            }
                        }
                    }
                }
                if ((status & 0x4000) == 0) {
                    if ((status & 0x180000) == 0 and (buttonsPressed() & (btn.r3 | btn.start)) != 0) {
                        c._initBattleCameraTransition();
                        break :mode;
                    }
                    // ROOD_PC: a plugin's attack (rood.battle: pc/src/battle_targeting.c): begin_attack's, and ○'s tap
                    // (the selection with its screen hidden) or hold (the usual screen) in action mode; a held ○ is
                    // not the game's until then.
                    const ready = characterWeaponDrawn() != 0 and characterStats().actionRecoveryTimer == 0 and
                        (characterStats().statuses & 0x2000) == 0;
                    const attack = c.pc_battle_attack_button(@intFromBool(ready));
                    if (attack == attack_screen) {
                        c.vs_main_playSfxDefault(0x7E, 9);
                    }
                    if (attack == attack_screen or attack == attack_hidden) {
                        c.vs_battle_beginActorActionSelection(0, 1);
                        skipCameraUpdate.ptr().* = 1;
                        break :mode;
                    }
                    if (attack == attack_game and (buttonsPressed() & btn.circle) != 0) {
                        if (characterWeaponDrawn() != 0) {
                            if (characterStats().actionRecoveryTimer == 0 and (characterStats().statuses & 0x2000) == 0) {
                                c.vs_main_playSfxDefault(0x7E, 9);
                                c.vs_battle_beginActorActionSelection(0, 1);
                                skipCameraUpdate.ptr().* = 1;
                                break :mode;
                            }
                            c.vs_main_playSfxDefault(0x7E, 0xC);
                        } else if ((status & 0x180000) == 0) {
                            c.vs_battle_beginAshleyWeaponToggle();
                            break :mode;
                        }
                    }
                    if ((buttonsPressed() & btn.cross) != 0 and characterWeaponDrawn() != 0) {
                        c.vs_battle_beginAshleyWeaponToggle();
                        break :mode;
                    }
                }
                if (c.vs_actors_updateAshleyMovementInput() != 0) {
                    break :mode;
                }
                switch (c.vs_actors_executeQueuedActorCommands()) {
                    1 => c.vs_event_enterQueuedOrPreparedCutscene(),
                    2 => {
                        v.g.vs_battle_recoveryRewardMode().* = 0;
                        c.vs_items_openPendingEnemyLoot();
                    },
                    else => {},
                }
            },

            2 => c.vs_field_trackActionCameraTarget(0),

            3 => {
                if (v.g._cameraMode().* == 1) {
                    c.vs_field_updateCameraOrbitInput();
                    c.vs_actors_updateRoomActorMovement();
                    setCameraPosition();
                    if (v.g.vs_battle_cameraCurrentSpherical().delta.yaw != 0) {
                        break :mode;
                    }
                    if (v.g.vs_battle_cameraCurrentSpherical().delta.mode == 1 or
                        v.g.vs_battle_cameraCurrentSpherical().delta.mode == 3)
                    {
                        var ready: c_int = 1;
                        i = 0;
                        while (i < 16) : (i +%= 1) {
                            if (v.g.vs_battle_actors()[@intCast(i)] != null and
                                (c.vs_actors_actorStateFlags(i) & 0x20004000) != 0)
                            {
                                ready = 0;
                                break;
                            }
                        }
                        if (ready != 0) {
                            c.vs_event_startPreparedCutscene();
                        }
                    }
                } else {
                    c.vs_render_updateGimImageSet();
                    _ = c.vs_actors_executeQueuedActorCommands();
                    if (c.vs_event_evaluateRoomEventTriggers(0xFF, 0, 0, 0) == 0) {
                        if (v.g.vs_main_startState().* == 3 or v.g.vs_main_startState().* == 4) {
                            c.vs_main_resetGame();
                        } else {
                            c.vs_event_endFieldCutscene();
                        }
                    }
                }
            },

            4 => {
                if (c.vs_effects_canStartTrack() != 0) {
                    _ = c.vs_effects_startEffectTrack(0);
                }
                if ((v.g.vs_effects_effectBusyFlags().* & 3) == 0) {
                    c.vs_battle_restoreFieldAfterStandaloneEffect();
                }
            },

            5 => {
                if (v.g._cameraMode().* == 1) {
                    c.vs_menu_frameworkUpdateMenuOverlay();
                    const menu = c.vs_menu_frameworkActionSelectionState();
                    psx.put(v.g.vs_battle_actionSelection(), menu);
                    const view: *v.D_800F18EC_t = @ptrCast(@alignCast(menu.?));
                    if (view.menuStatus == 2) {
                        c.vs_field_dispatchBattleActionMenuResult(menu);
                    }
                }
            },

            6 => {
                if (shortcutMenuStays()) {
                    c.vs_battle_showShortcutHud();
                    var shortcut: c_int = undefined;
                    if ((buttonsPressed() & btn.circle) != 0) {
                        shortcut = 1;
                    } else if ((buttonsPressed() & btn.triangle) != 0) {
                        shortcut = 2;
                    } else if ((buttonsPressed() & btn.square) != 0) {
                        shortcut = 3;
                    } else if ((buttonsPressed() & btn.cross) != 0) {
                        shortcut = 4;
                    } else if ((buttonsPressed() & btn.up) != 0) {
                        shortcut = 5;
                    } else if ((buttonsPressed() & btn.down) != 0) {
                        shortcut = 6;
                    } else if ((buttonsPressed() & btn.right) != 0) {
                        shortcut = 7;
                    } else if ((buttonsPressed() & btn.left) != 0) {
                        shortcut = 8;
                    } else {
                        break :mode;
                    }
                    if (c.vs_battle_validateShortcutSelection(shortcut) != 0) {
                        c.vs_field_beginBattleActionMenu(0, 0);
                    } else if (shortcutMenuSetting.ptr().* != 0 and shortcut == 4) {
                        // ROOD_PC: tapped open, ✕ with nothing on its slot closes the menu.
                        c.vs_field_endShortcutMenu();
                    }
                } else {
                    c.vs_field_endShortcutMenu();
                }
            },

            7 => switch (v.g._cameraMode().*) {
                0 => c.vs_field_updateFirstPersonViewEntry(),
                1 => {
                    c._checkFirstPersonViewExit();
                    c.vs_field_updateFirstPersonCamera();
                },
                2 => {
                    c.vs_field_updateFirstPersonViewExit();
                    if ((buttonsPressed() & (btn.r3 | btn.start)) != 0) {
                        c._initBattleCameraTransition();
                    }
                },
                else => {},
            },

            8 => {
                switch (v.g._cameraMode().*) {
                    1 => {
                        if (c.vs_field_stepTrapCameraFocus() == 0) {
                            c.vs_field_dispatchTrapOrChestInteraction();
                        }
                    },
                    2 => {
                        if (c.vs_effects_actionEffectBusyFlags() == 0) {
                            c.vs_field_finishTrapInteraction();
                        }
                    },
                    4 => {
                        _ = c.vs_field_trackInteractionCameraToAshley();
                        if (c._isLookAtAtDestination() != 0) {
                            _ = c.vs_battle_aiRebuildActorActionPlans(&v.g.vs_battle_actionState().*.?.queue[0]);
                            c.vs_battle_beginPostActionRecovery(0);
                            v.g.vs_battle_execMode().* = 2;
                        }
                    },
                    else => {},
                }
                setCameraPosition();
            },

            9 => {
                switch (v.g._cameraMode().*) {
                    1 => {
                        if (c.vs_field_waitForChestCameraFocus() == 0) {
                            c.vs_field_dispatchTrapOrChestInteraction();
                        }
                    },
                    2 => {
                        if (c.vs_field_isChestAnimationReady() != 0) {
                            c.vs_field_openChestContents();
                        }
                    },
                    3 => {
                        if (c.vs_field_updateChestContentsSelection() == 0) {
                            c.vs_field_finishChestInteraction();
                        }
                    },
                    4 => {
                        const ready = c.vs_field_trackInteractionCameraToAshley();
                        if (c._isLookAtAtDestination() != 0 and ready != 0) {
                            c.vs_menu_closeSceneMessage();
                            c.vs_battle_beginPostActionRecovery(0);
                            v.g.vs_battle_execMode().* = 2;
                        }
                    },
                    else => {},
                }
                setCameraPosition();
            },

            10 => {
                c.vs_actors_setDirectMovement(0, 0, 0);
                if (c.vs_actors_isActorActionAnimationBusy(0) == 0) {
                    c.vs_field_returnToFieldExploration();
                }
            },

            11 => {
                if (c.vs_menu_pollSceneMessage() == 0) {
                    c.vs_field_endObjectInteractionWait();
                }
            },

            12 => {
                if (c.vs_field_areGimmicksMoving() == 0) {
                    c.vs_field_enterFieldExplorationMode();
                }
            },

            else => {},
        }
    } else {
        if (v.g.vs_battle_execMode().* == 3) {
            c.vs_render_updateGimImageSet();
        } else if ((status & 0x2000) == 0) {
            _ = c.vs_actors_updateAshleyMovementInput();
        }
    }

    _ = c.vs_event_updateEventPlayback();
    switch (v.g.vs_battle_execMode().*) {
        1, 10, 12 => _ = c.vs_field_updateAshleyFollowCamera(),
        2 => switch (v.g._cameraMode().*) {
            7...10 => {},
            else => setCameraPosition(),
        },
        else => {},
    }
    // ROOD_PC: right-stick camera in the menus that leave the scene in view (pc/src/camera_stick.c):
    // the follow camera's own yaw and zoom, placed again when the stick moved them.
    if (psx.weak(StickMenu, "pc_camera_stick_menu")) |stickMenu| {
        if (stickMenu(&v.g.vs_battle_cameraCurrentSpherical().*, psx.conv(c_int, v.g.vs_battle_execMode().*),
            psx.conv(c_int, v.g._cameraMode().*), psx.conv(c_int, v.g.vs_battle_menuState().currentMenu)) != 0)
        {
            setCameraPosition();
        }
    }

    c.vs_field_updateCameraFacingState();
    c.vs_render_buildCameraViewMatrix();
    common.gte.setFrame(&v.g.vs_view().viewMatrix);
    if (skipCameraUpdate.ptr().* == 0) {
        switch (v.g.vs_battle_execMode().*) {
            0, 1 => {
                const transition = v.g.vs_battle_screenTransitionStep().*;
                if (transition != 1 and transition != 2 and transition != 4) {
                    switch (c.vs_battle_updateRoomActorVitals()) {
                        1 => c.vs_event_enterQueuedOrPreparedCutscene(),
                        2 => {
                            v.g.vs_battle_recoveryRewardMode().* = 0;
                            c.vs_items_openPendingEnemyLoot();
                        },
                        else => {},
                    }
                }
            },
            2 => {
                c.vs_battle_updateTargetingRiskPenalty();
                camera: switch (v.g._cameraMode().*) {
                    1 => c.vs_battle_waitToCommitInitialTarget(),
                    2 => c.vs_battle_waitToFilterAreaTargets(),
                    3 => c.vs_battle_waitToCommitFinalTarget(),
                    4 => {
                        // ROOD_PC: the charging skip (pc/src/charge_skip.inc).
                        if (c.pc_charge_skip(4) != 0) break :camera;
                        c._handleCombatCameraZoom();
                    },
                    5 => {
                        if (c.pc_charge_skip(5) != 0) break :camera;
                        c.vs_battle_waitForActionEffectReady();
                    },
                    6 => c.vs_battle_startReadyActionAnimation(),
                    7 => c.vs_battle_updateBattleAbilityTiming(),
                    8 => c.vs_battle_startLiveActionPresentation(),
                    9 => c.vs_battle_waitForActionResolution(),
                    10 => c.vs_battle_waitForTargetRecovery(),
                    11 => c.vs_battle_finishActionSequence(),
                    12 => c.vs_battle_updateLootResults(),
                    13 => c.vs_battle_updateAbilityUnlockDelay(),
                    14 => c.vs_battle_updateAbilityUnlockResults(),
                    else => {},
                }
                if (v.g._cameraMode().* < 4) {
                    // ROOD_PC: the hidden selection (pc/src/battle_targeting.c) draws no sphere.
                    if (v.g._cameraMode().* != 0 and c.pc_battle_targets_hidden() == 0) {
                        c.vs_battle_drawSphere();
                    }
                }
            },
            else => {},
        }
    }

    if (v.g.vs_field_isFieldRenderingEnabled().* != 0) {
        c.vs_field_drawRoomBackground(null);
        c.vs_field_drawRoomScene();
        c.vs_field_advanceRoomAnimationClock();
        common.gte.setProjectionOrigin(160, 112);
        if (v.g.vs_field_isFieldRenderingEnabled().* != 0) {
            // ROOD_PC: while the right stick's free view is drawn (pc/src/camera_stick.c), the actors are posed on the game's own
            // view: their bones (which the game reads back for targets, distances and its camera) are the ones it would have without
            // the stick. The native renderers take the poses out of that view and draw them from the free one (actor_native.c).
            const game_view: ?*const v.MATRIX = if (psx.weak(GameView, "pc_camera_stick_game_view")) |own| @ptrCast(@alignCast(own())) else null;
            const drawn = v.g.vs_view().viewMatrix;
            if (game_view) |own| v.g.vs_view().viewMatrix = own.*;
            c.vs_actors_updateAndDrawRoomModels(psx.cptr(c.MATRIX, &v.g.vs_view().viewMatrix));
            if (game_view != null) v.g.vs_view().viewMatrix = drawn;
            _ = c.vs_battle_processObjectDataQueue();
            common.gte.setFrame(&v.g.vs_view().viewMatrix);
            c.vs_battle_updateAndDrawFloatingLabels();
        }
    }
    i = 0;
    v.g.vs_effects_effectBusyFlags().* = c.vs_effects_updateEffectRuntime();
    // ROOD_PC: rood.effects' retained primitives, once a frame (pc/src/effect_particles.c).
    if (psx.weak(PrimFlush, "vs_effects_primLuaFlush")) |flush| {
        setCursor(flush(psx.get(cursor()), ot + 18));
    }
    // ROOD_PC: PC_CLASSIC (classic_hook.h) around the status display, which widescreen anchors to the
    // left edge (pc/src/gpu_hw.c).
    {
        const first = cursor();
        const first_marker = if (psx.weak(MarkerCount, "pc_frame_marker_count")) |count| count() else -1;
        c.vs_battle_drawBattleHud();
        if (psx.weak(PlaceMarkers, "pc_frame_view_layer_markers")) |anchor| {
            anchor(first_marker, @as(c_int, c.PC_LAYER_FIXED_LEFT));
        }
        if (psx.weak(Site, "pc_classic_site")) |site| site(46, null, 0, 0, first, cursor());
    }
    c.vs_menu_updateTextBoxes();
    while (i < @divTrunc(v.g.vs_gametime_tickspeed().*, 2)) : (i +%= 1) {
        c.vs_main_setVibrateParams();
        c.vs_render_updateBackgroundGradientTransition();
        c.vs_render_updateModelTintTransitions();
        c.vs_render_updateClutTransitions();
    }
    c._drawScreenTransition(ot);
    c.vs_render_drawFramebufferEffect(ot);
    if (v.g.vs_battle_execMode().* == 1) {
        c.vs_battle_aiRunActorAiUpdateStages();
    } else if (v.g.vs_battle_execMode().* == 3) {
        c.vs_battle_aiUpdateActorNavigationOverrides();
    }
    sprite_item.mask(ot + 0x820, v.g.vs_render_framebufferEffectState().* == 1 or v.g.vs_render_framebufferEffectState().* == 2);
    _ = c.vs_core_elapsedFrameCounterTicks();
    return true;
}

fn finishFrame() void {
    const table: [*c]c.u_long = @ptrCast(@alignCast(v.g.vs_render_legacyCurrentOrderingTable().* orelse unreachable));
    field_frame.draw(table + 0x821);
    c.vs_render_advanceTexturePageRetirements();
    setPhase(if (transitionFinished()) .room_unload else .frame);
}

/// orig: vs_battle_exec (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Run the battle program until it requests a field for its frame.
pub fn battleExec() callconv(.c) void {
    while (true) {
        const phase: Phase = @enumFromInt(battlePhase.ptr().*);
        switch (phase) {
            .boot => {
                skipCameraUpdate.ptr().* = 0;
                lastActorPlacement.ptr().* = @import("std").mem.zeroes(v.func_8006EBF8_t);
                v.g.vs_field_isMenuRequestQueued().* = 0;
                c.vs_boot_initializeGameplayOverlay(v.g.vs_main_startState().*);
                setPhase(.ashley_load_poll);
            },
            .ashley_load_poll => {
                if (vs_boot_stepAshleyEquipment() != 0) {
                    setPhase(.zone_load);
                } else if (vs_main_beginGametimeFieldWait(0) != 0) {
                    setPhase(.ashley_load_wait);
                    return;
                } else {
                    vs_main_endGametimeFieldWait();
                }
            },
            .ashley_load_wait => {
                vs_main_endGametimeFieldWait();
                setPhase(.ashley_load_poll);
            },
            .zone_load => {
                zone_load.begin(v.g.vs_field_pendingDestinationDoor().zndId);
                setPhase(.zone_load_poll);
            },
            .room_load => {
                room_load.begin(v.g.vs_field_pendingDestinationDoor().mpdId);
                setPhase(.room_load_poll);
            },
            .zone_load_poll, .room_load_poll => {
                const zone = phase == .zone_load_poll;
                if (if (zone) zone_load.loaded() else room_load.loaded()) {
                    if (zone) {
                        c._finishLoadZnd(v.g.vs_field_pendingDestinationDoor().zndId);
                        setPhase(.zone_sound_poll);
                    } else {
                        c.vs_field_finishRoomLoad(v.g.vs_field_pendingDestinationDoor().mpdId);
                        setPhase(.room_story_poll);
                    }
                } else if (vs_main_beginGametimeFieldWait(0) != 0) {
                    setPhase(if (zone) .zone_load_wait else .room_load_wait);
                    return;
                } else {
                    vs_main_endGametimeFieldWait();
                }
            },
            .zone_load_wait, .room_load_wait => {
                vs_main_endGametimeFieldWait();
                setPhase(if (phase == .zone_load_wait) .zone_load_poll else .room_load_poll);
            },
            .zone_sound_poll => {
                if (zone_load.stepMusicLoad()) {
                    setPhase(.room_load);
                } else if (vs_main_beginGametimeFieldWait(0) != 0) {
                    setPhase(.zone_sound_wait);
                    return;
                } else {
                    vs_main_endGametimeFieldWait();
                }
            },
            .zone_sound_wait => {
                vs_main_endGametimeFieldWait();
                setPhase(.zone_sound_poll);
            },
            .room_story_poll => {
                if (pc_story_room_load_step() != 0) {
                    c.pc_room_warp_room_loaded();
                    c.vs_field_spawnRoomActors();
                    setPhase(.room_actors_poll);
                } else if (vs_main_beginGametimeFieldWait(0) != 0) {
                    setPhase(.room_story_wait);
                    return;
                } else {
                    vs_main_endGametimeFieldWait();
                }
            },
            .room_story_wait => {
                vs_main_endGametimeFieldWait();
                setPhase(.room_story_poll);
            },
            .room_actors_poll => {
                if (room_actors.step()) {
                    room_load.finishAfterSpawns();
                    v.g.vs_field_isMenuRequestQueued().* = 0;
                    setPhase(.frame);
                } else if (vs_main_beginGametimeFieldWait(0) != 0) {
                    setPhase(.room_actors_wait);
                    return;
                } else {
                    vs_main_endGametimeFieldWait();
                }
            },
            .room_actors_wait => {
                vs_main_endGametimeFieldWait();
                setPhase(.room_actors_poll);
            },
            .frame => {
                c.pc_story_frame();
                if (pc_story_frame_waiting() != 0) {
                    fieldsRemaining.ptr().* = vs_main_beginGametimeFieldWait(0);
                    setPhase(.story_wait);
                    continue;
                }
                if (!prepareFrame()) {
                    if (transitionFinished()) setPhase(.room_unload);
                    continue;
                }
                field_frame.prepare();
                fieldsRemaining.ptr().* = vs_main_beginGametimeFieldWait(v.g.vs_gametime_tickspeed().*);
                setPhase(.field_wait);
            },
            .story_wait, .field_wait, .room_fade_wait => {
                if (fieldsRemaining.ptr().* > 0) {
                    fieldsRemaining.ptr().* -= 1;
                    return;
                }
                vs_main_endGametimeFieldWait();
                if (phase == .story_wait) {
                    setPhase(.frame);
                    continue;
                }
                if (phase == .room_fade_wait) {
                    field_frame.draw(room_unload.fadeOrderingTable());
                    roomFadeBuffers.ptr().* -= 1;
                    if (roomFadeBuffers.ptr().* != 0) {
                        setPhase(.room_fade);
                    } else {
                        c.pc_room_load_begin();
                        fieldsRemaining.ptr().* = vs_main_beginGametimeFieldWait(0);
                        setPhase(.room_release_wait);
                    }
                } else {
                    finishFrame();
                }
            },
            .room_unload => {
                roomFadeBuffers.ptr().* = 2;
                setPhase(.room_fade);
            },
            .room_fade => {
                room_unload.prepareFade();
                field_frame.prepare();
                fieldsRemaining.ptr().* = vs_main_beginGametimeFieldWait(v.g.vs_gametime_tickspeed().*);
                setPhase(.room_fade_wait);
            },
            .room_release_wait => {
                if (fieldsRemaining.ptr().* > 0) {
                    fieldsRemaining.ptr().* -= 1;
                    return;
                }
                vs_main_endGametimeFieldWait();
                c.vs_field_unloadCurrentRoom();
                if (v.g.vs_battle_screenTransitionStep().* == 2) {
                    c.vs_field_releaseZoneData();
                    setPhase(.zone_load);
                } else {
                    setPhase(.room_load);
                }
            },
        }
    }
}

const btn = common.buttons;

// The buttons' names (common/buttons.zig) are the one table's (pc/src/pad_input.h PAD_*), bit for bit.
comptime {
    if (btn.l2 != c.PAD_L2) @compileError("buttons.l2 is not PAD_L2");
    if (btn.r2 != c.PAD_R2) @compileError("buttons.r2 is not PAD_R2");
    if (btn.l1 != c.PAD_L1) @compileError("buttons.l1 is not PAD_L1");
    if (btn.r1 != c.PAD_R1) @compileError("buttons.r1 is not PAD_R1");
    if (btn.triangle != c.PAD_TRIANGLE) @compileError("buttons.triangle is not PAD_TRIANGLE");
    if (btn.circle != c.PAD_CIRCLE) @compileError("buttons.circle is not PAD_CIRCLE");
    if (btn.cross != c.PAD_CROSS) @compileError("buttons.cross is not PAD_CROSS");
    if (btn.square != c.PAD_SQUARE) @compileError("buttons.square is not PAD_SQUARE");
    if (btn.select != c.PAD_SELECT) @compileError("buttons.select is not PAD_SELECT");
    if (btn.l3 != c.PAD_L3) @compileError("buttons.l3 is not PAD_L3");
    if (btn.r3 != c.PAD_R3) @compileError("buttons.r3 is not PAD_R3");
    if (btn.start != c.PAD_START) @compileError("buttons.start is not PAD_START");
    if (btn.up != c.PAD_UP) @compileError("buttons.up is not PAD_UP");
    if (btn.right != c.PAD_RIGHT) @compileError("buttons.right is not PAD_RIGHT");
    if (btn.down != c.PAD_DOWN) @compileError("buttons.down is not PAD_DOWN");
    if (btn.left != c.PAD_LEFT) @compileError("buttons.left is not PAD_LEFT");
}
