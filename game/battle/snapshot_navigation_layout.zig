const v = @import("views_actor_cleanup");

const ActorAI = v.vs_battle_aiState;
const RoomAI = v.D_800F58BC_t;

/// The AI records' data links. The callback slots have their own catalog.
pub export const pc_snapshot_ai_layout: extern struct {
    actor_bytes: usize,
    room_bytes: usize,
    actor_links: [8]usize,
    candidates: usize,
    engaged: [2]usize,
    registered: usize,
    callbacks: [2]usize,
} = .{
    .actor_bytes = @sizeOf(ActorAI),
    .room_bytes = @sizeOf(RoomAI),
    .actor_links = .{
        @offsetOf(ActorAI, "actor"),
        @offsetOf(ActorAI, "object"),
        @offsetOf(ActorAI, "stats"),
        @offsetOf(ActorAI, "position60"),
        @offsetOf(ActorAI, "tilePointer"),
        @offsetOf(ActorAI, "route"),
        @offsetOf(ActorAI, "next1A0"),
        @offsetOf(ActorAI, "candidate"),
    },
    .candidates = @offsetOf(ActorAI, "entries"),
    .engaged = .{
        @offsetOf(RoomAI, "engagedHead"),
        @offsetOf(RoomAI, "engagedCursor"),
    },
    .registered = @offsetOf(RoomAI, "registered"),
    .callbacks = .{ @offsetOf(ActorAI, "callback"), @offsetOf(ActorAI, "savedCallback") },
};
