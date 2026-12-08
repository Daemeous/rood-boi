//! Surface and trigger flags in MPD section 3.
pub const MpdTileCell = packed struct(u32) {
    surfaceKind: u5,
    reserved5: u1,
    blocksSphereTerrain: bool,
    reserved7: u3,
    doorPassability: u3,
    hasEventTrigger: bool,
    isPlatformDocked: bool,
    reserved15: u1,
    hasRoomTrigger: bool,
    isPit: bool,
    occlusionAndFloorFlags: u2,
    reserved: u12,
};
