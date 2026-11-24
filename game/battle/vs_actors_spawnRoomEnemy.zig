//! Spawns an enemy: its actor block, its ZUD models loaded and requested, its setup (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const std = @import("std");
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

fn at(comptime T: type, base: *anyopaque, offset: usize) *T {
    return @ptrCast(@alignCast(@as([*]u8, @ptrCast(base)) + offset));
}

/// The saved state of this spawn when the room is the one the save names (vs_state_recentRoomEnemyStates[vs_state_currentRoomStateSlot]).
fn savedState(index: u8) ?*v.savedEnemyState {
    const zone = v.g._zoneContext();
    const place = psx.at(v.g.vs_state_recentRoomEnemyStates(), v.g.vs_state_currentRoomStateSlot().*);
    if (@as(c_int, place.zndId) == zone.zndId and @as(c_int, place.mapId) == zone.mapId) {
        return @ptrCast(@alignCast(c.vs_actors_findRememberedEnemy(index)));
    }
    return null;
}

const pendingActor = psx.Global(?*v.vs_battle_actor, "vs_actors_pendingSpawn");
const spawnPhase = psx.Global(c_int, "vs_actors_spawnLoadPhase");
const Phase = enum(c_int) { models, zud_wait, drain };

/// The actor's heap block (the actor, its stats, its model, then two weapon records or a two-part enemy's second part)
/// and its weapon category, from its record.
fn allocate(data: *v.vs_battle_charInitData) *v.vs_battle_actor {
    const bladeId: c_int = @as(u8, @bitCast(data.weapon.blade.wepId));
    const two_part = psx.GlobalMany(u8, "vs_actors_usesSecondaryBodyModel").ptr()[data.characterKind] != 0;
    var actor: *v.vs_battle_actor = undefined;
    // The block: the actor, its stats, its object (the model), then the equipment model records: two weapon records,
    // or for a two-part enemy the second part's object.
    const stats_at = @offsetOf(v.vs_battle_actor_dat2, "actorAndStats") + @offsetOf(@FieldType(v.vs_battle_actor_dat2, "actorAndStats"), "stats");
    const object_at = @offsetOf(v.vs_battle_actor_dat2, "model");
    const records_at = @offsetOf(v.vs_battle_actor_dat, "modelSlots");
    const object_size = common.object.region(v.D_800F4538_t);
    if (two_part) {
        const block = common.heap.bytes(c, "two_part_actor", @intCast(records_at + object_size)).?;
        actor = @ptrCast(@alignCast(block));
        psx.put(&actor.stats, at(v.vs_battle_actor2, block, stats_at));
        actor.allocationKind = 2;
        psx.put(&actor.model, at(v.vs_actors_ModelInstance, block, object_at));
        psx.put(&actor.equipmentModels[0], at(v.vs_battle_actor4, block, records_at));
    } else {
        const block = common.heap.new(c, v.vs_battle_actor_dat).?;
        actor = @ptrCast(@alignCast(block));
        psx.put(&actor.stats, at(v.vs_battle_actor2, block, stats_at));
        actor.allocationKind = 1;
        psx.put(&actor.model, at(v.vs_actors_ModelInstance, block, object_at));
        psx.put(&actor.equipmentModels[0], at(v.vs_battle_actor4, block, records_at));
        psx.put(&actor.equipmentModels[1], at(v.vs_battle_actor4, block, records_at + @sizeOf(v.vs_battle_actor4)));
    }
    var category: c_int = 10;
    if (bladeId != 0) {
        category = data.weapon.blade.category;
    }
    actor.equippedWeaponCategory = psx.conv(u8, category);
    return actor;
}

pub fn begin(id: c_int, data: *v.vs_battle_charInitData) bool {
    const zone = v.g._zoneContext();
    const actors = v.g.vs_battle_actors();
    // the slot is not bounded by the C
    if (psx.at(actors, id).* != null) {
        return false;
    }
    const zudIndex = data.mpdIdentifer;
    pendingActor.ptr().* = allocate(data);
    spawnPhase.ptr().* = @intFromEnum(Phase.models);
    var loaded = false;
    if (psx.get(zone.zudData) != null) {
        if (zudIndex +% 1 == zone.loadedZudIndexPlusOne) {
            loaded = true;
        } else {
            c.vs_main_freeHeapR(psx.get(zone.zudData));
            psx.put(&zone.zudData, null);
            zone.loadedZudIndexPlusOne = 0;
        }
    }
    if (!loaded) {
        const file = psx.at(psx.get(zone.zudFiles).?, zudIndex);
        if (zone.zudDiscRequest != 0) {
            c.vs_main_nop9(0xA7, 0);
        }
        zone.zudDiscRequest = c.vs_main_allocateDataSlot(@ptrCast(file));
        psx.put(&zone.zudData, common.heap.bytesR(c, "zud_file", psx.conv(c_uint, file.size)));
        c.vs_main_cdEnqueuePriority(zone.zudDiscRequest, psx.get(zone.zudData));
        spawnPhase.ptr().* = @intFromEnum(Phase.zud_wait);
    }
    return true;
}

/// Queues the enemy's models from its ZUD file `file`: the body, a two-part enemy's second part or its weapon and shield,
/// and its animations. `models` is the record at the ZUD's index (the model ids), `saved` the remembered state that places it.
fn queueModels(id: c_int, enemy: *v.mpdEnemySpawn, data: *v.vs_battle_charInitData, flags: c_int, actor: *v.vs_battle_actor,
    file: ?*anyopaque, models: *const v.vs_battle_charInitData, saved_state: ?*v.savedEnemyState) void {
    var object = std.mem.zeroes(v.vs_battle_objectData);
    const bladeId: c_int = @as(u8, @bitCast(data.weapon.blade.wepId));
    const shieldId: c_int = @as(u8, @bitCast(data.shield.base.wepId));
    var zud: c.pc_nm_zud = undefined;
    c.pc_nm_zud_decode(&zud, file);
    object.dataType = 2;
    object.index = psx.conv(i8, id);
    object.dataAddr = @intFromPtr(zud.shp.data);
    object.modelId = models.characterKind;
    var height: c_int = undefined;
    if (saved_state) |saved| {
        psx.setBits(&object.placement.enemySpawn, "tileX", saved.x);
        psx.setBits(&object.placement.enemySpawn, "tileZ", saved.z);
        psx.setBits(&object.placement.enemySpawn, "direction", saved.direction);
        height = saved.height;
        psx.setBits(&object.placement.enemySpawn, "direction", psx.getBits(&object.placement.enemySpawn, "direction") & 1);
    } else {
        psx.setBits(&object.placement.enemySpawn, "tileX", enemy.x);
        psx.setBits(&object.placement.enemySpawn, "tileZ", enemy.z);
        psx.setBits(&object.placement.enemySpawn, "direction", enemy.direction);
        height = @as(c_int, enemy.height) << 6;
        psx.setBits(&object.placement.enemySpawn, "direction", psx.getBits(&object.placement.enemySpawn, "direction") & 1);
    }
    psx.setBits(&object.placement.enemySpawn, "height", psx.conv(u8, height));
    psx.put(&object.destination, @as(?*anyopaque, psx.get(actor.model)));
    object.actorId = 0xFF;
    object.variant = enemy.variant & 1;
    object.material = data.body.material;
    _ = c.vs_battle_populateDataSlot(@ptrCast(&object));
    if (data.characterKind != 0x7F) {
        if (psx.GlobalMany(u8, "vs_actors_usesSecondaryBodyModel").ptr()[data.characterKind] != 0) {
            object.dataType = 1;
            object.index = psx.conv(i8, id +% 4);
            object.modelId = @as(i16, models.characterKind) + 1;
            psx.put(&object.destination, @as(?*anyopaque, psx.get(actor.equipmentModels[0])));
            object.actorId = psx.conv(u8, id);
            object.asset.attachmentSlot = 0xFC;
            object.variant = 0;
            _ = c.vs_battle_populateDataSlot(@ptrCast(&object));
        } else {
            if (bladeId != 0) {
                object.dataType = 4;
                object.index = psx.conv(i8, id *% 2);
                object.dataAddr = @intFromPtr(zud.weaponWep.data);
                object.modelId = @intCast(bladeId); // a byte
                psx.put(&object.destination, @as(?*anyopaque, psx.get(actor.equipmentModels[0])));
                object.actorId = psx.conv(u8, id);
                object.asset.attachmentSlot = 0xF0;
                object.material = psx.conv(u8, data.weapon.material);
                _ = c.vs_battle_populateDataSlot(@ptrCast(&object));
            }
            if (shieldId != 0) {
                object.dataType = 4;
                object.index = psx.conv(i8, id *% 2 +% 1);
                object.dataAddr = @intFromPtr(zud.shieldWep.data);
                object.modelId = @intCast(shieldId); // a byte
                psx.put(&object.destination, @as(?*anyopaque, psx.get(actor.equipmentModels[1])));
                object.actorId = psx.conv(u8, id);
                object.asset.attachmentSlot = 0xF1;
                object.material = psx.conv(u8, data.shield.material);
                _ = c.vs_battle_populateDataSlot(@ptrCast(&object));
            }
        }
        if ((id < 2 or (flags & 3) == 1) and zud.battleSeq.size != 0) {
            object.dataType = 8;
            object.index = psx.conv(i8, id);
            object.dataAddr = @intFromPtr(zud.battleSeq.data);
            object.actorId = 0;
            object.modelId = actor.equippedWeaponCategory;
            _ = c.vs_battle_populateDataSlot(@ptrCast(&object));
        }
        if (zud.commonSeq.size != 0) {
            object.dataType = 8;
            object.index = psx.conv(i8, id);
            object.dataAddr = @intFromPtr(zud.commonSeq.data);
            object.actorId = 0;
            object.modelId = 0;
            _ = c.vs_battle_populateDataSlot(@ptrCast(&object));
        }
    }
}

pub fn step(id: c_int, enemy: *v.mpdEnemySpawn, data: *v.vs_battle_charInitData, flags: c_int) bool {
    const zone = v.g._zoneContext();
    if (spawnPhase.ptr().* == @intFromEnum(Phase.zud_wait)) {
        c.vs_main_freeCdQueueSlot(zone.zudDiscRequest);
        zone.zudDiscRequest = 0;
        zone.loadedZudIndexPlusOne = data.mpdIdentifer +% 1;
        spawnPhase.ptr().* = @intFromEnum(Phase.models);
    }
    if (spawnPhase.ptr().* == @intFromEnum(Phase.models)) {
        const templates: [*]v.vs_battle_charInitData = @ptrCast(@alignCast(psx.get(zone.zndEnemies).?));
        queueModels(id, enemy, data, flags, pendingActor.ptr().*.?, psx.get(zone.zudData), psx.at(templates, data.mpdIdentifer),
            savedState(enemy.index));
        spawnPhase.ptr().* = @intFromEnum(Phase.drain);
    }
    if (c.vs_battle_getEmptyObjectDataSlot() != 0) {
        _ = c.vs_battle_processObjectDataQueue();
        return false;
    }
    _ = vs_actors_spawnRoomEnemy(id, enemy, data, flags);
    return true;
}

/// orig: vs_actors_spawnRoomEnemy (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Install the actor after its model and equipment queue finishes.
/// ROOD_PC: none (null) when its models did not load (abandon).
pub fn vs_actors_spawnRoomEnemy(id: c_int, spawn: ?*v.mpdEnemySpawn, init: ?*v.vs_battle_charInitData, flags: c_int) callconv(.c) ?*v.vs_battle_actor {
    const actor = pendingActor.ptr().*.?;
    pendingActor.ptr().* = null;
    if (abandon(id, init.?, actor)) {
        psx.Global(c_int, "vs_actors_lostRoomActors").ptr().* += 1; // (the room's: script_actors.zig lostActors)
        return null;
    }
    install(id, spawn.?, init.?, flags, actor, savedState(spawn.?.index));
    return actor;
}

/// A line in the game's log (boot_runtime.c).
extern fn pc_log(message: [*c]const u8) void;

/// ROOD_PC: whether the actor's models did not load (its body's, or a two-part enemy's second part's: parse_shp.zig failed left the
/// record as the empty model, or none, and the queue dropped what built on it). Then nothing of it stays: the records it has are
/// released (with the weapons that loaded), its block freed, and it is never installed: the room goes on without that enemy. The
/// original installed it on the half-made record, drawn and fought with no texture of its own.
fn abandon(id: c_int, data: *v.vs_battle_charInitData, actor: *v.vs_battle_actor) bool {
    if (data.characterKind == 0x7F) return false; // (a model-less enemy: none was asked for)
    const records = v.g.vs_actors_actorRecords();
    const parts: c_int = if (actor.allocationKind == 2) 2 else 1;
    var whole = true;
    var k: c_int = 0;
    while (k < parts) : (k += 1) {
        const r = psx.at(records, id + 4 * k).*;
        whole = whole and r != null and psx.getBits(&r.?.instance, "isParsed") != 0;
    }
    if (whole) return false;
    var line: [96]u8 = undefined;
    _ = c.sprintf(&line, @constCast("[actor] slot %d: the enemy's models did not load: not spawned"), id);
    pc_log(&line);
    k = 0;
    while (k < parts) : (k += 1) _ = c.vs_content_releaseActorModel(id + 4 * k);
    c.vs_main_freeHeap(actor);
    return true;
}

/// The actor `actor` (its models loaded) installed in slot `id` from its record and its spawn: its stats, drops, settings
/// and AI state; `saved_state` the remembered state that replaces its stats.
fn install(id: c_int, enemy: *v.mpdEnemySpawn, data: *v.vs_battle_charInitData, flags: c_int, actor: *v.vs_battle_actor,
    saved_state: ?*v.savedEnemyState) void {
    const actors = v.g.vs_battle_actors();
    const bladeId: c_int = @as(u8, @bitCast(data.weapon.blade.wepId));
    const shieldId: c_int = @as(u8, @bitCast(data.shield.base.wepId));
    psx.at(actors, id).* = actor;
    c.vs_actors_initializeActorFromTemplate(id, @ptrCast(data), bladeId, shieldId, flags, 1);
    if (actor.weaponDrawn & 1 != 0) {
        c.vs_actors_setActorDisplayFlags(id, 0x1846);
    } else {
        c.vs_actors_setActorDisplayFlags(id, 0x46);
    }
    _ = c.vs_actors_playActorAnimation(id, 0, 0, 0);
    const stats = psx.get(actor.stats).?;
    c.vs_actors_setActorWalkRunSpeeds(id, @as(c_int, stats.walkSpeed) << 12, @as(c_int, psx.get(actor.stats).?.runSpeed) << 12);
    if (actor.allegiance & 7 != 0) {
        psx.put(&actor.next, psx.get(actors[0].?.next)); // the C copies the raw word
        psx.put(&actors[0].?.next, actor);
    }
    actor.facing = enemy.facing;
    actor.combatPose = enemy.combatPose;
    actor.roomSpawnIndex = enemy.index;
    actor.killCounted = 0;
    actor.defeated = 0;
    const DropRecords = extern struct {
        misc: v.vs_battle_uiMisc,
        second: extern struct { id: u16, count: u8, padding: u8 },

        comptime {
            std.debug.assert(@offsetOf(@This(), "second") ==
                @offsetOf(v.vs_battle_actor2, "unk95C") - @offsetOf(v.vs_battle_actor2, "miscItem"));
        }
    };
    const drops: *DropRecords = @ptrCast(&stats.miscItem);
    drops.misc.id = enemy.itemId;
    drops.misc.count = enemy.itemCount;
    drops.second.id = enemy.item2Id;
    drops.second.count = enemy.item2Count;
    stats.randomDropItem.id = enemy.item3Id;
    stats.randomDropItem.dropRate = enemy.item3Count;
    // the spawn's 8 setting bytes fill flags30 and spawnAiSettings
    actor.flags30.raw = std.mem.readInt(u32, enemy.settings.bytes[0..4], .little);
    actor.spawnAiSettings = std.mem.readInt(i32, enemy.settings.bytes[4..8], .little);
    actor.aiSettings = data.aiSettings;
    var result: c_int = undefined;
    if (saved_state) |saved| {
        stats.currentHP = saved.currentHP;
        stats.maxHP = saved.maxHP;
        stats.currentMP = saved.currentMP;
        stats.maxMP = saved.maxMP;
        stats.totalStrength = @bitCast(saved.strength);
        stats.strength = stats.totalStrength;
        stats.totalIntelligence = @bitCast(saved.intelligence);
        stats.intelligence = stats.totalIntelligence;
        stats.totalAgility = @bitCast(saved.agility);
        stats.agility = stats.totalAgility;
        for (0..6) |k| {
            stats.limbs[k].hp = saved.limbHP[k];
        }
        c.pc_difficulty_restore(@ptrCast(saved), id, @ptrCast(data), @ptrCast(stats)); // enemy difficulty
        c.vs_battle_inflictActorStatuses(saved.statuses, @ptrCast(stats));
        result = c.vs_battle_aiCreateActorAiState(@ptrCast(actor), saved.aiFlags);
    } else {
        result = c.vs_battle_aiCreateActorAiState(@ptrCast(actor), -1);
    }
    if (result == 0) {
        c.vs_battle_setEnemyCombatPose(id, enemy.combatPose);
    } else {
        c.vs_battle_setEnemyCombatPose(id, 0);
    }
}

/// ROOD_PC: an enemy spawned from a record and a ZUD file the caller holds, never the zone's (pc/src/enemy_spawn.c: the
/// training spawns; pc/docs/plans/2026-12-14-enemy-spawn.md). The game's own steps: the actor's block, its models queued
/// from `file` (the caller then runs the object-data queue until it is empty and calls pc_enemy_spawn_install). Null when
/// slot `id` is taken. `data` is the record and the models' record both (a ZUD's record is the one at its index).
export fn pc_enemy_spawn_queue(id: c_int, data: *v.vs_battle_charInitData, file: *anyopaque, spawn: *v.mpdEnemySpawn, flags: c_int) ?*v.vs_battle_actor {
    if (id < 1 or id >= 16 or psx.at(v.g.vs_battle_actors(), id).* != null) return null;
    const actor = allocate(data);
    queueModels(id, spawn, data, flags, actor, file, data, null);
    return actor;
}

/// ROOD_PC: the actor pc_enemy_spawn_queue made, installed in slot `id` once its models are loaded (no remembered state),
/// marked a training spawn (trainingIndex): no kill, loot, kill flag or remembered state comes of it, and its blows count
/// no weapon kills (killCounted already set). 0 when its models did not load (abandon: nothing spawned, the actor freed).
export fn pc_enemy_spawn_install(id: c_int, data: *v.vs_battle_charInitData, spawn: *v.mpdEnemySpawn, flags: c_int, actor: *v.vs_battle_actor,
    passive: c_int) c_int {
    if (abandon(id, data, actor)) return 0;
    install(id, spawn, data, flags, actor, null);
    // the room's load enables every actor after its spawns (vs_field_finishRoomLoad: vs_actors_enableAllActorModels):
    // without it the actor neither animates nor leaves its first command
    c.vs_actors_enableActorModel(id);
    actor.roomSpawnIndex = trainingIndex(id, passive != 0);
    actor.killCounted = 1;
    return 1;
}

/// ROOD_PC: a training spawn's roomSpawnIndex: 0x60 + its slot, 0x70 + its slot when passive. A room's spawns are numbered
/// below 32 and 0x80 is the game's "no room spawn" (no damage numbers, no defeat), so the mark keeps the actor an enemy
/// in every other way and lives in the game's memory (save states and rewinds keep it).
pub fn trainingIndex(id: c_int, passive: bool) u8 {
    return @as(u8, if (passive) 0x70 else 0x60) | @as(u8, @intCast(id & 15));
}

/// ROOD_PC: whether roomSpawnIndex `index` marks a training spawn (trainingIndex).
pub fn isTraining(index: u8) bool {
    return index >= 0x60 and index < 0x80;
}
