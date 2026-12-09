//! The moving-platform record in MPD section 12.
const v = @import("views_146C");

pub const MovingPlatform = extern struct {
    path: packed struct(u32) {
        sceneObjectId: u8,
        isLooping: bool,
        isHidden: bool,
        endWaypoint: u2,
        swapsColorsWhenFrozen: u2,
        startWaypoint: u2,
        reserved: u10,
        isMovingForward: bool,
        currentWaypoint: u2,
        currentSegment: u3,
    },
    motion: packed struct(u32) {
        isWaiting: bool,
        controlState: u7,
        terminalWaypoint: u2,
        reserved: u6,
        motionTicks: u16,
    },
    waypoints: [4]v.VECTOR,
    segmentVelocities: [6]v.VECTOR,
    positionX: i32,
    positionY: i32,
    positionZ: i32,
    tileCell: v._mpdRoomSection3,

    comptime {
        const Shared = v._mpdRoomSection12;
        if (@sizeOf(@This()) != @sizeOf(Shared) or
            @offsetOf(@This(), "waypoints") != @offsetOf(Shared, "waypoints") or
            @offsetOf(@This(), "segmentVelocities") != @offsetOf(v.RoomMotionVectors, "velocities") or
            @offsetOf(@This(), "positionX") != @offsetOf(Shared, "positionX") or
            @offsetOf(@This(), "tileCell") != @offsetOf(Shared, "tileCell"))
            @compileError("MPD moving platform layout changed");
    }
};
