//! The weapon model records (vs_battle_wepModels: two for each of actors 0-9, its weapon's then its shield's), the one way in by
//! index. ROOD_PC: an actor in slots 10-16 has none (the game's room enemies, script actors and equipment stay in 2-9; a room's
//! objects in 10-15 are gimmicks with no actor record), and the training spawn takes an armed enemy in 1-9 only. The original read
//! past the 20 entries for such an actor: on the PS1 into the last asset request's word and the room's gimmick table, here into the
//! shared sequences and the actor records, where the weapon flags it set landed (the display flags of an actor in slot 13 set a bit
//! of record 3's texture slot count). (No import is named here: a name in Zig source marks its address taken, build_boot.py.)

/// Record `k` of the table (`table`: v.g.vs_battle_wepModels()), null past it.
pub inline fn at(table: anytype, k: c_int) @TypeOf(table[0]) {
    return if (k >= 0 and k < table.len) table[@intCast(k)] else null;
}

/// Actor slot `actor`'s record `i` (0 its weapon's, 1 its shield's), null for an actor past the table.
pub inline fn of(table: anytype, actor: c_int, i: c_int) @TypeOf(table[0]) {
    return if (actor >= 0 and actor < table.len / 2) table[@intCast(actor * 2 + i)] else null;
}
