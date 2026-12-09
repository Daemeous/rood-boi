//! Battle state byte machine: settles a 2-bit-per-step flag word into a
//! state byte (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");

/// orig: vs_battle_finalizeActionHit (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Advances the hit state from the effect flags, or from the status masks when those flags are zero.
pub fn vs_battle_finalizeActionHit(arg0: ?*v.func_80085A34_t) callconv(.c) void {
    const state = arg0.?;
    if (state.kind == 0) {
        if (state.hitThreshold == 0xFF) {
            state.hitThreshold = 0;
        }
        if (state.impactKind == 6) {
            var bits: c_uint = psx.conv(c_uint, state.effectFlags);
            if (bits != 0) {
                // Nine 2-bit digits, lowest first; digit 0 leaves the state alone.
                var i: c_int = 0;
                while (i < 9) : ({
                    bits /= 4;
                    i += 1;
                }) {
                    switch (bits & 3) {
                        2 => {
                            state.impactKind = 5;
                            return;
                        },
                        1 => {
                            state.impactKind = 0;
                            return;
                        },
                        3 => {
                            state.impactKind = 1;
                            return;
                        },
                        else => {},
                    }
                }
            } else if ((state.inflictStatuses | state.removeStatuses) == 0) {
                state.impactKind = 4;
                state.hitThreshold = 0;
            }
        }
    }
}
