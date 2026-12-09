//! A battle actor's collision footprint, as kept in its collisionFootprint bytes.

/// The footprint: the half-width of the box the actor covers around its position (x and z), and its height above the position.
pub const Extent = extern struct { radius: u16, height: u16 };

/// The footprint of `actor` (a battle actor record; its collisionFootprint bytes hold the radius and the height as two halfwords).
pub fn of(actor: anytype) *align(1) Extent {
    return @ptrCast(&actor.collisionFootprint);
}
