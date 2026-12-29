//! An actor's step onto a cell: the cell's event, object or door, and falling out of the map (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const std = @import("std");
const TileTarget = @import("tile_target.zig").TileTarget;
const MpdTileCell = @import("mpd_tile_cell.zig").MpdTileCell;
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_checkAshleyTileTriggers (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// When the actor (not frozen, 0x1000000, and with no screen transition running) stands on a new cell (its word
/// differs from the one kept in unk2C, the falling flag changed, or it is lifted), outside battle state 3: a cell
/// event (unk0_13) that vs_event_evaluateRoomEventTriggers(2) accepts starts, an object cell (unk0_16) not under a busy actor runs its
/// object (vs_field_beginTrapInteraction; a 0x10 object is a pickup, vs_effects_spawnTrapTileEffect), a door cell (unk0_14) takes the first open
/// door (its flag up to its level) into this zone or another; then the cell is kept. A deep cell (unk0_17) under
/// a raised actor warps to vs_field_roomFallDestination's location, or takes 20 HP (fatal under 21) and goes back to the door.
/// Returns 1 when something happened.
pub fn vs_field_checkAshleyTileTriggers(actorId: c_int, cell: [*c]u8) callconv(.c) c_int {
    // The C's local door is partly written: the bytes it leaves are 0 here (PORTING.md §11.4).
    var door = std.mem.zeroes(v._mpdRoomDoorSection_t);
    const entered = false;
    var status: c_int = @bitCast(c.vs_actors_actorStateFlags(actorId));
    const falling: c_int = @intFromBool((status & 0x4000) != 0);
    const position: *v.vs_actors_ActorLocation = @ptrCast(@alignCast(cell));
    const tile: *align(1) const TileTarget = @ptrCast(&position.packedTile);
    // Outside the map there is no cell: no event, object or door, and no pit under him (the original read address 0).
    var room: ?*align(1) const MpdTileCell = undefined;
    if (status & 0x70000 != 0) {
        room = @ptrCast(c.vs_field_collisionCellAt(0, 0, (status & 0x70000) >> 16));
    } else {
        room = @ptrCast(c.vs_field_collisionCellAt(tile.tileX, tile.tileZ, tile.tileLayer));
    }
    if (v.g.vs_battle_screenTransitionStep().* != 0) {
        return 0;
    }
    if (status & 0x1000000 != 0) {
        return 0;
    }
    const actor = psx.at(v.g.vs_battle_actors(), actorId).*.?;
    const word: *const i32 = &position.packedTile.value;
    if ((word.* & 0xFFFFFF) != (actor.lastTriggerTile.s32 & 0xFFFFFF) or falling != actor.lastTriggerTile.u8[3] or (status & 0x70000) != 0) {
        if (v.g.vs_battle_execMode().* != 3) {
            if (room != null and room.?.hasEventTrigger and c.vs_event_evaluateRoomEventTriggers(2, 0, 0, 0) == 1) {
                c.vs_event_enterQueuedOrPreparedCutscene();
                actor.lastTriggerTile.s32 = word.*;
                actor.lastTriggerTile.u8[3] = @intCast(falling); // 0 or 1
                if (room.?.hasRoomTrigger) {
                    const object = c.vs_field_findRoomTriggerAtTile(tile.tileX, tile.tileZ, tile.tileLayer);
                    if (object != null and object.*.kind == 0x10) {
                        c.vs_effects_spawnTrapTileEffect(@ptrCast(position));
                    }
                }
                c.vs_actors_resetActorRunMomentum(actorId);
                return 1;
            }
            if (room != null and room.?.hasRoomTrigger and (status & 0x504000) == 0) {
                const object = c.vs_field_findRoomTriggerAtTile(tile.tileX, tile.tileZ, tile.tileLayer);
                if (object != null) {
                    if (object.*.kind != 0x10) {
                        c.vs_field_beginTrapInteraction(@ptrCast(object), @ptrCast(position), actorId);
                        actor.lastTriggerTile.s32 = word.*;
                        actor.lastTriggerTile.u8[3] = @intCast(falling); // 0 or 1
                        return 1;
                    }
                    c.vs_effects_spawnTrapTileEffect(@ptrCast(position));
                }
            }
            if (room != null and room.?.isPlatformDocked and (status & 0x4000) == 0) {
                var doors: ?*v.vs_field_DoorMatchList = undefined;
                if (status & 0x70000 != 0) {
                    if (status & 0x20000000 != 0) {
                        doors = null;
                    } else {
                        doors = @ptrCast(c.vs_field_transitionDoorsAtTile(0, 0, (status & 0x70000) >> 16));
                    }
                } else {
                    doors = @ptrCast(c.vs_field_transitionDoorsAtTile(tile.tileX, tile.tileZ, tile.tileLayer));
                }
                if (doors) |list| {
                    var i: c_int = 0;
                    while (i < list.count) : (i += 1) { // i < an int
                        const entry = psx.get(psx.at(&list.values, i).*).?;
                        if (c.vs_battle_getStateFlag(psx.conv(c_short, psx.getBits(&entry.entryWord.trigger, "requiredFlagId"))) >= psx.getBits(entry, "requiredFlagValue")) {
                            if (@as(c_int, entry.zndId) == v.g._zoneContext().zndId) {
                                _ = c.vs_field_beginRoomTransition(@ptrCast(entry), 0, 8);
                            } else {
                                _ = c.vs_field_beginZoneTransition(@ptrCast(entry), 0, 8);
                            }
                            c.vs_actors_resetActorRunMomentum(actorId);
                            c.vs_field_setEntranceDoorRecord(@ptrCast(psx.get(psx.at(&list.values, i).*)));
                            return 1;
                        }
                    }
                }
            }
        }
        if ((status & 0x104000) == 0) {
            actor.lastTriggerTile.s32 = word.*;
        }
        actor.lastTriggerTile.u8[3] = @intCast(falling); // 0 or 1
    }
    if (!entered and room != null and room.?.isPit and position.position.vy > 16) {
        status = c.vs_field_roomFallDestination();
        if (status != -1 and status != 0) {
            door.zndId = psx.conv(u8, @divTrunc(status, 65536));
            door.mpdId = psx.conv(u8, @rem(status, 65536));
            psx.setBits(&door.tileLocation, "tileX", psx.conv(u5, tile.tileX));
            psx.setBits(&door, "entryTileX", psx.getBits(&door.tileLocation, "tileX"));
            psx.setBits(&door.tileLocation, "tileZ", psx.conv(u5, tile.tileZ));
            psx.setBits(&door.entryWord.entry, "entryTileZ", psx.getBits(&door.tileLocation, "tileZ"));
            psx.setBits(&door.tileLocation, "floorLayer", psx.conv(u3, tile.tileLayer));
            psx.setBits(&door.tileLocation, "entrySurface", 7);
            psx.setBits(&door, "entryFacing", psx.conv(u2, tile.facing >> 6));
            psx.setBits(&door, "hasEntryStep", 0);
            psx.setBits(&door.entryWord.entry, "walksIn", 0);
            if (@as(c_int, door.zndId) == v.g._zoneContext().zndId) {
                _ = c.vs_field_beginRoomTransition(@ptrCast(&door), 0, 8);
            } else if (psx.get(actor.stats).?.actorId != 0) {
                _ = c.vs_field_beginZoneTransition(@ptrCast(&door), 0, 8);
            } else {
                _ = c.vs_field_beginZoneTransition(@ptrCast(&door), 0, 8);
            }
            c.vs_actors_resetActorRunMomentum(actorId);
            c.vs_field_setEntranceDoorRecord(null);
            return 0;
        }
        const stats = psx.get(actor.stats).?;
        if (stats.currentHP < 21) {
            if (stats.currentHP != 0) {
                c.vs_battle_queueActorValueLabel(stats.actorId, 0, std.math.minInt(c_int) | 0x14, 0);
            }
            psx.get(actor.stats).?.currentHP = 0;
            _ = c.vs_battle_beginActorDefeatAnimation(psx.get(actor.stats).?.actorId);
            return 1;
        }
        stats.currentHP = psx.conv(i16, @as(c_int, stats.currentHP) - 20); // at least 21
        c.vs_battle_setDoorEntered();
        _ = c.vs_field_beginRoomTransition(@ptrCast(v.g.vs_field_pendingDestinationDoor()), 0, 8);
        c.vs_battle_queueActorValueLabel(psx.get(actor.stats).?.actorId, 0, std.math.minInt(c_int) | 0x14, 0);
        c.vs_actors_resetActorRunMomentum(actorId);
        c.vs_field_setEntranceDoorRecord(@ptrCast(v.g.vs_field_pendingDestinationDoor()));
        return 1;
    }
    return 0;
}
