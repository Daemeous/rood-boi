//! Two-step battle call sequence that stops at the first negative result (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c).
const c = @import("c_38C1C");

/// orig: vs_actors_getBoneEndpointByLimb (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c)
/// Runs vs_actors_findBoneIndex then vs_actors_computeBoneEndpoint, returning the first negative result, else 0.
pub fn vs_actors_getBoneEndpointByLimb(arg0: c_int, arg1: c_int, arg2: [*c]c_ushort, arg3: c_int) callconv(.c) c_int {
    var result: c_int = c.vs_actors_findBoneIndex(arg0, arg1, 2);

    if (result < 0) {
        return result;
    }

    result = c.vs_actors_computeBoneEndpoint(arg0, result, arg2, arg3);

    if (result < 0) {
        return result;
    }

    return 0;
}
