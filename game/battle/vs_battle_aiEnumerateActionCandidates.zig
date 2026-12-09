//! Chooses each enabled action slot's best target and writes the candidate list
//! (pc/src/game/BATTLE/BATTLE.PRG/74088.c).
const nextRandom15 = @import("common").nextRandom15;
const psx = @import("common").psx;
const v = @import("views_74088");
const c = @import("c_74088");

/// orig: actorLimb (pc/src/game/BATTLE/BATTLE.PRG/74088.c)
/// The limb entry `limb` of `stats`, addressed as the C addresses it (limbs[] field of the stats block).
fn actorLimb(stats: *v.vs_battle_actor2, limb: c_int) *align(1) v.vs_battle_uiEquipment_limb {
    // The index is signed and unchecked, as the C's: the limbs are read as an array from the block's first.
    const limbs: [*]align(1) v.vs_battle_uiEquipment_limb = @ptrCast(&stats.limbs);
    return &limbs[@as(usize, @bitCast(@as(isize, limb)))];
}

/// orig: vs_battle_aiEnumerateActionCandidates (pc/src/game/BATTLE/BATTLE.PRG/74088.c)
/// Scores every enabled action slot against every living actor and keeps the best candidate in the state.
pub fn vs_battle_aiEnumerateActionCandidates(state: ?*v.vs_battle_aiState, threshold: c_int) callconv(.c) void {
    const st = state.?;
    // The candidate list (the pad's 0x30C): the best so far, the one being scored, and the two the part search keeps; each is written (cleared or copied) before it is read.
    var list: [4]v.actionCandidateEntry = undefined;

    c.vs_core_memoryClearAlignedWords(@ptrCast(&list), @sizeOf(v.actionCandidateEntry));
    list[0].distanceSquared = 256;
    psx.setBits(&list[0], "threshold", psx.conv(u16, threshold));
    c.vs_battle_aiEvaluateActionCandidate(@ptrCast(st), @ptrCast(&list[0]), 0, null);
    c.vs_battle_aiCopyActionCandidate(@ptrCast(&list[1]), @ptrCast(&list[0]));
    psx.setBits(&list[1], "threshold", psx.conv(u16, threshold));
    const candidate: *v.actionCandidateEntry = &list[1];

    var row: c_int = 0;
    while (row < 6) : (row += 1) {
        var col: c_int = 0;
        while (col < 4) : (col += 1) {
            const r: usize = @intCast(row);
            const k: usize = @intCast(col);
            const action: c_int = psx.conv(c_int, psx.conv(u16, psx.get(st.stats.actor2).?.armor[r][k].id));
            const config = &st.configs.actionSlotConfig[r][k];
            const info = psx.at(@as([*]v.actionChoiceInfo, @ptrCast(v.g.actions())), action);
            if (action == 0 or psx.getBits(config, "enabled") == 0) continue;

            psx.setBits(&list[1], "column", psx.conv(u2, col));
            psx.setBits(&list[1], "row", psx.conv(u3, row));
            psx.setBits(&list[1], "action", psx.conv(u8, action));
            const flag: c_int = psx.conv(c_int, psx.getBits(info, "flag29"));
            psx.setBits(&list[1], "flag1", psx.conv(u1, @as(c_int, psx.getBits(info, "flag23")) | flag));
            psx.setBits(&list[1], "flag2", psx.getBits(info, "flag28"));
            psx.setBits(&list[1], "flag3", psx.getBits(config, "flag2"));
            psx.setBits(&list[1], "range", psx.getBits(config, "range"));
            list[1].distanceSquared = config.value;

            var actor: ?*v.vs_battle_actor = v.g.vs_battle_actors()[0];
            while (actor != null) : (actor = psx.get(actor.?.next)) {
                const a = actor.?;
                const id: c_uint = psx.conv(c_uint, a.id);
                if (@as(*v.vs_battle_aiState, @ptrCast(psx.at(v.g.vs_battle_aiActorAiStates(), id).*.?)).dead != 0) continue;

                psx.setBits(&list[1], "targetId", psx.conv(u4, id));
                psx.setBits(&list[1], "flag4", psx.conv(u1, c.vs_battle_aiIsActionHarmfulToActor(action, psx.conv(c_int, id))));
                psx.setBits(&list[1], "flag5", psx.conv(u1, c.vs_battle_aiIsActionBeneficialToActor(action, psx.conv(c_int, id))));
                psx.setBits(&list[1], "low", @intFromBool(psx.getBits(config, "flag5") != 0 and psx.getBits(&list[1], "flag4") != 0));
                if (c.vs_battle_aiCanAiActionAffectActor(@ptrCast(st), @ptrCast(candidate), psx.conv(c_int, id)) == 0 or
                    psx.at(psx.at(v.g.vs_battle_aiCandidateExclusions().*.?, id), action).* != 0) continue;

                switch (psx.getBits(config, "mode")) {
                    1 => {
                        c.vs_battle_aiEvaluateActionCandidate(@ptrCast(st), @ptrCast(candidate), 1, @ptrCast(@alignCast(info)));
                        c.vs_battle_aiCacheFallbackActionCandidate(@ptrCast(candidate), @ptrCast(@alignCast(info)));
                        if (list[1].score > list[0].score) {
                            c.vs_battle_aiAppendActionCandidate(@ptrCast(st), @ptrCast(candidate));
                        }
                    },
                    2 => {
                        var last: c_int = -1;
                        c.vs_battle_aiCopyActionCandidate(@ptrCast(&list[2]), @ptrCast(&list[0]));
                        c.vs_battle_aiCopyActionCandidate(@ptrCast(&list[3]), @ptrCast(&list[0]));
                        var limb: c_int = 0;
                        while (limb < 6) : (limb += 1) {
                            if (actorLimb(psx.get(a.stats).?, limb).maxHp != 0) {
                                last = limb;
                                psx.setBits(&list[1], "part", psx.conv(u3, last));
                                c.vs_battle_aiEvaluateActionCandidate(@ptrCast(st), @ptrCast(candidate), 2, @ptrCast(@alignCast(info)));
                                const chance: c_int = psx.conv(c_int, psx.getBits(&list[1], "weight"));
                                if ((nextRandom15() & 127) < chance and list[1].score > list[2].score) {
                                    c.vs_battle_aiCopyActionCandidate(@ptrCast(&list[2]), @ptrCast(candidate));
                                }
                                if (list[1].score > list[3].score) {
                                    c.vs_battle_aiCopyActionCandidate(@ptrCast(&list[3]), @ptrCast(&list[1]));
                                }
                            }
                        }
                        var part: c_int = nextRandom15();
                        part = (part & 3) +% ((part >> 2) & 1) +% ((part >> 3) & 1);
                        if (actorLimb(psx.get(a.stats).?, part).maxHp == 0 and last >= 0) {
                            part = last;
                        }
                        if (part >= 0) {
                            psx.setBits(&list[1], "part", psx.conv(u3, part));
                            c.vs_battle_aiCacheFallbackActionCandidate(@ptrCast(&list[1]), @ptrCast(@alignCast(info)));
                        }
                        if (list[2].score > list[0].score) {
                            c.vs_battle_aiAppendActionCandidate(@ptrCast(st), @ptrCast(&list[2]));
                        } else if (list[0].score < list[3].score) {
                            c.vs_battle_aiAppendActionCandidate(@ptrCast(st), @ptrCast(&list[3]));
                        }
                    },
                    3 => {
                        const target: *v.vs_battle_aiState = @ptrCast(psx.at(v.g.vs_battle_aiActorAiStates(), a.id).*.?);
                        c.vs_battle_aiCopyActionCandidate(@ptrCast(&list[2]), @ptrCast(&list[0]));
                        c.vs_battle_aiCopyActionCandidate(@ptrCast(&list[3]), @ptrCast(&list[0]));
                        psx.setBits(&list[1], "heading", 0);
                        var pass: c_int = 0;
                        while (pass < 1) : (pass += 1) {
                            const h: c_int = target.height;
                            const absHeading: c_int = if (h >= 0) h else -%h;
                            psx.setBits(&list[1], "heading", psx.conv(u12, absHeading));
                            c.vs_battle_aiEvaluateActionCandidate(@ptrCast(st), @ptrCast(candidate), 3, @ptrCast(@alignCast(info)));
                            const chance: c_int = psx.conv(c_int, psx.getBits(&list[1], "weight"));
                            if ((nextRandom15() & 127) < chance and list[1].score > list[2].score) {
                                c.vs_battle_aiCopyActionCandidate(@ptrCast(&list[2]), @ptrCast(candidate));
                            }
                            if (list[1].score > list[3].score) {
                                c.vs_battle_aiCopyActionCandidate(@ptrCast(&list[3]), @ptrCast(&list[1]));
                            }
                        }
                        c.vs_battle_aiCacheFallbackActionCandidate(@ptrCast(&list[1]), @ptrCast(@alignCast(info)));
                        if (list[2].score > list[0].score) {
                            c.vs_battle_aiAppendActionCandidate(@ptrCast(st), @ptrCast(&list[2]));
                        } else if (list[0].score < list[3].score) {
                            c.vs_battle_aiAppendActionCandidate(@ptrCast(st), @ptrCast(&list[3]));
                        }
                    },
                    else => {},
                }
            }
        }
    }
}
