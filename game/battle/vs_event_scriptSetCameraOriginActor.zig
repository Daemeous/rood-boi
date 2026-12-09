//! An event script opcode (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const psx = @import("common").psx;
const c = @import("c_4A0A8");

/// orig: vs_event_scriptSetCameraOriginActor (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Resolves the script's actor reference getShort(script + 1) and hands it to vs_event_setCameraOriginStep.
pub fn vs_event_scriptSetCameraOriginActor(script: [*c]u8, _: c_short) callconv(.c) c_int {
    c.vs_event_setCameraOriginStep(psx.conv(u16, c.vs_event_resolveScriptActorReference(psx.conv(u16, c.vs_battle_getShort(script + 1)))));
    return 0;
}
