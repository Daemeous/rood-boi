//! Copies a battle actor's value word and facing into a script-visible result (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const psx = @import("common").psx;
const v = @import("views_3A1A0");

/// orig: vs_actors_actorSavedPlacement (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Writes actor `arg0`'s value word and facing (in 16ths) to `arg2`, taking the tile position for modes 0x10 and 0x20.
pub fn vs_actors_actorSavedPlacement(arg0: c_int, arg1: c_int, arg2: ?*v.func_8006EBF8_t) callconv(.c) void {
    const temp = psx.at(v.g.vs_actors_actorRecords(), arg0).*;
    if (temp) |t| {
        const out = arg2.?;
        out.location.packedTile.value = t.savedPlacement;
        if (psx.getBits(&t.instance, "motionLocked") != 0 and (arg1 == 0x10 or arg1 == 0x20)) {
            // *(int*)&temp->instance.currentTileX: an unaligned 4-byte read across the tile fields.
            const word: *align(1) i32 = @ptrCast(&t.instance.currentTileX);
            out.location.packedTile.value = word.*;
        }
        psx.setBits(&out.location.packedTile.fields, "unk0_24", psx.conv(u8, @divTrunc(@as(c_int, t.instance.facing), 16)));
    }
}
