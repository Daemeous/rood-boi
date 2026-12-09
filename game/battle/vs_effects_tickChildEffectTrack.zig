//! An effect command: spawns child scripts on the targets over time (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// The P-file's sound-target block (vs_effects_package->targetData.soundTargets), read afresh each time as the C does.
fn targetsOf() *@FieldType(@FieldType(v.D_800F569C_t, "targetData"), "soundTargets") {
    return &v.g.vs_effects_package().*.?.targetData.soundTargets;
}

fn targetsCount() u8 {
    const targets: *v.func_800D6894_t = @ptrCast(@alignCast(psx.get(targetsOf().*).?));
    return targets.targetList.count;
}

/// psx_set of a guest address: the 4-byte field's address on 64-bit, the pointer's bits on 32-bit (stored as
/// the C stores it: by its bits, so an unaligned address does not trap).
fn setAddress(field: anytype, address: usize) void {
    const F = @typeInfo(@TypeOf(field)).pointer.child;
    switch (@typeInfo(F)) {
        .optional, .pointer => @as(*usize, @ptrCast(field)).* = address,
        else => field.raw = address,
    }
}

const ActorTarget = extern struct {
    kind: u16,
    routing: u16,
    binding: extern struct { slot: u8, actorIndex: u8 },
};

/// orig: vs_effects_tickChildEffectTrack (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// From its frame on: spawns one child script per P-file target (a delay between them), each told its actor, then a final one once the children are done; 0 after that.
pub fn vs_effects_tickChildEffectTrack(script: ?*v.vs_effects_EffectInstance, state_arg: ?*v.timedSpawnState, kind: c_int) callconv(.c) c_int {
    const Event = extern struct { actors: [6]u8, final: u8, frame: u8, delay: u8 };
    const s = script.?;
    const state = state_arg.?;
    var spawn: v.vs_effects_EffectSpawnRequest = undefined; // unk21..unk24 stay uninitialised, as in the C
    const event: *align(1) Event = @ptrCast(psx.get(state.data).?);
    var result: c_int = 1;
    const block = psx.get(s.context.timeline) orelse return result;
    if (event.frame <= block.frame) {
        if (state.index < targetsCount()) {
            if (state.delay == 0) {
                while (true) {
                    setAddress(&spawn.script, @intFromPtr(psx.get(v.g.vs_effects_package().*.?.block8Data)));
                    spawn.scriptOffset = kind;
                    spawn.priority = 0;
                    setAddress(&spawn.source, @intFromPtr(psx.get(targetsOf().*)) +% 4);
                    setAddress(&spawn.emitFrom, @intFromPtr(psx.get(targetsOf().*)) +% 4);
                    setAddress(&spawn.target, @intFromPtr(psx.get(targetsOf().*)) +% @as(usize, @as(u32, @bitCast(@as(i32, state.index) *% 12 +% 16))));
                    setAddress(&spawn.emitTo, @intFromPtr(psx.get(targetsOf().*)) +% @as(usize, @as(u32, @bitCast(@as(i32, state.index) *% 12 +% 16))));
                    psx.put(&spawn.parent, s);
                    spawn.token = psx.getBits(s, "token");
                    const child: *v.vs_effects_EffectInstance = @ptrCast(@alignCast(c.vs_effects_createPrimaryEffectInstance(@ptrCast(&spawn)).?));
                    psx.setBits(s, "childCount", psx.getBits(s, "childCount") +% 1);
                    const target: *align(1) const ActorTarget = @ptrCast(psx.get(spawn.target).?);
                    if (target.kind == 4) {
                        child.registers[1] = psx.at(&event.actors, target.binding.actorIndex).*; // actors[6]: the byte is not checked
                    } else {
                        child.registers[1] = event.actors[0];
                    }
                    state.index +%= 1;
                    if (state.index == targetsCount()) break;
                    state.delay +%= event.delay;
                    if (state.delay != 0) break;
                }
            }
            if (state.delay != 0) {
                state.delay -%= 1;
            }
        } else if (state.index == targetsCount()) {
            if (psx.getBits(s, "childCount") == 0) {
                setAddress(&spawn.script, @intFromPtr(psx.get(v.g.vs_effects_package().*.?.block8Data)));
                spawn.scriptOffset = kind;
                spawn.priority = 0;
                setAddress(&spawn.source, @intFromPtr(psx.get(targetsOf().*)) +% 4);
                setAddress(&spawn.emitFrom, @intFromPtr(psx.get(targetsOf().*)) +% 4);
                setAddress(&spawn.target, @intFromPtr(psx.get(targetsOf().*)) +% 16);
                setAddress(&spawn.emitTo, @intFromPtr(psx.get(targetsOf().*)) +% 16);
                psx.put(&spawn.parent, s);
                spawn.token = psx.getBits(s, "token");
                const child: *v.vs_effects_EffectInstance = @ptrCast(@alignCast(c.vs_effects_createPrimaryEffectInstance(@ptrCast(&spawn)).?));
                psx.setBits(s, "childCount", psx.getBits(s, "childCount") +% 1);
                child.registers[1] = event.final;
                state.index +%= 1;
            }
        } else {
            result = 0;
        }
    }
    return result;
}
