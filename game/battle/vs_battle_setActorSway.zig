//! Sets a battle actor's flag and counter from a slot of the actor table
//! (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const v = @import("views_30DB0");

/// orig: vs_battle_setActorSway (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Clears flag 21 of the actor in slot `arg0`; a nonzero `arg1` instead resets counter 1802 and sets it from `arg1`.
pub fn vs_battle_setActorSway(arg0: c_int, arg1: c_int) callconv(.c) void {
    // The C indexes the slot table without a bound check: psx.at keeps that.
    if (psx.at(v.g.vs_actors_actorRecords(), arg0).*) |temp_a2| {
        if (arg1 == 0) {
            psx.setBits(temp_a2, "isSwaying", 0);
        } else {
            temp_a2.textureAnimationFrames[0] = 0;
            psx.setBits(temp_a2, "isSwaying", 1);
            temp_a2.textureAnimationFrames[1] = psx.conv(u8, @as(c_int, arg1) *% 2);
            psx.setBits(temp_a2, "swayReturning", 0);
        }
    }
}
