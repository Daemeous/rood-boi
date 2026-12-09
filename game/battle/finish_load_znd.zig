//! Finishes loading a zone file (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");


fn musicFadeEnabled() bool {
    return v.g._zoneContext().musicFadeEnabled != 0;
}

const pendingMusicId = psx.Global(c_int, "vs_field_pendingZoneMusicId");
const pendingMusicSlot = psx.Global(c_int, "vs_field_pendingZoneMusicSlot");

pub fn begin(id: c_int) void {
    const zone = v.g._zoneContext();
    pendingMusicId.ptr().* = 0;
    if (psx.get(zone.zndCdFile) == null) {
        loadZnd(id);
    }
    // ROOD_PC: while the old music fades out under this wait (loadZnd's fade, or the door's earlier one) the waits are heard: on an audio
    // device they stay real vblanks (pc/src/game/SLUS_010.40/main.c pc_room_load_audible).
    const musicOn = musicFadeEnabled();
    const heard = musicOn and c.vs_main_getCurrentMusicId() != psx.at(psx.GlobalMany(u8, "vs_field_zoneMusicIds").ptr(), id).*;
    c.pc_load_mark(if (heard) "znd wait (music fades)" else "znd wait");
    if (heard) c.pc_room_load_audible(1);
}

pub fn loaded() bool {
    return c.vs_main_cdSlotLoaded(@ptrCast(psx.get(v.g._zoneContext().zndCdFile).?)) != 0;
}

/// orig: _finishLoadZnd (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Queues zone file `id` unless one is queued, waits for it, frees its queue slot, hands its enemies, textures and
/// map list to their loaders, frees it, and switches the music to the zone's (when the music is on, vs_audio_zoneMusicSwitchEnabled).
pub fn finishLoadZnd(_: c_int) callconv(.c) void {
    const zone = v.g._zoneContext();
    const musicOn = musicFadeEnabled();
    c.pc_room_load_audible(0);
    c.pc_load_mark("znd wait done");
    c.vs_main_freeCdQueueSlot(@ptrCast(@alignCast(psx.get(zone.zndCdFile))));
    psx.put(&zone.zndCdFile, null);
    if (v.g.vs_state_sceneTimer().resetScope == 1) {
        c.vs_state_resetSceneTimer();
    }
    const header = psx.get(zone.zndData).?;
    var znd: c.vs_znd_file = undefined;
    c.vs_znd_decode(&znd, header);
    c._loadZndEnemies(@ptrCast(@alignCast(znd.enemies.data)), znd.enemies.size);
    c._loadZndTims(znd.tims.data);
    c._loadMpdLbas(znd.mpd.data, znd.mpd.size);
    const musicId = znd.musicId;
    c.vs_main_freeHeapR(header);
    psx.put(&zone.zndData, null);
    if (v.g.vs_main_startState().* == 1) {
        c.vs_state_scriptFlagsResetZone(1);
    } else {
        c.vs_state_scriptFlagsResetZone(0);
    }
    if (c.vs_main_getCurrentMusicId() != musicId) {
        if (musicOn) {
            c.vs_main_stopMusic();
            var i: c_int = 0;
            while (i < 4) {
                i += 1; // i < 4
                _ = c.vs_main_freeMusic(i);
            }
            zone.musicSlot = 0;
            if (musicId != 0) {
                pendingMusicId.ptr().* = musicId;
                pendingMusicSlot.ptr().* = -1;
                c.vs_main_loadSoundFile(musicId);
                return;
            }
        }
    }
    finishZoneMusic(musicId);
}

fn finishZoneMusic(musicId: c_int) void {
    const zone = v.g._zoneContext();
    zone.musicId = musicId;
    zone.musicFadeEnabled = 1;
    zone.reserved38 = 0;
}

pub fn stepMusicLoad() bool {
    const musicId = pendingMusicId.ptr().*;
    if (musicId == 0)
        return true;
    if (pendingMusicSlot.ptr().* == -1) {
        if (c.vs_main_processSoundQueue() != 0)
            return false;
        pendingMusicSlot.ptr().* = c.vs_main_loadMusicSlot(musicId, 3);
    }
    const slot = pendingMusicSlot.ptr().*;
    if (slot != 0 and c.vs_main_clearMusicLoadSlot(3) != 0)
        return false;

    v.g._zoneContext().musicSlot = slot;
    pendingMusicId.ptr().* = 0;
    finishZoneMusic(musicId);
    return true;
}

/// orig: _loadZnd (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Queues zone file `id` (vs_main_zndFiles) into a fresh heap block, the slot and block kept in _zoneContext
/// (vs_main_nop9 notes a slot or block still held); with music on (musicFadeEnabled), stops the current music when the
/// zone's (vs_field_zoneMusicIds) differs. Static in the C: ported with each caller (PORTING.md §13).
fn loadZnd(id: c_int) void {
    const zone = v.g._zoneContext();
    const files = psx.Global([256]c.vs_main_AssetFile, "vs_main_zndFiles").ptr();
    const file = psx.at(files, id);
    if (psx.get(zone.zndCdFile) != null) {
        c.vs_main_nop9(0x87, 0);
    }
    psx.put(&zone.zndCdFile, @as(?*v.vs_main_CdQueueSlot, @ptrCast(@alignCast(c.vs_main_allocateAssetSlot(file.asset, file.size)))));
    if (psx.get(zone.zndData) != null) {
        c.vs_main_nop9(0x88, 0);
    }
    psx.put(&zone.zndData, c.vs_main_allocHeapR(psx.conv(c_uint, file.size)));
    c.vs_main_cdEnqueuePriority(@ptrCast(@alignCast(psx.get(zone.zndCdFile))), psx.get(zone.zndData));
    if (musicFadeEnabled()) {
        const music: c_int = psx.at(psx.GlobalMany(u8, "vs_field_zoneMusicIds").ptr(), id).*;
        if (c.vs_main_getCurrentMusicId() != music) {
            _ = c.vs_audio_fadeMusicSlotVolume(v.g.vs_main_soundData().currentMusicSlot, 0, 0x78);
        }
    }
}
