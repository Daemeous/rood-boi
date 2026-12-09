//! Steps a P-file block 2 sequence (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const texture = @import("particle_texture_animation.zig");
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");

/// orig: vs_effects_advanceTextureAnimation (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Counts the current frame down by 2; at 0 runs commands: 0 shows a block 1 frame for a time, 1 sets an offset, 2 restarts, 3 stops.
pub fn vs_effects_advanceTextureAnimation(sequence: [*c]v.func_800D6CF_t) callconv(.c) void {
    const s = texture.view(sequence);
    if (s.frameTimer != 0) {
        s.frameTimer -%= 2;
        if (s.frameTimer != 0) {
            return;
        }
    }
    while (true) {
        const program: [*]const u8 = @ptrCast(psx.get(s.program).?);
        const command: *align(1) const i32 = @ptrCast(program + s.cursor);
        const word = command.*;
        switch (@as(c_uint, @bitCast(word)) & 0xF0000000) {
            0 => {
                const table = psx.get(psx.at(&v.g.vs_effects_package().*.?.block1Tables, s.textureIndex).*); // block1Tables[4]: textureIndex is not checked
                if (table == null) { // ROOD_PC guard: the effect's data names a table its file does not have (another action's file is loaded: the dev RPC action's start); the PS1 reads low RAM here
                    psx.put(&s.textureInfo, @as(?*v.pFileBlock1Indices, null));
                    return;
                }
                const frames: [*]v.pFileBlock1Indices = @ptrCast(table.?);
                psx.put(&s.textureInfo, frames + @as(u16, @truncate(@as(u32, @bitCast(word)))));
                const delay: u14 = @truncate(@as(u32, @bitCast(word)) >> 16);
                s.frameTimer = @truncate(delay);
                s.frameFlags = @intCast(delay >> 8);
                s.cursor +%= 4;
                return;
            },
            0x10000000 => {
                s.frameOffsetX = psx.conv(i16, (word << 18) >> 18);
                s.frameOffsetY = psx.conv(i16, (word << 4) >> 18);
                s.cursor +%= 4;
            },
            0x20000000 => s.cursor = 0,
            0x30000000 => return,
            else => {},
        }
    }
}
