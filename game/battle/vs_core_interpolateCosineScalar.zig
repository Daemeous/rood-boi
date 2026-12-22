//! Eased interpolation between two values (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const fixed_angle = @import("common").fixed_angle;
const c = @import("c_5BF94");

/// orig: vs_core_interpolateCosineScalar (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// from + (to - from) * (4096 - rcos(step * 2048 / steps)) / 8192.
/// orig: vs_effects_interpolateCameraCosine (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// vs_effects_interpolateCameraCosine is the same code (Interpolates from arg0 to arg1 by 4096 - cos of the angle arg3 / arg2 (scaled to 4096 per turn)).
pub fn vs_core_interpolateCosineScalar(from: c_int, to: c_int, steps: c_int, step: c_int) callconv(.c) c_int {
    const weight = 4096 -% fixed_angle.cosineQ12(@divTrunc(@divTrunc(step *% 4096, 2), steps));
    return from +% @divTrunc((to -% from) *% weight, 4096 * 2);
}
