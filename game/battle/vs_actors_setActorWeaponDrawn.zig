//! Weapon draw and sheathe for a battle entity (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const v = @import("views_30DB0");
const weapon_records = @import("weapon_records.zig");
const c = @import("c_30DB0");

/// orig: vs_actors_setActorWeaponDrawn (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Draws (arg1 != 0) or sheathes entity arg0's weapon; mode 2 only sets its weapon models.
pub fn vs_actors_setActorWeaponDrawn(arg0: c_int, arg1: c_int, arg2: c_int) callconv(.c) void {
    const entity = psx.at(v.g.vs_actors_actorRecords(), arg0).* orelse return;

    if (arg2 == 2) {
        psx.setBits(&entity.instance, "weaponDrawn", psx.conv(u1, arg1));
        var i: c_int = 0;
        while (i < 2) : (i += 1) {
            const model = weapon_records.of(v.g.vs_battle_wepModels(), arg0, i) orelse continue;
            if (arg1 != 0) {
                model.scale = 0x40;
                model.scaleTarget = 0x40;
                psx.setBits(model, "shown", 1);
            } else {
                model.scale = 0;
                model.scaleTarget = 0;
                psx.setBits(model, "shown", 0);
            }
        }
        return;
    }

    var var_s2: c_int = 5;
    var temp_s1: c_int = undefined;
    if (arg2 != 0) {
        var_s2 = 16;
        temp_s1 = @as(c_int, v.g.vs_actors_drawnWeaponAnimationBases()[@as(usize, entity.sequenceModelId)]);
    } else {
        temp_s1 = @as(c_int, v.g.vs_actors_sheathedWeaponAnimationBases()[@as(usize, entity.sequenceModelId)]);
    }

    if (@as(c_int, c.vs_event_eventPlaybackState()) == 4) {
        psx.setBits(&entity.instance, "weaponDrawn", psx.conv(u1, arg1));
        _ = c.vs_actors_playActorAnimation(arg0, 1, 0, 16);
        return;
    }

    if (arg1 != @as(c_int, psx.getBits(&entity.instance, "weaponDrawn"))) {
        if (arg1 == 0) {
            if (entity.modelId == 0) {
                c.vs_audio_playActorSoundPair(@ptrCast(entity), temp_s1 +% 1, 0);
            }

            _ = c.vs_actors_playActorAnimation(arg0, arg2 *% 2 +% 10, 0, var_s2);

            psx.setBits(entity, "actionLocked", 1);
            psx.setBits(&entity.instance, "weaponDrawn", 0);

            _ = c.vs_actors_queueActorAnimation(arg0, 1, 16, 0);
        } else {
            if (entity.modelId == 0) {
                c.vs_audio_playActorSoundPair(@ptrCast(entity), temp_s1, 0);
            }

            psx.setBits(&entity.instance, "weaponDrawn", psx.conv(u1, arg1));

            _ = c.vs_actors_playActorAnimation(arg0, arg2 *% 2 +% 9, 0, var_s2);

            psx.setBits(entity, "actionLocked", 1);

            _ = c.vs_actors_queueActorAnimation(arg0, 1, 16, 0);
        }
    }
}
