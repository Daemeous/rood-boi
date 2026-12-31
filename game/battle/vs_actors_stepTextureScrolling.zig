//! Scrolls an actor's animated texture parts: moves each part's source window
//! inside its bounds (wrapping or bouncing) and queues a move packet
//! (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");
const model_images = @import("model_images.zig");
const c = @import("c_40564");
extern fn pc_actor_texture_scroll(actor: *const anyopaque, move: *const v.RECT, dx: c_int, dy: c_int, previous_x: c_int, previous_y: c_int) void;

/// orig: vs_battlePacketBegin (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Reads the packet cursor from the cursor (a file-scope static inline).
fn packetBegin() *v.DR_MOVE {
    return @ptrCast(@alignCast(common.scratch.get().nextPrim));
}

/// orig: vs_battlePacketEnd (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Stores the packet cursor past `p` into the cursor (a file-scope static inline).
fn packetEnd(p: *v.DR_MOVE) void {
    common.scratch.get().nextPrim = psx.at(p, 1);
}

/// orig: vs_actors_stepTextureScrolling (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Steps the four scrolling texture parts of `actor` and copies each moved window with a move packet.
pub fn vs_actors_stepTextureScrolling(actor: ?*v.D_800F4538_t) callconv(.c) void {
    const a = actor.?;
    const page: usize = a.textureSlot;
    if (c.pc_table_index_ok("actor texture slots", @intCast(page), 24, "actor texture slot", page, 0) == 0) return;
    // ROOD_PC: within the texture's image where it lies (model_images.zig)
    const place = model_images.origin(.model, @intCast(page)) orelse return;
    // The part bounds (textureCellOrigins from byte 8), the scroll states (textureScroll) and the part records (texMapOverlays).
    const bounds_base: [*]u8 = @as([*]u8, @ptrCast(&a.textureCellOrigins)) + 8;
    const state_base: [*]u8 = @ptrCast(&a.textureScroll);
    const part_base: [*]u8 = @ptrCast(&a.texMapOverlays);
    const originX: c_int = place.x;
    const originY: c_int = place.y;
    // Uninitialised in the original (the caller's register): 0 here, so the
    // first part's `bounds[2] != height` holds, as it does unless that register
    // happens to equal the part's width.
    var height: c_int = 0;
    var i: usize = 0;
    while (i < 4) : (i += 1) {
        const bounds = bounds_base + i * 8;
        if (bounds[2] != 0) {
            const state = state_base + i * 8;
            state[5] = psx.conv(u8, @as(c_int, state[5]) +% @divTrunc(v.g.vs_gametime_tickspeed().*, 2));
            if (state[4] < state[5]) {
                state[5] = 0;
                const part = part_base + i * 4;
                if (bounds[2] != 0 and @as(c_int, bounds[2]) != height) {
                    var width: c_int = part[2];
                    const px: c_int = state[0];
                    const dx: c_int = @as(i8, @bitCast(state[2]));
                    const py: c_int = state[1];
                    const dy: c_int = @as(i8, @bitCast(state[3]));
                    const sx: c_int = bounds[0];
                    height = part[3];
                    var x: c_int = px +% dx;
                    var y: c_int = py +% dy;
                    const limitX: c_int = sx +% bounds[2];
                    const limitY: c_int = @as(c_int, bounds[1]) +% bounds[3];
                    if (limitX < x +% width or x < sx) {
                        if (bounds[6] & 1 != 0) {
                            x -%= dx *% 2;
                            state[2] = psx.conv(u8, -%@as(c_int, state[2]));
                        } else x = sx;
                    }
                    if (limitY < y +% height or y < @as(c_int, bounds[1])) {
                        if (bounds[6] & 1 != 0) {
                            y -%= @as(c_int, @as(i8, @bitCast(state[3]))) *% 2;
                            state[3] = psx.conv(u8, -%@as(c_int, state[3]));
                        } else y = bounds[1];
                    }
                    state[0] = psx.conv(u8, x);
                    state[1] = psx.conv(u8, y);
                    const pack: c_int = if (@as(c_int, @bitCast(common.object.flags5AC(a).*)) & 0x8000000 == 0) 4 else 2;
                    x = @divTrunc(x, pack);
                    width = @divTrunc(width, pack);
                    const destX = @divTrunc(@as(c_int, part[0]), pack);
                    var rect: v.RECT = undefined;
                    rect.x = psx.conv(i16, originX +% x);
                    const packet = packetBegin();
                    rect.y = psx.conv(i16, originY +% y);
                    rect.w = psx.conv(i16, width);
                    rect.h = psx.conv(i16, height);
                    // ROOD_PC: within its kept texels when it is parked or unplaced (model_images.zig moveFor; then no in-between scroll: the
                    // scroll motion samples the space, S4)
                    if (!model_images.moveFor(a.instance.slot, @intCast(page), @ptrCast(packet), @ptrCast(&rect), originX +% destX, originY +% part[1])) continue;
                    packetEnd(packet);
                    pc_actor_texture_scroll(a, &rect, originX +% destX, originY +% part[1],
                        originX +% @divTrunc(px, pack), originY +% py);
                }
            }
        }
    }
}
