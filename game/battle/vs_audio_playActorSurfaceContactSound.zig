//! Chooses the marker id for an actor from its room or enemy class, then hands it to vs_audio_playActorModelSound (pc/src/game/BATTLE/BATTLE.PRG/44F14.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_44F14");
const c = @import("c_44F14");

/// orig: vs_audio_playActorSurfaceContactSound (pc/src/game/BATTLE/BATTLE.PRG/44F14.c)
/// Picks the id for an actor's marker from its room or enemy class, adjusts it by the variant, and draws it through vs_audio_playActorModelSound.
pub fn vs_audio_playActorSurfaceContactSound(arg0: c_int, arg1: ?*v.D_800F4538_t, arg2: c_int) callconv(.c) void {
    const a = arg1.?;

    if (psx.conv(u8, @as(c_int, a.animationId) -% 0xCA) < 18) {
        return;
    }
    if (arg0 == 1) {
        return;
    }

    var id: c_int = undefined;
    if (psx.getBits(a, "supportGimmick") != 0) {
        // The int at 0x5AC (the C's *((int*)&commonEntryCount - 2)): its top nibble is supportGimmick.
        const k = c.vs_field_findTopGimmickAtTile(a.instance.currentTileX, a.instance.currentTileZ, 1);
        const e = psx.at(v.g.vs_field_gimmickInstances(), k).*.?;
        const actorId = psx.getBits(&e.modelData.object.info, "actorId");
        id = @as(c_int, v.g.vs_audio_objectSurfaceSoundIds()[actorId]);
    } else {
        var floor: c_int = a.instance.currentTileLayer;
        id = 0xD;
        if (a.contactKind != 0) {
            floor = a.contactKind;
        }
        const room = c.vs_field_collisionCellAt(a.instance.currentTileX, a.instance.currentTileZ, floor);
        if (room) |r| {
            const rv: *v._mpdRoomSection3 = @ptrCast(r);
            id = @as(c_int, v.g.vs_field_tileSurfaceIds()[psx.getBits(rv, "unk0_0")]);
        }
    }

    if (arg2 == 0x41) {
        id +%= 0x10;
    } else if (arg2 == 0x42) {
        id +%= 0x18;
    } else {
        var sp10: c_int = undefined;
        var sp14: c_int = undefined;
        c.vs_effects_roomWeatherStateOf(&sp10, &sp14);
        if (sp14 >= 6 and sp10 > 0 and sp10 < 3) {
            id +%= 8;
        }
    }

    c.vs_audio_playActorModelSound(@ptrCast(&a.instance), id);
}
