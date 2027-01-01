//! Event script opcodes whose actor isn't there. A script names an actor by battle slot or model id; played out of the
//! story's order (the Room Browser), a room's spawn list can refuse, on one story flag, an actor its scene addresses on
//! another: 48/3's and 14/0's bosses. The PS1's handlers have no check: they write low RAM through a null record,
//! unseen, and op 0x30 would wait for ever. Here such an opcode is passed over, in the interpreter, for every opcode that
//! takes an actor; the first of each event is logged, so an actor the port lost shows in the log.
//! An actor whose model is still loading holds its battle slot: it is there, and its opcodes run.
const std = @import("std");
const psx = @import("common").psx;
const actors = @import("views_146C").g;
const records = @import("views_30DB0").g;
const field = @import("views_4A0A8").g;
const c = @import("c_573B8");

const doors_barred_flag = 40; // the room's own flag (32..63 are cleared at each room load): 1 while its fight bars the doors
const fight_trigger = 8; // the bit of a room trigger's type mask that is asked as actors are hurt and defeated
const actor_slots = 17;
const crate_slots = 16;

/// Where an opcode's actor references are (`second` 0: it has one), and whether its handler takes a room crate of the
/// same index too.
const Operands = struct { first: u8, second: u8 = 0, crates: bool = false };

/// The opcodes of pc/assets/events/opcodes.json with an `actor` argument (pc/tests/event_catalog_test.py holds the two
/// together), less those that must run without one (null):
/// 0x10, 0x13, 0x5b open or label a text box (the script then waits on the box); 0x1f, 0xb2, 0xb6 store an answer the
/// script branches on (0x1f's own for an absent actor is 0xFF); 0x20 fills the slot it names; 0x2f empties it (53/1's scene
/// does so before it fills it, and an empty one stays so); 0xa0 starts an effect the script waits for (40/22).
fn operands(op: u8) ?Operands {
    return switch (op) {
        0x1e, 0x21, 0x22, 0x24, 0x25, 0x27, 0x28, 0x2a, 0x2b, 0x2d, 0x2e, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37,
        0x39, 0x3e, 0x3f, 0x54, 0x57, 0x5c, 0x5d, 0x71, 0x81, 0xb3, 0xe8 => .{ .first = 1 },
        0x23, 0x26, 0x30, 0xc7, 0xc8, 0xca, 0xd7, 0xd8, 0xda => .{ .first = 1, .crates = true },
        0x29, 0x2c, 0x38 => .{ .first = 1, .second = 3 },
        0x70 => .{ .first = 2, .crates = true },
        0xaa => .{ .first = 2 },
        else => null,
    };
}

inline fn skipped() *c_int {
    return psx.Global(c_int, "vs_event_absentActorOps").ptr();
}

fn reference(script: [*c]u8, offset: u8) u16 {
    return @bitCast(c.vs_battle_getShort(script + offset));
}

fn isThere(ref: u16, crates: bool) bool {
    if (ref >> 12 > 1) return true; // a group, or no actor
    const slot = c.vs_event_resolveScriptActorReference(ref);
    if (slot < 0 or slot >= actor_slots) return false;
    if (psx.at(records.vs_actors_actorRecords(), slot).* != null) return true;
    if (c.vs_actors_isBattleActorSlot(slot) != null) return true;
    return crates and slot < crate_slots and psx.at(records.vs_field_gimmickInstances(), slot).* != null;
}

/// Whether the opcode at `script` names an actor that isn't there: the interpreter goes on to the next one.
pub fn passesOver(script: [*c]u8) bool {
    const op = script[0];
    var at = operands(op) orelse return false;
    // A crate never sets the bit an animation's end does: a wait for it (mask 0x80) needs an actor.
    if (op == 0x30 and script[3] & 0x80 != 0) at.crates = false;
    var ref = reference(script, at.first);
    if (isThere(ref, at.crates)) {
        if (at.second == 0) return false;
        ref = reference(script, at.second);
        if (isThere(ref, at.crates)) return false;
    }
    if (skipped().* == 0) {
        var line: [192]u8 = undefined;
        const door = actors.vs_field_pendingDestinationDoor();
        const kind = if (ref >> 12 == 0) "model" else "slot";
        const text = std.fmt.bufPrint(line[0 .. line.len - 1], "[event] room {d}/{d}: op 0x{x:0>2} names actor {s} {d}, which isn't there: passed over (as are this event's others like it)",
            .{ door.zndId, door.mpdId, op, kind, if (ref >> 12 == 0) ref else ref & 0x1F }) catch unreachable;
        line[text.len] = 0;
        log(@ptrCast(&line));
    }
    skipped().* +%= 1;
    return true;
}

/// An event starts: none passed over yet.
pub fn eventStarted() void {
    skipped().* = 0;
}

/// An event ended. If it passed opcodes over and left the doors barred for a fight that cannot be won, as every trigger
/// that would end it asks for an actor who isn't there, they open. Only the room's flag changes, none of the story's.
pub fn eventEnded() void {
    const count = skipped().*;
    skipped().* = 0;
    if (count == 0 or c.vs_battle_getStateFlag(doors_barred_flag) != 1 or fightCanEnd()) return;
    c.vs_battle_setStateFlag(doors_barred_flag, 0);
    log("[event] the fight this event barred the doors for cannot end without the actor who isn't there: the doors open");
}

/// A room whose enemies (or a scene's actors) did not load (vs_actors_lostRoomActors: process_object_data_queue.zig lost,
/// vs_actors_spawnRoomEnemy.zig abandon; only then: a room that lost none is never touched here, so a vanilla room's barred doors
/// with no enemy standing, between waves or before a scene brings one, are the game's own), once no scene runs:
/// - the player is told, once a room load, on screen (pc_game_warn_player): someone here did not load, the game files may be
///   damaged, go back to a save. The room cannot play as the story has it, and nothing stands in for the fight's win: no trigger
///   is asked for the lost one, so neither a boss's end (48/3's EVT 54: story flag 187 to 19 and 293 to 1, which later rooms test)
///   nor a room's clear (12/1's door script 1: flag 201) plays for an enemy who was never there;
/// - once none of its enemies is left standing, barred doors open (the game's own scene skips a fight whose enemy is not there, as
///   12/1's does, or bars the doors for one: those are what the player could not leave).
pub fn lostActors() void {
    const lost = psx.Global(c_int, "vs_actors_lostRoomActors").ptr();
    if (lost.* == 0 or field.vs_event_playbackPhase().* != 0) return;
    const told = psx.Global(c_int, "vs_actors_lostRoomTold").ptr();
    if (told.* == 0) {
        told.* = 1;
        @extern(*const fn ([*:0]const u8) callconv(.c) void, .{ .name = "pc_game_warn_player" })("Someone in this room (an enemy, or a " ++
            "scene's character) did not load, so the room cannot play as the story has it. The game files may be damaged: check " ++
            "them against the disc image, and go back to a save.");
    }
    for (1..16) |i| {
        const a = psx.at(actors.vs_battle_actors(), i).* orelse continue;
        if (a.allegiance & 0x7FFF == enemy_allegiance and a.defeated == 0 and psx.get(a.stats).?.currentHP != 0) return;
    }
    lost.* = 0;
    if (c.vs_battle_getStateFlag(doors_barred_flag) == 1) {
        c.vs_battle_setStateFlag(doors_barred_flag, 0);
        log("[event] the room's doors were barred for actors that did not load, and no enemy is left: they open");
    }
}

const enemy_allegiance = 4; // (an actor's allegiance, its high bit aside: an enemy's)

/// Whether a trigger asked during a fight has all its actors here, or the room has no such trigger (something else
/// opens its doors).
fn fightCanEnd() bool {
    const section: [*]u8 = @ptrCast(field._mpdClearedSection().* orelse return true);
    const offsets: [*]align(1) const u16 = @ptrCast(section);
    var asked = false;
    for (0..16) |i| {
        if (offsets[i] == 0xFFFF) break;
        const trigger = section + offsets[i];
        if (trigger[0] & fight_trigger == 0) continue;
        asked = true;
        if (hasItsActors(trigger + 3)) return true;
    }
    return !asked;
}

/// The conditions of vs_event_evaluateRoomEventTriggers, up to their end marker 0xFF.
fn hasItsActors(conditions: [*]u8) bool {
    var p = conditions;
    while (p[0] != 0xFF) {
        switch (p[0]) {
            7, 13, 14, 16 => if (!isThere(reference(p, 1), false)) return false,
            else => {},
        }
        p += switch (p[0]) {
            9, 0xFE => 1,
            1, 4, 8, 16 => 3,
            3, 5, 15 => 4,
            2, 6, 7, 10, 12, 13 => 5,
            11 => 6,
            14 => 7,
            else => return true, // not one of the game's: leave the doors as they are
        };
    }
    return true;
}

fn log(line: [*:0]const u8) void {
    @extern(*const fn ([*:0]const u8) callconv(.c) void, .{ .name = "pc_log" })(line);
}
