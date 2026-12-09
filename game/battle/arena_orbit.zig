//! The arena boss's shared orbit and transition state.
const psx = @import("common").psx;
const views = @import("views_7EE98");

pub const ArenaOrbitState = extern struct {
    heading: u16,
    phase: u8,
    distanceCached: u8,
    distanceSquared: i32,
    reserved8: [2]u8,
    isOrbiting: u8,
    pathStep: u8,
    cooldown: i16,
    requested: i16,
    orbitAngle: i16,
    savedHeight: i16,
    healthPhase: u8,
    reserved15: u8,
    planSaved: u8,
    savedPlanCount: u8,
    startX: i16,
    startZ: i16,
    started: u8,
};

comptime {
    const std = @import("std");
    std.debug.assert(@offsetOf(ArenaOrbitState, "cooldown") == 0xc);
    std.debug.assert(@sizeOf(ArenaOrbitState) == 0x20);
    std.debug.assert(@offsetOf(ArenaOrbitState, "savedHeight") == @offsetOf(views.D_800F5920_t, "orbitHeight"));
    std.debug.assert(@offsetOf(ArenaOrbitState, "started") == @offsetOf(views.D_800F5920_t, "started"));
}

pub fn state() *?*ArenaOrbitState {
    return psx.Global(?*ArenaOrbitState, "vs_battle_aiArenaOrbit").ptr();
}
