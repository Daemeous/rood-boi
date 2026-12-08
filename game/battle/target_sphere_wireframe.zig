//! The prefix shared by the target sphere wireframe builders and renderer.
// Battle_TargetVolume (func_800C1564_t) and the wireframe prefix of
// Battle_TargetSphere. The generated C views still own the shared ABI.
pub const TargetVolume = extern struct {
    kind: u8,
    reserved: u8,
    angle: i16,
    extents: [4]u8,
    position: [4]i16,
};

pub const TargetSphereWireframe = extern struct {
    volumes: [2]TargetVolume,
    depth: i16,
    cameraYaw: i16,
    wirePhase: extern struct {
        x: i16,
        y: i16,
        z: i16,
        wireShape: i16,
    },
    targetCount: u8,
    selectedTarget: u8,
    sphereMode: u8,
    reserved: [2]u8,
    targetMode: u8,
    vertexCount: i16,
};
