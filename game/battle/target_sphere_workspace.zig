//! Temporary data passed between the targeting sphere's draw routines.
const c = @import("c_573B8");
const psx = @import("common").psx;
const Matrix = @import("views_573B8").MATRIX;
const TargetVolume = @import("target_sphere_wireframe.zig").TargetVolume;

const Workspace = extern struct {
    basis: extern union {
        flat: [12]i16,
        circle: [3][3]i16,
        curved: [3][4]i16,
    },
    sine: [40]i16,
    volumes: [2]TargetVolume,
    scaled: Matrix,
    cameraBasis: [3][4]i16,
};

comptime {
    if (@sizeOf(Workspace) != @sizeOf(c.vs_battle_sphere_workspace))
        @compileError("target sphere workspace layout changed");
    for (.{ "basis", "sine", "volumes", "scaled", "cameraBasis" }) |field| {
        if (@offsetOf(Workspace, field) != @offsetOf(c.vs_battle_sphere_workspace, field))
            @compileError("target sphere workspace field moved: " ++ field);
    }
}

pub inline fn get() *Workspace {
    return psx.Global(Workspace, "vs_battle_targetSphereWorkspace").ptr();
}
