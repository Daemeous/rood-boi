//! Battle room setup: camera, room section, enemy table and action index
//! (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_beginChestInteraction (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets up the battle room from a room section and resets the action index.
pub fn vs_field_beginChestInteraction(arg0: ?*v._mpdRoomSectionA, arg1: c_int) callconv(.c) void {
    // sp10[1] and sp10[3] are uninitialised in the original; zeroed here.
    var sp10: [4]c_short = .{ 0, 0, 0, 0 };

    v.g.vs_battle_execMode().* = 9;
    v.g._cameraMode().* = 1;
    c.vs_field_storePreferredActionCameraDistance();
    psx.put(&v.g.vs_field_interactionFocus().triggerRecord, arg0);
    _ = c.vs_actors_actorPlacement(arg1, @ptrCast(&v.g.vs_field_interactionFocus().actorQuery));
    v.g.vs_field_interactionFocus().actorQuery.actorIndex = arg1;

    var i: c_int = 0;
    while (i < 16) : (i +%= 1) {
        c.vs_actors_restoreActorIdlePose(i);
    }

    const section = arg0.?;
    sp10[0] = psx.conv(c_short, (@as(c_int, section.trigger.tileX) << 7) +% 0x40);
    sp10[2] = psx.conv(c_short, (@as(c_int, section.trigger.tileZ) << 7) +% 0x40);
    c.vs_actors_playActorActionPose(0, @ptrCast(&sp10), 1);

    v.g.vs_battle_actionState().*.?.chainStep = 0;
    v.g.vs_battle_actionState().*.?.selection.actionIndex = 0;
}
