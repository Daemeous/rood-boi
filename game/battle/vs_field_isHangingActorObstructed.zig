//! Sweeps the actor's collision probe over the scratchpad contact slots (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const pad = @import("common").pad;
const psx = common.psx;
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

/// orig: vs_field_isHangingActorObstructed (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Clears the actor's contact slots at its probe position, then reports whether any of the eight slots is set.
pub fn vs_field_isHangingActorObstructed(actor: ?*v.D_800F4538_t) callconv(.c) c_int {
    const a = actor.?;
    // The eight contact slots, one byte each, from the view's `contact`.
    const contacts: [*]u8 = @ptrCast(&pad.collision(v.collisionScratchView).contact);

    const saved = psx.getBits(&a.instance, "supportLayer");
    const radius: c_int = a.collisionRadius;

    psx.setBits(&a.instance, "supportLayer", 0);
    psx.setBits(&a.instance, "locomotionState", 0);
    psx.setBits(&a.instance, "movementPending", 0);
    _ = c.vs_field_sampleActorCollisionPerimeter(@ptrCast(a), @divTrunc(fixed_angle.sineQ12(512) *% radius, 4096));
    psx.setBits(&a.instance, "supportLayer", saved);
    psx.setBits(&a.instance, "locomotionState", 2);

    var direction: c_int = @as(c_int, psx.conv(u16, a.moveFacing)) >> 9;
    contacts[@intCast(direction)] = 0;
    contacts[@intCast(direction + 1)] = 0;

    direction = (direction -% 1) & 7;
    contacts[@intCast(direction)] = 0;

    var i: c_int = 0;
    while (i < 8) : (i +%= 1) {
        if (contacts[@intCast(i)] != 0) {
            return 1;
        }
    }
    return 0;
}
