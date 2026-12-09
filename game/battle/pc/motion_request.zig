//! Actor motion request blocks (D2: 4A0A8.c's inline assembly; oracle pc/src/battle_motion.c).
//! The block is the actor object's turnState: the kind word, then the packed pair
//! (unk4, unk6), unk8 and the position pair (unk10).
const psx = @import("common").psx;
const c = @import("c_battle_motion");
const v = @import("views_battle_motion");

fn objectOf(id: c_int) *v.D_800F4538_t {
    return v.g.vs_actors_actorRecords()[@intCast(id)].?;
}

/// The request's position pair (unk10: vx and vy, vz and pad) set from two words.
fn setPosition(a: *v.D_800F4538_t, words: [*]const c_uint) void {
    const xy: [2]i16 = @bitCast(words[0]);
    const zp: [2]i16 = @bitCast(words[1]);
    const step = &a.turnState.step;
    step.vx = xy[0];
    step.vy = xy[1];
    step.vz = zp[0];
    step.pad = zp[1];
}

/// The kind word of the request: unk0 to unk3 as one u32, set to `n`.
fn setKind(a: *v.D_800F4538_t, n: u8) void {
    a.turnState.mode = n;
    a.turnState.reserved1 = 0;
    a.turnState.reserved2 = 0;
    a.turnState.reserved3 = 0;
}

/// orig: vs_actors_setDirectMovement (pc/src/battle_motion.c)
/// vs_actors_queueDirectionalMovement with c = a, then byte 0x1848 cleared (the kind becomes 0).
pub fn setMotionRequestParams(id: c_int, a: c_int, b: c_int) callconv(.c) void {
    c.vs_actors_queueDirectionalMovement(id, a, b, a);
    objectOf(id).turnState.mode = 0;
}

/// orig: vs_actors_queueGroundOffset (pc/src/battle_motion.c)
/// Kind 2: the position's two words.
pub fn setMotionRequestPosition(id: c_int, pos: [*]const c_uint) callconv(.c) void {
    const a = objectOf(id);
    setPosition(a, pos);
    setKind(a, 2);
}

/// orig: vs_actors_queueFlightMovement (pc/src/battle_motion.c)
/// Kind 3: `b` in unk8, the low half of `c` in unk6, the position, and
/// bit 5 of byte 0xA set.
pub fn setMotionRequestAnimated(id: c_int, pos: [*]const c_uint, b: c_int, cc: c_int) callconv(.c) void {
    const a = objectOf(id);
    a.turnState.distance = @bitCast(b);
    a.turnState.facing = @bitCast(@as(u16, @truncate(@as(c_uint, @bitCast(cc)))));
    setPosition(a, pos);
    psx.bitsAt(u8, &a.instance._bits_skip, 2).* |= 0x20;
    setKind(a, 3);
}

/// orig: vs_actors_queueMovementVector (pc/src/battle_motion.c)
/// vs_actors_queueFlightMovement with c = b, then the kind word becomes 4.
pub fn setMotionRequestAnimatedTurn(id: c_int, pos: [*]const c_uint, b: c_int) callconv(.c) void {
    c.vs_actors_queueFlightMovement(id, @constCast(pos), b, b);
    setKind(objectOf(id), 4);
}
