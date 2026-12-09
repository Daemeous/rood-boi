//! Movement dispatch by priority state (D2: 7C7E0.s; oracle pc/src/battle_movement.c).
const ai = @import("views_71618");
const c = @import("c_battle_movement");

/// orig: vs_battle_aiDispatchAiLocomotionMode (pc/src/battle_movement.c)
/// Dispatches `angle` through the six movement functions (jtbl_800F1740) by
/// priority state (0x125) * 2 + `kind`. An index past the table is reported
/// as the original does; its call through the missing entry is not ported.
pub fn dispatchMovement(state: *ai.vs_battle_aiState, kind: c_int, angle: c_int) callconv(.c) void {
    const index: c_uint = @as(c_uint, state.locomotionMode) *% 2 +% @as(c_uint, @bitCast(kind));
    switch (index) {
        0 => c.vs_battle_aiMoveActorTowardDestinationTile(state, angle),
        1 => c.vs_battle_aiBeginAiGroundMovement(state, angle),
        2 => c.vs_battle_aiUpdateFlightMovement(state, angle),
        3 => c.vs_battle_aiUpdateFlightDirectionalMovement(state, angle),
        4 => c.vs_battle_aiMoveToRadialDestination(state, angle),
        5 => c.vs_battle_aiMoveAwayFromReference(state, angle),
        else => c.pc_unimplemented("actor movement dispatch index"),
    }
}
