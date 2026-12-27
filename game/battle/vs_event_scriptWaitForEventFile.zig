//! Battle check on the event file's disc read vs_event_eventFileDiscRequest (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_scriptWaitForEventFile (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Returns 1 while the event file's read is held and not yet in, else 0.
pub fn vs_event_scriptWaitForEventFile(_: [*c]u8, _: c_short) callconv(.c) c_int {
    const read = v.g.vs_event_eventFileDiscRequest().*;
    if (read != 0 and c.vs_main_cdSlotLoaded(read) == 0) return 1;
    return 0;
}
