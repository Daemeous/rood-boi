//! Approach point refresh while approaching (D2: 7BDD4.s; oracle pc/src/battle_movement.c).
const ai = @import("views_71618");
const c = @import("c_battle_movement");

/// orig: vs_battle_aiRefreshAiTargetTileWhenTracking (pc/src/battle_movement.c)
/// Refreshes the approach point (vs_battle_aiRefreshAiTargetTile) while in approach mode (0x89 == 1).
pub fn refreshApproachPointIfApproaching(state: *ai.vs_battle_aiState) callconv(.c) void {
    if (state.requestedMovementMode == 1) c.vs_battle_aiRefreshAiTargetTile(state);
}
