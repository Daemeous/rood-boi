//! Room navigation grid setup (D2: 7E05C.s; oracle pc/src/navigation.c).
const RoomTiles = @import("../nav_grid.zig").RoomTiles;
const c = @import("c_navigation");
const v = @import("views_navigation");
const room_views = @import("views_146C");
const grid_views = @import("views_actor_cleanup"); // the navigation record's type and its global

const GridHeader = grid_views.D_800F58BC_t;
const TileGrid = [32][32]u16;

const TileBounds = extern struct {
    maxX: u8,
    maxZ: u8,
    minX: u8,
    minZ: u8,
};

const RoomNavigationSection = extern struct {
    areaLinks: [256]u32,
    patrolRoutes: [4][8]u16,
    waypoints: [8]u16,
    settings: u32,
    routeGates: [8]u32,
    reserved: [0x20]u8,
    bounds: TileBounds,
    occupancy: [0]u8,
};

const Nav = @import("common").pad.Nav;

export const pc_snapshot_nav_layout: extern struct {
    bytes: usize,
    bitmap: usize,
    absent: [5]usize,
} = .{
    .bytes = @sizeOf(Nav),
    .bitmap = @offsetOf(Nav, "bitmap"),
    .absent = .{
        @offsetOf(RoomNavigationSection, "patrolRoutes"),
        @offsetOf(RoomNavigationSection, "waypoints"),
        @offsetOf(RoomNavigationSection, "routeGates"),
        @offsetOf(RoomNavigationSection, "settings"),
        @offsetOf(RoomNavigationSection, "occupancy"),
    },
};

const Grid = extern struct {
    header: GridHeader,
    cells: TileGrid,
    heights: TileGrid,
};

// The first part of the generated header holds the room's dimensions and options.
pub const RoomOptions = extern struct {
    bounds: TileBounds,
    dimensions: u16,
    reserved6: [2]u8,
    defaultActionDelay: u16,
    allowsNonSpellActions: u8,
    reservedB: [2]u8,
    engagementLimit: u8,
    reservedE: [6]u8,
    flightCeiling: i32,
};

const FloorTrigger = extern struct {
    tileX: i16,
    tileZ: i16,
    floorLayer: i16,
    kind: u16,
    switchValue: u16,
};

comptime {
    const std = @import("std");
    std.debug.assert(@offsetOf(RoomNavigationSection, "bounds") == 0x494);
    std.debug.assert(@offsetOf(RoomNavigationSection, "occupancy") == 0x498);
    std.debug.assert(@offsetOf(Grid, "cells") == @offsetOf(GridHeader, "cells"));
    std.debug.assert(@offsetOf(Grid, "heights") == @offsetOf(Grid, "cells") + 0x800);
    std.debug.assert(@sizeOf(Grid) == @sizeOf(GridHeader) + 0x1000);
    std.debug.assert(@offsetOf(RoomOptions, "dimensions") == @offsetOf(GridHeader, "unk4"));
    std.debug.assert(@offsetOf(RoomOptions, "defaultActionDelay") == @offsetOf(GridHeader, "unk8"));
    std.debug.assert(@offsetOf(RoomOptions, "allowsNonSpellActions") == @offsetOf(GridHeader, "allowsNonSpellActions"));
    std.debug.assert(@offsetOf(RoomOptions, "engagementLimit") == @offsetOf(GridHeader, "engagementLimit"));
    std.debug.assert(@offsetOf(RoomOptions, "flightCeiling") == @offsetOf(GridHeader, "flightCeiling"));
}

/// orig: vs_battle_aiInitializeRoomAiMap (pc/src/navigation.c)
/// Bind the room's navigation tables and build the tile flags and heights.
pub fn buildNavigationGrid() callconv(.c) void {
    comptime {
        _ = &pc_snapshot_nav_layout;
        _ = &@import("../snapshot_navigation_layout.zig").pc_snapshot_ai_layout;
    }
    const section: ?*align(2) RoomNavigationSection = @ptrCast(@alignCast(room_views.g.vs_battle_roomData().section6));
    // The table slots retain their offsets as sentinel values when section 6 is absent.
    const tables: *allowzero align(2) RoomNavigationSection = @ptrCast(section);
    v.g.vs_battle_roomExitLinks().* = @ptrCast(section);
    v.g.vs_battle_roomNavigationPatrolRoutes().* = @ptrCast(&tables.patrolRoutes);
    v.g.vs_battle_roomNavigationWaypoints().* = @ptrCast(&tables.waypoints);
    v.g.vs_battle_roomNavigationSettings().* = @ptrCast(&tables.settings);
    v.g.vs_battle_roomNavigationRouteGates().* = @ptrCast(&tables.routeGates);
    v.g.vs_battle_roomNavigationOccupancy().* = @ptrCast(&tables.occupancy);
    const bytes = @sizeOf(Grid);
    const grid: *Grid = @ptrCast(@alignCast(@import("common").heap.new(c, Grid) orelse {
        c.pc_unimplemented("navigation allocation failed");
        return;
    }));
    grid_views.g.vs_battle_aiRoomAiState().* = &grid.header;
    c.vs_core_memoryClearAlignedWords(grid, bytes);
    RoomTiles.flags().* = &grid.cells;
    RoomTiles.heights().* = &grid.heights;
    const options: *RoomOptions = @ptrCast(&grid.header);
    const size = c._getCollisionMapDimensions(0);
    const packed_size: u16 = @truncate(((size & 0xffff) >> 4) | (size >> 12));
    options.dimensions = packed_size;
    options.bounds.maxX = @truncate(packed_size);
    options.bounds.maxZ = @truncate(packed_size >> 8);
    options.flightCeiling = -%(@as(c_int, c.vs_field_roomFlightCeilingParameter()) *% 64);
    // Missing tiles retain the preceding flags and add the blocked bit.
    var flags: c_uint = 0;
    var i: c_uint = 0;
    while (i < 1024) : (i += 1) {
        const x = i & 31;
        const z = i >> 5;
        if (c.vs_field_collisionCellAt(x, z, 0)) |tile| {
            const raw = tile.*;
            flags = ((raw >> 23) & 15) | (((raw >> 27) & 1) << 4) | (((raw >> 17) & 1) << 5) |
                (((raw >> 28) & 1) << 6) | (((raw >> 31) & 1) << 11) | (((raw >> 30) & 1) << 12) |
                (((raw >> 29) & 1) << 13);
            grid.heights[z][x] = @truncate(@as(c_uint, @bitCast(c.vs_battle_aiSampleAiTileGroundHeight(@bitCast(x), @bitCast(z)) >> 6)) & 0x3ff);
            if (c.vs_field_findRoomTriggerAtTile(x, z, 0)) |object| {
                const trigger: *const FloorTrigger = @ptrCast(object);
                if (trigger.kind < 16 and trigger.switchValue < 2) flags |= @as(c_uint, 1) << @as(u5, @intCast(trigger.switchValue + 8));
            }
        } else {
            flags |= 0x8000;
        }
        grid.cells[z][x] = @truncate(flags);
    }
    c.vs_battle_aiBuildAiTerrainHeightsWithWorkspace();
    if (section) |s| {
        const settings = s.settings;
        options.bounds = s.bounds;
        options.engagementLimit = @truncate(settings >> 29);
        options.defaultActionDelay = @truncate((settings << 3) >> 24);
        options.allowsNonSpellActions = @truncate((settings << 11) >> 31);
    } else {
        options.defaultActionDelay = 150;
    }
    c.vs_battle_aiUpdateRouteGateAvailability();
}
