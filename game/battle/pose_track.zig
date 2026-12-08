//! A key and its accumulated track delta in the actor's pose buffers.
const views = @import("views_44F14");

const Vector = views.SVECTOR;
pub const TrackPair = extern struct {
    key: Vector,
    interveningKeys: [83]Vector,
    delta: Vector,
};

comptime {
    const std = @import("std");
    const Pose = views.D_800F4538_unkC54;
    std.debug.assert(@offsetOf(TrackPair, "delta") == @offsetOf(Pose, "rotationDeltas") - @offsetOf(Pose, "turns"));
    std.debug.assert(@offsetOf(TrackPair, "delta") == @offsetOf(Pose, "scaleDeltas") - @offsetOf(Pose, "scaleKeys"));
}
