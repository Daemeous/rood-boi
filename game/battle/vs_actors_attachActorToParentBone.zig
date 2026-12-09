//! Resets a battle actor slot's placement and re-links it to its parent slot (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const v = @import("views_30DB0");

/// orig: vs_actors_attachActorToParentBone (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Re-links actor slot `arg0` under parent slot `arg1` (kind `arg2`) and zeroes its position, pitch, roll and flag bit.
pub fn vs_actors_attachActorToParentBone(arg0: c_int, arg1: c_int, arg2: c_int, _: c_int) callconv(.c) void {
    const temp_a0: *v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), arg0).*.?;

    if (arg1 != -1) {
        if (temp_a0.instance.attachParent != 0xFF) {
            if (psx.at(v.g.vs_actors_actorRecords(), @as(c_int, temp_a0.instance.attachParent)).*) |other| {
                psx.setBits(other, "attachedChildCount", psx.conv(u2, @as(c_int, psx.getBits(other, "attachedChildCount")) -% 1));
            }
        }
        temp_a0.instance.attachParent = psx.conv(u8, arg1);
        temp_a0.instance.attachment.attachBone = psx.conv(u8, arg2);
    }

    // The C stores 4-byte zeros over the SVECTOR halves (vx/vy, then vz/pad), and over pitch with facing, and roll with the halfword after it.
    temp_a0.instance.position.vx = 0;
    temp_a0.instance.position.vy = 0;
    temp_a0.instance.position.vz = 0;
    temp_a0.instance.position.pad = 0;
    temp_a0.instance.translationFrames = 0;
    temp_a0.instance.pitch = 0;
    temp_a0.instance.facing = 0;
    temp_a0.instance.roll = 0;
    temp_a0.instance.reserved2a = 0;
    temp_a0.instance.turnFrames = 0;
    psx.setBits(&temp_a0.instance, "isAttached", 1);
}
