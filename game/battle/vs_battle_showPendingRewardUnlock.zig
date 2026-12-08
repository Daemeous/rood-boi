//! After an action: the message for a newly learned one, else the art or ability to unlock (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_showPendingRewardUnlock (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Camera mode 6 and vs_battle_beginRewardPause either way. A still-locked action (not 0) used with no unk40, no defense continuation and
/// target actor 0 shows message 0xC for it and is marked unlocked; otherwise _isArtOrAbilityUnlocked's art (high
/// half) and ability (low half) go to _setArtAndAbilityToUnlock.
pub fn vs_battle_showPendingRewardUnlock() callconv(.c) void {
    const block = v.g.vs_battle_actionState();
    // vs_main_actions has 256 entries in the views; actionIndex is a u16 the C does not bound: psx.at.
    if (block.*.?.selection.actionIndex != 0 and
        psx.getBits(psx.at(v.g.actions(), block.*.?.selection.actionIndex), "unlocked") == 0 and
        block.*.?.selection.primaryTarget.unk40 == 0 and block.*.?.defenseContinued == 0 and
        block.*.?.selection.primaryTarget.target.targetActor == 0)
    {
        v.g._cameraMode().* = 6;
        c.vs_battle_beginRewardPause();
        c.vs_battle_displaySceneMessage(0xC, block.*.?.selection.actionIndex, 1);
        psx.setBits(psx.at(v.g.actions(), block.*.?.selection.actionIndex), "unlocked", 1);
        return;
    }
    const unlocked: c_uint = @bitCast(c._isArtOrAbilityUnlocked());
    v.g._cameraMode().* = 6;
    c.vs_battle_beginRewardPause();
    c._setArtAndAbilityToUnlock(@bitCast(unlocked >> 16), @bitCast(unlocked & 0xFFFF));
}
