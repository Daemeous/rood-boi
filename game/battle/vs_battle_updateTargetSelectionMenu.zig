//! The battle target-selection menu: moves the cursor, fills the description box and reports the chosen target (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// The battle state block (vs_battle_targetSphere), dereferenced.
fn battleState() *v.D_800EB9B8_t {
    return v.g.vs_battle_targetSphere().*.?;
}

/// The current selection's slot in the battle state's 24-entry array.
fn slotAt(idx: c_int) *v.D_800EB9B8_unk990 {
    return psx.at(&battleState().labels, idx);
}

/// The slot at the current cursor position (`vs_battle_targetSphere->labels[vs_battle_targetSphere->selectedTarget]`).
fn curSlot() *v.D_800EB9B8_unk990 {
    return slotAt(@as(c_int, battleState().selectedTarget));
}

/// `psx_get(vs_battle_targetSphere->unk40)[idx]`.
fn entryAt(idx: c_int) *v.func_800C5798_t {
    return psx.at(battleState().targetList0.?, idx);
}

/// `vs_battle_actors[idx]`, dereferenced.
fn actorAt(idx: c_int) *v.vs_battle_actor {
    return psx.at(v.g.vs_battle_actors(), idx).*.?;
}

/// `vs_battle_targetColumnEntries[row][k]`.
fn tableC70(row: usize, k: c_int) c_int {
    const tbl = v.g.vs_battle_targetColumnEntries();
    return psx.at(&tbl[row], k).*;
}

/// An 8-entry byte table indexed by `k`.
fn arr8(p: *[8]u8, k: c_int) c_int {
    return psx.at(p, k).*;
}

/// A byte global's value, widened the way C promotes it.
fn byteVal(p: *u8) c_int {
    return p.*;
}

/// The pad's pressed-buttons word.
fn pressed() u32 {
    return v.g.vs_main_buttonsPressed().all;
}

/// The pad's auto-repeat word.
fn repeatBits() i32 {
    return v.g.vs_main_buttonRepeat().*;
}

/// `vs_battle_stringContext.strings[slot] = (char*)&vs_battle_statusStrings[vs_battle_statusStrings[idx]]`.
fn putStatus(slot: usize, idx: c_int) void {
    const ss = v.g.vs_battle_statusStrings();
    psx.put(&v.g.stringContext().strings[slot], psx.at(ss, psx.at(ss, idx).*));
}

/// Closes the menu's text box and the menu itself; the menu is done.
fn finishMenu() c_int {
    _ = c.vs_battle_dismissTextBox(7);
    c.vs_battle_clearPrimarySphereVolume();
    c.pc_battle_targets_closed();
    return 1;
}

/// ROOD_PC: the hidden selection (rood.battle, pc/src/battle_targeting.c) closes at its first step, before any of the
/// menu's pieces are made: with the plugin's entry (`pick` >= 0), else cancelled as ✕ would (no entry).
fn closeHidden(target: [*c]u8, pick: c_int) c_int {
    if (pick >= 0) {
        battleState().selectedTarget = psx.conv(u8, pick);
        target[0] = psx.conv(u8, pick);
    } else {
        target[0] = 0xFF;
    }
    c.vs_battle_clearPrimarySphereVolume();
    c.pc_battle_targets_closed();
    return 1;
}

/// One row's slot: its `unk7` follows the slot before it in the row.
fn setRowItem(row: usize, mode: c_int) void {
    const i = tableC70(row, v.g.vs_battle_targetSelectionStep().*);
    const item: ?*v.D_800EB9B8_unk990 = @ptrCast(@alignCast(c.vs_battle_initTargetSelectionRow(i, mode, v.g.vs_battle_targetSelectionStep().*)));
    if (v.g.vs_battle_targetSelectionStep().* != 0) {
        const prev = tableC70(row, @as(c_int, v.g.vs_battle_targetSelectionStep().*) - 1);
        if (entryAt(i).actorId != entryAt(prev).actorId) {
            item.?.fade = psx.conv(u8, @as(c_int, 1) -% @as(c_int, slotAt(prev).fade));
        } else {
            item.?.fade = slotAt(prev).fade;
        }
    }
}

/// The cursor-movement and description state (state 19 of the menu).
fn caseNineteen(target: [*c]u8) void {
    curSlot().pulsePhase +%= 1;
    if (curSlot().pulsePhase == 0x22) curSlot().pulsePhase = 0x12;
    curSlot().selected = 0;

    if ((pressed() & btn.cross) != 0) {
        c.vs_battle_playMenuLeaveSfx();
        c.vs_battle_dismissTargetSelectionRows();
        v.g.vs_battle_reuseSphereVolumes().* = @intFromBool(battleState().volumes[0].rangeKind == 2);
        v.g.vs_battle_targetSelectionStep().* = 21;
        return;
    }
    target[0] = battleState().selectedTarget;
    if ((pressed() & btn.circle) != 0) {
        c.vs_battle_dismissTargetSelectionRows();
        v.g.vs_battle_targetSelectionStep().* = 20;
        return;
    }

    // ROOD_PC: a plugin's confirm (rood.battle.attack: pc/src/battle_targeting.c) is ○'s, with its entry.
    const asked = c.pc_battle_targets_take_attack();
    if (asked >= 0) {
        curSlot().selected = 0;
        battleState().selectedTarget = psx.conv(u8, asked);
        target[0] = battleState().selectedTarget;
        c.vs_battle_dismissTargetSelectionRows();
        v.g.vs_battle_targetSelectionStep().* = 20;
        return;
    }

    const prev: c_int = battleState().selectedTarget;
    var pos: c_int = prev;
    const cb0 = byteVal(v.g.vs_battle_secondColumnEntryCount());
    const cb1 = byteVal(v.g.vs_battle_firstColumnEntryCount());
    const cb2 = byteVal(v.g.vs_battle_secondColumnGroupCount());
    const cb3 = byteVal(v.g.vs_battle_firstColumnGroupCount());

    chain: {
        if ((repeatBits() & 1) != 0) {
            const kind: c_int = entryAt(prev).actorId;
            var i: c_int = 0;
            while (i < cb3) : (i += 1) {
                if (arr8(v.g.vs_battle_firstColumnGroups(), i) == kind) break;
            }
            if (i != cb3) {
                i += 1;
                if (i == cb3) {
                    if (cb2 != 0) pos = tableC70(1, 0);
                    break :chain;
                }
                pos = arr8(v.g.vs_battle_firstColumnGroupFirstTargets(), i);
                break :chain;
            }
            i = 0;
            while (i < cb2) : (i += 1) {
                if (arr8(v.g.vs_battle_secondColumnGroups(), i) == kind) break;
            }
            i += 1;
            if (i == cb2) {
                pos = tableC70(0, 0);
                break :chain;
            }
            pos = arr8(v.g.vs_battle_secondColumnGroupFirstTargets(), i);
            break :chain;
        }

        var i: c_int = 0;
        while (i < cb1) : (i += 1) {
            if (tableC70(0, i) == prev) break;
        }
        if (i != cb1) {
            if ((pressed() & btn.left) != 0 and cb0 != 0) {
                if (i >= cb0) i = cb0 - 1;
                pos = tableC70(1, i);
                break :chain;
            }
            if ((repeatBits() & 0x1000) != 0) {
                if (i == 0) {
                    if (cb0 != 0) {
                        pos = tableC70(1, cb0 - 1);
                        break :chain;
                    }
                    i = cb1 - 1;
                } else {
                    i -= 1;
                }
            }
            if ((repeatBits() & 0x4000) != 0) {
                if (i != cb1 - 1) {
                    i += 1;
                } else {
                    i = 0;
                    if (cb0 != 0) {
                        pos = tableC70(1, 0);
                        break :chain;
                    }
                }
            }
            pos = tableC70(0, i);
            break :chain;
        }

        i = 0;
        while (i < cb0) : (i += 1) {
            if (tableC70(1, i) == prev) break;
        }
        if ((pressed() & btn.right) != 0) {
            if (i >= cb1) i = cb1 - 1;
            pos = tableC70(0, i);
            break :chain;
        }
        if ((repeatBits() & 0x1000) != 0) {
            if (i == 0) {
                pos = tableC70(0, cb1 - 1);
                break :chain;
            }
            i -= 1;
        }
        if ((repeatBits() & 0x4000) != 0) {
            if (i == cb0 - 1) {
                pos = tableC70(0, 0);
                break :chain;
            }
            i += 1;
        }
        pos = tableC70(1, i);
    }

    // ROOD_PC: a plugin's highlight (rood.battle.select) moves the cursor as the d-pad does, without its sound.
    const picked = c.pc_battle_targets_take_select();
    if (picked >= 0 and pos == prev) {
        pos = picked;
    }
    battleState().selectedTarget = psx.conv(u8, pos);
    curSlot().selected = 1;
    if (prev != @as(c_int, battleState().selectedTarget)) {
        curSlot().pulsePhase = 0;
        if (picked < 0) {
            c.vs_battle_playMenuChangeSfx();
        }
        c.vs_battle_updateTargetSelectionHighlight(3);
    }

    const entry = entryAt(@as(c_int, battleState().selectedTarget));
    const unk9: c_int = entry.actorId;
    const type_: c_int = entry.kind;

    if ((unk9 >> 4) != 0) {
        putStatus(0, (unk9 >> 5) + c.VS_statusStrings_INDEX_blocker);
    } else if (type_ == 16) {
        const stats = psx.get(actorAt(unk9).stats).?;
        psx.put(&v.g.stringContext().strings[0], &stats.name);
    } else {
        putStatus(0, type_);
    }

    var k: usize = 1;
    while (k < 6) : (k += 1) {
        psx.put(&v.g.stringContext().strings[k], v.g.vs_battle_emptyStatusString());
    }

    var value: c_int = entry.effect;
    if (type_ == 16 and (unk9 >> 4) == 0 and (actorAt(unk9).allegiance & 0x10) != 0) {
        value = 5;
        putStatus(1, if (entry.hitChance == 0) c.VS_statusStrings_INDEX_indestructable else c.VS_statusStrings_INDEX__3);
    } else if (value == 0x3A) {
        value = 1;
    } else if (value == 0x3B) {
        value = 2;
    } else if (value == 0x3E) {
        value = 3;
    } else if (value == 0x3F) {
        value = 4;
    } else {
        psx.put(&v.g.stringContext().strings[1], v.g.vs_battle_targetStatusLineTemplate());
        psx.put(&v.g.stringContext().strings[6], c._getStatusString(entry.removedStatuses));
        value = 0;
    }
    putStatus(2, @as(c_int, entry.actionKind) + c.VS_statusStrings_INDEX_indestructable);
    if (value != 0) {
        if (value < 5) {
            putStatus(1, c.VS_statusStrings_INDEX_mpTemplate - (value & 1));
            putStatus(5, @as(c_int, entry.enemyClass) + c.VS_statusStrings_INDEX_human);
        }
        putStatus(3, @as(c_int, entry.damageType) + c.VS_statusStrings_INDEX_empty);
        putStatus(4, @as(c_int, entry.affinity) + c.VS_statusStrings_INDEX_physical);
    }
    v.g.stringContext().integers[0] = @as(i32, entry.previewAmount);
    v.g.stringContext().integers[1] = @as(i32, entry.hitChance);
    _ = c.vs_battle_printf(@ptrCast(&battleState().outlines[1336]), v.g.vs_battle_targetInfoTemplate());
    _ = c.vs_battle_setTextBox(7, @ptrCast(&battleState().outlines[1336]));
}

/// orig: vs_battle_updateTargetSelectionMenu (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Runs one frame of the target-selection menu, writing the highlighted target to `target`; returns 1 when the menu closes.
pub fn vs_battle_updateTargetSelectionMenu(target: [*c]u8) callconv(.c) c_int {
    if (target == null) {
        v.g.vs_battle_targetSelectionStep().* = 0;
        return 0;
    }
    if (v.g.vs_battle_targetSelectionStep().* == 0) {
        // ROOD_PC: the list is ready: plugins hear of it (rood.battle's event battle.targets); a highlight they ask
        // here is the cursor's start, an attack is taken at the pad's step (19), and the hidden selection closes now
        // (pc/src/battle_targeting.c).
        const asked = c.pc_battle_targets_opened();
        if (c.pc_battle_targets_hidden() != 0) {
            return closeHidden(target, asked);
        }
        const picked = c.pc_battle_targets_take_select();
        if (picked >= 0) {
            battleState().selectedTarget = psx.conv(u8, picked);
        }
        battleState().highlightTint = 0x808080;
        c.vs_battle_initInformationTextBox(0);
        c.vs_battle_updateTargetSelectionHighlight(2);
        c.vs_battle_buildTargetSelectionColumns();
        if (battleState().targetCount == 0) {
            v.g.vs_battle_targetSelectionStep().* = 16;
        }
    }

    target[0] = 0xFF;

    if (v.g.vs_battle_targetSelectionStep().* < 16) {
        if (v.g.vs_battle_targetSelectionStep().* >= v.g.vs_battle_firstColumnEntryCount().* and v.g.vs_battle_targetSelectionStep().* >= v.g.vs_battle_secondColumnEntryCount().*) {
            v.g.vs_battle_targetSelectionStep().* = 18;
        } else {
            if (v.g.vs_battle_targetSelectionStep().* < v.g.vs_battle_firstColumnEntryCount().*) {
                setRowItem(0, 2);
            }
            if (v.g.vs_battle_targetSelectionStep().* < v.g.vs_battle_secondColumnEntryCount().*) {
                setRowItem(1, 3);
            }
            v.g.vs_battle_targetSelectionStep().* +%= 1;
        }
    } else {
        switch (v.g.vs_battle_targetSelectionStep().*) {
            16 => {
                psx.setBits(&v.g.textBoxes()[7].flags.information, "headerIcon", 1);
                const sm = v.g.sceneMessages();
                _ = c.vs_battle_setTextBox(7, @ptrCast(psx.at(sm, psx.at(sm, 0).*)));
                if ((pressed() & (btn.circle | btn.cross)) != 0) {
                    c.vs_battle_playMenuLeaveSfx();
                    v.g.vs_battle_targetSelectionStep().* = 17;
                }
            },
            17 => {
                v.g.vs_battle_reuseSphereVolumes().* = @intFromBool(battleState().volumes[0].rangeKind == 2);
                v.g.vs_battle_targetSelectionStep().* = 21;
            },
            18 => {
                if (c.vs_battle_areTargetLabelsSettled() != 0) {
                    v.g.vs_battle_targetSelectionStep().* +%= 1;
                }
            },
            19 => {
                caseNineteen(target);
            },
            20 => {
                target[0] = battleState().selectedTarget;
                return finishMenu();
            },
            21 => {
                return finishMenu();
            },
            else => {},
        }
    }
    return 0;
}

const btn = common.buttons;
