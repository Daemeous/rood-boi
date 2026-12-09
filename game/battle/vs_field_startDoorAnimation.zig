//! Activates a room section and its paired section, then runs the common tail (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_startDoorAnimation (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Plays the section's sounds, locks it, locks the paired section when it has one, then runs the common tail.
pub fn vs_field_startDoorAnimation(arg0: ?*v._mpdRoomSectionA) callconv(.c) c_int {
    const section = arg0.?;

    if (section.interaction.door.isOpen == 0) {
        c.vs_main_playSfxDefault(0x7E, 0x1D);
        c.vs_main_playSfxDefault(0x7E, 0x1E);
    } else {
        c.vs_main_playSfxDefault(0x7E, 0x16);
        c.vs_main_playSfxDefault(0x7E, 0x17);
    }
    _ = c.vs_field_startRoomEffect(@as(c_int, section.trigger.lockState.lock.effectId));
    if (section.interaction.door.isOpen != 0) {
        c.vs_field_toggleDoorCollision(psx.cptr(c._mpdRoomSectionA, section));
    }
    if (section.linkedLockIndex != -1) {
        const temp_s0 = psx.get(v.g.vs_battle_roomData().sectionA).?;
        // The index is re-read from the section at each use, as the C re-reads it after calls.
        if (psx.at(temp_s0, section.linkedLockIndex).trigger.parameter.activation != 0) {
            _ = c.vs_field_startRoomEffect(@as(c_int, psx.at(temp_s0, section.linkedLockIndex).trigger.lockState.lock.effectId));
            if (psx.at(temp_s0, section.linkedLockIndex).interaction.door.isOpen != 0) {
                c.vs_field_toggleDoorCollision(psx.cptr(c._mpdRoomSectionA, psx.at(temp_s0, section.linkedLockIndex)));
            }
            psx.at(temp_s0, section.linkedLockIndex).isTriggered = 1;
        }
    }
    c.vs_field_queueGimmickAnimation(1, psx.cptr(c._mpdRoomSectionA, section));
    return 1;
}
