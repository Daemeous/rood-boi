//! Runs the next queued object-data load, times it, and shifts the queue down
//! (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const std = @import("std");
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");
const battle = @import("views_146C").g;

/// orig: vs_battle_processObjectDataQueue (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Runs the first queued object-data load, times it, and removes it from the queue.
pub fn processObjectDataQueue() callconv(.c) c_int {
    const slots = v.g.vs_battle_objectDataSlots();
    const slot = &slots[0];

    v.g.vs_content_assetQueueFrameTicks().* = c.vs_main_elapsedTicks();

    const ret: c_int = switch (slot.dataType) {
        0 => return 0,
        1 => c._loadShp(@ptrCast(slot)),
        3 => c._loadWep(@ptrCast(slot)),
        7 => c.vs_content_updateActorSequenceLoad(@ptrCast(slot)),
        2 => c._parseShp(@ptrCast(slot)),
        4 => c._parseWep(@ptrCast(slot)),
        6 => c.vs_field_createGimmickInstance(@ptrCast(slot)),
        8 => c._loadSeq(@ptrCast(slot)),
        9 => c._loadEtm(@ptrCast(slot)),
        else => return -1,
    };

    const now = c.vs_main_elapsedTicks();
    v.g.vs_content_assetQueueFrameTicks().* = now -% v.g.vs_content_assetQueueFrameTicks().*;

    if (v.g._loadShpState().* == 2) {
        if (v.g.vs_content_assetQueuePeakTicks().* < v.g.vs_content_assetQueueFrameTicks().*) {
            v.g.vs_content_assetQueuePeakTicks().* = v.g.vs_content_assetQueueFrameTicks().*;
            v.g.vs_content_lastAssetRequestType().* = psx.conv(i32, slot.dataType);
            v.g.vs_content_lastLoadPhaseSnapshot().* = psx.conv(i32, v.g._loadShpState().*);
        }
    }

    if (ret == -1) return 1;
    // ROOD_PC: an actor's model that did not load (parse_shp.zig failed: the record left as the empty model) takes the loads that build
    // on it out of the queue: its sequences and ETMs (by its record) and the models attached to it (its weapons, a two-part enemy's
    // second part, by the actor they attach to), and theirs in turn. The original ran them on the half-made record.
    // (A failed palette reload of Ashley's intact record leaves it as it was, and what builds on it stays.)
    if (ret == -2 and (slot.dataType == 1 or slot.dataType == 2) and slot.index >= 0) { // (1 reads the file and parses it, 2 parses)
        const record = psx.at(v.g.vs_actors_actorRecords(), slot.index).*;
        if (record == null or record.?.modelId == 0x7F) {
            dropDependents(slots, slot.index);
            lost(slot.index);
        }
    }

    var i: usize = 1;
    while (i < 15) : (i +%= 1) {
        c.vs_main_memcpy(&slots[i - 1], &slots[i], @sizeOf(v.vs_battle_objectData));
    }
    slots[i - 1].dataType = 0;

    return if (ret < 0) -1 else 1;
}

extern fn pc_log(message: [*c]const u8) void;
extern fn pc_game_cannot_go_on(message: [*c]const u8) noreturn;
extern fn vs_actors_removeActorAtSlot(slot: c_int) void;

/// ROOD_PC: the actor whose body did not load (record `index`), past its record: Ashley's is the end of the game, with a plain
/// error (there is no game without him); an actor already in its battle slot (a scene's: vs_actors_queueScriptedActorSpawn
/// installs it before its model loads) is taken out the game's way (vs_actors_removeActorAtSlot: its record released, its block
/// freed), so it is an actor who isn't there, whose opcodes the scene passes over (script_actors.zig). A room's enemy and a
/// training spawn are not in their slot yet: their spawn gives them up (vs_actors_spawnRoomEnemy.zig abandon). A scene's, as a
/// room's enemy, is counted for the room (vs_actors_lostRoomActors: script_actors.zig lostActors tells the player, and opens doors
/// barred with none of its enemies left).
fn lost(index: i8) void {
    if (index == 0) pc_game_cannot_go_on("Ashley's model did not load (its texture did not load): the game cannot go on. " ++
        "The game files may be damaged: check them against the disc image.");
    if (index < 16 and psx.at(battle.vs_battle_actors(), index).* != null) {
        psx.Global(c_int, "vs_actors_lostRoomActors").ptr().* += 1;
        var line: [96]u8 = undefined;
        const text = std.fmt.bufPrint(line[0 .. line.len - 1], "[actor] slot {d}: the scene's actor did not load: taken out", .{index}) catch unreachable;
        line[text.len] = 0;
        pc_log(@ptrCast(&line));
        vs_actors_removeActorAtSlot(index);
    }
}

/// The queued loads (after the first) that build on record `failed`, and on those, taken out; the rest keep their order.
fn dropDependents(slots: anytype, failed: i8) void {
    var gone: [16]i8 = undefined;
    var count: usize = 1;
    gone[0] = failed;
    var i: usize = 1;
    while (i < 15 and slots[i].dataType != 0) {
        const s = &slots[i];
        const on = for (gone[0..count]) |g| {
            const by_record = (s.dataType == 7 or s.dataType == 8 or s.dataType == 9) and s.index == g;
            const attached = (s.dataType >= 1 and s.dataType <= 4) and @as(i8, @bitCast(s.actorId)) == g;
            if (by_record or attached) break true;
        } else false;
        if (!on) {
            i += 1;
            continue;
        }
        if ((s.dataType == 1 or s.dataType == 2) and count < gone.len) {
            gone[count] = s.index;
            count += 1;
        }
        var j = i;
        while (j + 1 < 15) : (j += 1) c.vs_main_memcpy(&slots[j], &slots[j + 1], @sizeOf(v.vs_battle_objectData));
        slots[14].dataType = 0;
    }
}
