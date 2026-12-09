//! The object an actor faces on its next tile, and whether the actor can
//! act on it (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const objectInfo = @import("gimmick_object_info.zig").objectInfo;
const common = @import("common");
const psx = common.psx;
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

/// orig: vs_field_findInteractableGimmickAhead (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Returns the id of the object the actor faces on its next tile, or -1 when it cannot act on one.
pub fn vs_field_findInteractableGimmickAhead(actorId: c_int) callconv(.c) c_int {
    const actor = psx.at(v.g.vs_actors_actorRecords(), actorId).* orelse return -1;

    if (psx.getBits(actor, "routePhase") != 0) return -1;
    if (psx.getBits(&actor.instance, "movementMode") != 0) return -1;
    if (psx.getBits(&actor.instance, "locomotionState") != 0) return -1;

    var direction: c_int = @as(c_int, actor.instance.facing) +% 0x200;
    direction &= 0xFFF;
    direction = if (actorId == 0) common.analog.cardinal(direction) else @divTrunc(direction, 1024); // PC: Ashley's side with hysteresis (analog_move.c)
    v.g.vs_field_gimmickInteractionDirection().* = direction;

    const oldX: c_int = actor.instance.currentTileX;
    const oldZ: c_int = actor.instance.currentTileZ;
    var x: c_int = oldX;
    var z: c_int = oldZ;
    var farX: c_int = oldX;
    var farZ: c_int = oldZ;
    const step: c_int = if (direction < 2) -1 else 1;
    if ((direction & 1) != 0) {
        x +%= step;
        farX = oldX +% (step *% 2);
    } else {
        z +%= step;
        farZ = oldZ +% (step *% 2);
    }

    if (x < 0 or z < 0) return -1;

    if (psx.getBits(actor, "isCarrying") != 0) {
        x = (x *% 128) +% 64;
        const objectId: c_int = actor.instance.attachment.interactingGimmickId;
        const object = psx.at(v.g.vs_field_gimmickInstances(), objectId).*;
        z = (z *% 128) +% 64;
        if (object.?.mode != 0) return -1;
        if (c.vs_field_canPlaceGimmickAtPoint(x, z, @as(c_int, actor.instance.position.vy) -% 128) == 0) return -1;
        direction = @as(c_int, actor.instance.position.vy) -% 384;
        if (direction < c.vs_field_roomCeilingHeight(actor.instance.position.vx, actor.instance.position.vz)) return -1;
        if (direction < c.vs_field_roomCeilingHeight(x, z)) return -1;
        return objectId;
    }

    const found: c_int = c.vs_field_findTopGimmickAtTile(x, z, 0);
    if (found == 0) return -1;
    const object = psx.at(v.g.vs_field_gimmickInstances(), found).*;
    const objectId: c_int = found;
    const flags = objectInfo(object.?).flags;
    if (flags.interaction == 1) return -1;
    if (object.?.mode != 0) return -1;

    x = (x *% 128) +% 64;
    z = (z *% 128) +% 64;
    farX = (farX *% 128) +% 64;
    farZ = (farZ *% 128) +% 64;

    if (@as(c_int, object.?.positionY) < @as(c_int, actor.instance.position.vy) -% 128) return -1;
    if (@as(c_int, actor.instance.position.vy) +% 64 < @as(c_int, object.?.positionY)) return -1;

    if (flags.objectId < 4) {
        if (c.vs_field_canPlaceGimmickAtPoint(farX, farZ, @as(c_int, object.?.positionY)) == 0) return -1;
    } else {
        direction = @as(c_int, actor.instance.position.vy) -% 384;
        if (direction < c.vs_field_roomCeilingHeight(actor.instance.position.vx, actor.instance.position.vz)) return -1;
        if (direction < c.vs_field_roomCeilingHeight(x, z)) return -1;
    }

    if (c.vs_field_findActorAboveGimmick(@ptrCast(object.?), 1) == null) return objectId;
    return -1;
}
