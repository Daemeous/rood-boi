//! Derives a battle object's world position from its rotated offset (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const gte = @import("common").gte;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_placeParticleSpawn (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Rotates the object's offset into its local vector when flagged, then writes its world position from the offset and the base position.
pub fn vs_effects_placeParticleSpawn(object: ?*v.vs_effects_ParticleEmitterScratch, out: ?*v.func_800D2904_t, rotation: *const gte.View) callconv(.c) void {
    const a = object.?;
    if ((a.flags & 0x40000) != 0) {
        gte.rotateTo(&a.aimPoint, rotation, &a.vector);
    } else {
        a.aimPoint.vx = a.vector.vx;
        a.aimPoint.vy = a.vector.vy;
        a.aimPoint.vz = a.vector.vz;
    }
    const o = out.?;
    o.positionX = a.position.vx +% a.aimPoint.vx *% 4096;
    o.positionY = a.position.vy +% a.aimPoint.vy *% 4096;
    o.positionZ = a.position.vz +% a.aimPoint.vz *% 4096;
}
