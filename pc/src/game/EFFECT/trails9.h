/*
 * Byte-identical nine-sample trail routines shared by several effect overlays.
 * Each including module supplies its original function and state symbols.
 */
#define TRAIL_SAMPLE_COUNT 9
/* The sample `k` samples back from a trail's newest, in its ring. */
#define TRAIL_SAMPLE(trail, k) (&(trail)->splineSamples[(((trail)->currentSplineSample - (k)) % TRAIL_SAMPLE_COUNT + TRAIL_SAMPLE_COUNT) % TRAIL_SAMPLE_COUNT])

#include "pc/src/fixed_angle.h"
#include "pc/src/game_random.h"
#include "common.h"
#include "pc/src/game/EFFECT/trails9Types.h"
#include "pc/src/game/SLUS_010.40/32154.h"
#include "gpu.h"
#include <libgte.h>
#include "pc/src/gte_value.h"
#include "pc/src/game/EFFECT/effectItem.h"


extern int VS_TRAIL_CORNER_STATE;

static void VS_TRAIL_ORIGIN_FUNCTION(vs_effects_ParticleDefinition* arg0, vs_effects_ParticleEmitterScratch* arg1,
    vs_effects_EffectInstance* arg2, vs_trail9State* arg3)
{
    vs_gte_view view;
    int sp10;
    int sp14;
    MATRIX* matrix;
    SVECTOR* splinePoint;
    int temp_a1;
    int temp_lo;
    int temp_s0_2;
    int temp_s3;
    int temp_v0;
    int temp_v0_4;
    int i;
    u_short var_a0;
    u_short var_v1;
    u_short var_v1_2;

    vs_battle_lerpVector(arg0->positionRange,
        vs_battle_sampleCurve(arg0->positionCurve, arg3->curveSampleDistance), &arg1->position);

    matrix = &arg2->transforms[arg0->transformIndex].world;

    // Determines trail origin:
    switch (arg1->flags & 7) {
    case 0:
        break;
    // Fixed point vs_effects_effectOrigin
    case 1:
        vs_battle_addVecToSvec(&arg1->position, vs_effects_effectOrigin, &arg1->position);
        break;
    // Caster
    case 2:
        applyVector(&arg1->position, matrix->t[0], matrix->t[1], matrix->t[2], +=);
        break;
    }

    vs_battle_lerpVector(arg0->extentRange,
        vs_battle_sampleCurve(arg0->extentCurve, arg3->curveSampleDistance), &arg1->extent);
    view = vs_gte_view_rotation(matrix, VS_GTE_NO_SCREEN);

    switch (arg1->flags & 0x38) {
    case 0:
        for (i = 0; i < arg3->trailcount; ++i) {

            splinePoint = &arg3->trails[i].splinePoints[0];

            temp_v0 = vs_main_nextRandom15();
            arg1->sinAngle0 = vs_core_mathSineQ12(temp_v0);
            arg1->cosAngle0 = vs_core_mathCosineQ12(temp_v0);

            temp_v0 = vs_main_nextRandom15();
            arg1->sinAngle1 = vs_core_mathSineQ12(temp_v0);
            arg1->cosAngle1 = vs_core_mathCosineQ12(temp_v0);

            setVector(splinePoint,
                ((((arg1->extent.vx * arg1->cosAngle0) >> 0xC) * arg1->cosAngle1) >> 0xC),
                ((((arg1->extent.vy * arg1->cosAngle0) >> 0xC) * arg1->sinAngle1) >> 0xC),
                ((arg1->extent.vz * arg1->sinAngle0) >> 0xC));

            if (arg1->flags & 0x40000) {
                vs_gte_rotate_to(&arg1->aimPoint, &view, splinePoint);
                copyVector(splinePoint, &arg1->aimPoint);
            }

            addVector(splinePoint, &arg1->position);
        }
        return;

    case 8:
        for (i = 0; i < arg3->trailcount; ++i) {

            splinePoint = &arg3->trails[i].splinePoints[0];

            switch (arg1->flags & 0x1800) {
            case 0x0:
            case 0x800:
                switch (vs_main_nextRandom15() % 6) {
                case 0:
                    splinePoint->vx = arg1->extent.vx;
                    if (0) {
                    case 1:
                        splinePoint->vx = -arg1->extent.vx;
                    }

                    splinePoint->vy =
                        vs_battle_randUniformInt(arg1->extent.vy, -arg1->extent.vy);
                    splinePoint->vz =
                        vs_battle_randUniformInt(arg1->extent.vz, -arg1->extent.vz);
                    break;

                case 2:
                    splinePoint->vy = arg1->extent.vy;
                    if (0) {
                    case 3:
                        splinePoint->vy = -arg1->extent.vy;
                    }

                    splinePoint->vx =
                        vs_battle_randUniformInt(arg1->extent.vx, -arg1->extent.vx);
                    splinePoint->vz =
                        vs_battle_randUniformInt(arg1->extent.vz, -arg1->extent.vz);
                    break;

                case 4:
                    splinePoint->vz = arg1->extent.vz;
                    if (0) {
                    case 5:
                        splinePoint->vz = -arg1->extent.vz;
                    }

                    splinePoint->vx =
                        vs_battle_randUniformInt(arg1->extent.vx, -arg1->extent.vx);
                    splinePoint->vy =
                        vs_battle_randUniformInt(arg1->extent.vy, -arg1->extent.vy);
                    break;
                }

                break;

            case 0x1000:
                temp_a1 = VS_TRAIL_CORNER_STATE + 1;
                VS_TRAIL_CORNER_STATE = temp_a1 & 7;

                var_a0 = arg1->extent.vx;
                if (!(temp_a1 & 1)) {
                    var_a0 = -var_a0;
                }

                splinePoint->vx = var_a0;

                var_v1 = arg1->extent.vy;
                if (!(temp_a1 & 2)) {
                    var_v1 = -var_v1;
                }
                splinePoint->vy = var_v1;

                var_v1_2 = arg1->extent.vz;
                if (!(temp_a1 & 4)) {
                    var_v1_2 = -var_v1_2;
                }
                splinePoint->vz = var_v1_2;

                break;
            }

            if (arg1->flags & 0x40000) {
                vs_gte_rotate_to(&arg1->aimPoint, &view, splinePoint);
                copyVector(splinePoint, &arg1->aimPoint);
            }

            addVector(splinePoint, &arg1->position);
        }

        return;

    case 16:
    case 24:
    case 32:
    case 40:
        arg1->ringSegments = 4;
        arg1->ringPositions = 4;
        break;

    case 48:
        arg1->ringSegments = arg0->ringSegments;
        if (arg1->ringSegments == 0) {
            arg1->ringSegments = 1;
        }
        arg1->ringPositions = arg0->ringPositions;
        if (arg1->ringPositions == 0) {
            arg1->ringPositions = arg1->ringSegments;
        }
        break;

    default:
        return;
    }

    temp_lo = ONE / arg1->ringSegments;

    if ((arg1->flags & 0x1800) != 0x1000) {
        VS_TRAIL_CORNER_STATE = VS_TRAIL_CORNER_STATE % arg1->ringPositions;
        temp_s0_2 = (VS_TRAIL_CORNER_STATE * temp_lo) + ONE / 8;
        sp10 = (vs_core_mathCosineQ12(temp_s0_2) * arg1->extent.vx) >> 0xC;
        sp14 = (vs_core_mathSineQ12(temp_s0_2) * arg1->extent.vz) >> 0xC;
    }

    for (i = 0; i < arg3->trailcount; ++i) {
        splinePoint = &arg3->trails[i].splinePoints[0];
        VS_TRAIL_CORNER_STATE = (VS_TRAIL_CORNER_STATE + 1) % arg1->ringPositions;
        temp_s0_2 = (VS_TRAIL_CORNER_STATE * temp_lo) + ONE / 8;
        temp_s3 = (vs_core_mathCosineQ12(temp_s0_2) * arg1->extent.vx) >> 0xC;
        temp_s0_2 = (vs_core_mathSineQ12(temp_s0_2) * arg1->extent.vz) >> 0xC;

        if ((arg1->flags & 0x1800) == 0x1000) {
            splinePoint->vx = temp_s3;
            splinePoint->vz = temp_s0_2;
        } else {
            temp_v0_4 = vs_main_nextRandom15() >> 3;
            splinePoint->vx = (((temp_s3 - sp10) * temp_v0_4) >> 0xC) + sp10;
            splinePoint->vz = (((temp_s0_2 - sp14) * temp_v0_4) >> 0xC) + sp14;
        }

        splinePoint->vy = 0;

        if (arg1->flags & 0x40000) {
            vs_gte_rotate_to(&arg1->aimPoint, &view, splinePoint);
            copyVector(splinePoint, &arg1->aimPoint);
        }

        addVector(splinePoint, &arg1->position);
    }
}

static void VS_TRAIL_TARGET_FUNCTION(vs_effects_ParticleDefinition* arg0, vs_effects_ParticleEmitterScratch* arg1,
    vs_effects_EffectInstance* arg2, vs_trail9State* arg3)
{
    int i;

    vs_battle_lerpSvector(arg0->vectorRanges[6],
        vs_battle_sampleCurve(arg0->attractionOffsetCurve, arg3->curveSampleDistance), &arg1->attractionOffset);
    vs_battle_lerpSvector(arg0->vectorRanges[7],
        vs_battle_sampleCurve(arg0->attractionJitterCurve, arg3->curveSampleDistance), &arg1->attractionJitter);

    switch (arg1->flags & 0x1C0) {
    case 0:
        break;

    case 0xC0:
        applyVector(&arg1->attractionOffset, arg2->transforms[arg0->attractionTransform].world.t[0],
            arg2->transforms[arg0->attractionTransform].world.t[1], arg2->transforms[arg0->attractionTransform].world.t[2], +=);
        break;

    case 0x80:
        applyVector(&arg1->attractionOffset, vs_effects_actionRequest.position.vx, vs_effects_actionRequest.position.vy,
            vs_effects_actionRequest.position.vz, +=);
        break;
    }

    for (i = 0; i < arg3->trailcount; ++i) {
        SVECTOR* v = &arg3->trails[i].splinePoints[3];
        setVector(v,
            arg1->attractionOffset.vx + vs_battle_randUniformInt(arg1->attractionJitter.vx, -arg1->attractionJitter.vx),
            arg1->attractionOffset.vy + vs_battle_randUniformInt(arg1->attractionJitter.vy, -arg1->attractionJitter.vy),
            arg1->attractionOffset.vz
                + vs_battle_randUniformInt(arg1->attractionJitter.vz, -arg1->attractionJitter.vz));
    }
}

static void VS_TRAIL_CONTROL_FUNCTION(vs_effects_ParticleDefinition* arg0, vs_effects_ParticleEmitterScratch* arg1,
    vs_effects_EffectInstance* arg2 __attribute__((unused)), vs_trail9State* arg3)
{
    vs_gte_view view;
    SVECTOR sp10;
    SVECTOR sp18;
    int temp_s0;
    int i;
    int var_s0;
    int var_s1;
    int var_s3;
    int var_s4;

    do {
        for (i = 0; i < arg3->trailcount; ++i) {

            SVECTOR* temp_s5 = arg3->trails[i].splinePoints;

            setVector(&arg1->aimPoint, temp_s5[3].vx - temp_s5[0].vx,
                temp_s5[3].vy - temp_s5[0].vy, temp_s5[3].vz - temp_s5[0].vz);

            temp_s0 = vs_gte_rsqrt((arg1->aimPoint.vx * arg1->aimPoint.vx)
                                   + (arg1->aimPoint.vy * arg1->aimPoint.vy)
                                   + (arg1->aimPoint.vz * arg1->aimPoint.vz));
            vs_battle_lerp2DVector(arg0->pairRanges[0],
                vs_battle_sampleCurve(arg0->massCurve, arg3->curveSampleDistance),
                arg1->massRange);
            vs_battle_lerp2DVector(arg0->pairRanges[1],
                vs_battle_sampleCurve(arg0->gravityScaleCurve, arg3->curveSampleDistance),
                arg1->gravityScaleRange);
            vs_battle_lerp2DVector(arg0->pairRanges[2],
                vs_battle_sampleCurve(arg0->speedCurve, arg3->curveSampleDistance),
                arg1->speedRange);
            vs_battle_lerpVector(arg0->vectorRanges[1],
                vs_battle_sampleCurve(arg0->directionJitterCurve, arg3->curveSampleDistance),
                &arg1->directionJitter);
            vs_battle_lerpVector(arg0->vectorRanges[0],
                vs_battle_sampleCurve(arg0->directionCurve, arg3->curveSampleDistance),
                &arg1->baseDirection);
            vs_battle_lerpSvector(arg0->vectorRanges[2],
                vs_battle_sampleCurve(arg0->forceCurve, arg3->curveSampleDistance),
                &arg1->forceMin);

            if (arg1->forceMin.vx != 0) {
                int var_v0_2 =
                    (arg1->speedRange[0] + (vs_main_nextRandom15() % arg1->forceMin.vx)) - (arg1->forceMin.vx / 2);
                sp10.vz = (temp_s0 * var_v0_2) / 256;
            } else {
                sp10.vz = (temp_s0 * arg1->speedRange[0]) / 256;
            }

            if (arg1->forceMin.vy != 0) {
                int var_v0_3 =
                    (arg1->speedRange[1] + (vs_main_nextRandom15() % arg1->forceMin.vy)) - (arg1->forceMin.vy / 2);
                sp18.vz = temp_s0 + ((temp_s0 * var_v0_3) / 256);
            } else {
                sp18.vz = temp_s0 + ((temp_s0 * arg1->speedRange[1]) / 256);
            }

            var_s3 = arg1->massRange[0];

            var_s0 = arg1->massRange[1] != 0;
            if (var_s0) {
                var_s3 += vs_main_nextRandom15() % arg1->massRange[1];
            }

            var_s4 = arg1->gravityScaleRange[0];

            if (arg1->gravityScaleRange[1] != 0) {
                var_s4 += vs_main_nextRandom15() % arg1->gravityScaleRange[1];
            }

            var_s0 = arg1->baseDirection.vx;

            if (arg1->directionJitter.vx != 0) {
                var_s0 += (vs_main_nextRandom15() % (arg1->directionJitter.vx * 2)) - arg1->directionJitter.vx;
            }

            var_s1 = arg1->baseDirection.vy;

            if (arg1->directionJitter.vy != 0) {
                if (&arg1->aimPoint) {
                    var_s1 += (vs_main_nextRandom15() % (arg1->directionJitter.vy * 2)) - arg1->directionJitter.vy;
                } else {
                    var_s1 += (vs_main_nextRandom15() % (arg1->directionJitter.vy * 2)) - arg1->directionJitter.vy;
                }
            }

            sp10.vx = (vs_core_mathCosineQ12(var_s0) * var_s3) >> 0xC;
            sp10.vy = (vs_core_mathSineQ12(var_s0) * var_s3) >> 0xC;
            sp18.vx = (vs_core_mathCosineQ12(var_s1) * var_s4) >> 0xC;
            sp18.vy = (vs_core_mathSineQ12(var_s1) * var_s4) >> 0xC;

            vs_battle_svecToVec(temp_s5, &arg1->aimPoint);
            vs_battle_svecToVec(temp_s5 + 3, &arg1->spawnPoint);
            vs_battle_lookAt(&arg1->aimPoint, &arg1->spawnPoint, &arg1->aimMatrix);
            view = vs_gte_view_at(&arg1->aimMatrix, &arg1->aimPoint, VS_GTE_NO_SCREEN);
            vs_gte_transform_to(&arg1->aimPoint, &view, &sp10);
            vs_battle_vecToSvec(&arg1->aimPoint, temp_s5 + 1);
            vs_gte_transform_to(&arg1->spawnPoint, &view, &sp18);
            vs_battle_vecToSvec(&arg1->spawnPoint, temp_s5 + 2);
        }
    } while (0);
}

static void VS_TRAIL_INIT_FUNCTION(vs_effects_ParticleDefinition* arg0, vs_effects_ParticleEmitterScratch* arg1,
    vs_effects_EffectInstance* arg2 __attribute__((unused)), vs_trail9State* arg3)
{
    int speed;
    int i;

    vs_battle_lerp2DVector(arg0->pairRanges[4], 0, arg1->lifetimeRange);

    speed = vs_core_mathInterpolateShortPairQ7(arg0->innerExtentRange, 0) << 0xC;

    for (i = 0; i < arg3->trailcount; ++i) {
        int stepCount = vs_battle_randUniformInt(arg1->lifetimeRange[0], arg1->lifetimeRange[1]);
        if (stepCount == 0) {
            stepCount = 1;
        }
        arg3->trails[i].stepCount = stepCount;
        arg3->trails[i].splineSampleCount = 1;
        arg3->trails[i].trailCollapseCounter = 8;
        arg3->trails[i].currentSplineSample = 0;
        arg3->trails[i].splineSamples[0] = arg3->trails[i].splinePoints[0];
        arg3->trails[i].splineProgress = 0;
        arg3->trails[i].speed = speed;
        arg3->trails[i].unk =
            ((0x06000000 / (stepCount * stepCount)) - ((speed * 2) / stepCount));
    }
}

static void VS_TRAIL_UPDATE_FUNCTION(vs_effects_ParticleDefinition* arg0 __attribute__((unused)),
    vs_effects_ParticleEmitterScratch* arg1 __attribute__((unused)),
    vs_effects_EffectInstance* arg2 __attribute__((unused)), vs_trail9State* arg3)
{
    int i;

    for (i = 0; i < arg3->trailcount; ++i) {

        vs_trail9* temp_s0 = &arg3->trails[i];

        if (temp_s0->trailCollapseCounter == 0) {
            continue;
        }

        if (arg3->curveSampleDistance >= temp_s0->stepCount) {
            --temp_s0->trailCollapseCounter;
            if (temp_s0->trailCollapseCounter < temp_s0->stepCount) {
                --temp_s0->splineSampleCount;
            }
        } else {
            int currentStep = temp_s0->stepCount - arg3->curveSampleDistance;
            int speed = temp_s0->speed;

            speed += ((0x06000000 - (temp_s0->splineProgress * 2))
                         / (currentStep * currentStep))
                   - ((speed * 2) / currentStep);
            temp_s0->speed = speed;
            temp_s0->splineProgress += speed;
            temp_s0->currentSplineSample = (temp_s0->currentSplineSample + 1) % 9;

            vs_battle_splineInterpolate(&temp_s0->splinePoints[0],
                &temp_s0->splinePoints[1], &temp_s0->splinePoints[2],
                &temp_s0->splinePoints[3], (temp_s0->splineProgress >> 0xC) - ONE,
                &temp_s0->splineSamples[temp_s0->currentSplineSample]);

            if (temp_s0->splineSampleCount < 9) {
                ++temp_s0->splineSampleCount;
            }
        }
    }
}

void VS_TRAIL_RENDER_FUNCTION(vs_effects_ParticleDefinition* arg0, vs_effects_ParticleEmitterScratch* arg1,
    vs_effects_EffectInstance* arg2, vs_trail9State* arg3)
{
    vs_gte_view view;
    vs_gte_result projected;
    pc_item sp10;
    DVECTOR sp50[10];
    int sp78[10];
    int spA0[8];
    CVECTOR spC0;
    int _[10] __attribute__((unused));
    DVECTOR* spF0;
    int i;
    int spF8;
    int spFC;
    vs_trail9* temp_s1;
    int temp_a1_2;
    int temp_s0;
    int var_s0_2;
    int j;
    pc_item* temp_a3;
    pFileBlock1Data* temp_s7;
    SVECTOR* temp;
    DVECTOR* temp2;
    int temp_s3;

    vs_battle_lerpSvector(arg0->vectorRanges[4],
        vs_battle_sampleCurve(arg0->accelerationCurve, arg3->curveSampleDistance), &arg1->accelerationMin);

    if (arg0->rCurve != 0) {
        j = vs_battle_sampleCurve(arg0->rCurve, arg3->curveSampleDistance) * 2;
        spC0.r = j <= 255 ? j : 255;
    } else {
        spC0.r = 128;
    }

    if (arg0->gCurve != 0) {
        j = vs_battle_sampleCurve(arg0->gCurve, arg3->curveSampleDistance) * 2;
        spC0.g = j <= 255 ? j : 255;
    } else {
        spC0.g = 128;
    }

    if (arg0->bCurve != 0) {
        j = vs_battle_sampleCurve(arg0->bCurve, arg3->curveSampleDistance) * 2;
        spC0.b = j <= 255 ? j : 255;
    } else {
        spC0.b = 128;
    }


    if (arg1->flags & 0x20000) {
        view = vs_gte_view_of(&arg2->transforms[arg0->transformIndex].view, vs_gte_screen_current());
    } else {
        view = vs_gte_view_of(&vs_view.viewMatrix, vs_gte_screen_current());
    }

    vs_effects_advanceTextureAnimation(&arg3->texture);

    temp_s7 = &vs_effects_package->block1Data[arg3->texture.textureInfo->dataIndex];

    for (i = 0; i < arg3->trailcount; ++i) {

        temp_s1 = &arg3->trails[i];

        temp = temp_s1->splineSamples;
        if (temp_s1->splineSampleCount >= 2) {
            temp_s3 = temp_s1->currentSplineSample;
            for (j = 0; j < temp_s1->splineSampleCount; ++j) {
                projected = vs_gte_project(&view, &temp[temp_s3]);
                sp50[j].vx = projected.sx;
                sp50[j].vy = projected.sy;
                sp78[j] = projected.otz;
                temp_s3 = (temp_s3 + 8) % 9;
            }

            for (j = 0; j < (temp_s1->splineSampleCount - 1); ++j) {
                DVECTOR* p = &sp50[j];
                spA0[j] = vs_core_mathAtan2Angle(p[1].vy - p[0].vy, p[1].vx - p[0].vx);
                spA0[j] -= 0x400;
            }

            temp_s3 = arg1->accelerationMin.vx / 2;
            temp_s0 = (vs_core_mathCosineQ12(spA0[0]) * temp_s3) >> 0xC;
            temp_a1_2 = (vs_core_mathSineQ12(spA0[0]) * temp_s3) >> 0xC;
            spF0 = sp50;
            sp10.x[0] = spF0[0].vx + temp_s0;
            sp10.y[0] = spF0[0].vy + temp_a1_2;
            sp10.x[2] = spF0[0].vx - temp_s0;
            sp10.y[2] = spF0[0].vy - temp_a1_2;

            sp10.u[0] = sp10.u[2] =
                temp_s7->u0 + ((temp_s7->u1 * temp_s1->trailCollapseCounter) / 8);
            spF8 = temp_s7->v0;
            spFC = temp_s7->v0 + temp_s7->v1;
            sp10.v[0] = spF8;
            sp10.v[2] = spFC;
            sp10.rgb[0][0] =
                (spC0.r * arg3->sampledTransparencyCurve[temp_s1->trailCollapseCounter])
                >> 7;
            sp10.rgb[0][1] =
                (spC0.g * arg3->sampledTransparencyCurve[temp_s1->trailCollapseCounter])
                >> 7;
            sp10.rgb[0][2] =
                (spC0.b * arg3->sampledTransparencyCurve[temp_s1->trailCollapseCounter])
                >> 7;

            for (j = 0; j < (temp_s1->splineSampleCount - 2); ++j) {
                var_s0_2 = (spA0[j] + spA0[j + 1]) / 2;

                if (((spA0[j + 1] - spA0[j]) + 0x7FF) >= 0xFFFU) {
                    var_s0_2 += 0x800;
                }

                temp_s0 = (vs_core_mathCosineQ12(var_s0_2) * temp_s3) >> 0xC;
                temp_a1_2 = (vs_core_mathSineQ12(var_s0_2) * temp_s3) >> 0xC;
                temp2 = &spF0[j];
                sp10.x[1] = temp2[1].vx + temp_s0;
                sp10.y[1] = temp2[1].vy + temp_a1_2;
                sp10.x[3] = temp2[1].vx - temp_s0;
                sp10.y[3] = temp2[1].vy - temp_a1_2;

                sp10.u[1] = sp10.u[3] =
                    temp_s7->u0
                    + ((temp_s7->u1 * ((temp_s1->trailCollapseCounter - j) - 1)) / 8);
                sp10.v[1] = spF8;
                sp10.v[3] = spFC;
                sp10.rgb[1][0] =
                    ((spC0.r
                         * arg3->sampledTransparencyCurve[temp_s1->trailCollapseCounter
                                                          - j - 1])
                        >> 7);
                sp10.rgb[1][1] =
                    ((spC0.g
                         * arg3->sampledTransparencyCurve[temp_s1->trailCollapseCounter
                                                          - j - 1])
                        >> 7);
                sp10.rgb[1][2] =
                    ((spC0.b
                         * arg3->sampledTransparencyCurve[temp_s1->trailCollapseCounter
                                                          - j - 1])
                        >> 7);

                temp_s0 = (sp78[j] + sp78[j + 1]) / 2;

                if ((temp_s0 < 0x800) && (vs_main_nearClip < temp_s0)) {
                    temp_a3 = vs_effect_stage(PC_ITEM_POLY, 4, VS_EFFECT_GT4, temp_s0);
                    vs_effect_quad(temp_a3, &sp10, temp_s7->tpage, temp_s7->clut);
                    vs_effect_rgb_of(temp_a3, 0, &sp10, 0);
                    vs_effect_rgb_of(temp_a3, 1, &sp10, 1);
                    vs_effect_rgb_of(temp_a3, 2, &sp10, 0);
                    vs_effect_rgb_of(temp_a3, 3, &sp10, 1);
                    vs_effect_ribbon(temp_a3, &sp10, &view, TRAIL_SAMPLE(temp_s1, j),
                        TRAIL_SAMPLE(temp_s1, j + 1));
                }
                vs_effect_advance(&sp10, 0, 1);
                vs_effect_advance(&sp10, 2, 3);
                vs_effect_rgb_of(&sp10, 0, &sp10, 1);
            }

            temp_s0 = (vs_core_mathCosineQ12(spA0[j]) * temp_s3) >> 0xC;
            temp_a1_2 = (vs_core_mathSineQ12(spA0[j]) * temp_s3) >> 0xC;
            sp10.x[1] = ((u_short*)spF0)[j * 2 + 2] + temp_s0;
            sp10.y[1] = ((u_short*)spF0)[j * 2 + 3] + temp_a1_2;
            sp10.x[3] = ((u_short*)spF0)[j * 2 + 2] - temp_s0;
            sp10.y[3] = ((u_short*)spF0)[j * 2 + 3] - temp_a1_2;
            sp10.u[1] = sp10.u[3] = temp_s7->u0;
            sp10.v[1] = spF8;
            sp10.v[3] = spFC;
            sp10.rgb[1][0] = (spC0.r * arg3->sampledTransparencyCurve[0]) >> 7;
            sp10.rgb[1][1] = (spC0.g * arg3->sampledTransparencyCurve[0]) >> 7;
            sp10.rgb[1][2] = (spC0.b * arg3->sampledTransparencyCurve[0]) >> 7;

            temp_s0 = (sp78[j] + sp78[j + 1]) / 2;

            if ((temp_s0 < 0x800) && (vs_main_nearClip < temp_s0)) {
                temp_a3 = vs_effect_stage(PC_ITEM_POLY, 4, VS_EFFECT_GT4, temp_s0);
                vs_effect_quad(temp_a3, &sp10, temp_s7->tpage, temp_s7->clut);
                vs_effect_rgb_of(temp_a3, 0, &sp10, 0);
                vs_effect_rgb_of(temp_a3, 1, &sp10, 1);
                vs_effect_rgb_of(temp_a3, 2, &sp10, 0);
                vs_effect_rgb_of(temp_a3, 3, &sp10, 1);
                vs_effect_ribbon(temp_a3, &sp10, &view, TRAIL_SAMPLE(temp_s1, j),
                    TRAIL_SAMPLE(temp_s1, j + 1));
            }
        }
    }
    vs_effect_stage_end_world(arg3);
}

/* Shared nine-sample trail lifecycle. */
int VS_TRAIL_DISPATCH_FUNCTION(func_800D4910_t* arg0, u_int arg1, int arg2)
{
    vs_gte_view view;
    func_800FB4C0_t sp18 = { 0 }; /* (variant, the draw order the children take: 0, their own) */
    vs_effects_ParticleDefinition* temp_s3;
    int trail;
    int j;
    vs_trail9State* temp_v0;

    vs_effects_ParticleEmitterScratch* s4 = &pc_effect_scratch;
    vs_trail9State* temp_s0 = arg0->state;
    vs_effects_EffectInstance* temp_s5 = vs_effects_currentInstance;
    int s6 = 1;

    switch (arg1) {
    case 1:
        temp_v0 = vs_main_allocHeapR(sizeof *temp_v0 + 12);
        arg0->state = temp_v0;
        temp_v0->effect = arg2 >> 8;
        temp_v0->lifetime = arg2;
        temp_v0->curveSampleDistance = 0;
        temp_s3 = &vs_effects_package->block5Data->definitions[temp_v0->effect];
        trail = temp_s3->intervalRange[0];

        if (trail > 8) {
            trail = 8;
        }

        temp_v0->trails = vs_main_allocHeapR(trail * sizeof *temp_v0->trails);
        temp_v0->trailcount = trail;
        temp_v0->initialized = 0;

        if (temp_s3->transparencyCurve != 0) {

            // bad var reuse, trail = length of curve
            trail =
                vs_effects_package->curveBlock->curveSizes[temp_s3->transparencyCurve];

            if (trail > 1) {
                --trail;
            }

            for (j = 0; j < 9; ++j) {
                temp_v0->sampledTransparencyCurve[j] = 
                    vs_effects_package->curves[temp_s3->transparencyCurve][(j * trail) / 8];
            }

        } else {
            for (j = 0; j < 9; ++j) {
                temp_v0->sampledTransparencyCurve[j] = 128;
            }
        }

        vs_effects_clearTextureAnimation((int*)&temp_v0->texture);
        vs_effects_restartTextureAnimation(&temp_v0->texture, temp_s3->textureIndex, temp_s3->animationId);

        break;

    case 2:
        temp_s3 = &vs_effects_package->block5Data->definitions[temp_s0->effect];
        s4->flags = temp_s3->flags;

        if (temp_s0->initialized == 0) {
            VS_TRAIL_ORIGIN_FUNCTION(temp_s3, s4, temp_s5, temp_s0);
            VS_TRAIL_TARGET_FUNCTION(temp_s3, s4, temp_s5, temp_s0);
            VS_TRAIL_CONTROL_FUNCTION(temp_s3, s4, temp_s5, temp_s0);
            VS_TRAIL_INIT_FUNCTION(temp_s3, s4, temp_s5, temp_s0);
            temp_s0->initialized = 1;
        }

        VS_TRAIL_UPDATE_FUNCTION(temp_s3, s4, temp_s5, temp_s0);
        VS_TRAIL_RENDER_FUNCTION(temp_s3, s4, temp_s5, temp_s0);

        if (temp_s3->tickEvent != 0) {
            for (trail = 0; trail < temp_s0->trailcount; ++trail) {

                sp18.transparency = 0;

                if (temp_s3->flags & 0x20000) {

                    view = vs_gte_view_of(&temp_s5->transforms[temp_s3->transformIndex].world, VS_GTE_NO_SCREEN);

                    setVector(&s4->vector,
                        temp_s0->trails[trail]
                            .splineSamples[temp_s0->trails[trail].currentSplineSample]
                            .vx,
                        temp_s0->trails[trail]
                            .splineSamples[temp_s0->trails[trail].currentSplineSample]
                            .vy,
                        temp_s0->trails[trail]
                            .splineSamples[temp_s0->trails[trail].currentSplineSample]
                            .vz);

                    vs_gte_transform_to(&s4->aimPoint, &view, &s4->vector);

                    setVector(&sp18.position, s4->aimPoint.vx * ONE, s4->aimPoint.vy * ONE,
                        s4->aimPoint.vz * ONE);
                } else {
                    setVector(&sp18.position,
                        temp_s0->trails[trail]
                                .splineSamples[temp_s0->trails[trail].currentSplineSample]
                                .vx
                            * ONE,
                        temp_s0->trails[trail]
                                .splineSamples[temp_s0->trails[trail].currentSplineSample]
                                .vy
                            * ONE,
                        temp_s0->trails[trail]
                                .splineSamples[temp_s0->trails[trail].currentSplineSample]
                                .vz
                            * ONE);
                }
                vs_effects_emitParticleEvent(temp_s5, temp_s3->tickEvent - 1, 0, 0, &sp18);
            }
        }

        ++temp_s0->curveSampleDistance;

        if (temp_s0->lifetime != 0) {
            --temp_s0->lifetime;
            if (!temp_s0->lifetime) {
                vs_main_freeHeapR(temp_s0->trails);
                s6 = 0;
            }
        }
        break;

    case 3:
        temp_s0->lifetime = 1;
        break;

    case 4:
        vs_main_freeHeapR(temp_s0->trails);
        s6 = 0;
        break;
    }

    return s6;
}

#undef VS_TRAIL_ORIGIN_FUNCTION
#undef VS_TRAIL_TARGET_FUNCTION
#undef VS_TRAIL_CONTROL_FUNCTION
#undef VS_TRAIL_INIT_FUNCTION
#undef VS_TRAIL_UPDATE_FUNCTION
#undef VS_TRAIL_RENDER_FUNCTION
#undef VS_TRAIL_DISPATCH_FUNCTION
#undef VS_TRAIL_CORNER_STATE
#undef TRAIL_SAMPLE
#undef TRAIL_SAMPLE_COUNT
