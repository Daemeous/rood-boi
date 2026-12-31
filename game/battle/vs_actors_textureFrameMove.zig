//! Queues one frame of an actor's texture-map sprite as a DR_MOVE packet
//! (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");
const c = @import("c_40564");
const model_images = @import("model_images.zig");

const TextureAnimationFrames = extern struct {
    paletteFadeState: [2]u8,
    frames: [2]v.func_800AB098_t,
};

comptime {
    const std = @import("std");
    const type_size = @sizeOf(@FieldType(v.D_800F4538_t, "textureAnimationFrames"));
    std.debug.assert(@sizeOf(TextureAnimationFrames) == type_size);
}

/// orig: vs_actors_textureFrameMove (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Draws animation frame `frame` of `index` from the actor's texture-map overlay as a move packet.
pub fn vs_actors_textureFrameMove(actor: ?*v.D_800F4538_t, index: c_int, frame: c_int) callconv(.c) void {
    const a = actor.?;
    const sel: c_int = v.g.vs_actors_sharedSequenceBankIndex().*;
    if (psx.at(&a.textureRowOffsets, sel).* == 0xFF) return;

    const animation: *TextureAnimationFrames = @ptrCast(&a.textureAnimationFrames);
    var anim = psx.at(&animation.frames, index);
    var fallback: v.func_800AB098_t = undefined;
    if (anim.columns == 0) {
        fallback.overlay = if (index != 0) 7 else 5;
        const offset: c_int = index *% 4;
        fallback.x = psx.at(&a.textureCellOrigins, offset).*;
        fallback.y = psx.at(&a.textureCellOrigins, offset +% 1).*;
        fallback.columns = psx.at(&a.textureCellOrigins, offset +% 2).*;
        if (fallback.columns == 0) return;
        anim = &fallback;
    }

    var srcX: c_int = anim.x;
    var srcY: c_int = anim.y;
    // anim->overlay - 1 with overlay 0 gives -1: the C indexes before the array.
    const overlay: *v.texMapOverlay_t = psx.at(&a.texMapOverlays, @as(c_int, anim.overlay) - 1);
    var dstX: c_int = overlay.x;
    var width: c_int = overlay.w;
    const height: c_int = overlay.h;

    if ((psx.bitsAt(c_int, &a._bits_routePhase, 0).* & 0x0800_0000) == 0) {
        srcX = @divTrunc(srcX, 4);
        width = @divTrunc(width, 4);
        dstX = @divTrunc(dstX, 4);
    } else {
        srcX = @divTrunc(srcX, 2);
        width = @divTrunc(width, 2);
        dstX = @divTrunc(dstX, 2);
    }

    // columns is nonzero here (checked above), so the remainder and quotient are defined.
    const cols: c_int = anim.columns;
    srcX +%= @rem(frame, cols) *% width;
    srcY +%= @divTrunc(frame, cols) *% height;
    srcY +%= @as(c_int, psx.at(&a.textureRowOffsets, sel).*);

    // vs_battlePacketBegin
    const packet: *v.DR_MOVE = @ptrCast(@alignCast(common.scratch.get().nextPrim));

    const slot: c_int = a.textureSlot;
    if (c.pc_table_index_ok("actor texture slots", slot, 24, "actor texture slot", @intCast(slot), 0) == 0) return;
    // ROOD_PC: into the texture's image where it lies (model_images.zig)
    const place = model_images.origin(.model, slot) orelse return;
    const py: c_int = overlay.y;
    const f: c_int = @as(c_int, psx.at(v.g.vs_actors_sharedSequenceBankTexturePages(), sel).*) & 15;

    var rect: v.RECT = undefined;
    rect.x = psx.conv(i16, (f << 6) +% srcX);
    rect.y = psx.conv(i16, srcY +% 256);
    rect.w = psx.conv(i16, width);
    rect.h = psx.conv(i16, height);

    srcY = place.y +% py;
    // ROOD_PC: into its kept texels when it is parked or unplaced (model_images.zig moveFor)
    if (!model_images.moveFor(a.instance.slot, slot, @ptrCast(packet), @ptrCast(&rect), dstX +% place.x, srcY)) return;

    // vs_battlePacketEnd: the cursor advances by one DR_MOVE.
    common.scratch.get().nextPrim = psx.at(packet, 1);
}
