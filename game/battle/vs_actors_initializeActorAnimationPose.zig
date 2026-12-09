//! Per-frame pose setup for a battle actor: resets its pose and loads the current animation frame's keys (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");
const c = @import("c_40564");

/// orig: vs_actors_initializeActorAnimationPose (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Resets an actor's pose and loads its animation's keyframes for the current frame into the pose.
pub fn vs_actors_initializeActorAnimationPose(arg0: ?*anyopaque, arg1: ?*anyopaque) callconv(.c) void {
    const actor: *v.D_800F4538_t = @ptrCast(@alignCast(arg0.?));
    const pose: *v.D_800F4538_unkC54 = @ptrCast(@alignCast(arg1.?));

    if (psx.getBits(actor, "verticesDisplaced") != 0) {
        c.vs_actors_restartActorAnimationEvents(@ptrCast(actor));
    }
    psx.setBits(actor, "verticesDisplaced", 0);
    pose.frame = 0;
    psx.bitsAt(u8, &pose._bits_unk548_0, 1).* = 0;
    pose.scaleKeys[41].vx = 0;
    pose.scaleKeys[41].vy = 0;
    pose.scaleKeys[41].vz = 0;
    pose.scaleKeys[41].pad = 0;
    pose.scaleDeltas[41].pad = 0;

    var headerC: [*c]c_ushort = null;
    const ret = c.vs_actors_findActorAnimationHeader(actor, @as(c_int, actor.animationId), &headerC);
    if (ret == null) return;
    const anim: *align(1) v.func_800AD494_t = @ptrCast(ret.?);
    // The animation's key data: byte streams at offsets from dataOffset, as the header's words name them.
    const animBytes: [*]align(1) u8 = @ptrCast(ret.?);
    const keys: [*]align(1) u8 = animBytes + anim.dataOffset;
    var header: [*]align(1) c_ushort = @ptrCast(headerC);

    if (header[2] == 0) {
        pose.nextEventFrame = 0xFFFF;
    } else {
        var data: [*]align(1) u8 = keys + header[2];
        var value: c_int = data[0];
        if (value == 0xFF) {
            value = @as(c_int, data[1]) +% 0xFF;
            data += 2;
        } else {
            data += 1;
        }
        pose.nextEventFrame = psx.conv(u16, value);
        psx.put(&pose.eventScript, &data[0]);
    }
    psx.setBits(pose, "holdingLastFrame", 0);
    psx.bitsAt(u8, &pose._bits_unk548_0, 0).* = actor.animationId;

    if (header[4] != 0) {
        c.vs_actors_decodeInitialPoseVector(psx.cptr(c.SVECTOR, &pose.scaleKeys[41]), @ptrCast(keys + header[4]), 0xFF);
    }

    // The header's frame byte (the high byte of its second word) and its flags byte (the next one).
    const frame: c_int = @as([*]align(1) u8, @ptrCast(header))[2];
    if (frame != 0xFF) {
        const stride: c_int = (@as(c_int, actor.instance.nBones) *% 4 +% 10) *% frame +% 8;
        header = @ptrCast(animBytes + @as(usize, @intCast(stride)));
    }
    const headerBytes: [*]align(1) u8 = @ptrCast(header);

    c.vs_actors_decodeInitialPoseVector(psx.cptr(c.SVECTOR, &pose.turns[41]), @ptrCast(keys + header[3]), frame);

    var i: c_int = 0;
    while (i < actor.instance.nBones) : (i +%= 1) {
        c.vs_actors_decodeInitialPoseVector(psx.cptr(c.SVECTOR, psx.at(&pose.turns, i)), @ptrCast(keys + header[@as(usize, @intCast(5 +% i))]), frame);
    }

    if ((headerBytes[3] & 1) != 0) {
        i = 0;
        while (i < actor.instance.nBones) : (i +%= 1) {
            const hi: usize = @intCast(@as(c_int, actor.instance.nBones) +% i +% 5);
            const data: [*]align(1) u8 = keys + header[hi];
            const sv = psx.at(&pose.scaleKeys, i);
            if (data[0] == 0xFE and data[1] == 1) {
                c.vs_actors_decodeInitialPoseVector(psx.cptr(c.SVECTOR, sv), @ptrCast(data + 2), frame);
                sv.pad = 0;
                sv.vx >>= 1;
                sv.vy >>= 1;
                sv.vz >>= 1;
                if (frame == 0xFF) sv.pad = 8;
            } else {
                sv.vx = data[0];
                sv.vy = data[1];
                sv.vz = data[2];
                sv.pad = 0;
                if (frame == 0xFF) sv.pad = 3;
            }
            psx.at(&pose.scaleDeltas, i).pad = 0;
        }
    } else {
        i = 0;
        while (i < actor.instance.nBones) : (i +%= 1) {
            const sv = psx.at(&pose.scaleKeys, i);
            sv.vx = 0x40;
            sv.vy = 0x40;
            sv.vz = 0x40;
            sv.pad = 0;
            psx.at(&pose.scaleDeltas, i).pad = 0;
        }
    }
}
