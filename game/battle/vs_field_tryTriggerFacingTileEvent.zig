//! Whether the room's event script holds a type-4 event for the cell an
//! actor is facing (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const TileTarget = @import("tile_target.zig").TileTarget;
const events = @import("vs_event_evaluateRoomEventTriggers.zig");
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_tryTriggerFacingTileEvent (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
pub fn vs_field_tryTriggerFacingTileEvent(actor: c_int) callconv(.c) c_int {
    var position: v.func_8006EBF8_t = undefined;
    var target: TileTarget = undefined;
    _ = c.vs_actors_actorPlacement(actor, @ptrCast(&position));
    _ = c.vs_field_tileInFrontOfActor(@ptrCast(&position), @ptrCast(&target));
    return @intFromBool(events.facingTileEvent(&target) == 1);
}
