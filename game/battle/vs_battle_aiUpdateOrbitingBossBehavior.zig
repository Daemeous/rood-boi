//! Steps the battle state flag 0xA6 machine for `arg0` and its orbit timers (pc/src/game/BATTLE/BATTLE.PRG/7EE98.c).
const common = @import("common");
const psx = common.psx;
const orbit = @import("arena_orbit.zig");
const v = @import("views_7EE98");
const c = @import("c_7EE98");

/// orig: vs_battle_aiUpdateOrbitingBossBehavior (pc/src/game/BATTLE/BATTLE.PRG/7EE98.c)
/// Runs one step of the state flag 0xA6 machine on `arg0`, then stores the flag back.
pub fn vs_battle_aiUpdateOrbitingBossBehavior(arg0: ?*v.vs_battle_aiState) callconv(.c) c_int {
    const self = arg0.?;

    if (c.vs_battle_aiIsBossActionReady(@ptrCast(self)) != 0) {
        c.vs_battle_aiTryEngageActor(@ptrCast(self));
    }

    var state: u8 = c.vs_battle_getStateFlag(0xA6);
    const temp = orbit.state().*.?;

    if (temp.cooldown > 0) {
        temp.cooldown -%= 1;
    }

    switch (state) {
        0 => {
            if (temp.planSaved != 0) {
                temp.planSaved = 0;
                self.count470 = temp.savedPlanCount;
            }

            temp.isOrbiting = 0;
            c.vs_battle_aiUpdateBossOrbitTracking(@ptrCast(self));

            if (temp.requested != 0 and temp.cooldown == 0 and psx.get(self.stats.actor2).?.limbs[4].hp >= 2) {
                temp.cooldown = 900;
                temp.requested = 0;
                temp.savedPlanCount = psx.conv(u8, self.count470);
                state = 1;
                self.count470 = 0;
                temp.planSaved = 1;
            }
        },
        4 => {
            temp.started = 0;
            c.vs_battle_aiDisengageActor(@ptrCast(self));

            if (c.vs_battle_aiUpdateBossRadialRetreat(@ptrCast(self)) != 0) {
                if (temp.isOrbiting != 0) {
                    const temp_a1 = psx.get(self.actor).?;

                    if (psx.get(temp_a1.stats).?.limbs[4].hp >= 2) {
                        temp_a1.commandArg0 = 4;
                                        // setVector expanded in the object: x, then y, then z, each read from vs_actors_actorRecords[0].
                        const cam = v.g.vs_actors_actorRecords()[0].?;
                        const sv: *align(1) v.SVECTOR = @ptrCast(&temp_a1.commandArg1);
                        sv.vx = cam.instance.position.vx;
                        sv.vy = psx.conv(i16, @as(c_int, cam.instance.position.vy) -% (@as(c_int, cam.menuCameraHeightOffset) >> 1));
                        sv.vz = v.g.vs_actors_actorRecords()[0].?.instance.position.vz;
                        temp_a1.commandOpcode = 24;
                        temp_a1.commandState = 0x80;
                    }

                    temp.savedHeight = self.position.v.vy;
                    self.count470 = temp.savedPlanCount;
                    temp.planSaved = 0;
                } else {
                    state = 6;
                }

                v.g.vs_battle_aiOrbitHeightOffset().* = 0;
                temp.requested = 0;
                v.g.vs_battle_aiOrbitAngularVelocity().* = 0;
            }
        },
        else => {},
    }

    c.vs_battle_setStateFlag(0xA6, state);
    return 1;
}
