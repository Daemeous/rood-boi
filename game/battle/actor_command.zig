//! The queued command shared by the AI and the actor update.

const CommandArgument = extern union {
    word: u32,
    signed: i32,
    halves: [2]u16,
    signedHalves: [2]i16,
    bytes: [4]u8,
};

pub const ActorCommand = extern struct {
    state: u8,
    opcode: u8,
    target: u8,
    flags: u8,
    arg0: CommandArgument,
    arg1: CommandArgument,
    arg2: CommandArgument,
};

/// The queued command has the same layout in each generated actor view.
pub fn of(actor: anytype) *ActorCommand {
    comptime {
        const std = @import("std");
        const Actor = @typeInfo(@TypeOf(actor)).pointer.child;
        const first = @offsetOf(Actor, "commandState");
        std.debug.assert(@offsetOf(ActorCommand, "opcode") == @offsetOf(Actor, "commandOpcode") - first);
        std.debug.assert(@offsetOf(ActorCommand, "target") == @offsetOf(Actor, "commandTarget") - first);
        std.debug.assert(@offsetOf(ActorCommand, "arg0") == @offsetOf(Actor, "commandArg0") - first);
        std.debug.assert(@offsetOf(ActorCommand, "arg1") == @offsetOf(Actor, "commandArg1") - first);
        std.debug.assert(@offsetOf(ActorCommand, "arg2") == @offsetOf(Actor, "commandArg2") - first);
    }
    return @ptrCast(@alignCast(&actor.commandState));
}
