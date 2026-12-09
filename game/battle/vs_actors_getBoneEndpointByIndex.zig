//! Battle helper at 38C1C.c: forwards to vs_actors_computeBoneEndpoint and keeps only a negative result.
const c = @import("c_38C1C");

/// orig: vs_actors_getBoneEndpointByIndex (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c)
/// Calls vs_actors_computeBoneEndpoint with the same arguments and returns its result if negative, else 0.
pub fn vs_actors_getBoneEndpointByIndex(arg0: c_int, arg1: c_int, arg2: [*c]c_ushort, arg3: c_int) callconv(.c) c_int {
    const result = c.vs_actors_computeBoneEndpoint(arg0, arg1, arg2, arg3);

    if (result < 0) {
        return result;
    }

    return 0;
}
