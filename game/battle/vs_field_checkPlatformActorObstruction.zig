//! Hit test of a contact point against the actor slots in vs_actors_actorRecords (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

/// orig: vs_field_checkPlatformActorObstruction (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Finds the actor a contact point touches and sends it to the knockback state; returns 1 if one was hit.
pub fn vs_field_checkPlatformActorObstruction(contact: c_int, point: ?*v.SVECTOR) callconv(.c) c_int {
    var i: usize = 0;
    while (i < 17) : (i += 1) {
        const actor = v.g.vs_actors_actorRecords()[i] orelse continue;
        if (psx.getBits(&actor.instance, "skip") != 0) continue;
        if (@as(c_int, psx.getBits(&actor.instance, "supportLayer")) == contact) {
            if (psx.getBits(&actor.instance, "locomotionState") != 2) continue;
            const sx: *align(1) i16 = @ptrCast(&actor.platformAnchor[0]);
            const sz: *align(1) i16 = @ptrCast(&actor.platformAnchor[4]);
            const dx: c_int = @as(c_int, point.?.vx) -% @as(c_int, sx.*);
            const dz: c_int = @as(c_int, point.?.vz) -% @as(c_int, sz.*);
            actor.instance.position.vx = psx.conv(i16, @as(c_int, actor.instance.position.vx) +% dx);
            actor.instance.position.vz = psx.conv(i16, @as(c_int, actor.instance.position.vz) +% dz);
            const hit = c.vs_field_isHangingActorObstructed(@ptrCast(actor));
            actor.instance.position.vx = psx.conv(i16, @as(c_int, actor.instance.position.vx) -% dx);
            actor.instance.position.vz = psx.conv(i16, @as(c_int, actor.instance.position.vz) -% dz);
            if (hit == 0) continue;
        } else {
            const radius: c_int = actor.collisionRadius;
            const x: c_int = point.?.vx;
            if (x +% 64 < @as(c_int, actor.instance.position.vx) -% radius or
                x -% 64 > @as(c_int, actor.instance.position.vx) +% radius) continue;
            const z: c_int = point.?.vz;
            if (z +% 64 < @as(c_int, actor.instance.position.vz) -% radius or
                z -% 64 > @as(c_int, actor.instance.position.vz) +% radius) continue;
            const y: c_int = actor.instance.position.vy;
            const py: c_int = point.?.vy;
            if (py < y -% 288 or py >= y) continue;
            if (psx.getBits(&actor.instance, "locomotionState") != 2) return 1;
        }
        // transition: the knockback state
        actor.instance.rootMotion.vx = 0;
        actor.instance.rootMotion.vy = 3;
        actor.instance.rootMotion.vz = 0;
        actor.platformOffsetX = 0;
        actor.platformOffsetZ = 0;
        psx.setBits(&actor.instance, "movementMode", 3);
        psx.setBits(&actor.instance, "locomotionState", 0);
        psx.setBits(&actor.instance, "movementPending", 0);
        psx.setBits(&actor.instance, "supportLayer", 0);
        _ = c.vs_actors_updateActorPlatformContact(@ptrCast(actor), 2);
        return 1;
    }
    return 0;
}
