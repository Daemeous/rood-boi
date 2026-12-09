//! Takes the next byte from a counted byte queue (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_4A0A8");

/// orig: vs_event_nextScriptSelectedActor (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Pops the next byte of a counted queue, or returns 1 when the count is zero.
pub fn vs_event_nextScriptSelectedActor(arg0: ?*v.vs_event_ActorSelection) callconv(.c) c_ushort {
    const q = arg0.?;
    if (q.remainingCount == 0) {
        return 1;
    }

    q.remainingCount -%= 1;
    // The index is the read position before the increment; it may pass the 22-byte array's end, as the C does.
    const idx: c_uint = q.cursor;
    q.cursor +%= 1;
    return psx.conv(c_ushort, psx.at(&q.actorIds, idx).*);
}
