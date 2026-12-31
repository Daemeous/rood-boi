//! The event script's frame (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const psx = @import("common").psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");
const script_actors = @import("script_actors.zig");

/// A refused script (pc/src/event_scripts.h, which logged why) runs no step: the event goes on as one whose main thread
/// finished at once, so it ends the way every event ends: the field camera given back (a refused chain too: the
/// parent left that to it), the camera's moves awaited, the actors released. vs_event_initializeEventScriptData is not
/// called (there is no script to open); what it resets that the ending reads is reset here, and no thread is left.
/// A refused chain (`chained`) also lets go of what its parent held for it, as a chained scene's own ending does
/// (evt-0041's: the player's group flags 0x47 with its equipment bits kept, attached; the HUD shown): the parent
/// hid and stopped the player (group flags 0) and hid the HUD, and nothing else would give them back.
fn refuse(state: anytype, chained: bool) void {
    var i: usize = 0;
    while (i < 4) : (i += 1) v.g.vs_event_threadCursors()[i] = null;
    v.g.vs_event_skipState().* = 0;
    v.g.vs_event_isFieldCameraRestoreScripted().* = 0;
    v.g.vs_event_isMainThreadFinished().* = 1;
    if (v.g.vs_event_isChainedEventLoaded().* == 0 and v.g.vs_event_roomChangeState().* == 0) {
        c.vs_event_restoreEventFieldCamera(-1, -1);
    }
    if (chained) {
        const player: c_int = 0;
        const kept: c_uint = c.vs_actors_actorStateFlags(player) & 0x1800;
        c.vs_actors_setActorDetached(player, 0);
        c.vs_actors_setActorDisplayFlags(player, psx.conv(c_int, kept | 0x47));
        c.vs_actors_resetActorWeaponVisibilityBlend(player);
        _ = c.vs_battle_setUiHidden(0);
    }
    state.* = 4;
}

/// orig: vs_event_updateEventPlayback (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Runs the event script state machine (vs_event_playbackPhase): 0 idle; 1 waits for the start (vs_event_isStartConfirmed);
/// 2 opens the script (the room's, a door's, or loads an event file: 3 waits for the load; a door's and an event
/// file's compiled from their documents, the room's at the room load: pc/src/event_scripts.h; a refused one: refuse
/// below); else
/// runs the threads, the camera and the screen effects, and ends the script when its text is done.
/// Returns 0 when no script runs, else 2.
pub fn vs_event_updateEventPlayback() callconv(.c) c_int {
    const state = v.g.vs_event_playbackPhase();
    if (state.* == 0) return 0;
    if (state.* == 1) {
        if (v.g.vs_event_isStartConfirmed().* != 0) {
            state.* = 2;
            v.g.vs_event_isStartConfirmed().* = 0;
            script_actors.eventStarted();
            c.vs_event_startEventCamera();
            c.vs_actors_returnAllActorsToIdle();
            var i: usize = 0;
            while (i < 17) : (i += 1) v.g.vs_event_scriptControlledActors()[i] = 0;
            return 2;
        }
        return 0;
    }
    if (state.* == 2) {
        v.g.vs_event_isScriptBackdropEnabled().* = 0;
        v.g.vs_event_isChainedEventLoaded().* = 0;
        _ = c.pc_events_install_subroutine(0); // the layers as they stand now
        switch (@as(i16, @bitCast(v.g.vs_event_eventSource().*))) {
            1 => {
                // installed by the room load (load_mpd_cleared_script_door_sections.zig)
                c.vs_event_initializeEventScriptData(@ptrCast(v.g.vs_event_scriptBuffer().*));
                state.* = 4;
            },
            2 => {
                const script = c.pc_event_script(2, v.g._evtFile().*, @ptrCast(v.g._mpdRoomDoorSection().*), 0);
                if (script == null) {
                    refuse(state, false);
                    return 2;
                }
                c.vs_event_initializeEventScriptData(script);
                state.* = 4;
            },
            0 => {
                c.vs_event_queueEventScriptLoad(v.g._evtFile().*, v.g.vs_event_scriptBuffer().*);
                state.* = 3;
            },
            else => {},
        }
        return 2;
    }
    if (state.* == 3) {
        // the file is in (a read is in when it is queued); the step stays, as the original's poll
        c.vs_main_freeCdQueueSlot(v.g.vs_event_eventFileDiscRequest().*);
        v.g.vs_event_eventFileDiscRequest().* = 0;
        const chained = v.g.vs_event_isChainedEventLoaded().* != 0;
        if (chained) {
            // The chained file's bytes are not copied over: its document is compiled into the buffer below.
            c.vs_main_freeHeapR(v.g.vs_event_chainedEventBuffer().*);
            v.g.vs_event_isChainedEventLoaded().* = 0;
        }
        const script = c.pc_event_script(0, v.g._evtFile().*, @ptrCast(v.g.vs_event_scriptBuffer().*), 0x1800);
        if (script == null) {
            refuse(state, chained);
            return 2;
        }
        c.vs_event_initializeEventScriptData(script);
        state.* = 4;
        return 2;
    }
    c.vs_event_updateEventCameraOrigin();
    if (v.g.vs_event_isMainThreadFinished().* == 0) {
        const threads: [*c][*c]u8 = @ptrCast(v.g.vs_event_threadCursors());
        if (c.vs_event_executeScriptThread(threads, 0) != 0) {
            if (v.g.vs_event_isFieldCameraRestoreScripted().* == 0 and v.g.vs_event_isChainedEventLoaded().* == 0 and v.g.vs_event_roomChangeState().* == 0) {
                c.vs_event_restoreEventFieldCamera(-1, -1);
            }
            v.g.vs_event_isMainThreadFinished().* = 1;
        }
        var i: c_short = 1;
        while (i < 4) : (i += 1) {
            if (v.g.vs_event_threadCursors()[@intCast(i)] != null) _ = c.vs_event_executeScriptThread(threads + @as(usize, @intCast(i)), i);
        }
    }
    c.vs_event_updateEventCameraTracks();
    c.vs_event_updateEventScreenTransforms();
    c.vs_battle_applyCameraState();
    c.vs_event_updateEventImageTweens();
    c.vs_event_updateEventWeatherTween();
    if (v.g.vs_event_isScanlineOverlayEnabled().* != 0) c.vs_event_drawEventScanlineOverlay();
    if (v.g.vs_event_isMainThreadFinished().* != 0 and psx.conv(u8, c.vs_event_eventCameraCompletionMask()) == 0xFF) {
        if (v.g.vs_event_isChainedEventLoaded().* != 0) {
            state.* = 3;
            v.g.vs_event_eventSource().* = 0;
        } else {
            c.vs_event_releaseScriptActorControl();
            script_actors.eventEnded();
            state.* = 0;
        }
        v.g.vs_event_isMainThreadFinished().* = 0;
    }
    return 2;
}
