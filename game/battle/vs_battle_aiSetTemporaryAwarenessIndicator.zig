//! Stores a temporary awareness marker and its duration.
const common = @import("common");
const psx = common.psx;
const v = @import("views_6FA60");

/// orig: vs_battle_aiSetTemporaryAwarenessIndicator (pc/src/game/BATTLE/BATTLE.PRG/6FA60.c)
/// Keeps the marker active for the requested number of frames.
pub fn vs_battle_aiSetTemporaryAwarenessIndicator(block: ?*v.vs_battle_aiState, wide: c_int, narrow: c_int) callconv(.c) void {
    const state = block.?;
    state.awarenessMarker = psx.conv(u16, wide);
    state.awarenessFramesRemaining = psx.conv(u8, narrow);
}
