//! Steps an actor's two texture animation slots through their frame tables
//! and redraws the frame each one shows (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");
const c = @import("c_40564");

/// The first slot's key row `row`: rows of 28 two-byte keys from vs_actors_sheathedWeaponAnimationBases (row 0 is not a key row).
fn keyRow(row: anytype) [*]v.vs_actors_TextureAnimationKey {
    return @ptrCast(@as([*]u8, @ptrCast(v.g.vs_actors_sheathedWeaponAnimationBases())) + @as(usize, row) * 56);
}

/// orig: vs_actors_stepTextureAnimations (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Advances the texture animation slots of `actor` (frame timers, table wrap) and draws each slot's frame.
pub fn vs_actors_stepTextureAnimations(actor: ?*v.D_800F4538_t) callconv(.c) c_int {
    if (v.g.vs_actors_sharedSequenceBankTexturePages()[v.g.vs_actors_sharedSequenceBankIndex().*] == 0) {
        return 0;
    }
    // The C's bare `return;` and its end return nothing; the 64-bit object
    // returns the slot index (1 at the end), the 32-bit one the actor: every
    // caller declares the function void.
    var i: c_int = 0;
    while (i < 2) : (i += 1) { // i < 2: no overflow
        const slot = &actor.?.textureAnimationSlots[@intCast(i)];
        if (psx.getBits(slot, "timeline") == 0) continue;
        const mode = psx.getBits(slot, "mode");
        if (mode == 2) continue;
        if (mode == 0 and slot.currentFrame == 1) {
            psx.setBits(slot, "timeline", 0);
            continue;
        }
        if (mode == 0 or mode == 1) {
            const row: c_uint = psx.getBits(slot, "timeline");
            var p: *v.vs_actors_TextureAnimationKey = if (i == 0)
                psx.at(keyRow(row), slot.keyIndex)
            else
                psx.at(@as([*]v.vs_actors_TextureAnimationKey, @ptrCast(psx.at(v.g.vs_actors_secondarySlotSequences(), row))), slot.keyIndex);

            slot.ticks +%= 1;

            if (p.duration < slot.ticks) {
                slot.ticks = 0;
                slot.keyIndex +%= 1;
                p = psx.at(p, 1);

                if (p.frame == 0) {
                    slot.keyIndex = 0;
                    p = if (i == 0)
                        &keyRow(psx.getBits(slot, "timeline"))[0]
                    else
                        &psx.at(v.g.vs_actors_secondarySlotSequences(), psx.getBits(slot, "timeline"))[0];
                }
            }

            if (p.frame == 0) {
                return i;
            }

            slot.currentFrame = p.frame;
        }
        c.vs_actors_textureFrameMove(@ptrCast(actor.?), i, @as(c_int, slot.currentFrame) -% 1);
    }
    return 1;
}
