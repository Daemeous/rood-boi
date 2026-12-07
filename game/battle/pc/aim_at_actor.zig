//! Aiming at an actor (D2: 72B70.s; oracle pc/src/battle_movement.c).
const ai = @import("views_71618");
const c = @import("c_battle_movement");
const v = @import("views_battle_movement");
const psx = @import("common").psx;
const words = @import("../actor_words.zig");

/// orig: vs_battle_aiTrackActorPosition (pc/src/battle_movement.c)
/// Aims at actor `id`'s position (0x17C/0x180) and tile (0x168); on a plan
/// (vs_battle_aiUpdateTargetFacing) enters mode 6.
pub fn aimAtActor(state: *ai.vs_battle_aiState, id: c_int) callconv(.c) c_int {
    const model = words.body(psx.at(v.g.vs_actors_actorRecords(), id).*.?);
    state.moveX = model.position.vx;
    state.moveZ = model.position.vz;
    state.destination168.destination = words.tileWord(model);
    return if (c.vs_battle_aiUpdateTargetFacing(state, id) != 0) c.vs_battle_aiSetMovementBehavior(state, 6) else 0;
}
