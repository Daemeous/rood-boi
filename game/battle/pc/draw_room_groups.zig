//! Room group submission (D2: 2EA3C.s; oracle pc/src/room_geometry.c).
const c = @import("c_room_geometry");
const v = @import("views_room_geometry");
const common = @import("common");
const gte = common.gte;
const psx = common.psx;

/// The view's facing word (cutaway direction mask, first-person bit).
fn facingWord() *c_uint {
    return common.view.at(c_uint, 0);
}

const NativeBegin = *const fn (?*const anyopaque, c_uint, [*c]const c_uint) callconv(.c) c_int;
const NativeGroup = *const fn (?*const anyopaque, c_uint) callconv(.c) void;
const NativeEnd = *const fn ([*c]c_uint, [*c]c_uint) callconv(.c) [*c]c_uint;
const NativeGroupCut = *const fn (f32, f32) callconv(.c) void;
const NativeGroupMasked = *const fn () callconv(.c) void;
const NativeSeeThrough = *const fn (?*const anyopaque, c_uint, c_int, f32, f32) callconv(.c) void;
const SeeFrame = *const fn (c_int, c_int) callconv(.c) c_int;
const GroupBlack = *const fn (?*const anyopaque, c_uint) callconv(.c) c_int;
const LiveCameraActive = *const fn () callconv(.c) c_int;
const EditorFacing = *const fn () callconv(.c) c_uint;
const EditorHidden = *const fn (?*const anyopaque, c_uint) callconv(.c) c_int;
const WallsFrame = *const fn (?*const anyopaque, c_uint, c_int) callconv(.c) c_int;
const WallsGroup = *const fn (c_uint, c_int, [*c]f32, [*c]f32, [*c]c_int) callconv(.c) c_int;
const WallsYaw = *const fn (c_uint) callconv(.c) c_int;
const WallsAngleKeeps = *const fn (c_uint, c_int) callconv(.c) c_int;
const OcclusionFrame = *const fn (c_int) callconv(.c) void;
const SavePointHidden = *const fn (?*const anyopaque, c_uint) callconv(.c) c_int;
const PhotoWhole = *const fn () callconv(.c) c_int;
const SceneRoomData = *const fn () callconv(.c) ?*const anyopaque;

/// orig: vs_render_drawRoomGeometry (pc/src/room_geometry.c)
/// Submits the room's groups (a count, then 0x40-byte groups) into the
/// packet buffer at the cursor, honouring the facing mask, the
/// hidden flags and the native-room, free-camera and occlusion hooks.
pub fn drawRoomGroups(data: [*]u8, mode: c_uint) callconv(.c) void {
    const scratch = common.scratch.get();
    var packet: [*]c_uint = @ptrCast(@alignCast(scratch.nextPrim.?));
    const limit: [*]c_uint = packet + 0x10000 / @sizeOf(c_uint);
    const first = packet;
    const ot: [*]c_uint = @ptrCast(@alignCast(scratch.depthOt.?));
    const count: c_uint = @as(*align(1) const c_uint, @ptrCast(data)).*;
    var group: [*]u8 = data + 4;
    if (count > 4096) c.pc_unimplemented("room group count");
    const native = v.g.native();
    native.* = if (psx.weak(NativeBegin, "pc_room_native_begin")) |begin| begin(data, mode, first) else 0;
    const free_camera: c_int = @intFromBool(if (psx.weak(LiveCameraActive, "pc_live_camera_active")) |active| active() != 0 else false);
    const editor_facing = psx.weak(EditorFacing, "pc_room_editor_facing");
    const free_facing: c_uint = if (free_camera != 0 and editor_facing != null) editor_facing.?() else 0x10000;
    const photo_whole = psx.weak(PhotoWhole, "pc_room_photo_whole");
    const hidden_flags: c_uint = if (free_camera != 0 and photo_whole != null and photo_whole.?() != 0) 0x100 else 0x1100;
    const record = if (psx.weak(SceneRoomData, "pc_scene_room_data")) |room_data|
        @intFromPtr(data) == @intFromPtr(room_data()) and count <= 4096
    else
        false;
    if (record) {
        v.g.drawn_data().* = data;
        v.g.drawn_count().* = count;
        v.g.drawn_facing().* = if (free_camera != 0) free_facing else facingWord().*;
        var i: c_uint = 0;
        while (i < count) : (i +%= 1) v.g.drawn_groups()[i] = 0; // count <= 4096 here
    }
    // PC: the cutaway angle (gameplay_walls_angle) narrows the game's cut about the yaw the frame's facing bits came from
    // (gameplay only: not the free camera or an event script; -1 leaves the mask alone).
    const angle_yaw: c_int = if (free_camera != 0) -1 else if (psx.weak(WallsYaw, "pc_gameplay_walls_yaw")) |yaw| yaw(facingWord().*) else -1;
    const angle_keeps = psx.weak(WallsAngleKeeps, "pc_gameplay_walls_angle_keeps");
    // PC: wall pieces (gameplay_walls.c): the groups the mask can cut are decided as whole pieces, cut only while in the way.
    const pieces = record and angle_yaw >= 0 and if (psx.weak(WallsFrame, "pc_gameplay_walls_frame")) |frame|
        frame(data, facingWord().*, angle_yaw) != 0
    else
        false;
    // PC: see-through cut walls (gameplay_walls_see_through, the native room only): a piece in the way is drawn see-through
    // instead of left out, one out of the way the mask cuts shows its back see-through, the cut ones' black shells never.
    const see_through = psx.weak(NativeSeeThrough, "pc_room_native_see_through");
    const see_on = record and if (psx.weak(SeeFrame, "pc_gameplay_walls_see_frame")) |frame|
        frame(free_camera, @intFromBool(native.* != 0 and see_through != null)) != 0
    else
        false;
    const group_black = psx.weak(GroupBlack, "pc_room_group_black");
    var i: c_uint = 0;
    while (i < count) : ({
        i +%= 1;
        group += 0x40;
    }) {
        const flags: c_uint = @as(*align(1) const c_uint, @ptrCast(group)).*;
        var facing: c_uint = facingWord().*;
        if (free_camera != 0) facing = free_facing;
        if (@intFromPtr(packet) >= @intFromPtr(limit)) break;
        if (flags & hidden_flags != 0 or ((flags >> 15) & mode & 1) != 0) continue;
        if (psx.weak(SavePointHidden, "pc_room_savepoint_hidden")) |save| {
            if (save(data, i) != 0) continue; // PC: the photo mode hides save points (rood.ui.hide{savepoints})
        }
        if (free_camera != 0) {
            if (psx.weak(EditorHidden, "pc_room_editor_hidden")) |hidden| {
                if (hidden(data, i) != 0) continue;
            }
        }
        const game_kept: c_int = @intFromBool((facing >> 16) != 0 or ((flags ^ 255) & facing & 255) == 0);
        // The cut wall's black outside is never kept by the angle, nor drawn see-through.
        const black = game_kept == 0 and group_black != null and group_black.?(data, i) != 0;
        var kept: c_int = game_kept;
        if (kept == 0 and !black and angle_yaw >= 0 and angle_keeps != null) kept = angle_keeps.?(flags, angle_yaw);
        var cut: f32 = 0;
        var cut_previous: f32 = 0;
        var see: c_int = 0; // RENDER_SEE_BOTH (1): drawn see-through only; RENDER_SEE_BACK (2): drawn, its back see-through
        const decided: c_int = if (pieces) psx.weak(WallsGroup, "pc_gameplay_walls_group").?(i, game_kept, &cut, &cut_previous, &see) else -1;
        if (decided == 0) continue;
        if (decided < 0) {
            if (pieces) {
                // Not a piece's (cut from every direction, the alternate set, black shells): the mask and the angle alone.
                if (kept == 0) continue;
                if (see_on and game_kept == 0) see = 2;
            } else if (see_on and game_kept == 0) {
                if (black) continue;
                see = if (kept != 0) 2 else 1;
                cut = 1;
                cut_previous = 1;
            } else if (kept == 0) continue;
        }
        const gp: c_uint = (flags & 0xffff6000) | (if (flags & 0x800 != 0) @as(c_uint, 0) else 3);
        if (see != 0) {
            if (record) v.g.drawn_groups()[i] = @intCast(@as(c_uint, @intCast(see)) << 1); // record: count <= 4096
            see_through.?(group, gp, see, cut, cut_previous);
            if (see == 1) continue; // (not in the room list, no packets)
            cut = 0;
            cut_previous = 0;
        }
        const matrix: [*c]c.MATRIX = @ptrCast(@alignCast(group + 0x20));
        const view = gte.viewOf(matrix, gte.screenCurrent());
        const geometry_offset: c_uint = @as(*align(1) const c_uint, @ptrCast(group + 0x1c)).*;
        const geometry: [*c]c_uint = @ptrCast(@alignCast(data + geometry_offset));
        if (record) v.g.drawn_groups()[i] |= 1; // record: count <= 4096
        if (native.* != 0) {
            if (psx.weak(NativeGroupCut, "pc_room_native_group_cut")) |group_cut| {
                if (cut > 0 or cut_previous > 0) group_cut(cut, cut_previous);
            }
            if (game_kept == 0) {
                if (psx.weak(NativeGroupMasked, "pc_room_native_group_masked")) |masked| masked(); // its black outside left out
            }
            psx.weak(NativeGroup, "pc_room_native_group").?(group, gp);
        }
        packet = @ptrCast(@alignCast(c.pc_room_group_packets(geometry, packet, ot, gp, mode, limit, @ptrCast(&view))));
    }
    if (record) {
        if (psx.weak(OcclusionFrame, "pc_occlusion_frame")) |frame| frame(free_camera);
    }
    if (native.* != 0) packet = @ptrCast(@alignCast(psx.weak(NativeEnd, "pc_room_native_end").?(packet, ot)));
    native.* = 0;
    scratch.nextPrim = packet;
}

const NativeMarker = *const fn (?*const anyopaque, c_uint, [*c]const c_uint, c_int, c_int, c_int, c_uint) callconv(.c) c_int;

/// The floor trigger marker (vs_field_drawRoomTriggerMarker): the record's quad (a block of one group, the game's
/// layout: vs_field_triggerMarkerBlock_t) drawn with its first vertex at (x, y, z) in the shade `fill`, layered over
/// the room. The record is not written: room_native.c draws one mesh of the quad at the marker's place, and the game's
/// decisions for the quad's semi-transparent polygon (back face, visibility, ordering-table bucket) are made on a copy
/// of its words placed there. Only the hardware path draws it, as the room's semi-transparent polygons.
export fn pc_room_trigger_marker(record: [*]u8, mode: c_uint, x: c_int, y: c_int, z: c_int, fill: c_uint) callconv(.c) void {
    const marker = psx.weak(NativeMarker, "pc_room_native_marker") orelse return;
    const group: [*]u8 = record + 4;
    // The quad's words from the record, its first vertex where the marker stands (the record's end bounds the copy).
    const record_bytes = 0x7c;
    var words: [(record_bytes - 0x44) / 4]c_uint = undefined;
    const offset: usize = @as(*align(1) const c_uint, @ptrCast(group + 0x1c)).*;
    if (offset < record_bytes - words.len * 4 or offset + 12 > record_bytes) {
        c.pc_unimplemented("trigger marker geometry");
        return;
    }
    const count = (record_bytes - offset) / 4;
    @memcpy(@as([*]u8, @ptrCast(&words))[0 .. count * 4], record[offset .. offset + count * 4]);
    words[2] = @as(c_uint, @as(u16, @truncate(@as(c_uint, @bitCast(x))))) | (@as(c_uint, @as(u16, @truncate(@as(c_uint, @bitCast(y))))) << 16);
    words[3] = (words[3] & 0xffff0000) | @as(u16, @truncate(@as(c_uint, @bitCast(z))));
    const scratch = common.scratch.get();
    var packet: [*]c_uint = @ptrCast(@alignCast(scratch.nextPrim.?));
    const limit: [*]c_uint = packet + 0x10000 / @sizeOf(c_uint);
    const ot: [*]c_uint = @ptrCast(@alignCast(scratch.depthOt.?));
    const native = v.g.native();
    native.* = marker(record, mode, packet, x, y, z, fill);
    if (native.* == 0) return;
    const flags: c_uint = @as(*align(1) const c_uint, @ptrCast(group)).*;
    const gp: c_uint = (flags & 0xffff6000) | (if (flags & 0x800 != 0) @as(c_uint, 0) else 3);
    const matrix: [*c]c.MATRIX = @ptrCast(@alignCast(group + 0x20));
    const view = gte.viewOf(matrix, gte.screenCurrent());
    packet = @ptrCast(@alignCast(c.pc_room_group_packets(&words, packet, ot, gp, mode, limit, @ptrCast(&view))));
    packet = @ptrCast(@alignCast(psx.weak(NativeEnd, "pc_room_native_end").?(packet, ot)));
    native.* = 0;
    scratch.nextPrim = packet;
}
