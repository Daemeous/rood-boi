//! Sets a text box's flags and indent from a script command (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const psx = @import("common").psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_scriptSetDialogSpeaker (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Reads a short at script offset 2 and sets text box (byte 1 & 0xF)'s unk0_24 and speakerAnimation from it and byte 1.
pub fn vs_event_scriptSetDialogSpeaker(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    const temp_s0: u16 = psx.conv(u16, c.vs_battle_getShort(arg0 + 2));
    const temp_s1: *align(1) v.vs_battle_textBox = @ptrCast(c.vs_battle_getTextBox(@as(c_int, arg0[1]) & 0xF).?);

    const var_a0: c_int = if (temp_s0 < 0x2000)
        psx.conv(c_int, c.vs_event_resolveScriptActorReference(temp_s0))
    else
        0x20;

    psx.setBits(&temp_s1.flags.frame, "speakerTexture", psx.conv(u6, var_a0));
    temp_s1.speakerAnimation = psx.conv(i16, @as(c_int, arg0[1]) >> 4);
    return 0;
}
