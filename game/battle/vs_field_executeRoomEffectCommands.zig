//! Steps the command scripts of a list of entries through their handlers
//! (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const psx = @import("common").psx;
const v = @import("views_2842C");

const RoomEffectCommandHeader = extern struct {
    size: i16,
    opcode: i16,

    comptime {
        const Shared = v.vs_field_RoomEffectCommandHeader;
        if (@sizeOf(@This()) != @sizeOf(Shared) or
            @offsetOf(@This(), "size") != @offsetOf(Shared, "size") or
            @offsetOf(@This(), "opcode") != @offsetOf(Shared, "opcode"))
            @compileError("room effect command header must match the shared layout");
    }
};

/// orig: vs_field_executeRoomEffectCommands (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Runs each of the arg1 entries' command scripts until it ends; returns nonzero unless every entry is idle.
pub fn vs_field_executeRoomEffectCommands(arg0: ?*v.func_80092F74_t, arg1: c_int, _: ?*v.vs_field_RoomEffectInstance) callconv(.c) c_int {
    const Handler = *const fn (?*anyopaque, ?*anyopaque) callconv(.c) c_int;

    var idle: c_int = 0;
    const entries: [*c]v.func_80092F74_t = arg0;
    var i: c_int = 0;
    while (i < arg1) : (i +%= 1) {
        const entry = &entries[@intCast(i)];
        if (psx.get(entry.scriptCursor) != null) {
            while (true) {
                const cmd: *align(1) RoomEffectCommandHeader = @ptrCast(psx.get(entry.scriptCursor).?);
                if (cmd.size != 0 and cmd.opcode < 0xD) {
                    const flagged = v.g.vs_main_stateFlags().roomScriptFastForward != 0;
                    if (flagged) {
                        if (cmd.opcode == 0xB) break;
                    }
                    // The handler is looked up again on every call: it may change the script.
                    var stop = false;
                    while (true) {
                        const slot: ?*const anyopaque = psx.at(v.g.vs_field_roomEffectOpcodeHandlers(), cmd.opcode).*;
                        const handler: Handler = @ptrCast(slot.?);
                        if (handler(entry, cmd) == 0) break;
                        if (!flagged) {
                            stop = true;
                            break;
                        }
                    }
                    if (stop) break;
                    const cursor: [*]u8 = @ptrCast(psx.get(entry.scriptCursor).?);
                    psx.put(&entry.scriptCursor, psx.at(cursor, cmd.size));
                } else {
                    psx.put(&entry.scriptCursor, null);
                    break;
                }
            }
        } else {
            idle +%= 1;
        }
    }
    return @as(c_int, @intFromBool(idle != arg1));
}
