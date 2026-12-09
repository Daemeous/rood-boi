//! Battle unit 38C1C: chains two calls and returns the first negative status, else 0.
const c = @import("c_38C1C");

/// orig: vs_actors_getBoneEndpointByTag (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c)
/// Runs vs_actors_findBoneIndex, then vs_actors_computeBoneEndpoint on its result; returns the first negative status, else 0.
pub fn vs_actors_getBoneEndpointByTag(arg0: c_int, arg1: c_int, arg2: [*c]c_ushort, arg3: c_int) callconv(.c) c_int {
    var var_v0: c_int = c.vs_actors_findBoneIndex(arg0, arg1, 1);

    if (var_v0 < 0) {
        return var_v0;
    }

    var_v0 = c.vs_actors_computeBoneEndpoint(arg0, var_v0, arg2, arg3);

    if (var_v0 < 0) {
        return var_v0;
    }

    return 0;
}
