//! A battle actor record's leading model instance (its first fields: bits, tile, position), read as the words the AI's code compares.
const ai = @import("views_71618");

/// The model instance at the start of an actor record (`record` is the pointer the actor table holds, of any pointer type).
pub fn body(record: anytype) *ai.vs_actors_ModelInstance {
    return @ptrCast(@alignCast(record));
}

/// The actor's tile as one word: currentTileX, the byte after it, currentTileZ, the byte after it (what the C reads at +0x5C).
pub fn tileWord(b: *const ai.vs_actors_ModelInstance) c_uint {
    return @bitCast([4]u8{ b.currentTileX, b.currentTileLayer, b.currentTileZ, b.currentTileSpare });
}

/// The last tile it touched as one word, in the same layout (+0x60).
pub fn lastTileWord(b: *const ai.vs_actors_ModelInstance) c_uint {
    return @bitCast([4]u8{ b.lastTouchedTileX, b.previousTileLayer, b.lastTouchedTileZ, b.previousTileSpare });
}

/// The position's x (low half) and y (high half) as one word (+0x1C).
pub fn positionWord(b: *const ai.vs_actors_ModelInstance) c_uint {
    return @bitCast([2]i16{ b.position.vx, b.position.vy });
}

/// The position's z (low half) and the vector's pad (high half) as one word (+0x20).
pub fn depthWord(b: *const ai.vs_actors_ModelInstance) c_uint {
    return @bitCast([2]i16{ b.position.vz, b.position.pad });
}
