//! Toggles a room section and its linked section (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_finishDoorAnimation (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Toggles a room section and its linked section, returning 0 if the section's lock is held.
pub fn vs_field_finishDoorAnimation(arg0: ?*v._mpdRoomSectionA) callconv(.c) c_int {
    const section = arg0.?;
    if (c.vs_field_isRoomEffectActive(@as(c_int, section.trigger.lockState.lock.effectId)) != 0) {
        return 0;
    }
    if (section.interaction.door.isOpen == 0) {
        c.vs_field_toggleDoorCollision(psx.cptr(c._mpdRoomSectionA, section));
    }
    section.isTriggered = 0;
    section.interaction.door.isOpen = psx.conv(i16, @as(c_int, @intFromBool(section.interaction.door.isOpen == 0)));
    if (section.linkedLockIndex != -1) {
        const p = psx.get(v.g.vs_battle_roomData().sectionA).?;
        if (psx.at(p, section.linkedLockIndex).trigger.parameter.activation != 0) {
            if (psx.at(p, section.linkedLockIndex).interaction.door.isOpen == 0) {
                c.vs_field_toggleDoorCollision(psx.cptr(c._mpdRoomSectionA, psx.at(p, section.linkedLockIndex)));
            }
            psx.at(p, section.linkedLockIndex).interaction.door.isOpen = psx.conv(i16, @as(c_int, @intFromBool(psx.at(p, section.linkedLockIndex).interaction.door.isOpen == 0)));
            psx.at(p, section.linkedLockIndex).isTriggered = 0;
        }
    }
    return 1;
}
