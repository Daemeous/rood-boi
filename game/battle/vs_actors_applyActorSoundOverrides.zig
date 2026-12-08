//! Updates slot `slot`'s status record from a 4-byte update: its kind and the two
//! bytes it replaces (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_actors_applyActorSoundOverrides (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Stores an update into the status record of slot `arg0`, from its kind and the record it replaces.
pub fn vs_actors_applyActorSoundOverrides(arg0: c_int, arg1: ?*v.D_800F4538_unk64) callconv(.c) void {
    const t: *v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), arg0).* orelse return;
    const update: *v.D_800F4538_unk64 = arg1.?;
    const a2: c_int = update.unk0;

    if (a2 == 0) {
        t.actorSoundOverride.unk1 = 0;
        t.actorSoundOverride.unk2 = 0;
    } else if (a2 == 1) {
        if (update.unk3 == 0) {
            t.actorSoundOverride = update.*;
        } else {
            var sp10: c_int = undefined;
            var sp14: c_int = undefined;

            t.actorSoundOverrideTarget = update.*;
            t.actorSoundOverride.unk3 = update.unk3;
            const v1: c_int = t.actorSoundOverride.unk0;

            if (v1 == 0) {
                c.vs_audio_actorSoundPanAndVolume(arg0, &sp10, &sp14, arg0);
                t.actorSoundOverride.unk1 = psx.conv(u8, sp10);
                t.actorSoundOverride.unk2 = psx.conv(u8, sp14);
            } else if (v1 == a2) {
                c.vs_audio_actorSoundPanAndVolume(arg0, &sp10, &sp14, arg0);
                if (t.actorSoundOverride.unk1 == 0) {
                    t.actorSoundOverride.unk1 = psx.conv(u8, sp10);
                }
                if (t.actorSoundOverride.unk2 == 0) {
                    t.actorSoundOverride.unk2 = psx.conv(u8, sp14);
                }
            } else if (v1 == 2) {
                t.actorSoundOverride.unk1 = 0x80;
                t.actorSoundOverride.unk2 = psx.conv(u8, a2);
            }
            if (update.unk1 == 0) {
                t.actorSoundOverride.unk1 = 0;
            }
            if (update.unk2 == 0) {
                t.actorSoundOverride.unk2 = 0;
            }
        }
    }
    t.actorSoundOverride.unk0 = update.unk0;
}
