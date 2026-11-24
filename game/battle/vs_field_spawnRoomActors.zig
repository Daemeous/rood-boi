//! The room's enemies and objects spawned from its MPD spawn list (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");
const auxiliary = @import("vs_actors_createAuxiliaryActor.zig");
const enemy_spawn = @import("vs_actors_spawnRoomEnemy.zig");

fn flag(id: c_int) c_int {
    return c.vs_battle_getStateFlag(psx.conv(c_short, id));
}

/// The zone's ZUD buffer freed and forgotten.
fn dropZud() void {
    const zone = v.g._zoneContext();
    if (psx.get(zone.zudData) != null) {
        c.vs_main_freeHeapR(psx.get(zone.zudData));
    }
    psx.put(&zone.zudData, null);
    zone.loadedZudIndexPlusOne = 0;
}

const spawnSlots = psx.Global([16]c_int, "vs_field_spawnSlots");
const spawnData = psx.Global([4]u8, "vs_field_spawnPlacement");
const spawnParam = psx.Global(u16, "vs_field_spawnParam");
const spawnIndex = psx.Global(c_int, "vs_field_spawnIndex");
const pendingObject = psx.Global(?*v.vs_battle_actor, "vs_field_pendingRoomObject");
const pendingSlot = psx.Global(c_int, "vs_field_pendingEnemySlot");

/// orig: vs_field_spawnRoomActors (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Reserve the actor slots named by the MPD spawn list before loading actors.
pub fn vs_field_spawnRoomActors() callconv(.c) void {
    const slots = spawnSlots.ptr();
    slots.* = @splat(0);
    spawnData.ptr().* = @splat(0);
    spawnParam.ptr().* = 0;
    spawnIndex.ptr().* = 0;
    pendingSlot.ptr().* = 0;
    pendingObject.ptr().* = null;
    const zone = v.g._zoneContext();
    if (zone.mpdEnemyCount == 0)
        return;

    const spawns: [*]v._mpdEnemy = @ptrCast(psx.get(zone.mpdEnemies).?);
    var i: c_int = 0;
    while (psx.conv(c_uint, i) < zone.mpdEnemyCount) : (i += 1) { // i below a u32
        const enemy: *v.mpdEnemySpawn = @ptrCast(&spawns[@intCast(i)]);
        var slot: u16 = undefined;
        if (enemy.@"type" == 0) {
            slot = enemy.slot;
        } else {
            slot = @as(*v.mpdObjectSpawn, @ptrCast(enemy)).slot;
        }
        if (slot < 16) {
            slots[slot] = 1;
        }
    }
}

fn drainObject(auxiliaryActor: bool, param: u16) bool {
    const actor = pendingObject.ptr().* orelse return true;
    if (c.vs_battle_getEmptyObjectDataSlot() != 0) {
        _ = c.vs_battle_processObjectDataQueue();
        return false;
    }
    if (auxiliaryActor) {
        const model: c_uint = param;
        auxiliary.complete(actor, @bitCast((model >> 12) | (model & 0xF00)));
    } else {
        c.vs_actors_registerLoadedActor(@ptrCast(actor), pendingSlot.ptr().*, 0x7F, 0, 0, param);
    }
    pendingObject.ptr().* = null;
    pendingSlot.ptr().* = 0;
    return true;
}

/// One spawn step; true once the list is done. Merlose joins then, on every way out, an empty spawn list (workshops)
/// included (mod/hooks.h).
pub fn step() bool {
    if (!stepSpawns()) return false;
    if (comptime @hasDecl(c, "vs_mod_spawnCallo")) c.vs_mod_spawnCallo();
    return true;
}

fn stepSpawns() bool {
    const zone = v.g._zoneContext();
    if (zone.mpdEnemyCount == 0)
        return true;
    const slots = spawnSlots.ptr();
    const data = spawnData.ptr();
    const param = spawnParam.ptr();
    const actors = v.g.vs_battle_actors();
    const spawns: [*]v._mpdEnemy = @ptrCast(psx.get(zone.mpdEnemies).?);
    var j: c_int = undefined;
    const i = spawnIndex.ptr();
    while (psx.conv(c_uint, i.*) < zone.mpdEnemyCount) : (i.* += 1) {
        const enemy: *v.mpdEnemySpawn = @ptrCast(&spawns[@intCast(i.*)]);
        if (pendingObject.ptr().* != null) {
            if (!drainObject(enemy.@"type" != 0, param.*))
                return false;
            continue;
        }
        if (pendingSlot.ptr().* != 0) {
            const templates: [*]v._zndEnemy = @ptrCast(psx.get(zone.zndEnemies).?);
            if (!enemy_spawn.step(pendingSlot.ptr().*, enemy, @ptrCast(@alignCast(&templates[enemy.id])), param.*))
                return false;
            pendingSlot.ptr().* = 0;
            continue;
        }
        if (enemy.@"type" == 0) {
            var visible = enemy.hidden == 0;
            switch (enemy.sceneTest) {
                1 => if (flag(1) != 0) {
                    visible = false;
                },
                2 => if (flag(1) != 1) {
                    visible = false;
                },
                3 => if (flag(2) != 1) {
                    visible = false;
                },
                else => {},
            }
            switch (enemy.flagTest) {
                1 => if (flag(0x82) != enemy.flagValue) {
                    visible = false;
                },
                2 => if (flag(0x82) > enemy.flagValue) {
                    visible = false;
                },
                3 => if (flag(0x82) < enemy.flagValue) {
                    visible = false;
                },
                else => {},
            }
            const hp: c_int = psx.get(v.g.vs_battle_characterState().*.?.stats).?.currentHP;
            switch (enemy.statTest) {
                1 => if ((enemy.statValue & 0x3FF) < hp) {
                    visible = false;
                },
                2 => if (hp < (enemy.statValue & 0x3FF)) {
                    visible = false;
                },
                3 => if (flag(enemy.statValue & 0x3FF) != (enemy.statValue >> 10)) {
                    visible = false;
                },
                4 => if (flag(enemy.statValue & 0x3FF) > (enemy.statValue >> 10)) {
                    visible = false;
                },
                5 => if (flag(enemy.statValue & 0x3FF) < (enemy.statValue >> 10)) {
                    visible = false;
                },
                else => {},
            }
            if (c.pc_room_state_may_spawn(i.*) == 0) { // ROOD_PC: a load, into a room saved without this enemy
                visible = false;
            }
            const id: u16 = enemy.id;
            switch (enemy.facing) {
                0, 3 => param.* = 6,
                1 => param.* = 0,
                2 => param.* = 1,
                else => {},
            }
            if (enemy.retainAfterDefeat != 0) {
                param.* |= 0x80;
            }
            const template = &@as([*]v._zndEnemy, @ptrCast(psx.get(zone.zndEnemies).?))[id];
            const two_part = psx.GlobalMany(u8, "vs_actors_usesSecondaryBodyModel").ptr()[template.header.characterKind] != 0;
            var slot: u16 = enemy.slot;
            // slots has 16 entries: the list's slots stay below 12 (slot + 4 is not bounded by the C).
            if (slot == 0) {
                j = 2;
                while (j < 10) : (j += 1) { // j < 10
                    if (actors[@intCast(j)] == null and slots[@intCast(j)] == 0) {
                        if (two_part) {
                            if (actors[@intCast(j + 4)] != null or slots[@intCast(j + 4)] != 0) {
                                continue;
                            }
                            slots[@intCast(j + 4)] = 1;
                        }
                        slot = @intCast(j); // 2..9
                        break;
                    }
                }
                if (j >= 10) {
                    c.vs_main_nop10(0x86, 0);
                    dropZud();
                    return true;
                }
            } else if (two_part) {
                if (actors[slot + 4] == null and slots[slot + 4] == 0) {
                    slots[slot + 4] = 1;
                } else {
                    c.vs_main_nop10(0x86, 0);
                    dropZud();
                    return true;
                }
            }
            if (visible) {
                if (id == 0x7F) {
                    data[0] = enemy.x;
                    data[2] = enemy.z;
                    data[1] = enemy.direction;
                    data[3] = enemy.height << 6;
                    pendingObject.ptr().* = @ptrCast(@alignCast(c.vs_actors_allocateActorWithEquipment(
                        slot, 0x7F, 0, 0, 0, 0, @ptrCast(data), param.*,
                    )));
                    if (pendingObject.ptr().* != null) {
                        pendingSlot.ptr().* = slot;
                        if (!drainObject(false, param.*))
                            return false;
                    }
                } else {
                    const init: *v.vs_battle_charInitData = @ptrCast(@alignCast(template));
                    if (enemy_spawn.begin(slot, init)) {
                        if (!enemy_spawn.step(slot, enemy, init, param.*)) {
                            pendingSlot.ptr().* = slot;
                            return false;
                        }
                    }
                }
            }
        } else {
            const object: *v.mpdObjectSpawn = @ptrCast(enemy);
            const value: c_uint = @intCast(flag(object.flag & 0x3FF)); // a byte
            const min: c_uint = object.flagMin;
            const max: c_uint = object.flagMax;
            if (value >= min and value <= max) {
                data[0] = object.x;
                data[2] = object.z;
                data[1] = object.y;
                data[3] = object.direction *% 64;
                var slot: u16 = object.slot;
                if (slot == 0xFF) {
                    j = 2;
                    while (j < 16) : (j += 1) { // j < 16
                        if (actors[@intCast(j)] == null and slots[@intCast(j)] == 0) {
                            slot = @intCast(j); // 2..15
                            break;
                        }
                    }
                    if (j >= 16) {
                        c.vs_main_nop10(0x86, 0);
                        return true;
                    }
                }
                param.* = object.model;
                const model: c_uint = param.*;
                pendingObject.ptr().* = auxiliary.queue(slot, @bitCast((model >> 12) | (model & 0xF00)), @ptrCast(data),
                    @bitCast(((model >> 3) & 0x1C) | (data[3] / 64)));
                if (!drainObject(true, param.*))
                    return false;
            }
        }
    }
    var saved_index: c_int = 0;
    while (saved_index < 32) : (saved_index += 1) {
        const enemy: *v.mpdEnemySpawn = @ptrCast(&spawns[@intCast(saved_index)]);
        const saved: ?*v.savedEnemyState = @ptrCast(@alignCast(c.vs_actors_findRememberedEnemy(saved_index)));
        if (saved) |state| {
            state.hidden = enemy.hidden;
        }
    }
    dropZud();
    return true;
}
