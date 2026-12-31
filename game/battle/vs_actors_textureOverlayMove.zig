//! Queues a move packet that copies a texture block of one part of a battle actor to the screen (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");
const model_images = @import("model_images.zig");
const c = @import("c_40564");

/// Reads the packet cursor from the cursor (vs_battlePacketBegin).
fn packetBegin() *v.DR_MOVE {
    return @ptrCast(@alignCast(common.scratch.get().nextPrim));
}

/// Stores the packet cursor past `p` into the cursor (vs_battlePacketEnd).
fn packetEnd(p: *v.DR_MOVE) void {
    common.scratch.get().nextPrim = psx.at(p, 1);
}

/// orig: vs_actors_textureOverlayMove (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Queues a move packet copying part `arg[1]` of actor `index` from texture page `arg[2..3]` to the screen.
pub fn vs_actors_textureOverlayMove(index: c_int, arg: [*c]u8) callconv(.c) void {
    // The actor pointer is only dereferenced inside the branch, as in the C.
    const actorPtr: ?*v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), index).*;

    if (v.g.vs_actors_sharedSequenceBankTexturePages()[v.g.vs_actors_sharedSequenceBankIndex().*] != 0) {
        const actorStruct = actorPtr.?;
        const row_offsets: *[3]u8 = @ptrCast(&actorStruct.textureRowOffsets);
        const selected = v.g.vs_actors_sharedSequenceBankIndex().*;
        const part = psx.at(&actorStruct.texMapOverlays, arg[1]);
        var srcX: c_int = arg[2];
        const srcY: c_int = @as(c_int, arg[3]) +% @as(c_int, psx.at(row_offsets, selected).*);
        var dstX: c_int = part.x;
        var width: c_int = part.w;
        const height: c_int = part.h;

        if (psx.getBits(actorStruct, "is8bitTexture") == 0) {
            srcX = @divTrunc(srcX, 4);
            width = @divTrunc(width, 4);
            dstX = @divTrunc(dstX, 4);
        } else {
            srcX = @divTrunc(srcX, 2);
            width = @divTrunc(width, 2);
            dstX = @divTrunc(dstX, 2);
        }

        const slot: usize = actorStruct.textureSlot;
        if (c.pc_table_index_ok("actor texture slots", @intCast(slot), 24, "actor texture slot", slot, 0) == 0) return;
        const packet = packetBegin();

        // ROOD_PC: into the texture's image where it lies (model_images.zig)
        const place = model_images.origin(.model, @intCast(slot)) orelse return;
        const py: c_int = part.y;
        const page: c_int = v.g.vs_actors_sharedSequenceBankTexturePages()[v.g.vs_actors_sharedSequenceBankIndex().*];

        var rect: v.RECT = undefined;
        rect.y = psx.conv(i16, srcY +% 256);
        rect.w = psx.conv(i16, width);
        rect.h = psx.conv(i16, height);
        rect.x = psx.conv(i16, ((page & 15) << 6) +% srcX);

        // ROOD_PC: into its kept texels when it is parked or unplaced (model_images.zig moveFor)
        if (model_images.moveFor(actorStruct.instance.slot, @intCast(slot), @ptrCast(packet), @ptrCast(&rect), dstX +% place.x, place.y +% py)) packetEnd(packet);
    }
}
