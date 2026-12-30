//! Unlock effects for doors and treasure chests, selected by the target's pad field (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

// Zig view of the shared MPD treasure chest record.
const TreasureChest = extern struct {
    tileX: i16,
    tileZ: i16,
    layer: i16,
    lidRotationId: i16,
    isOpen: i16,
    reservedA: i16,
    lockLevel: i16,
    reservedE: i16,
    openedFlag: i16,
    facing: i16,
    loot: v.vs_battle_loot,

    comptime {
        if (@sizeOf(@This()) != @sizeOf(v._mpdRoomSection13) or
            @alignOf(@This()) != @alignOf(v._mpdRoomSection13) or
            @offsetOf(@This(), "lockLevel") != @offsetOf(v._mpdRoomSection13, "lockLevel") or
            @offsetOf(@This(), "openedFlag") != @offsetOf(v._mpdRoomSection13, "openedFlag"))
            @compileError("treasure chest view must match the shared MPD record");
    }
};

/// orig: vs_field_applyUnlockEffectToRoomObject (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Opens a lock or switch slot when its state is in range and the check passes; otherwise runs the fallback.
pub fn vs_field_applyUnlockEffectToRoomObject(arg0: ?*v.func_8006CE70_t) callconv(.c) void {
    const self = arg0.?;
    const position = &self.position;
    const target = @as(c_int, position.pad);
    const slot: usize = @intCast(target & 0xF);

    switch (target & 0x1F0) {
        0x10 => {
            var sp10: c_int = undefined;
            const rooms: [*c]v._mpdRoomSectionA = @ptrCast(c.vs_field_roomInteractiveDoors(&sp10));
            const entry = &rooms[slot];
            const state: c_int = entry.trigger.lockState.lock.state;

            if (state < 4 and state >= 2 and c.vs_field_rollRiskLockBreak() != 0) {
                entry.trigger.lockState.lock.state = 0;
                c.pc_room_state_changed(c.PC_ROOM_CHANGE_UNLOCK); // ROOD_PC: a load locks it again (pc/src/room_state.c)

                c.vs_main_playSfxDefault(0x7E, 0x3F);
                c.vs_main_playSfxDefault(0x7E, 0x40);
            } else {
                c.vs_battle_queueWorldLockedLabel(self);
            }
        },
        0x20, 0x100 => {
            var sp10: c_int = undefined;
            const rooms: [*]TreasureChest = @alignCast(@ptrCast(c.vs_items_roomTreasureChests(&sp10).?));
            const entry = &rooms[slot];

            if (entry.lockLevel < 4 and entry.lockLevel >= 2 and
                c.vs_battle_getStateFlag(psx.conv(c_short, @as(c_int, entry.openedFlag) +% 0x3C0)) == 0 and
                c.vs_field_rollRiskLockBreak() != 0)
            {
                entry.lockLevel = 0;
                c.pc_room_state_changed(c.PC_ROOM_CHANGE_UNLOCK); // ROOD_PC: a load locks it again (pc/src/room_state.c)

                c.vs_main_playSfxDefault(0x7E, 0x3F);
                c.vs_main_playSfxDefault(0x7E, 0x40);
            } else {
                c.vs_battle_queueWorldLockedLabel(self);
            }
        },
        else => {},
    }
}
