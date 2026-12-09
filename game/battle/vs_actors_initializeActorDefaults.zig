//! Sets an actor slot's defaults (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_actors_initializeActorDefaults (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Actor `id` gets its id, modelId (arg1), bladeId/shieldId (arg2, arg3) and allegiance: 1 for the player, 2 for slot 1,
/// else from arg4's low bits (1: 4 with the weapon drawn, 0: 2, 2 or 3: 8); interactionFlags from arg4's bits 2..4; its stats
/// 100 HP and MP, no risk, the movement/gait and walk/run pairs (16/32 for modelId 41, 2/8 for 48, else 2/4; 9/18) and range 5/4/5.
pub fn vs_actors_initializeActorDefaults(id: c_uint, arg1: c_int, arg2: c_int, arg3: c_int, arg4: c_int) callconv(.c) void {
    const actor = v.g.vs_battle_actors()[id].?;
    const stats = psx.get(actor.stats).?;
    actor.id = @bitCast(id);
    actor.modelId = psx.conv(u16, arg1);
    actor.subType = 0;
    actor.bladeId = psx.conv(u8, arg2);
    actor.shieldId = psx.conv(u8, arg3);
    actor.weaponDrawn = 0;
    switch (id) {
        0 => actor.allegiance = 1,
        1 => actor.allegiance = 2,
        else => switch (arg4 & 3) {
            1 => {
                actor.allegiance = 4;
                actor.weaponDrawn |= 1;
                c.vs_actors_setActorWeaponDrawn(@bitCast(id), 1, 0);
            },
            0 => actor.allegiance = 2,
            2, 3 => actor.allegiance = 8,
            else => unreachable, // arg4 & 3
        },
    }
    actor.interactionFlags = psx.conv(u8, arg4 & 0x1C);
    actor.lastTriggerTile.u8[3] = 0;
    actor.lastTriggerTile.u8[2] = 0;
    actor.lastTriggerTile.u8[1] = 0;
    actor.lastTriggerTile.u8[0] = 0;
    actor.facing = 0;
    actor.commandState = 0;
    stats.maxHP = 100;
    stats.currentHP = 100;
    stats.maxMP = 100;
    stats.currentMP = 100;
    stats.risk = 0;
    stats.actionRecoveryTimer = 0;
    if (arg1 == 41) {
        stats.movementClass = 16;
        stats.gaitClass = 32;
    } else if (arg1 == 48) {
        stats.movementClass = 2;
        stats.gaitClass = 8;
    } else {
        stats.movementClass = 2;
        stats.gaitClass = 4;
    }
    stats.walkSpeed = 9;
    stats.runSpeed = 18;
    stats.weapon.recoveryDelay = 20;
    stats.weapon.range.range = 5;
    stats.weapon.range.rangeY = 4;
    stats.weapon.range.rangeZ = 5;
    psx.setBits(stats, "cancelsHitResults", 0);
    psx.setBits(&stats.weapon.range, "attackShapeAngle", 0);
    actor.roomSpawnIndex = 128;
    actor.killCounted = 0;
    actor.defeated = 0;
    stats.actorId = 128;
}
