//! Per-frame animation update for a battle actor: advances the shadow tween and
//! the animation frame, applies the frame's root motion and bone poses
//! (pc/src/game/BATTLE/BATTLE.PRG/44F14.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_44F14");
const c = @import("c_44F14");

// Callees the unit's translate-c declarations do not list: linked by their
// original symbols.
const LoadAnimFn = *const fn (*anyopaque, c_int, *anyopaque) callconv(.c) ?*anyopaque;
/// (A function, not a module-level pointer constant: that would be a relocated data slot in the engine library.)
inline fn loadAnimation() LoadAnimFn {
    return @extern(LoadAnimFn, .{ .name = "vs_actors_findActorAnimationHeader" });
}

const QueueAnimFn = *const fn (c_int, c_int, c_int, c_int) callconv(.c) void;
/// (A function, not a module-level pointer constant: that would be a relocated data slot in the engine library.)
inline fn queueAnimation() QueueAnimFn {
    return @extern(QueueAnimFn, .{ .name = "vs_actors_playActorAnimationAtFrame" });
}

const EventFn = *const fn (*anyopaque, *anyopaque, c_int) callconv(.c) void;
/// (A function, not a module-level pointer constant: that would be a relocated data slot in the engine library.)
inline fn frameEvent() EventFn {
    return @extern(EventFn, .{ .name = "vs_actors_runAnimationEvents" });
}

// The animation header precedes the bone rotation and optional scale track offsets.
const AnimationHeader = extern struct {
    frameCount: u16,
    flags: packed struct(u16) {
        reservedLow: u9,
        hasScaleTracks: bool,
        reservedHigh: u6,
    },
    basePose: u16,
    rootRotationTrack: u16,
    rootScaleTrack: u16,
    boneTracks: [0]u16,
};

/// orig: vs_actors_advanceSkeletalAnimation (pc/src/game/BATTLE/BATTLE.PRG/44F14.c)
/// Advances an actor's animation by its pending frames and applies the frame's root motion and bone poses.
pub fn vs_actors_advanceSkeletalAnimation(actor: ?*v.D_800F4538_t, state: ?*v.D_800F4538_unkC54, mode: c_int) callconv(.c) void {
    const a = actor.?;
    const st = state.?;
    // The frame range and animation data handed to each track decode (the pad's 0x3EC): written below before the first decode.
    var track: c.animationFrameScratch = undefined;
    const scratch = &track;

    // The state word at unk548_0: bit 17 cleared here, set and cleared below.
    const flags = psx.bitsAt(c_uint, &st._bits_unk548_0, 0);
    flags.* &= 0xFFFD_FFFF;

    var firstFrame: c_int = @as(c_int, psx.conv(i16, st.frame));
    var i: c_int = 0;
    if (a.framesPerStep != 0) {
        const shadow = &a.shadowBlend;
        while (true) {
            if (shadow.levelFrames != 0) {
                const delta = @divTrunc(@as(c_int, shadow.levelDelta), @as(c_int, shadow.levelFrames));
                shadow.levelDelta = psx.conv(i16, @as(c_int, shadow.levelDelta) -% delta);
                shadow.level = psx.conv(u16, @as(c_int, shadow.level) +% delta);
                shadow.levelFrames -%= 1;
            }
            shadow.level &= 0xFFF;
            if (shadow.radiusFrames != 0) {
                var delta = @divTrunc(@as(c_int, shadow.radiusExpandDelta), @as(c_int, shadow.radiusFrames));
                shadow.radiusExpandDelta = psx.conv(i16, @as(c_int, shadow.radiusExpandDelta) -% delta);
                shadow.radiusExpandRate = psx.conv(u16, @as(c_int, shadow.radiusExpandRate) +% delta);
                delta = @divTrunc(@as(c_int, shadow.radiusShrinkDelta), @as(c_int, shadow.radiusFrames));
                shadow.radiusShrinkDelta = psx.conv(i16, @as(c_int, shadow.radiusShrinkDelta) -% delta);
                shadow.radiusShrinkRate = psx.conv(u16, @as(c_int, shadow.radiusShrinkRate) +% delta);
                shadow.radiusFrames -%= 1;
            }
            if (@as(c_int, psx.conv(i16, st.frame)) >= @as(c_int, psx.conv(u16, a.animationLength))) {
                flags.* |= 0x20000;
                const queued = a.queuedAnimation;
                if (queued != 0) {
                    queueAnimation()(@as(c_int, a.instance.slot), @as(c_int, a.queuedAnimation), @as(c_int, a.queuedBlendFrames), @as(c_int, a.queuedStartFrame));
                    a.queuedAnimation = 0;
                    return;
                }
            }
            if ((psx.bitsAt(c_uint, &a.instance._bits_skip, 0).* & 4) != 0) {
                if (@as(c_int, st.nextEventFrame) == @as(c_int, psx.conv(i16, st.frame))) {
                    frameEvent()(@ptrCast(a), @ptrCast(st), mode);
                }
            }
            if (@as(c_int, psx.conv(i16, st.frame)) >= @as(c_int, psx.conv(u16, a.animationLength))) {
                st.frame -%= 1;
                flags.* |= 0x10000;
            }
            st.frame +%= 1;
            i +%= 1;
            if (i >= @as(c_int, a.framesPerStep)) break;
        }
    }

    // update_bones:
    const frame: c_int = @as(c_int, psx.conv(i16, st.frame));
    if (frame != 1 and (flags.* & 0x10000) == 0) {
        const lastFrame = frame -% 1;
        if (psx.bitsAt(u8, &st._bits_unk548_0, 1).* == 0) {
            if (lastFrame < firstFrame) firstFrame = 1;
            if (firstFrame == 0) firstFrame = 1;

            var header: [*c]u16 = null;
            const dataWord = loadAnimation()(@ptrCast(a), @as(c_int, a.animationId), @ptrCast(&header));
            if (dataWord != null) {
                const frames: *align(1) u8 = @ptrCast(dataWord.?);
                scratch.first = psx.conv(@TypeOf(scratch.first), firstFrame);
                scratch.last = psx.conv(@TypeOf(scratch.last), lastFrame);
                psx.put(&scratch.data, frames);

                const animation: *align(1) const AnimationHeader = @ptrCast(header.?);
                const tracks: [*]align(1) const u16 = &animation.boneTracks;
                const rootTrack = animation.rootScaleTrack;
                if (rootTrack != 0) {
                    c.vs_actors_decodeAnimationTrack(@as(c_int, rootTrack), psx.cptr(c.SVECTOR, &st.scaleKeys[41]), 0, scratch);

                    var x: c_int = @as(c_int, st.scaleKeys[41].vx);
                    if (x < 0) x +%= 3;
                    a.instance.position.vx = psx.conv(i16, @as(c_int, psx.conv(u16, a.instance.position.vx)) +% (x >> 2));

                    var y: c_int = @as(c_int, st.scaleKeys[41].vy);
                    if (y < 0) y +%= 3;
                    a.instance.position.vy = psx.conv(i16, @as(c_int, psx.conv(u16, a.instance.position.vy)) +% (y >> 2));

                    var z: c_int = @as(c_int, st.scaleKeys[41].vz);
                    if (z < 0) z +%= 3;
                    a.instance.position.vz = psx.conv(i16, @as(c_int, psx.conv(u16, a.instance.position.vz)) +% (z >> 2));
                }

                c.vs_actors_decodeAnimationTrack(@as(c_int, animation.rootRotationTrack), psx.cptr(c.SVECTOR, &st.turns[41]), 0, scratch);

                i = 0;
                if (a.instance.nBones != 0) {
                    while (true) {
                        c.vs_actors_decodeAnimationTrack(
                            @as(c_int, psx.at(tracks, i).*),
                            psx.cptr(c.SVECTOR, psx.at(&st.turns, i)),
                            1,
                            scratch,
                        );
                        if (animation.flags.hasScaleTracks) {
                            c.vs_actors_decodeAnimationTrack(
                                @as(c_int, psx.at(tracks, i +% @as(c_int, a.instance.nBones)).*),
                                psx.cptr(c.SVECTOR, psx.at(&st.scaleKeys, i)),
                                0,
                                scratch,
                            );
                        }
                        i +%= 1;
                        if (i >= @as(c_int, a.instance.nBones)) break;
                    }
                }
            }
        }
    }
}
