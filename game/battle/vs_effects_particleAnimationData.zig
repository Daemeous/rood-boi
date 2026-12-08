//! Guest address of a block-2 entry: the block's base plus a 16-bit offset read from the block
//! (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_6F014");

const AnimationBlock = extern struct {
    count: u32,
    animationOffsets: [0]u16,
};

/// orig: vs_effects_particleAnimationData (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Returns the address of a block-2 entry: the block base plus the u16 at word `arg0 + 2`.
pub fn vs_effects_particleAnimationData(arg0: c_int) callconv(.c) ?*anyopaque {
    const block: *align(1) const AnimationBlock = @ptrCast(psx.get(v.g.vs_effects_package().*.?.block2Data).?);
    // The halfword index wraps before it is rebased from the start of the offset table.
    const index = psx.conv(isize, @as(i64, arg0 +% 2) - 2);
    const offset = psx.at(&block.animationOffsets, index).*;
    const bytes: [*]const u8 = @ptrCast(block);
    return @constCast(psx.at(bytes, offset));
}
