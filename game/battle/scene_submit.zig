//! The room submission of pc/src/scene_submit.inc (compiled into pc/src/game/BATTLE/BATTLE.PRG/146C.c): the
//! scene's packets, the area map's frame and its host queries.
const fixed_angle = @import("common").fixed_angle;
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");
const sprite_item = @import("common").sprite_item;
const frames = @import("common").frames;

/// The scene's view.
fn view() *v.vs_view_t {
    return v.g.vs_view();
}

fn scratch() *v.vs_scratch_t {
    return v.g.vs_scratch();
}

/// The packet cursor (what the packets made so far end at).
fn cursor() ?*anyopaque {
    return psx.get(scratch().nextPrim);
}

const ItemCount = *const fn () callconv(.c) c_int;
const ViewLayer = *const fn (c_int, c_int) callconv(.c) void;

fn itemCount() c_int {
    return psx.weak(ItemCount, "pc_frame_count").?();
}

const PhotoLayer = *const fn (c_int, c_int, c_int) callconv(.c) void;

fn placeMinimap(first: c_int) void {
    psx.weak(ViewLayer, "pc_frame_view_layer").?(first, c.PC_LAYER_MINIMAP);
}

const minimapSlot = 5;

fn minimapOrderingEntry() *u32 {
    const entries: [*]u32 = @ptrCast(@alignCast(psx.get(scratch().depthOt).?));
    return &entries[minimapSlot];
}

const Site = *const fn (c_int, ?*anyopaque, c_int, c_int, ?*anyopaque, ?*anyopaque) callconv(.c) void;
const ShapesClip = *const fn (c_int, c_int, c_int, c_int) callconv(.c) void;
/// pc/src/save_picture.cpp: the camera yaw (game angles) the capture's camera has, 1 while it is in force.
const PictureYaw = *const fn (*c_int) callconv(.c) c_int;
const CutawayYaw = *const fn (c_int) callconv(.c) void;
/// ROOD_PC: the right stick's free view during an action turns the view drawn from the game's (pc/src/camera_stick.c), 4096 to the turn.
/// ROOD_PC: 0 while a host eye view is drawn (no cutaway: pc/src/camera_stick.c pc_camera_stick_cutaway).
const StickCutaway = *const fn () callconv(.c) c_int;
const StickViewYaw = *const fn () callconv(.c) c_int;
/// classic_hook.h pc_classic_minimap: the camera the area map is drawn from (its yaw) and how far it has slid in.
const MinimapRecord = extern struct { yaw: c_int, slide: c_int };
const site_minimap: c_int = 47; // PC_CLASSIC_SITE_MINIMAP

/// The area map's rooms by the game's own draw (the packets of vs_field_drawMinimapScene), from the camera yaw `yaw` (game angles), slid in `slide` steps of 8:
/// what drawRoomScene draws at a game frame, and what the minimap claim draws again at an image between two (pc_field_minimap_draw).
fn minimapScene(yaw: c_int, slide: c_int) void {
    var savedOffset: v.vs_battle_geomOffset = undefined;
    var mapOffset: v.vs_battle_geomOffset = undefined;
    var rotation: v.MATRIX = undefined;
    c.vs_field_buildMinimapRotation(psx.cptr(c.MATRIX, &rotation), 0x800 -% yaw);
    mapOffset.y = 196;
    mapOffset.x = 392 -% (slide << 4);
    c.vs_battle_getGeomOffset(psx.cptr(c.vs_battle_geomOffset, &savedOffset));
    c.vs_battle_setGeomOffset(psx.cptr(c.vs_battle_geomOffset, &mapOffset));
    v.g.pc_gte_anchored().* = 1;
    const mapView = @import("common").gte.viewOf(&rotation, @import("common").gte.screenCurrent());
    c.vs_field_drawMinimapScene(psx.cptr(c.vs_battle_scene, psx.get(v.g.vs_battle_roomData().sectionF).?), @ptrCast(&mapView));
    v.g.pc_gte_anchored().* = 0;
    c.vs_battle_setGeomOffset(psx.cptr(c.vs_battle_geomOffset, &savedOffset));
}

/// orig: pc_field_minimap_draw (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// The area map's rooms again from the camera yaw `yaw`, slid in `slide`, into the packets being made (the minimap claim's draw at an image between two game
/// frames: a private arena and table); what the game's draw keeps is put back by the caller.
pub fn minimapDraw(yaw: c_int, slide: c_int) callconv(.c) void {
    if (roomState() != 0x101 or psx.get(v.g.vs_battle_roomData().sectionF) == null) return;
    // The rooms are the area map's: held to the screen's right edge as the game's own draw of them is, whichever image they are drawn for.
    const first = itemCount();
    minimapScene(yaw, slide);
    placeMinimap(first);
}

/// orig: vs_field_drawRoomScene (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Submits the room: the effects and actors, the room's geometry with the facing bits of the compass, and the area map with its frame.
pub fn vs_field_drawRoomScene() callconv(.c) void {
    var clip: v.RECT = undefined;

    @import("common").gte.setFrame(&view().viewMatrix);
    c.vs_field_drawRoomTriggerMarkers();
    c.vs_battle_drawActorMarkers();
    c.vs_field_updateGimmickAnimationQueue();
    if (v.g.vs_field_areRoomUpdatesPaused().* == 0) {
        var i: c_int = 0;
        while (i < v.g.vs_gametime_tickspeed().* >> 1) : (i +%= 1) {
            c.vs_field_updateRoomEffects();
        }
    }
    c.vs_field_drawMovingPlatformShadows();
    c.vs_field_updateRoomWeather();

    const state: u16 = roomState();
    if (state != 0x101) return;
    if (psx.get(v.g.vs_battle_roomData().geometrySection) != null) {
        var vy: c_int = view().camera.angles.vy;
        // ROOD_PC: the walls the view drawn cuts away are its own: the right stick's free view during an action turns it.
        if (psx.weak(StickViewYaw, "pc_camera_stick_view_yaw")) |free| {
            vy = (vy +% free()) & 0xFFF;
        }
        // ROOD_PC: a save's picture is taken from the camera its location is given (pc/src/save_picture.cpp), so the walls the camera cuts away are
        // that camera's, not the player's.
        if (psx.weak(PictureYaw, "pc_save_picture_yaw")) |picture| {
            _ = picture(&vy);
        }
        // the masked angle is 0..0xFFF, so the shift amounts are 0..7
        const left: c_int = @as(c_int, 1) << @intCast((((0x9C0 -% vy) & 0xFFF) >> 9));
        const right: c_int = @as(c_int, 1) << @intCast((((0x840 -% vy) & 0xFFF) >> 9));
        const front: c_int = @as(c_int, 1) << @intCast((((0x900 -% vy) & 0xFFF) >> 9));
        // ROOD_PC: a host eye view (pc/src/camera_stick.c "the eye view") is drawn from inside the room: nothing cut away,
        // as in the game's own first-person view.
        const cut = if (psx.weak(StickCutaway, "pc_camera_stick_cutaway")) |cutaway| cutaway() != 0 else true;
        view().firstPersonViewFacing = (view().firstPersonViewFacing & 0xFFFF_FF00) |
            (if (cut) psx.conv(c_uint, left) | psx.conv(c_uint, right) | psx.conv(c_uint, front) else 0);
        // ROOD_PC: the cutaway angle (pc/src/gameplay_walls.c) narrows the mask's cut about the yaw these bits came from.
        if (psx.weak(CutawayYaw, "pc_gameplay_walls_view_yaw")) |cutaway| cutaway(vy);
        c.vs_field_drawRoomGeometry(psx.get(v.g.vs_battle_roomData().geometrySection));
    }
    if (roomState() != state or (v.g.vs_main_settings().simpleMap & 1) == 0 or
        psx.get(v.g.vs_battle_roomData().sectionF) == null)
    {
        return;
    }

    if (v.g.vs_field_isMinimapVisible().* != 0) {
        v.g.vs_field_minimapSlideFrame().* +%= 1;
        if (v.g.vs_field_minimapSlideFrame().* > 8) v.g.vs_field_minimapSlideFrame().* = 8;
    } else {
        v.g.vs_field_minimapSlideFrame().* -%= 2;
        if (v.g.vs_field_minimapSlideFrame().* < 0) v.g.vs_field_minimapSlideFrame().* = 0;
    }
    if (v.g.vs_field_minimapSlideFrame().* <= 0) return;

    // The map's drawing areas and frame are draw items placed at the table's slot 5 (the packets AddPrim linked there): the
    // first area is the other buffer's whole one, the second the map's window.
    const first = itemCount();
    const buffer = &v.g.vs_main_frames()[@intCast((v.g.vs_main_frameBuf().* +% 1) & 1)];
    const other = frames.place(buffer.draw, 0, 0, buffer.w, buffer.h);
    sprite_item.area(minimapOrderingEntry(), @intCast(other[0]), @intCast(other[1]), @intCast(other[2]), @intCast(other[3]), null);

    clip.x = @intCast(other[0] + 216);
    clip.y = 156;
    clip.w = 96;
    clip.h = 64;
    const yaw: c_int = view().camera.angles.vy;
    const slide: c_int = v.g.vs_field_minimapSlideFrame().*;
    // The rooms by the game's own draw, from the camera's yaw: through the classic claim (the minimap, classic_hook.h PC_CLASSIC_SITE_MINIMAP); the
    // display's images between two game frames draw their shapes between the two frames' (pc/src/ui_shapes.c).
    // ROOD_PC: the rooms' window, for that drawing at the display's rate, as the screen has it.
    if (psx.weak(ShapesClip, "pc_ui_shapes_clip")) |shapesClip| shapesClip(216, 156, 96, 64);
    const siteFirst = cursor();
    minimapScene(yaw, slide);
    var record = MinimapRecord{ .yaw = yaw, .slide = slide };
    if (psx.weak(Site, "pc_classic_site")) |site| site(site_minimap, &record, 0, 0, siteFirst, cursor());

    sprite_item.area(minimapOrderingEntry(), clip.x, clip.y, clip.w, clip.h, null);

    if ((v.g.vs_main_settings().simpleMap & 2) == 0) {
        placeMinimap(first);
        return;
    }

    // The frame's colours (the corners of its outline and the ends of its left edge): pulsing red while the weapon is drawn, else green.
    var frame_rgb: [4]c_int = undefined;
    var edge_rgb: [2]c_int = undefined;
    if (psx.get(v.g.vs_battle_characterState().*).?.weaponDrawn == 1) {
        const pulse = @divTrunc(fixed_angle.sineQ12(v.g.vs_field_minimapBorderPulsePhase().* << 8), 64);
        v.g.vs_field_minimapBorderPulsePhase().* +%= @divTrunc(v.g.vs_gametime_tickspeed().*, 2);
        const red: c_int = 128 -% pulse;
        frame_rgb = .{ rgb(red, 0, 0), rgb(red +% 32, 0, 0), rgb(red +% 63, 0, 0), rgb(red +% 32, 0, 0) };
        edge_rgb = .{ rgb(red +% 32, 0, 0), rgb(red, 0, 0) };
    } else {
        v.g.vs_field_minimapBorderPulsePhase().* = 0;
        frame_rgb = .{ rgb(0, 128, 0), rgb(0, 192, 0), rgb(0, 255, 0), rgb(0, 192, 0) };
        edge_rgb = .{ rgb(0, 192, 0), rgb(0, 128, 0) };
    }
    // Added last drawn first: the outline's three segments (the polyline's, in order), the left edge, then the draw mode (B+F).
    const outlineFirst = itemCount();
    const corners = [4]c_int{ xyOf(215, 155), xyOf(313, 155), xyOf(313, 220), xyOf(215, 220) };
    var seg: usize = 3;
    while (seg > 0) {
        seg -= 1;
        _ = sprite_item.lineG2(minimapOrderingEntry(), true, frame_rgb[seg], corners[seg], frame_rgb[seg + 1], corners[seg + 1]);
    }
    _ = sprite_item.lineG2(minimapOrderingEntry(), true, edge_rgb[0], xyOf(215, 220), edge_rgb[1], xyOf(215, 155));
    // ROOD_PC: the frame is the area map's as its rooms are (made after the classic claim, so not by its site): hidden with them in a held photo
    // (draw_items.h pc_photo_layer_of: the minimap is the game's 2D).
    psx.weak(PhotoLayer, "pc_frame_photo_layer").?(outlineFirst, itemCount(), c.PC_ITEM_PHOTO_GAME2D);
    c.pc_insert_tpage(minimapSlot, 96);
    placeMinimap(first);
}

/// A colour word from its parts (the low byte of each).
fn rgb(r: c_int, g: c_int, b: c_int) c_int {
    return (r & 0xFF) | (g & 0xFF) << 8 | (b & 0xFF) << 16;
}

/// A corner's packed screen position (x low, y high).
fn xyOf(x: c_int, y: c_int) c_int {
    return (x & 0xFFFF) | y << 16;
}

/// `*(u_short*)&vs_battle_roomData`: the room section's first two bytes.
fn roomState() u16 {
    const p: *const u16 = @ptrCast(v.g.vs_battle_roomData());
    return p.*;
}

/// The action request running now (the action state's queue head), or null outside the action state.
fn runningAction() ?*v.vs_battle_ActionRequest {
    if (v.g.vs_battle_execMode().* != 2 or v.g.vs_battle_actionState().* == null) return null;
    const block = v.g.vs_battle_actionState().*.?;
    return &block.queue[block.queueIndex & 3];
}

/// Whether a target entry is an actor (the others are points).
fn targetsActor(entry: anytype) bool {
    return entry.kind == 0;
}

/// orig: pc_battle_action (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Host query for the interactive fog: the battle action running now (performer, action, phase, chain step, kind, aim point and first target actor); 0 when none runs.
pub fn battleAction(actor: *c_int, action: *c_int, phase: *c_int, chain: *c_int, kind: *c_int, plain: *c_int, aim: *[3]c_int, target: *c_int) callconv(.c) c_int {
    const a = runningAction() orelse return 0;
    const block = v.g.vs_battle_actionState().*.?;
    actor.* = a.primaryTarget.target.targetActor;
    action.* = a.actionIndex;
    phase.* = psx.conv(c_int, v.g._cameraMode().*);
    chain.* = psx.conv(c_int, block.queueIndex);
    // the actions table has 256 entries: the index is checked first
    kind.* = if (a.actionIndex < 256) @as(c_int, psx.getBits(&v.g.actions()[a.actionIndex], "type")) else 0;
    plain.* = if (a.actionIndex < 256) @intFromBool(psx.getBits(&v.g.actions()[a.actionIndex], "unk2_0") == 0) else 1;
    aim[0] = block.selection.focusPosition.vx;
    aim[1] = block.selection.focusPosition.vy;
    aim[2] = block.selection.focusPosition.vz;
    target.* = if (a.targetCount != 0 and targetsActor(a.targets[0])) @as(c_int, a.targets[0].target.targetActor) else -1;
    return 1;
}

/// orig: pc_battle_action_targets (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Host query for the depth of field's camera subject: every actor the running action targets (the actor slots, at most `max`; area and point targets are left out); returns their count, 0 when no action runs.
pub fn battleActionTargets(out: [*]c_int, max: c_int) callconv(.c) c_int {
    const a = runningAction() orelse return 0;
    var n: c_int = 0;
    var i: c_int = 0;
    while (i < @as(c_int, a.targetCount) and n < max) : (i +%= 1) {
        const entry = psx.at(&a.targets, i);
        if (!targetsActor(entry)) continue;
        out[@intCast(n)] = @as(c_int, entry.target.targetActor);
        n += 1;
    }
    return n;
}

/// orig: pc_battle_event_running (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Whether an event loads or runs.
pub fn battleEventRunning() callconv(.c) c_int {
    return @intFromBool(v.g.vs_event_playbackPhase().* != 0);
}

/// orig: pc_battle_event_id (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// The running event's id ((source << 12) | event file), or -1 when none runs.
pub fn battleEventId() callconv(.c) c_int {
    if (v.g.vs_event_playbackPhase().* == 0) return -1;
    const id: c_int = (@as(c_int, v.g.vs_event_eventSource().*) << 12) | @as(c_int, v.g._evtFile().*);
    return @as(c_int, psx.conv(u16, id));
}

/// orig: pc_battle_camera_target (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// The point the battle camera follows in its modes 1 and 3 (weapon drawn, a target chosen); 0 when there is none.
pub fn battleCameraTarget(position: *[3]c_int) callconv(.c) c_int {
    const character = psx.get(v.g.vs_battle_characterState().*);
    if (character == null or character.?.weaponDrawn != 1 or v.g.vs_battle_actionState().* == null) return 0;
    const block = v.g.vs_battle_actionState().*.?;
    if (block.highlightedTargetPreviewIndex == 0xFF or block.previewCount == 0 or block.highlightedTargetPreviewIndex >= 23) return 0;
    position[0] = block.previews[block.highlightedTargetPreviewIndex].position.vx;
    position[1] = block.previews[block.highlightedTargetPreviewIndex].position.vy;
    position[2] = block.previews[block.highlightedTargetPreviewIndex].position.vz;
    return 1;
}

/// The script pointer of event thread `i` (vs_event_threadCursors holds guest-range byte pointers).
fn eventThread(i: usize) ?[*]u8 {
    return @ptrCast(v.g.vs_event_threadCursors()[i]);
}

/// orig: pc_battle_camera_focus (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Host query for the depth of field's camera subject. out: [0] the battle state vs_battle_execMode (-1 without the action block), [1] the camera mode,
/// [2] a target candidate is chosen, [3..5] its point, [6] an area point, [7..9] it, [10..12] the camera's look-at in world units, [13] the candidate's actor slot.
pub fn battleCameraFocus(out: *[14]c_int) callconv(.c) void {
    @memset(out, 0);
    const block = v.g.vs_battle_actionState().*;
    out[0] = if (block != null) psx.conv(c_int, v.g.vs_battle_execMode().*) else -1;
    out[1] = psx.conv(c_int, v.g._cameraMode().*);
    if (block != null and v.g.vs_battle_execMode().* == 2) {
        const b = block.?;
        const mode = v.g._cameraMode().*;
        if ((mode == 1 or mode == 3) and b.highlightedTargetPreviewIndex != 0xFF and b.previewCount != 0 and b.highlightedTargetPreviewIndex < 23) {
            out[2] = 1;
            out[3] = b.previews[b.highlightedTargetPreviewIndex].position.vx;
            out[4] = b.previews[b.highlightedTargetPreviewIndex].position.vy;
            out[5] = b.previews[b.highlightedTargetPreviewIndex].position.vz;
            out[13] = b.previews[b.highlightedTargetPreviewIndex].actorId;
        } else if (mode == 2) {
            out[6] = 1;
            out[7] = b.pendingAreaTargetCenter.vx;
            out[8] = b.pendingAreaTargetCenter.vy;
            out[9] = b.pendingAreaTargetCenter.vz;
        }
    }
    out[10] = v.g.vs_view().camera.lookAt.vx >> 12;
    out[11] = v.g.vs_view().camera.lookAt.vy >> 12;
    out[12] = v.g.vs_view().camera.lookAt.vz >> 12;
}

/// orig: pc_battle_event_threads (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Host query for the cutscene player: the event runner's state and skip state, and per script thread its offset in the script buffer (-1 when not running), the opcode there and that opcode's handler; returns whether an event loads or runs.
pub fn battleEventThreads(state: *[2]c_int, offset: *[4]c_int, opcode: *[4]c_int, handler: *[4]?*anyopaque) callconv(.c) c_int {
    const running = v.g.vs_event_playbackPhase().*;
    state[0] = running;
    state[1] = v.g.vs_event_skipState().*;
    for (0..4) |i| {
        const pc = if (running == 4) eventThread(i) else null;
        const base = v.g.vs_event_scriptBuffer().*;
        offset[i] = if (pc != null and base != null) psx.conv(c_int, @intFromPtr(pc.?) -% @intFromPtr(base.?)) else -1;
        opcode[i] = if (pc != null) pc.?[0] else -1;
        handler[i] = if (pc != null) @ptrCast(@constCast(v.g._opcodeFunctionTable()[pc.?[0]])) else null;
    }
    return @intFromBool(running != 0);
}

/// orig: pc_battle_event_arguments (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Host query for the cutscene sequencer: the raw operand bytes of the opcode thread `thread` is at (the count is the interpreter's operand size less the opcode), the text box line of opcode 0x11 and, for the object handlers, the actor its first operand names; 0 when the thread is not running.
pub fn battleEventArguments(thread: c_int, args: [*]c_int, line: *c_int, actor: *c_int) callconv(.c) c_int {
    line.* = -1;
    actor.* = -1;
    if (v.g.vs_event_playbackPhase().* != 4 or thread < 0 or thread >= 4) return 0;
    const pc = eventThread(@intCast(thread)) orelse return 0;
    const n: c_int = @as(c_int, v.g.vs_event_opcodeSizes()[pc[0]]) - 1;
    if (n < 0 or n > 16) return 0;
    if (pc[0] == 0x11 and n >= 3) line.* = pc[2];
    switch (pc[0]) {
        // object placement, move, face, transform and animation: the first short is an actor reference
        0x20, 0x21, 0x22, 0x2b, 0x2c, 0x33, 0x34, 0x35, 0x36 => {
            if (n >= 2) {
                const ref: c_uint = @as(c_uint, pc[1]) | (@as(c_uint, pc[2]) << 8);
                if ((ref >> 12) < 2) {
                    const resolved = c.vs_event_resolveScriptActorReference(psx.conv(u16, ref));
                    if (resolved >= 0 and resolved <= 16) actor.* = resolved;
                }
            }
        },
        else => {},
    }
    var i: usize = 0;
    while (i < n) : (i += 1) args[i] = pc[i + 1];
    return n;
}

/// orig: pc_battle_event_waiting (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Host query for the cutscene viewer's auto-advance: the pad bits the running event's threads wait on (opcode 0x15's mask; Circle for a shown text box or a screen of its own), 0 when nothing.
pub fn battleEventWaiting() callconv(.c) c_int {
    if (v.g.vs_event_playbackPhase().* != 4) return 0;
    var mask: c_int = 0;
    for (0..4) |i| {
        const pc = eventThread(i) orelse continue;
        if (pc[0] == 0x15) {
            mask |= pc[1];
        } else if (pc[0] == 0x11 and pc[1] < 8 and v.g.vs_battle_textBoxStatuses()[pc[1]] != 0) {
            mask |= 0x20;
        } else if (pc[0] == 0x59 and v.g.vs_event_isMenuTransitionActive().* != 0) {
            mask |= 0x20;
        }
    }
    return mask;
}
