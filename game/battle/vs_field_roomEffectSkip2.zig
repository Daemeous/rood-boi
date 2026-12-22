//! Stub returning 0 for two unused arguments (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const v = @import("views_2842C");

/// orig: vs_field_roomEffectSkip2 (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Does nothing and returns 0; both arguments are unused.
/// orig: vs_field_roomEffectSkip11 (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// vs_field_roomEffectSkip11 is the same code (Does nothing with its two arguments and returns 0).
pub fn vs_field_roomEffectSkip2(_: ?*v.func_80092F74_t, _: ?*v.vs_field_RoomEffectCommand) callconv(.c) c_int {
    return 0;
}
