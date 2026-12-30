//! Installs an actor into a battle slot and sets up its state (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

const Actor = v.vs_battle_actor;
const Model = v.D_800F4538_t;
const Pose = v.D_800F4538_unkC54;

// Describe the actor header using the same view as registration. Snapshot
// links to the model's own allocations are handled separately.
export const pc_snapshot_actor_layout: extern struct {
    bytes: usize,
    next: usize,
    stats: usize,
    model: usize,
    equipment: [2]usize,
    shape: usize,
    shape_bytes: usize,
    animation: [9]usize,
    allegiance: usize,
    second_part: usize,
    object_region: usize,
} = .{
    .bytes = @sizeOf(Actor),
    .next = @offsetOf(Actor, "next"),
    .stats = @offsetOf(Actor, "stats"),
    .model = @offsetOf(Actor, "model"),
    .equipment = .{
        @offsetOf(Actor, "equipmentModels"),
        @offsetOf(Actor, "equipmentModels") + @sizeOf(?*anyopaque),
    },
    .allegiance = @offsetOf(Actor, "allegiance"),
    .second_part = @offsetOf(v.vs_battle_actor_dat, "modelSlots"), // (vs_actors_spawnRoomEnemy: records_at)
    .object_region = common.object.region(Model),
    .shape = @offsetOf(v.vs_actors_ModelInstance, "model"),
    .shape_bytes = @sizeOf(v.vs_actors_ShpModel),
    .animation = .{
        @offsetOf(Model, "ownedSequence"),
        @offsetOf(Model, "commonSequence"),
        @offsetOf(Model, "battleSequence"),
        @offsetOf(Model, "sharedSequences"),
        @offsetOf(Model, "sharedSequences") + @sizeOf(?*anyopaque),
        @offsetOf(Model, "sharedSequences") + 2 * @sizeOf(?*anyopaque),
        @offsetOf(Model, "sharedSequences") + 3 * @sizeOf(?*anyopaque),
        @offsetOf(Model, "blendPose") + @offsetOf(Pose, "eventScript"),
        @offsetOf(Model, "pose") + @offsetOf(Pose, "eventScript"),
    },
};

const Weapon = @import("views_30DB0").vs_battle_wepModels_t;
const WeaponOffsets = @import("views_30DB0")._wepModelOffsets;

export const pc_snapshot_weapon_layout: extern struct {
    bytes: usize,
    offsets: usize,
    seq: usize,
    offsets_header_bytes: usize,
    common_offsets_bytes: usize,
} = .{
    .bytes = @sizeOf(Weapon),
    .offsets = @offsetOf(Weapon, "offsets"),
    .seq = @offsetOf(Weapon, "seq"),
    .offsets_header_bytes = @offsetOf(WeaponOffsets, "polygonsOffset") + @sizeOf(c_int),
    .common_offsets_bytes = @sizeOf(WeaponOffsets),
};

/// orig: vs_actors_registerLoadedActor (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Puts `actor` into battle slot `slot`, runs its setup calls and links it into the actor chain.
pub fn vs_actors_registerLoadedActor(actor: ?*v.vs_battle_actor, slot: c_int, arg2: c_int, arg3: c_int, arg4: c_int, arg5: c_int) callconv(.c) void {
    comptime {
        _ = &pc_snapshot_actor_layout;
        _ = &pc_snapshot_weapon_layout;
    }
    _ = c.vs_actors_playActorAnimation(slot, 0, 0, 0);
    c.vs_actors_setActorDisplayFlags(slot, 0x1847);
    psx.at(v.g.vs_battle_actors(), slot).* = actor;
    c.vs_actors_initializeActorDefaults(psx.conv(c_uint, slot), arg2, arg3, arg4, arg5);
    c.vs_actors_setActorWalkRunSpeeds(slot, 0x9000, 0x12000);
    c.vs_battle_setEnemyCombatPose(slot, 0);

    const a = actor.?;
    if ((@as(c_int, a.allegiance) & 7) != 0) {
        if (slot != 0) {
            a.next = v.g.vs_battle_actors()[0].?.next;
            psx.put(&v.g.vs_battle_actors()[0].?.next, a);
        } else {
            psx.put(&a.next, null);
        }
    }
    if ((a.weaponDrawn & 1) != 0) {
        c.vs_actors_setActorDisplayFlags(slot, 0x1846);
    } else {
        c.vs_actors_setActorDisplayFlags(slot, 0x46);
    }
    a.aiSettings = 0;
    _ = c.vs_battle_aiCreateActorAiState(@ptrCast(actor), -1);
}
