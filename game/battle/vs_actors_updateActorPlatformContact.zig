//! Battle actor contact state: the contact offset and contact ID (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const psx = @import("common").psx;
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

/// What a.platformAnchor remembers of the platform the actor stood on a frame ago: its position, and its contact id (the one the AI's occupancy holds).
const PlatformMemory = extern struct { x: i16, y: i16, z: i16, id: i16 };

/// orig: vs_actors_updateActorPlatformContact (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Updates an actor's contact for `mode`: 0 moves it by the contact offset, 1 prepares a new contact, 2 commits the contact ID.
pub fn vs_actors_updateActorPlatformContact(actor: ?*v.D_800F4538_t, mode: c_int) callconv(.c) void {
    const a = actor.?;
    const memory: *PlatformMemory = @ptrCast(@alignCast(&a.platformAnchor));
    // Uninitialised in the original for a mode other than 0..2: reads address 0, as the PS1 would.
    var contact: *align(1) v.func_8008D2C0_t = psx.absent(v.func_8008D2C0_t, @src());

    switch (mode) {
        0 => {
            if (psx.getBits(&a.instance, "supportLayer") == 0) return;
            contact = @ptrCast(c.vs_field_findMovingPlatformById(@as(c_int, psx.getBits(&a.instance, "supportLayer"))));
            a.platformOffsetX = psx.conv(u8, @as(c_int, contact.unk0) -% @as(c_int, memory.x));
            a.platformOffsetZ = psx.conv(u8, @as(c_int, contact.unk4) -% @as(c_int, memory.z));
            a.instance.position.vx = psx.conv(i16, @as(c_int, a.instance.position.vx) +% @as(c_int, psx.conv(i8, a.platformOffsetX)));
            a.instance.position.vz = psx.conv(i16, @as(c_int, a.instance.position.vz) +% @as(c_int, psx.conv(i8, a.platformOffsetZ)));
            a.instance.position.vy = psx.conv(i16, @as(c_int, a.instance.position.vy) +%
                (@as(c_int, contact.unk2) -% @as(c_int, memory.y)));
        },
        1 => {
            const movement: c_uint = psx.bitsAt(c_uint, &a.instance._bits_skip, 0).* & 0x70000;
            if (movement == 0x20000 or movement == 0x30000) return;
            const contactId: c_int = @as(c_int, psx.getBits(&a.instance, "supportLayer"));
            if (@as(c_int, psx.getBits(&a.instance, "placementLayer")) != contactId) {
                if (a.instance.slot == 0 and contactId != 0 and
                    contactId != @as(c_int, memory.id))
                {
                    c.vs_battle_aiSetAiContactOccupancy(contactId);
                }
                a.platformOffsetX = 0;
                a.platformOffsetZ = 0;
            }
            if (psx.getBits(&a.instance, "supportLayer") == 0) return;
            contact = @ptrCast(c.vs_field_findMovingPlatformById(@as(c_int, psx.getBits(&a.instance, "supportLayer"))));
        },
        2 => {
            const current: c_int = @as(c_int, psx.getBits(&a.instance, "supportLayer"));
            const previous: c_int = @as(c_int, psx.getBits(&a.instance, "placementLayer"));
            if (current != previous) {
                if (psx.getBits(&a.instance, "supportLayer") != 0) {
                    memory.id = psx.conv(i16, current);
                    c.vs_field_setMovingPlatformActor(@as(c_int, psx.getBits(&a.instance, "supportLayer")) -% 2, @as(c_int, a.instance.slot));
                } else {
                    c.vs_field_setMovingPlatformActor(previous -% 2, -1);
                    if ((psx.bitsAt(c_uint, &a.instance._bits_skip, 0).* & 0x70000) == 0) {
                        a.platformOffsetX = 0;
                        a.platformOffsetZ = 0;
                    }
                }
            }
            if (a.instance.slot == 0 and (psx.bitsAt(c_uint, &a.instance._bits_skip, 0).* & 0x70000) == 0 and
                @as(c_int, psx.getBits(&a.instance, "supportLayer")) != @as(c_int, memory.id))
            {
                c.vs_battle_aiClearAiContactOccupancy(@as(c_int, memory.id));
                memory.id = 0;
            }
            a.instance.currentTileLayer = psx.conv(u8, psx.getBits(&a.instance, "supportLayer"));
            psx.setBits(&a.instance, "placementLayer", psx.getBits(&a.instance, "supportLayer"));
            return;
        },
        else => {},
    }

    memory.x = contact.unk0;
    memory.y = contact.unk2;
    memory.z = contact.unk4;
}
