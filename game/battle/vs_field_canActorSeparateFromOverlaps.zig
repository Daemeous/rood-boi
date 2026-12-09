//! Whether an actor's move is blocked by another actor near its path, with the
//! per-slot exclusion flags kept in the scratchpad (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const pad = @import("common").pad;
const psx = common.psx;
const v = @import("views_40564");
const extent = @import("actor_extent.zig");

/// orig: vs_field_canActorSeparateFromOverlaps (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Returns 1 when moving the actor by `motion` brings it no closer to any overlapping actor, else 0; marks the actors that overlap in the scratchpad.
pub fn vs_field_canActorSeparateFromOverlaps(actor: ?*v.D_800F4538_t, motion: ?*v.SVECTOR) callconv(.c) c_int {
    const a = actor.?;
    // scratchpad exclusion bytes: one `excluded` byte per slot i, 0 to 16
    const excluded: [*]u8 = @ptrCast(&pad.collision(v.actorCollisionExclusion).excluded);
    @memset(excluded[0..17], 0);

    const flags: c_uint = psx.bitsAt(c_uint, &a._bits_routePhase, 0).*;
    if ((flags & 0x800) != 0) return psx.conv(c_int, flags & 0x800);

    const radius: c_int = extent.of(a).radius;
    var minY: c_int = @as(c_int, a.instance.position.vy) -% @as(c_int, extent.of(a).height);
    const minX: c_int = @as(c_int, a.instance.position.vx) -% radius;
    const maxX: c_int = @as(c_int, a.instance.position.vx) +% radius;
    const minZ: c_int = @as(c_int, a.instance.position.vz) -% radius;
    const maxZ: c_int = @as(c_int, a.instance.position.vz) +% radius;
    if ((flags & 8) != 0) minY -%= 128;

    const slots = v.g.vs_actors_actorRecords();
    var i: c_int = 2;
    while (i < 17) : (i += 1) {
        const other = slots[@intCast(i)] orelse continue;

        const otherFlags: c_uint = psx.bitsAt(c_uint, &other.instance._bits_skip, 0).*;
        if ((otherFlags & 1) != 0) continue;
        if ((psx.bitsAt(c_uint, &other._bits_routePhase, 0).* & 0x1000000) != 0) continue;
        if (other.instance.attachment.companionMarker == 0xFC) continue;
        if ((otherFlags & 0xF000000) == 0x2000000) continue;

        const otherRadius: c_int = extent.of(other).radius;
        const ox: c_int = other.instance.position.vx;
        const oy: c_int = other.instance.position.vy;
        const oz: c_int = other.instance.position.vz;
        if (ox +% otherRadius < minX) continue;
        if (maxX < ox -% otherRadius) continue;
        if (oz +% otherRadius < minZ) continue;
        if (maxZ < oz -% otherRadius) continue;
        if (oy < minY) continue;
        if (@as(c_int, a.instance.position.vy) < oy -% @as(c_int, extent.of(other).height)) continue;

        excluded[@intCast(i)] = 1;

        const otherX: i16 = other.instance.position.vx;
        const actorX: i16 = a.instance.position.vx;
        var dx: c_int = @as(c_int, otherX) -% @as(c_int, actorX);
        dx *%= dx;
        const otherZ: i16 = other.instance.position.vz;
        const actorZ: i16 = a.instance.position.vz;
        var dz: c_int = @as(c_int, otherZ) -% @as(c_int, actorZ);
        dz *%= dz;
        const oldDistance: c_int = dx +% dz;

        dx = @as(c_int, otherX) -% (@as(c_int, actorX) +% @as(c_int, motion.?.vx));
        dx *%= dx;
        dz = @as(c_int, otherZ) -% (@as(c_int, actorZ) +% @as(c_int, motion.?.vz));
        dz *%= dz;
        dx +%= dz;
        if (dx < oldDistance) return 0;
    }
    return 1;
}
