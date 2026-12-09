//! Per-tick update of one battle actor: its movement or action, its position
//! and its current tile (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const std = @import("std");
const common = @import("common");
const psx = common.psx;
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

// Called by this unit but not declared in c_3A1A0: the same symbols, declared here.
extern fn vs_actors_updateActorPlatformContact(?*anyopaque, c_int) callconv(.c) void;
extern fn vs_actors_updateActorTravelTransition(?*anyopaque) callconv(.c) void;

/// The actor's status word: the u32 at offset 8 (skip, visible, the actionAnimationState and movementMode fields).
fn statusWord(actor: *v.D_800F4538_t) c_uint {
    return psx.bitsAt(c_uint, &actor.instance._bits_skip, 0).*;
}

/// orig: vs_actors_updateActorMovement (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Runs one actor's movement or action for the tick, then its position and current tile.
pub fn vs_actors_updateActorMovement(arg0: c_int) callconv(.c) void {
    const s: *v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), arg0).*.?;
    var movement: v.SVECTOR = std.mem.zeroes(v.SVECTOR);

    const flags0 = statusWord(s);
    if (((flags0 & 0xF00) != 0) and (((flags0 >> 8) & 0xF) < 6)) return;

    if (arg0 == 0) {
        vs_actors_updateActorPlatformContact(s, 0);
        const usable = ((statusWord(s) & 0x70000) == 0) or (s.destinationMode == 0);
        // goto block_14 when not usable: the actor's call-out runs without the flag test.
        var callAC690 = !usable;
        if (usable) {
            var tail = false;
            switch (s.turnState.mode) {
                0, 7 => {
                    // movement.vx is not set on this path: uninitialised in the original.
                    movement.pad = 0;
                    tail = true;
                },
                1 => {
                    movement.pad = 1;
                    movement.vx = s.turnState.facing;
                    tail = true;
                },
                2 => c.vs_actors_applyActorGroundOffset(@ptrCast(s)),
                else => {},
            }
            if (tail) {
                _ = c.vs_actors_moveActorWithCollision(
                    0,
                    psx.conv(c_int, psx.conv(i16, s.turnState.direction)),
                    psx.conv(c_int, s.turnState.distance),
                    psx.cptr(c.SVECTOR, &movement),
                );
                if ((statusWord(s) & 0x70000) != 0) callAC690 = true;
            }
        }
        if (callAC690) c.vs_actors_updateActorJumpAndFall(0, @ptrCast(s));
        vs_actors_updateActorPlatformContact(s, 1);
        vs_actors_updateActorPlatformContact(s, 2);
    } else {
        vs_actors_updateActorPlatformContact(s, 0);
        if (s.turnState.mode == 2) {
            c.vs_actors_applyActorGroundOffset(@ptrCast(s));
        } else {
            const a0 = statusWord(s);
            // goto block_34 when the flags are set: the call-out runs directly.
            var callAC690 = (a0 & 0x70000) != 0;
            if (!callAC690) {
                if ((a0 & 0x0F000000) != 0) {
                    c.vs_actors_updateActorTeleportTransition(@ptrCast(s));
                } else if ((a0 & 0x70000000) != 0) {
                    vs_actors_updateActorTravelTransition(s);
                } else {
                    switch (s.turnState.mode) {
                        1 => {
                            if ((a0 & 0x8000_0000) == 0 and (a0 & 0x200000) == 0) {
                                movement.pad = 1;
                                movement.vx = s.turnState.facing;
                                _ = c.vs_actors_moveActorWithCollision(
                                    arg0,
                                    psx.conv(c_int, psx.conv(i16, s.turnState.direction)),
                                    psx.conv(c_int, s.turnState.distance),
                                    psx.cptr(c.SVECTOR, &movement),
                                );
                                if ((statusWord(s) & 0x70000) != 0) callAC690 = true;
                            }
                        },
                        3 => c.vs_actors_applyActorFlightMovement(@ptrCast(s)),
                        4 => c.vs_actors_applyActorMovementVector(@ptrCast(s)),
                        else => {},
                    }
                }
            }
            if (callAC690) c.vs_actors_updateActorJumpAndFall(arg0, @ptrCast(s));
        }

        const tile6E4 = s.contactKind;
        if (tile6E4 != 0) {
            if (@as(c_int, psx.getBits(&s.instance, "supportLayer")) == @as(c_int, tile6E4)) {
                psx.setBits(&s.instance, "supportLayer", 0);
            }
            if (c.vs_field_isPointOnMovingPlatform(s.contactKind, psx.cptr(c.SVECTOR, &s.instance.position)) == 0) {
                s.contactKind = 0;
                c.vs_battle_aiClearActorAiNavigationReset(s.instance.slot);
            }
            if (s.destinationMode == 1) {
                s.destinationX = s.instance.position.vx;
                s.destinationZ = s.instance.position.vz;
            }
        }

        vs_actors_updateActorPlatformContact(s, 1);
        vs_actors_updateActorPlatformContact(s, 2);

        var tx: c_int = s.instance.position.vx;
        if (tx < 0) tx +%= 0x7F;
        var tz: c_int = s.instance.position.vz;
        s.instance.currentTileX = psx.conv(u8, tx >> 7);
        if (tz < 0) tz +%= 0x7F;
        s.instance.currentTileZ = psx.conv(u8, tz >> 7);
    }

    c.vs_actors_clearActorMovementRequest(@ptrCast(s));
}
