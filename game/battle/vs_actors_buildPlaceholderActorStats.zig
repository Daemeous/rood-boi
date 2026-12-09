//! Clears a battle slot's stats block and sets its flags (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_actors_buildPlaceholderActorStats (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Resets a battle slot and copies its placeholder name. Mode selects the flag bit.
pub fn vs_actors_buildPlaceholderActorStats(arg0: c_int, arg1: c_int) callconv(.c) void {
    const temp_s1 = psx.at(v.g.vs_battle_actors(), arg0).*.?;
    const temp_s0 = psx.get(temp_s1.stats).?;

    c.vs_main_bzero(temp_s0, @sizeOf(v.vs_battle_actor2));

    temp_s0.maxHP = 1;
    temp_s0.currentHP = 1;

    for (&temp_s0.name, psx.Global([24]u8, "pc_placeholder_actor_name").ptr()) |*target, byte| {
        target.* = @bitCast(byte);
    }

    switch (@as(c_int, arg1) & 0xFF) {
        1 => {
            psx.setBits(temp_s0, "cancelsHitResults", 1);
            c.vs_battle_setActorMarker(arg0, 8);
        },
        2, 4 => {
            psx.setBits(temp_s0, "cancelsHitResults", 0);
        },
        else => {
            psx.setBits(temp_s0, "cancelsHitResults", 1);
        },
    }
    temp_s1.roomSpawnIndex = 0x80;
    temp_s1.killCounted = 0;
    temp_s1.defeated = 0;
    temp_s0.actorId = 0x80;
}
