//! An effect event's particle emission: the event's count of nodes taken
//! from the effect's pool, their start positions by the emitter shape, their
//! velocities, sizes, colours and lifetimes from the event's curves
//! (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const nextRandom15 = @import("common").nextRandom15;
const fixed_angle = @import("common").fixed_angle;
const native_math = @import("c_boot_sdk");
const common = @import("common");
const psx = common.psx;
const gte = common.gte;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

// Zig view of the shared particle definition in P-file block 5.
const ParticleDefinition = extern struct {
    animationId: u8,
    textureIndex: u8,
    endEvent: u8,
    tickEvent: u8,
    flagsAndTransparency: [4]u8,
    positionCurve: u8,
    extentCurve: u8,
    directionCurve: u8,
    directionJitterCurve: u8,
    speedCurve: u8,
    forceCurve: u8,
    accelerationCurve: u8,
    attractionOffsetCurve: u8,
    attractionJitterCurve: u8,
    attractionCurve: u8,
    massCurve: u8,
    gravityScaleCurve: u8,
    lifetimeCurve: u8,
    countCurve: u8,
    intervalCurve: u8,
    innerExtentCurve: u8,
    positionRange: [6]i16,
    extentRange: [6]i16,
    innerExtentRange: [2]i16,
    vectorRanges: [8][6]i16,
    pairRanges: [5][4]i16,
    countRange: [2]i16,
    intervalRange: [2]i16,
    rCurve: u8,
    gCurve: u8,
    bCurve: u8,
    reservedC7: u8,
    transformIndex: u8,
    attractionTransform: u8,
    ringSegments: u8,
    ringPositions: u8,

    const Shared = v.vs_effects_ParticleDefinition;
    pub const bitfields = Shared.bitfields;

    comptime {
        if (@sizeOf(@This()) != @sizeOf(Shared) or @alignOf(@This()) != @alignOf(Shared) or
            @offsetOf(@This(), "flagsAndTransparency") != @offsetOf(Shared, "_bits_flags") or
            @offsetOf(@This(), "positionRange") != @offsetOf(Shared, "positionRange") or
            @offsetOf(@This(), "vectorRanges") != @offsetOf(Shared, "vectorRanges") or
            @offsetOf(@This(), "rCurve") != @offsetOf(Shared, "rCurve"))
            @compileError("particle definition must match the shared layout");
    }
};

const Node = v.func_800D2904_t;
const Scratch = v.vs_effects_ParticleEmitterScratch;

fn vp(p: *v.VECTOR) [*c]c.VECTOR {
    return psx.cptr(c.VECTOR, p);
}

fn sp(p: *v.SVECTOR) [*c]c.SVECTOR {
    return psx.cptr(c.SVECTOR, p);
}

/// `x << n` as GCC computes it on an int (wrapping).
fn shl(x: c_int, comptime n: u5) c_int {
    return @bitCast(@as(c_uint, @bitCast(x)) << n);
}

/// A short field's store of an int (C truncation).
fn s16(x: c_int) i16 {
    return psx.conv(i16, x);
}

/// vs_effects_curveSamples[i]: the effect's current curve samples.
fn curveAt(i: u8) c_int {
    return psx.at(v.g.vs_effects_curveSamples(), i).*;
}

fn uniform(a: c_int, b: c_int) c_int {
    return c.vs_battle_randUniformInt(a, b);
}

/// RAND_UNIFORM_WIDE(a, b) (5BF94.c): a 31-bit draw (two nextRandom15()s) in [min, max].
fn uniformWide(a: c_int, b: c_int) c_int {
    if (a == b) return a;
    const lo = if (b < a) b else a;
    const hi = if (b < a) a else b;
    const low = nextRandom15();
    const r = low +% shl(nextRandom15(), 16);
    return @rem(r, hi -% lo +% 1) +% lo;
}

/// psx_get(node->next): null after the last.
fn next(node: *Node) ?*Node {
    return psx.get(node.next);
}

/// RotTrans through a view: the vector and the flags into `out` (the pad word held the flags).
fn rotTrans(out: [*c]c.VECTOR, view: *const gte.View, vec: *v.SVECTOR) void {
    const r = gte.transform(view, vec);
    out.*.vx = r.mac[1];
    out.*.vy = r.mac[2];
    out.*.vz = r.mac[3];
    out.*.pad = @bitCast(r.flag);
}

/// orig: vs_effects_emitParticleEvent (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Emits effect event `event` of the effect `arg0` (every intervalRange-curve frames):
/// takes the count (countRange curve, capped by the pool) of nodes, places them by
/// the emitter shape (flags & 0x38: box, octants, cylinder, disc, ring of
/// ringSegments points) around the origin (flags & 7: none, a vector, the bone
/// matrix's translation, the parent's position), aims their velocities
/// (flags & 0xE000: the bone matrix, a target, both, away from the origin),
/// and gives them angular speeds, sizes, a pivot (flags & 0x1C0), the colour
/// curves, the transparency curve (arg2, the event's, the parent's or 4) and
/// the blend mode (arg3, or the parent's).
pub fn vs_effects_emitParticleEvent(arg0: ?*v.vs_effects_EffectInstance, event: c_int, arg2: c_int, arg3_in: c_int, parent: ?*v.func_800FB4C0_t) callconv(.c) void {
    const effect = arg0.?;
    var arg3 = arg3_in;
    var node: ?*Node = null;
    var prevX: c_int = 0; // set before it is read (the ring's interpolated modes)
    var prevZ: c_int = 0;
    const scratch: *Scratch = v.g.pc_effect_scratch();
    const def: *ParticleDefinition = @ptrCast(psx.at(&psx.get(v.g.vs_effects_package().*.?.block5Data).?.definitions, event));

    scratch.flags = psx.getBits(def, "flags");
    scratch.savedFlags = psx.conv(u16, scratch.flags);
    scratch.transformIndex = def.transformIndex;
    scratch.attractionTransform = def.attractionTransform;

    if (arg2 != 0) {
        scratch.transparencyCurve = psx.conv(u8, arg2);
    } else if (psx.getBits(def, "transparencyCurve") != 0) {
        scratch.transparencyCurve = psx.getBits(def, "transparencyCurve");
    } else if (parent) |p| {
        scratch.transparencyCurve = psx.getBits(p, "transparency");
    } else {
        scratch.transparencyCurve = 4;
    }

    if (parent != null and arg3 == 0) {
        arg3 = @as(c_int, psx.getBits(parent.?, "variant")) & 0xF;
    }

    const frame: c_int = psx.getBits(effect, "frame");
    var sample: c_int = undefined;
    if (@rem(frame, c.vs_core_mathInterpolateShortPairQ7(&def.intervalRange, curveAt(def.intervalCurve))) != 0) return;

    var matrix: *v.MATRIX = &psx.at(&effect.transforms, scratch.transformIndex).world;
    var count = c.vs_core_mathInterpolateShortPairQ7(&def.countRange, curveAt(def.countCurve));
    if (count +% v.g.vs_effects_usedParticleCount().* >= v.g.vs_effects_particleCapacity().*) {
        count = v.g.vs_effects_particleCapacity().* -% v.g.vs_effects_usedParticleCount().*;
    }

    var i: c_int = 0;
    while (i < count) : (i += 1) {
        const n: *Node = @ptrCast(@alignCast(c.vs_effects_allocateEffectParticle(@ptrCast(effect)).?));
        node = n;
        n.transformIndex = psx.conv(u8, scratch.transformIndex);
        n.attractionTransform = psx.conv(u8, scratch.attractionTransform);
        c.vs_effects_restartTextureAnimation(@ptrCast(&n.sprite), def.textureIndex, def.animationId);
    }

    c.vs_battle_lerpVector(&def.positionRange, curveAt(def.positionCurve), vp(&scratch.position));
    const first = node;

    switch (scratch.flags & 7) {
        1 => c.vs_battle_addVecToSvec(vp(&scratch.position), @ptrCast(v.g.vs_effects_effectOrigin()), vp(&scratch.position)),
        2 => {
            scratch.position.vx +%= matrix.t[0];
            scratch.position.vy +%= matrix.t[1];
            scratch.position.vz +%= matrix.t[2];
        },
        4 => if (parent) |p| {
            scratch.position.vx +%= p.position.vx >> 12;
            scratch.position.vy +%= p.position.vy >> 12;
            scratch.position.vz +%= p.position.vz >> 12;
        },
        else => {},
    }

    scratch.position.vx = shl(scratch.position.vx, 12);
    scratch.position.vy = shl(scratch.position.vy, 12);
    scratch.position.vz = shl(scratch.position.vz, 12);

    c.vs_battle_lerpVector(&def.extentRange, curveAt(def.extentCurve), vp(&scratch.extent));
    node = first;
    sample = c.vs_core_mathInterpolateShortPairQ7(&def.innerExtentRange, curveAt(def.innerExtentCurve));

    // The rotation the emitter's nodes are placed by (vs_effects_placeParticleSpawn): the first matrix, translation zero (gte_zrtr).
    const emitterView = gte.viewRotation(matrix, gte.no_screen);
    const a = &scratch.extent;
    const d = &scratch.innerExtent;
    const s = &scratch.vector;
    switch (scratch.flags & 0x38) {
        0 => {
            d.vx = (a.vx *% sample) >> 12;
            d.vy = (a.vy *% sample) >> 12;
            d.vz = (a.vz *% sample) >> 12;
            i = 0;
            while (i < count) : (i += 1) {
                var angle = nextRandom15();
                scratch.sinAngle0 = fixed_angle.sineQ12(angle);
                scratch.cosAngle0 = fixed_angle.cosineQ12(angle);
                angle = nextRandom15();
                scratch.sinAngle1 = fixed_angle.sineQ12(angle);
                scratch.cosAngle1 = fixed_angle.cosineQ12(angle);
                const mode = scratch.flags & 0x1800;
                if (mode == 0 or mode == 0x800 or mode == 0x1000) {
                    if (mode == 0) {
                        s.vx = s16(uniform(a.vx, d.vx));
                        s.vy = s16(uniform(a.vy, d.vy));
                        s.vz = s16(uniform(a.vz, d.vz));
                    } else {
                        c.vs_battle_vecToSvec(vp(a), sp(s));
                    }
                    s.vx = s16((((@as(c_int, s.vx) *% scratch.cosAngle0) >> 12) *% scratch.cosAngle1) >> 12);
                    s.vy = s16((((@as(c_int, s.vy) *% scratch.cosAngle0) >> 12) *% scratch.sinAngle1) >> 12);
                    s.vz = s16((@as(c_int, s.vz) *% scratch.sinAngle0) >> 12);
                }
                c.vs_effects_placeParticleSpawn(@ptrCast(scratch), @ptrCast(node), @ptrCast(&emitterView));
                node = next(node.?);
            }
        },
        8 => {
            d.vx = (a.vx *% sample) >> 12;
            d.vy = (a.vy *% sample) >> 12;
            d.vz = (a.vz *% sample) >> 12;
            i = 0;
            while (i < count) : (i += 1) {
                switch (scratch.flags & 0x1800) {
                    0 => {
                        const angle = nextRandom15();
                        s.vx = s16(if (angle & 1 != 0) uniform(a.vx, d.vx) else uniform(-%a.vx, -%d.vx));
                        s.vy = s16(if (angle & 2 != 0) uniform(a.vy, d.vy) else uniform(-%a.vy, -%d.vy));
                        s.vz = s16(if (angle & 4 != 0) uniform(a.vz, d.vz) else uniform(-%a.vz, -%d.vz));
                    },
                    0x800 => switch (@rem(nextRandom15(), 6)) {
                        0, 1 => |face| {
                            s.vx = s16(if (face == 0) a.vx else -%a.vx);
                            s.vy = s16(uniform(a.vy, -%a.vy));
                            s.vz = s16(uniform(a.vz, -%a.vz));
                        },
                        2, 3 => |face| {
                            s.vy = s16(if (face == 2) a.vy else -%a.vy);
                            s.vx = s16(uniform(a.vx, -%a.vx));
                            s.vz = s16(uniform(a.vz, -%a.vz));
                        },
                        4, 5 => |face| {
                            s.vz = s16(if (face == 4) a.vz else -%a.vz);
                            s.vx = s16(uniform(a.vx, -%a.vx));
                            s.vy = s16(uniform(a.vy, -%a.vy));
                        },
                        else => {},
                    },
                    0x1000 => {
                        const corner = v.g.vs_effects_emissionCounter();
                        corner.* = (corner.* +% 1) & 7;
                        s.vx = s16(if (corner.* & 1 != 0) a.vx else -%a.vx);
                        s.vy = s16(if (corner.* & 2 != 0) a.vy else -%a.vy);
                        s.vz = s16(if (corner.* & 4 != 0) a.vz else -%a.vz);
                    },
                    else => {},
                }
                c.vs_effects_placeParticleSpawn(@ptrCast(scratch), @ptrCast(node), @ptrCast(&emitterView));
                node = next(node.?);
            }
        },
        16 => {
            d.vx = (a.vx *% sample) >> 12;
            d.vy = a.vy;
            d.vz = (a.vz *% sample) >> 12;
            i = 0;
            while (i < count) : (i += 1) {
                const angle = nextRandom15();
                scratch.sinAngle0 = fixed_angle.sineQ12(angle);
                scratch.cosAngle0 = fixed_angle.cosineQ12(angle);
                const mode = scratch.flags & 0x1800;
                if (mode == 0 or mode == 0x800 or mode == 0x1000) {
                    if (mode == 0) {
                        s.vx = s16(uniform(a.vx, d.vx));
                        s.vz = s16(uniform(a.vz, d.vz));
                    } else {
                        s.vx = s16(a.vx);
                        s.vz = s16(a.vz);
                    }
                    s.vy = s16(c.vs_gte_rsqrt(uniformWide(a.vy *% a.vy, 0)));
                    if (a.vy == 0) {
                        // The sampled height is zero, so vy and both numerators
                        // are zero. The original signed DIV stores -1 for 0 / 0.
                        s.vx = -1;
                        s.vz = -1;
                    } else {
                        s.vx = s16(@divTrunc(((@as(c_int, s.vx) *% scratch.cosAngle0) >> 12) *% s.vy, a.vy));
                        s.vz = s16(@divTrunc(((@as(c_int, s.vz) *% scratch.sinAngle0) >> 12) *% s.vy, a.vy));
                    }
                }
                c.vs_effects_placeParticleSpawn(@ptrCast(scratch), @ptrCast(node), @ptrCast(&emitterView));
                node = next(node.?);
            }
        },
        24, 32 => |shape| {
            d.vx = (a.vx *% sample) >> 12;
            d.vz = (a.vz *% sample) >> 12;
            i = 0;
            while (i < count) : (i += 1) {
                const angle = nextRandom15();
                scratch.sinAngle0 = fixed_angle.sineQ12(angle);
                scratch.cosAngle0 = fixed_angle.cosineQ12(angle);
                const mode = scratch.flags & 0x1800;
                if (mode == 0 or mode == 0x800 or mode == 0x1000) {
                    if (mode == 0) {
                        s.vx = s16(c.vs_gte_rsqrt(uniformWide(a.vx *% a.vx, d.vx *% d.vx)));
                        s.vz = s16(c.vs_gte_rsqrt(uniformWide(a.vz *% a.vz, d.vz *% d.vz)));
                    } else {
                        s.vx = s16(a.vx);
                        s.vz = s16(a.vz);
                    }
                    if (shape == 24) {
                        s.vx = s16((@as(c_int, s.vx) *% scratch.cosAngle0) >> 12);
                        s.vy = s16(uniform(a.vy, 0));
                        s.vz = s16((@as(c_int, s.vz) *% scratch.sinAngle0) >> 12);
                    } else {
                        s.vy = 0;
                        s.vx = s16((@as(c_int, s.vx) *% scratch.cosAngle0) >> 12);
                        s.vz = s16((@as(c_int, s.vz) *% scratch.sinAngle0) >> 12);
                    }
                }
                c.vs_effects_placeParticleSpawn(@ptrCast(scratch), @ptrCast(node), @ptrCast(&emitterView));
                node = next(node.?);
            }
        },
        40, 48 => |shape| {
            if (shape == 40) {
                scratch.ringSegments = 4;
                scratch.ringPositions = 4;
            } else {
                scratch.ringSegments = def.ringSegments;
                if (scratch.ringSegments == 0) scratch.ringSegments = 1;
                scratch.ringPositions = def.ringPositions;
                if (scratch.ringPositions == 0) scratch.ringPositions = scratch.ringSegments;
            }
            const step = @divTrunc(@as(c_int, 0x1000), scratch.ringSegments);
            const point = v.g.vs_effects_emissionCounter();
            const mode = scratch.flags & 0x1800;
            if (mode != 0x1000) {
                point.* = @rem(point.*, scratch.ringPositions);
                const angle = point.* *% step +% 0x200;
                prevX = (fixed_angle.cosineQ12(angle) *% a.vx) >> 12;
                prevZ = (fixed_angle.sineQ12(angle) *% a.vz) >> 12;
            }
            i = 0;
            while (i < count) : (i += 1) {
                const range = 0x1194 -% sample;
                point.* = @rem(point.* +% 1, scratch.ringPositions);
                const angle = point.* *% step +% 0x200;
                const x = (fixed_angle.cosineQ12(angle) *% a.vx) >> 12;
                const z = (fixed_angle.sineQ12(angle) *% a.vz) >> 12;
                if (mode == 0x1000) {
                    s.vx = s16(x);
                    s.vz = s16(z);
                } else {
                    var value = nextRandom15() >> 3;
                    s.vx = s16((((x -% prevX) *% value) >> 12) +% prevX);
                    s.vz = s16((((z -% prevZ) *% value) >> 12) +% prevZ);
                    prevX = x;
                    prevZ = z;
                    if (mode != 0x800) {
                        value = native_math.vs_core_mathSqrtQ12(((nextRandom15() *% range) >> 15) +% sample);
                        if (value > 0x1000) value = 0x1000;
                        s.vx = s16((@as(c_int, s.vx) *% value) >> 12);
                        s.vz = s16((@as(c_int, s.vz) *% value) >> 12);
                    }
                }
                s.vy = 0;
                c.vs_effects_placeParticleSpawn(@ptrCast(scratch), @ptrCast(node), @ptrCast(&emitterView));
                node = next(node.?);
            }
        },
        else => {},
    }

    c.vs_battle_lerp2DVector(&def.pairRanges[2], curveAt(def.speedCurve), &scratch.speedRange);
    scratch.speedRange[0] = shl(scratch.speedRange[0], 5);
    scratch.speedRange[1] = shl(scratch.speedRange[1], 5);
    c.vs_battle_lerpVector(&def.vectorRanges[1], curveAt(def.directionJitterCurve), vp(&scratch.directionJitter));
    c.vs_battle_lerpVector(&def.vectorRanges[0], curveAt(def.directionCurve), vp(&scratch.baseDirection));
    node = first;

    const b = &scratch.direction;
    const aim = scratch.flags & 0xE000;
    if (aim == 0x4000 or aim == 0x6000) {
        const target = if (aim == 0x4000) &effect.context.emitFrom else &effect.context.emitTo;
        if (target.type == 4) {
            const bytes: *const [4]u8 = @ptrCast(&target.value);
            _ = @import("bone_in_world.zig").point(bytes[0], bytes[2], @ptrCast(s), .origin);
        } else {
            s.* = @as(*align(1) const v.SVECTOR, @ptrCast(&target.value)).*;
        }
        c.vs_battle_svecToVec(sp(s), vp(&scratch.aimPoint));
        scratch.spawnPoint.vx = scratch.position.vx >> 12;
        scratch.spawnPoint.vy = scratch.position.vy >> 12;
        scratch.spawnPoint.vz = scratch.position.vz >> 12;
        c.vs_battle_lookAt(vp(&scratch.spawnPoint), vp(&scratch.aimPoint), @ptrCast(&scratch.aimMatrix));
        matrix = &scratch.aimMatrix;
    }
    switch (aim) {
        0, 0x4000, 0x6000, 0x8000 => {
            i = 0;
            while (i < count) : (i += 1) {
                const e = &scratch.baseDirection;
                const r = &scratch.directionJitter;
                s.vx = s16(e.vx +% uniform(r.vx, -%r.vx));
                s.vy = s16(e.vy +% uniform(r.vy, -%r.vy));
                s.vz = s16(e.vz +% uniform(r.vz, -%r.vz));
                gte.rotationXYZ(sp(s), scratch);
                // The translation is zero throughout (gte_zrtr): each transform is the rotation of the last matrix set.
                const scratchView = gte.viewRotation(scratch, gte.no_screen);
                s.vx = 0;
                s.vy = 0;
                s.vz = 0x1000;
                rotTrans(vp(b), &scratchView, s);
                if (aim == 0x8000) {
                    const matrixView = gte.viewRotation(matrix, gte.no_screen);
                    c.vs_battle_vecToSvec(vp(b), sp(s));
                    rotTrans(vp(b), &matrixView, s);
                } else if (scratch.flags & 0x40000 != 0) {
                    c.vs_battle_vecToSvec(vp(b), sp(s));
                    const matrixView = gte.viewRotation(matrix, gte.no_screen);
                    gte.rotateTo(vp(b), &matrixView, s);
                }
                scratch.speed = uniform(scratch.speedRange[0], scratch.speedRange[1]);
                const n = node.?;
                n.velocity[0] = (b.vx *% scratch.speed) >> 12;
                n.velocity[1] = (b.vy *% scratch.speed) >> 12;
                n.velocity[2] = (b.vz *% scratch.speed) >> 12;
                node = next(n);
            }
        },
        0x2000 => {
            i = 0;
            while (i < count) : (i += 1) {
                const n = node.?;
                b.vx = (scratch.position.vx -% n.positionX) >> 12;
                b.vy = (scratch.position.vy -% n.positionY) >> 12;
                b.vz = (scratch.position.vz -% n.positionZ) >> 12;
                scratch.speed = uniform(scratch.speedRange[0], scratch.speedRange[1]);
                if (b.vx != 0 or b.vy != 0 or b.vz != 0) {
                    _ = native_math.vs_core_mathNormalizeVectorQ12(@ptrCast(vp(b)), @ptrCast(vp(b)));
                    n.velocity[0] = (b.vx *% scratch.speed) >> 12;
                    n.velocity[1] = (b.vy *% scratch.speed) >> 12;
                    n.velocity[2] = (b.vz *% scratch.speed) >> 12;
                } else {
                    n.velocity[1] = scratch.speed;
                    n.velocity[2] = 0;
                    n.velocity[0] = 0;
                }
                node = next(n);
            }
        },
        else => {},
    }

    c.vs_battle_lerpSvector(&def.vectorRanges[2], curveAt(def.forceCurve), sp(&scratch.forceMin));
    c.vs_battle_lerpSvector(&def.vectorRanges[3], curveAt(def.forceCurve), sp(&scratch.forceMax));
    c.vs_battle_lerpSvector(&def.vectorRanges[4], curveAt(def.accelerationCurve), sp(&scratch.accelerationMin));
    c.vs_battle_lerpSvector(&def.vectorRanges[5], curveAt(def.accelerationCurve), sp(&scratch.accelerationMax));
    node = first;
    i = 0;
    while (i < count) : (i += 1) {
        const n = node.?;
        n.force[0] = uniform(scratch.forceMin.vx, scratch.forceMax.vx);
        n.force[1] = uniform(scratch.forceMin.vy, scratch.forceMax.vy);
        n.force[2] = uniform(scratch.forceMin.vz, scratch.forceMax.vz);
        n.acceleration[0] = uniform(scratch.accelerationMin.vx, scratch.accelerationMax.vx);
        n.acceleration[1] = uniform(scratch.accelerationMin.vy, scratch.accelerationMax.vy);
        n.acceleration[2] = uniform(scratch.accelerationMin.vz, scratch.accelerationMax.vz);
        node = next(n);
    }

    c.vs_battle_lerp2DVector(&def.pairRanges[0], curveAt(def.massCurve), &scratch.massRange);
    c.vs_battle_lerp2DVector(&def.pairRanges[1], curveAt(def.gravityScaleCurve), &scratch.gravityScaleRange);
    c.vs_battle_lerp2DVector(&def.pairRanges[4], curveAt(def.lifetimeCurve), &scratch.lifetimeRange);
    node = first;
    i = 0;
    while (i < count) : (i += 1) {
        const n = node.?;
        n.mass = s16(uniform(scratch.massRange[0], scratch.massRange[1]));
        n.gravityScale = s16(uniform(scratch.gravityScaleRange[0], scratch.gravityScaleRange[1]));
        n.lifetime = s16(uniform(scratch.lifetimeRange[0], scratch.lifetimeRange[1]));
        node = next(n);
    }

    c.vs_battle_lerpSvector(&def.vectorRanges[6], curveAt(def.attractionOffsetCurve), sp(&scratch.attractionOffset));
    c.vs_battle_lerpSvector(&def.vectorRanges[7], curveAt(def.attractionJitterCurve), sp(&scratch.attractionJitter));
    node = first;

    const pivot = &scratch.attractionOffset;
    const spread = &scratch.attractionJitter;
    switch (scratch.flags & 0x1C0) {
        0, 0x40 => {
            i = 0;
            while (i < count) : (i += 1) {
                const n = node.?;
                n.attractionTarget = .{ pivot.vx, pivot.vy, pivot.vz };
                node = next(n);
            }
        },
        0xC0 => {
            i = 0;
            while (i < count) : (i += 1) {
                const n = node.?;
                const t = &psx.at(&effect.transforms, scratch.attractionTransform).world.t;
                // BUG in the original: x's spread is [vx, -vy], not [vx, -vx].
                n.attractionTarget[0] = s16(t[0] +% pivot.vx +% uniform(spread.vx, -%@as(c_int, spread.vy)));
                n.attractionTarget[1] = s16(t[1] +% pivot.vy +% uniform(spread.vy, -%@as(c_int, spread.vy)));
                n.attractionTarget[2] = s16(t[2] +% pivot.vz +% uniform(spread.vz, -%@as(c_int, spread.vz)));
                node = next(n);
            }
        },
        0x80, 0x140 => {
            i = 0;
            while (i < count) : (i += 1) {
                const n = node.?;
                n.attractionTarget[2] = 0;
                n.attractionTarget[1] = 0;
                n.attractionTarget[0] = 0;
                node = next(n);
            }
        },
        else => {},
    }

    c.vs_battle_lerp2DVector(&def.pairRanges[3], curveAt(def.attractionCurve), &scratch.attractionRange);
    node = first;
    scratch.colorCurves.fields = .{
        .rCurve = def.rCurve,
        .gCurve = def.gCurve,
        .bCurve = def.bCurve,
        .age = def.reservedC7,
    };
    // The PC C skips this read when no node was taken (count 0).
    if (count > 0) scratch.colorCurves.fields.age = node.?.colorCurves.fields.age;
    i = 0;
    while (i < count) : (i += 1) {
        const n = node.?;
        n.flags = @bitCast(scratch.flags);
        const value = uniform(scratch.attractionRange[0], scratch.attractionRange[1]);
        n.colorCurves.@"packed" = scratch.colorCurves.@"packed";
        n.attraction = value;
        n.endEvent = def.endEvent;
        n.tickEvent = def.tickEvent;
        psx.setBits(n, "transparencyCurve", scratch.transparencyCurve);
        psx.setBits(n, "variant", psx.conv(u4, arg3));
        node = next(n);
    }
}
