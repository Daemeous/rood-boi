//! Resolves the action's target list: keeps the targets that qualify, records their hits
//! (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const std = @import("std");
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_filterAreaActionTargets (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Rebuilds the action's target list, keeping the qualifying targets and recording each one's hit.
pub fn vs_battle_filterAreaActionTargets() callconv(.c) void {
    const d = v.g.vs_battle_actionState().*.?;
    // uninitialised in the original: written by vs_battle_previewActionAgainstLimb before it is read
    var result: v.vs_battle_ActionRequest = std.mem.zeroes(v.vs_battle_ActionRequest);

    d.savedAreaCenter = d.pendingAreaTargetCenter;
    c.vs_battle_clearPrimarySphereVolume();
    if (d.savedAreaCenter.pad != 0) {
        c.vs_battle_clearSphereTargetCount();
        c.vs_battle_clearPrimarySphereVolume();
        c.vs_battle_clearSecondarySphereVolume();
        c.vs_battle_freeTargetSphereState();
        if (psx.getBits(psx.at(v.g.actions(), d.selection.actionIndex), "unk2_0") == 0) {
            c.vs_menu_frameworkReleaseMenuRows();
            c.vs_battle_beginPostActionRecovery(0);
            return;
        }
        c.vs_battle_returnToBattleActionMenu();
        return;
    }

    const action: c_int = @as(c_int, d.selection.actionIndex);
    d.areaOrigin = d.savedAreaCenter;
    c.vs_battle_setSecondarySphereVolume(@ptrCast(&d.areaShape));

    var kept: c_int = 0;
    var i: c_int = 0;
    while (i < @as(c_int, d.previewCount)) : (i +%= 1) {
        if (v.g.vs_battle_categoryTargetsBodyParts()[psx.getBits(psx.at(v.g.actions(), action), "category")] != 0) {
            if (c.vs_battle_isPointInTargetVolume(@ptrCast(&d.areaShape), @ptrCast(psx.at(&d.previews, i))) != 0) {
                c.vs_main_memcpy(@ptrCast(psx.at(&d.previews, kept)), @ptrCast(psx.at(&d.previews, i)), 24);
                _ = c.vs_battle_previewActionAgainstLimb(
                    action,
                    @as(c_int, d.selection.primaryTarget.target.targetActor),
                    @as(c_int, psx.at(&d.previews, kept).actorId),
                    @as(c_int, psx.conv(i8, psx.at(&d.previews, kept).limb)),
                    &result,
                );
                c.vs_battle_populateActionTargetPreview(@ptrCast(psx.at(&d.previews, kept)), @ptrCast(&result), @ptrCast(&result.targets[0]));
                kept +%= 1;
            }
        } else if (c.vs_battle_isPointInTargetVolume(@ptrCast(&d.areaShape), @ptrCast(psx.at(&d.previews, i))) != 0) {
            psx.at(&d.previews, kept).kind = 16;
            const av: *v.actionTargetContextView = @ptrCast(d);
            psx.at(&av.targets, kept).limb = -1;
            psx.at(&d.previews, kept).actorId = psx.at(&d.previews, i).actorId;
            psx.at(&d.previews, kept).position = psx.at(&d.previews, i).position;
            const slot: u8 = psx.at(&d.previews, kept).actorId;
            const stats = psx.get(v.g.vs_battle_actors()[slot].?.stats).?;
            _ = c.vs_battle_previewActionAgainstLimb(
                action,
                @as(c_int, d.selection.primaryTarget.target.targetActor),
                @as(c_int, slot),
                @as(c_int, psx.getBits(stats, "defaultTargetLimb")),
                &result,
            );
            c.vs_battle_populateActionTargetPreview(@ptrCast(psx.at(&d.previews, kept)), @ptrCast(&result), @ptrCast(&result.targets[0]));
            kept +%= 1;
        }
    }

    d.previewCount = psx.conv(u16, kept);
    c.vs_battle_setSphereTargets(kept, &d.previews[0], 1);
    v.g._cameraMode().* = 3;
}
