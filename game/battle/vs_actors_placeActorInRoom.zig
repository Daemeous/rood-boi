//! Places a battle actor at its placement: start position, facing and anchor (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const psx = @import("common").psx;
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

/// What a.platformAnchor remembers of the platform the actor stands on: its position and its contact id.
const PlatformMemory = extern struct { x: i16, y: i16, z: i16, id: i16 };
/// A platform record (vs_field_findMovingPlatformById): the position of its anchor.
const PlatformAnchor = extern struct { x: c_int, z: c_int };

/// orig: vs_actors_placeActorInRoom (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Places actor `actorId` at `placement`, on the floor, under the ceiling or on a platform, per `mode`.
pub fn vs_actors_placeActorInRoom(actorId: c_int, placement: ?*v.vs_field_ActorPlacement, height: c_int, mode: c_int) callconv(.c) void {
    const actor: *v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), actorId).*.?;
    const pl = placement.?;

    // The placement tile is also the actor's current tile: its three bytes (x, type, z) copy into currentTileX/currentTileLayer/currentTileZ.
    const tile: *align(1) const [4]u8 = @ptrCast(pl);
    const current: *align(1) [4]u8 = @ptrCast(&actor.instance.currentTileX);
    current.* = tile.*;
    actor.instance.position.vx = psx.conv(i16, (@as(c_int, pl.tileX) << 7) + 0x40);
    const z: i16 = psx.conv(i16, (@as(c_int, pl.tileZ) << 7) + 0x40);
    actor.instance.position.vz = z;
    actor.instance.position.vy = psx.conv(i16, c.vs_field_actorSupportHeight(actor.instance.position.vx, z));

    var value: c_int = undefined;
    if (mode == 0x10 or mode == 0x20) {
        const ceiling = c.vs_battle_aiRoomNavigationCeilingHeight();
        if (ceiling == 0) {
            value = -0x180;
        } else {
            value = ceiling -% @as(c_int, actor.instance.position.vy);
            if (value >= -0x7F) {
                value = -0x80;
            }
        }
        const position: *v.SVECTOR = &actor.instance.position;
        actor.instance.position.vy = psx.conv(i16, @as(c_int, psx.conv(u16, actor.instance.position.vy)) +% value);
        if (c.vs_actors_findActorAtFlightPosition(actorId, psx.cptr(c.SVECTOR, position)) != 0) {
            _ = c.vs_actors_separateActorFlightPlacement(actorId, psx.cptr(c.SVECTOR, position));
        }
        psx.setBits(&actor.instance, "motionLocked", 1);
        _ = c.vs_actors_playActorAnimation(actorId, 8, 0, 0);
    } else {
        if (mode == 0x40 or mode == 0x80) {
            psx.setBits(&actor.instance, "isJumping", 1);
        }
        const tileType: u8 = pl.surface;
        if (tileType == 7) {
            actor.instance.currentTileLayer = 0;
            actor.instance.position.vy = psx.conv(i16, height);
            actor.instance.rootMotion.vy = 0;
            psx.setBits(&actor.instance, "movementMode", 3);
        } else {
            if (tileType >= 2) {
                const anchorPtr = c.vs_field_findMovingPlatformById(tileType);
                // (no matching platform: vs_field_findMovingPlatformById returns a zeroed record, as the original's NULL read gave zeroes)
                const anchor: *align(1) const PlatformAnchor = @ptrCast(anchorPtr.?);
                const memory: *PlatformMemory = @ptrCast(@alignCast(&actor.platformAnchor));
                // The anchor's two words land on the position (x, y) pair and (z, unused) pair: vx/vy take x, vz/pad take z.
                const position: *align(2) [2]c_int = @ptrCast(&actor.instance.position.vx);
                position[0] = anchor.x;
                position[1] = anchor.z;
                const mem_words: *align(2) [2]c_int = @ptrCast(memory);
                mem_words[0] = anchor.x;
                mem_words[1] = anchor.z;
                memory.id = psx.conv(i16, tileType);
                psx.setBits(&actor.instance, "supportLayer", @truncate(tileType));
                psx.setBits(&actor.instance, "placementLayer", @truncate(tileType));
            }
            _ = c.vs_actors_playActorAnimation(actorId, 1, 0, 0);
        }
    }

    c.vs_actors_saveActorGroundedTransform(@ptrCast(actor));
    actor.instance.translationFrames = 0;
    value = tile[3];
    actor.instance.facingDelta = 0;
    actor.instance.turnFrames = 0;
    actor.pendingTargetX = 0;
    actor.pendingTargetZ = 0;
    actor.previousTargetX = 0;
    actor.previousTargetZ = 0;
    value *%= 0x10;
    actor.instance.facing = psx.conv(i16, value);
    _ = c.vs_actors_resetActorRunMomentum(actorId);
    actor.contactKind = 0;
}
