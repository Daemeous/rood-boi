//! Copy the actor stats that the AI mutates during planning.
const ActorStats = @import("views_74088").vs_battle_actor2;
const c = @import("c_battle_helpers");

const Gait = extern struct {
    movementClass: u8,
    walkSpeed: u8,
    gaitClass: u8,
    runSpeed: u8,
};

// Only the fields the planning snapshot copies. The gaps belong to the
// surrounding actor stats record.
const PlanningStats = extern struct {
    name: @FieldType(ActorStats, "name"),
    currentHP: i16,
    maxHP: i16,
    currentMP: i16,
    maxMP: i16,
    other_base_stats: [0x10]u8,
    gait: Gait,
    equipment: [0x398 - 0x34]u8,
    limbs: @FieldType(ActorStats, "limbs"),
    other_limb_stats: [0x948 - 0x8c0]u8,
    statuses: i32,
};

comptime {
    for (.{ "currentHP", "maxHP", "currentMP", "maxMP", "limbs", "statuses" }) |field| {
        if (@offsetOf(PlanningStats, field) != @offsetOf(ActorStats, field)) {
            @compileError("Unexpected layout of planning stats field " ++ field);
        }
    }
    if (@offsetOf(PlanningStats, "gait") != @offsetOf(ActorStats, "movementClass")) {
        @compileError("Unexpected AI planning gait layout");
    }
}

/// orig: vs_battle_aiCopyPlanningActorStats (pc/src/battle_helpers.c)
pub fn copyActorStats(src: *align(1) const PlanningStats, dst: *align(1) PlanningStats) callconv(.c) void {
    const hp = src.currentHP;
    const max_hp = src.maxHP;
    const mp = src.currentMP;
    const max_mp = src.maxMP;
    const statuses = src.statuses;
    const gait = src.gait;
    dst.currentHP = hp;
    dst.maxHP = max_hp;
    dst.currentMP = mp;
    dst.maxMP = max_mp;
    dst.statuses = statuses;
    dst.gait = gait;
    c.vs_main_memcpy(&dst.limbs, @constCast(&src.limbs), @sizeOf(@FieldType(PlanningStats, "limbs")));
}
