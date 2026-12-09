//! Builds the per-entry table for a script block's ids (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const psx = @import("common").psx;
const v = @import("views_2842C");
const c = @import("c_2842C");
const Group = @import("mpd_geometry_group.zig").Group;

const RoomEffectScriptHeader = extern struct {
    objectCount: u8,
    reserved01: u8,
    isActive: u8,
    reserved03: u8,
    objectIds: [0]i8,
};

const RoomEffectObject = extern struct {
    sceneEntry: ?*align(1) Group,
    scriptCursor: ?*anyopaque,
    objectId: i16,
    reserved: i16,
    position: v.VECTOR,
    rotation: v.SVECTOR,
    velocity: v.SVECTOR,
    angularVelocity: v.SVECTOR,

    comptime {
        const Shared = v.func_80092F74_t;
        if (@sizeOf(@This()) != @sizeOf(Shared) or
            @offsetOf(@This(), "scriptCursor") != @offsetOf(Shared, "scriptCursor") or
            @offsetOf(@This(), "objectId") != @offsetOf(Shared, "objectId") or
            @offsetOf(@This(), "position") != @offsetOf(Shared, "positionX") or
            @offsetOf(@This(), "rotation") != @offsetOf(Shared, "rotation"))
            @compileError("room effect object layout changed");
    }
};

/// orig: vs_field_createRoomEffectObjects (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Allocates one entry per script id, initializes it from its scene group, and points the block at the table.
pub fn vs_field_createRoomEffectObjects(arg0: ?*v.vs_field_RoomEffectInstance) callconv(.c) void {
    const instance = arg0.?;
    const objectCount: u32 = instance.kindOrObjectCount;
    const objects: ?*RoomEffectObject = @ptrCast(@alignCast(c.vs_main_allocHeap(
        @as(c_uint, @sizeOf(RoomEffectObject)) *% objectCount,
    )));

    const currentData = psx.get(instance.currentData);
    psx.put(&instance.currentData, @as(?*v.vs_field_SwingEffectRecord, @ptrCast(objects)));
    if (objectCount == 0) return;
    const header: *align(1) RoomEffectScriptHeader = @ptrCast(currentData.?);
    const ids: [*]i8 = &header.objectIds;
    const script = ids + ((objectCount + 3) & ~@as(u32, 3));

    var i: u32 = 0;
    while (i < objectCount) : (i += 1) {
        const object = psx.at(objects.?, i);
        object.objectId = ids[i];
        object.scriptCursor = @ptrCast(script);
        object.sceneEntry = if (object.objectId >= 0)
            @ptrCast(c.vs_field_findRoomGeometryGroup(object.objectId))
        else
            null;
        if (object.sceneEntry) |group| {
            object.position.vx = group.position[0] *% 16;
            object.position.vy = group.position[1] *% 16;
            object.position.vz = group.position[2] *% 16;
            object.rotation.vx = psx.conv(i16, group.rotationX);
            object.rotation.vy = psx.conv(i16, group.rotationY);
            object.rotation.vz = psx.conv(i16, group.rotationZ);
        } else {
            object.objectId = -1;
        }
        object.position.pad = 0;
        object.rotation.pad = 0;
    }
}
