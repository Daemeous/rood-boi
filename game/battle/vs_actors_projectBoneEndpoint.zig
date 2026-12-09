//! Passes a guest pointer through to vs_actors_getBoneScreenPosition and reports only its failures (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const c = @import("c_30DB0");

/// orig: vs_actors_projectBoneEndpoint (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Calls vs_actors_getBoneScreenPosition with arg2 as a guest address; returns its result if negative, else 0.
pub fn vs_actors_projectBoneEndpoint(arg0: c_int, arg1: c_int, arg2: [*c]c_int, arg3: c_int) callconv(.c) c_int {
    const result = c.vs_actors_getBoneScreenPosition(arg0, arg1, arg2, arg3);
    if (result < 0) {
        return result;
    }
    return 0;
}
