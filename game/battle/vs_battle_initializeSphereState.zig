//! Builds the 9x9 grid record's perimeter edge table (pc/src/game/BATTLE/BATTLE.PRG/573B8.c).
const psx = @import("common").psx;
const v = @import("views_573B8");
const c = @import("c_573B8");

// The snapshot follows vs_battle_targetSphere through the same typed view as the game: the block's size, its two
// pointers to the target rows (targetList0, the candidates; targetList1, the triggers), places in the heap or the statics,
// and its labels' limb names (vs_battle_initTargetSelectionRow: a vs_battle_limbNames text, in the battle's data), places.
export const pc_snapshot_target_sphere_layout: extern struct {
    size: usize,
    lists: [2]usize,
    labels: usize,
    label_size: usize,
    label_count: usize,
    limb_name: usize,
} = .{
    .size = @sizeOf(v.D_800EB9B8_t),
    .lists = .{ @offsetOf(v.D_800EB9B8_t, "targetList0"), @offsetOf(v.D_800EB9B8_t, "targetList1") },
    .labels = @offsetOf(v.D_800EB9B8_t, "labels"),
    .label_size = @sizeOf(v.D_800EB9B8_unk990),
    .label_count = @typeInfo(@FieldType(v.D_800EB9B8_t, "labels")).array.len,
    .limb_name = @offsetOf(v.D_800EB9B8_unk990, "limbName"),
};

/// orig: vs_battle_initializeSphereState (pc/src/game/BATTLE/BATTLE.PRG/573B8.c)
/// Allocates and clears the grid record if needed, then writes its 720 edge entries around the grid.
pub fn vs_battle_initializeSphereState() callconv(.c) void {
    comptime {
        _ = &pc_snapshot_target_sphere_layout;
    }
    if (v.g.vs_battle_targetSphere().* == null) {
        v.g.vs_battle_targetSphere().* = @ptrCast(@import("common").heap.new(c, v.D_800EB9B8_t));
    }
    c.vs_battle_rMemzero(v.g.vs_battle_targetSphere().*, @sizeOf(v.D_800EB9B8_t));
    var index: c_int = 0;
    v.g.vs_battle_targetSphere().*.?.selectedTarget = 0xFF;
    const edges: [*]align(1) i16 = @ptrCast(&v.g.vs_battle_targetSphere().*.?.outlines);

    var x: c_int = 0;
    var y: c_int = 0;

    // Top edge, alternating row and column segments.
    y = 0;
    while (true) : (y +%= 1) {
        x = 0;
        while (x < 9) : (x +%= 1) {
            edges[@intCast(index)] = psx.conv(i16, x +% (y << 4) +% ((x +% 1) << 8) +% (y << 12));
            index +%= 1;
        }
        if (y == 9) break;
        x = 0;
        while (x < 10) : (x +%= 1) {
            edges[@intCast(index)] = psx.conv(i16, x +% (y << 4) +% (x << 8) +% ((y +% 1) << 12));
            index +%= 1;
        }
    }

    // Right edge.
    x = 0;
    while (true) : (x +%= 1) {
        y = 9;
        while (y > 0) : (y -%= 1) {
            edges[@intCast(index)] = psx.conv(i16, x +% (y << 4) +% (x << 8) +% ((y -% 1) << 12));
            index +%= 1;
        }
        if (x == 9) break;
        y = 9;
        while (y >= 0) : (y -%= 1) {
            edges[@intCast(index)] = psx.conv(i16, x +% (y << 4) +% ((x +% 1) << 8) +% (y << 12));
            index +%= 1;
        }
    }

    // Bottom edge.
    y = 9;
    while (true) : (y -%= 1) {
        x = 9;
        while (x > 0) : (x -%= 1) {
            edges[@intCast(index)] = psx.conv(i16, x +% (y << 4) +% ((x -% 1) << 8) +% (y << 12));
            index +%= 1;
        }
        if (y == 0) break;
        x = 9;
        while (x >= 0) : (x -%= 1) {
            edges[@intCast(index)] = psx.conv(i16, x +% (y << 4) +% (x << 8) +% ((y -% 1) << 12));
            index +%= 1;
        }
    }

    // Left edge.
    x = 9;
    while (true) : (x -%= 1) {
        y = 0;
        while (y < 9) : (y +%= 1) {
            edges[@intCast(index)] = psx.conv(i16, x +% (y << 4) +% (x << 8) +% ((y +% 1) << 12));
            index +%= 1;
        }
        if (x == 0) break;
        y = 0;
        while (y < 10) : (y +%= 1) {
            edges[@intCast(index)] = psx.conv(i16, x +% (y << 4) +% ((x -% 1) << 8) +% (y << 12));
            index +%= 1;
        }
    }
}
