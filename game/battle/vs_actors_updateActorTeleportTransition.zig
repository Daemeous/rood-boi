//! Steps an actor's state machine: its reactionState state and the status word at +8 (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const psx = @import("common").psx;
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

/// orig: vs_actors_updateActorTeleportTransition (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Runs one step of the actor's state machine, dispatching on its reactionState state.
pub fn vs_actors_updateActorTeleportTransition(arg0: ?*v.D_800F4538_t) callconv(.c) void {
    const a = arg0.?;
    const word: *align(1) c_uint = psx.bitsAt(c_uint, &a.instance._bits_skip, 0);
    switch (@as(c_int, psx.getBits(&a.instance, "reactionState"))) {
        1 => {
            word.* &= 0xFFDF_FFFF;
            _ = c.vs_actors_playActorAnimation(@as(c_int, a.instance.slot), 0x13, 0, 8);
            _ = c.vs_actors_queueActorAnimation(@as(c_int, a.instance.slot), 0x14, 8, 0);
            const baseColor: *c.CVECTOR = @ptrCast(&a.instance.baseColor);
            baseColor.cd = 0;
            word.* = (((word.* & 0xF0FF_FFFF) | 0x0200_0000) & ~@as(c_uint, 0xF00)) | 0x600;
        },
        2 => {
            if (((word.* >> 8) & 0xF) >= 8) {
                var take: bool = true;
                var v2: c_int = 0;
                if (a.instance.attachment.companionMarker == 0xFC) {
                    const d = psx.at(v.g.vs_actors_actorRecords(), a.instance.attachParent).*.?;
                    v2 = @intFromBool((((psx.bitsAt(c_uint, &d.instance._bits_skip, 0).* >> 8) & 0xF)) < 9);
                } else if ((psx.bitsAt(c_uint, &a.pose._bits_unk548_0, 0).* & 0x20000) != 0) {
                    v2 = a.blendFrame;
                } else {
                    take = false;
                }
                if (take and v2 == 0) {
                    word.* = (word.* & ~@as(c_uint, 0xF00)) | 0x900;
                    _ = c.vs_actors_translateActorToTileAtRate(a.instance.slot, @ptrCast(&a.routeTarget), 0);
                    a.instance.facing = psx.conv(i16, a.routeTarget.pad);
                    _ = c.vs_actors_playActorAnimation(@as(c_int, a.instance.slot), 0x15, 0, 8);
                    _ = c.vs_actors_queueActorAnimation(@as(c_int, a.instance.slot), 0x16, 8, 0);
                    word.* = (word.* & 0xF0FF_FFFF) | 0x0300_0000;
                }
            }
        },
        3 => {
            if (((word.* & 0xF00)) != 0) return;
            const zero: bool = if (a.instance.attachment.companionMarker == 0xFC) blk: {
                const d = psx.at(v.g.vs_actors_actorRecords(), a.instance.attachParent).*.?;
                break :blk (psx.bitsAt(c_uint, &d.instance._bits_skip, 0).* & 0xF00) == 0;
            } else a.blendFrame == 0;
            if (!zero) return;
            _ = c.vs_actors_playActorAnimation(@as(c_int, a.instance.slot), 1, 0, 8);
            case4(a);
            case5(a, word);
        },
        4 => {
            case4(a);
            case5(a, word);
        },
        5 => case5(a, word),
        else => return,
    }
}

/// Calls the controller hooks for the actor's state 4 (case 4 of the original switch).
fn case4(a: *v.D_800F4538_t) void {
    _ = c.vs_actors_saveActorGroundedTransform(@ptrCast(a));
    _ = c.vs_battle_aiReleaseAiDestinationTile(@as(c_int, a.instance.currentTileX), @as(c_int, a.instance.currentTileZ));
}

/// Case 5 of the original switch: clears the status's state nibble, or sets it to 5 when the target is busy.
fn case5(a: *v.D_800F4538_t, word: *align(1) c_uint) void {
    if (a.companionSlot >= 2) {
        const d = psx.at(v.g.vs_actors_actorRecords(), a.companionSlot).*.?;
        if ((psx.bitsAt(c_uint, &d.instance._bits_skip, 0).* & 0x0F00_0000) != 0) {
            word.* = (word.* & 0xF0FF_FFFF) | 0x0500_0000;
            return;
        }
    }
    word.* &= 0xF0FF_FFFF;
}
