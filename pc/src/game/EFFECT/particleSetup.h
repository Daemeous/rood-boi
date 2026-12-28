/* Shared particle origin, target, and control-point generation.
 * The including effect supplies its original function and state symbols. */
#include "pc/src/fixed_angle.h"
#include "pc/src/game_random.h"
#include "common.h"
#include "pc/src/gte_value.h"
#include "pc/src/game/SLUS_010.40/32154.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/6E644.h"
#include "pc/src/game/EFFECT/payloadLayout.h"

#ifndef VS_PARTICLE_SETUP_TYPES
#define VS_PARTICLE_SETUP_TYPES

typedef struct {
    short reserved0;
    short reserved2;
} func_800FA098_arg3_2;

typedef struct {
    u_char lifetime;
    u_char definitionIndex;
    short count;
    SVECTOR* controlPoints;
    int cooldown;
    int age;
} vs_effects_ParticleState;

typedef struct {
    vs_effects_ParticleState state;
    func_800D6CF_t textureAnimation;
} func_800FA098_arg3;

_Static_assert(sizeof(vs_effects_ParticleState) == __builtin_offsetof(func_800FA098_arg3, textureAnimation),
    "textured particle state begins with the untextured state");
_Static_assert(__builtin_offsetof(vs_effects_ParticleState, controlPoints) == 8 &&
                   __builtin_offsetof(vs_effects_ParticleState, age) == 20 && sizeof(vs_effects_ParticleState) == 24 &&
                   sizeof(func_800FA098_arg3) == PC_EFFECT_TEXTURE_AFTER(24) + sizeof(func_800D6CF_t),
    "particle state: a new field (its save-state shape, payloadLayout.h, is to be looked at again)");

#endif

extern int VS_PARTICLE_CORNER_STATE;

void VS_PARTICLE_RENDER_FUNCTION(
    vs_effects_ParticleDefinition*, vs_effects_ParticleEmitterScratch*, vs_effects_EffectInstance*, func_800FA098_arg3*, int);

void VS_PARTICLE_ORIGIN_FUNCTION(vs_effects_ParticleDefinition* arg0, vs_effects_ParticleEmitterScratch* arg1,
    vs_effects_EffectInstance* arg2, func_800FA098_arg3* arg3)
{
    vs_gte_view view;
    int sp10;
    SVECTOR* temp_s1;
    int temp_a1;
    int temp_lo;
    int temp_s0_2;
    int temp_s3;
    int temp_v0;
    int temp_v0_4;
    int var_fp;
    int i;
    u_short var_a0_2;
    u_short var_v1;
    u_short var_v1_2;
    MATRIX* temp_s0;

    vs_battle_lerpVector(
        arg0->positionRange, vs_battle_sampleCurve(arg0->positionCurve, arg3->state.age), &arg1->position);
    temp_s0 = &arg2->transforms[arg0->transformIndex].world;

    switch (arg1->flags & 7) {
    case 0:
        break;
    case 1:
        vs_battle_addVecToSvec(&arg1->position, vs_effects_effectOrigin, &arg1->position);
        break;
    case 2:
        arg1->position.vx += temp_s0->t[0];
        arg1->position.vy += temp_s0->t[1];
        arg1->position.vz += temp_s0->t[2];
        break;
    }

    vs_battle_lerpVector(
        arg0->extentRange, vs_battle_sampleCurve(arg0->extentCurve, arg3->state.age), &arg1->extent);
    view = vs_gte_view_rotation(temp_s0, VS_GTE_NO_SCREEN);

    switch (arg1->flags & 0x38) {
    case 0:
        for (i = 0; i < arg3->state.count; ++i) {

            temp_s1 = arg3->state.controlPoints + (i * 4);

            temp_v0 = vs_main_nextRandom15();
            arg1->sinAngle0 = vs_core_mathSineQ12(temp_v0);
            arg1->cosAngle0 = vs_core_mathCosineQ12(temp_v0);

            temp_v0 = vs_main_nextRandom15();
            arg1->sinAngle1 = vs_core_mathSineQ12(temp_v0);
            arg1->cosAngle1 = vs_core_mathCosineQ12(temp_v0);

            temp_s1->vx =
                (((arg1->extent.vx * arg1->cosAngle0) >> 0xC) * arg1->cosAngle1) >> 0xC;
            temp_s1->vy =
                (((arg1->extent.vy * arg1->cosAngle0) >> 0xC) * arg1->sinAngle1) >> 0xC;
            temp_s1->vz = (arg1->extent.vz * arg1->sinAngle0) >> 0xC;

            if (arg1->flags & 0x40000) {
                vs_gte_rotate_to(&arg1->aimPoint, &view, temp_s1);
                temp_s1->vx = arg1->aimPoint.vx;
                temp_s1->vy = arg1->aimPoint.vy;
                temp_s1->vz = arg1->aimPoint.vz;
            }

            temp_s1->vx += arg1->position.vx;
            temp_s1->vy += arg1->position.vy;
            temp_s1->vz += arg1->position.vz;
        }
        return;

    case 8:
        for (i = 0; i < arg3->state.count; ++i) {

            temp_s1 = arg3->state.controlPoints + i * 4;

            switch (arg1->flags & 0x1800) {
            case 0x0:
            case 0x800:
                switch (vs_main_nextRandom15() % 6) {
                case 0:
                    temp_s1->vx = arg1->extent.vx;
                    goto jump1;

                case 1:
                    temp_s1->vx = -arg1->extent.vx;
                jump1:
                    temp_s1->vy =
                        vs_battle_randUniformInt(arg1->extent.vy, -arg1->extent.vy);
                    temp_s1->vz =
                        vs_battle_randUniformInt(arg1->extent.vz, -arg1->extent.vz);
                    break;

                case 2:
                    temp_s1->vy = arg1->extent.vy;
                    goto jump2;

                case 3:
                    temp_s1->vy = -arg1->extent.vy;
                jump2:
                    temp_s1->vx =
                        vs_battle_randUniformInt(arg1->extent.vx, -arg1->extent.vx);
                    temp_s1->vz =
                        vs_battle_randUniformInt(arg1->extent.vz, -arg1->extent.vz);
                    break;

                case 4:
                    temp_s1->vz = arg1->extent.vz;
                    goto jump3;

                case 5:
                    temp_s1->vz = -arg1->extent.vz;
                jump3:
                    temp_s1->vx =
                        vs_battle_randUniformInt(arg1->extent.vx, -arg1->extent.vx);
                    temp_s1->vy =
                        vs_battle_randUniformInt(arg1->extent.vy, -arg1->extent.vy);
                    break;
                }
                break;

            case 0x1000:
                temp_a1 = VS_PARTICLE_CORNER_STATE + 1;
                VS_PARTICLE_CORNER_STATE = temp_a1 & 7;

                var_a0_2 = arg1->extent.vx;
                if (!(VS_PARTICLE_CORNER_STATE & 1)) {
                    var_a0_2 = -var_a0_2;
                }
                temp_s1->vx = var_a0_2;

                var_v1 = arg1->extent.vy;
                if (!(VS_PARTICLE_CORNER_STATE & 2)) {
                    var_v1 = -var_v1;
                }
                temp_s1->vy = var_v1;

                var_v1_2 = arg1->extent.vz;
                if (!(VS_PARTICLE_CORNER_STATE & 4)) {
                    var_v1_2 = -var_v1_2;
                }
                temp_s1->vz = var_v1_2;

                break;
            }

            if (arg1->flags & 0x40000) {
                vs_gte_rotate_to(&arg1->aimPoint, &view, temp_s1);
                temp_s1->vx = arg1->aimPoint.vx;
                temp_s1->vy = arg1->aimPoint.vy;
                temp_s1->vz = arg1->aimPoint.vz;
            }

            temp_s1->vx = temp_s1->vx + arg1->position.vx;
            temp_s1->vy = temp_s1->vy + arg1->position.vy;
            temp_s1->vz = temp_s1->vz + arg1->position.vz;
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

    temp_lo = 0x1000 / arg1->ringSegments;

    if ((arg1->flags & 0x1800) != 0x1000) {
        VS_PARTICLE_CORNER_STATE %= arg1->ringPositions;
        temp_s0_2 = (VS_PARTICLE_CORNER_STATE * temp_lo) + 0x200;
        sp10 = (vs_core_mathCosineQ12(temp_s0_2) * arg1->extent.vx) >> 0xC;
        var_fp = (vs_core_mathSineQ12(temp_s0_2) * arg1->extent.vz) >> 0xC;
    }

    for (i = 0; i < arg3->state.count; ++i) {
        temp_s1 = arg3->state.controlPoints + (i * 4);
        VS_PARTICLE_CORNER_STATE = (VS_PARTICLE_CORNER_STATE + 1) % arg1->ringPositions;
        temp_s0_2 = (VS_PARTICLE_CORNER_STATE * temp_lo) + 0x200;
        temp_s3 = (vs_core_mathCosineQ12(temp_s0_2) * arg1->extent.vx) >> 0xC;
        temp_s0_2 = (vs_core_mathSineQ12(temp_s0_2) * arg1->extent.vz) >> 0xC;

        if ((arg1->flags & 0x1800) == 0x1000) {
            temp_s1->vx = temp_s3;
            temp_s1->vz = temp_s0_2;
        } else {
            temp_v0_4 = vs_main_nextRandom15() >> 3;
            temp_s1->vx = (((temp_s3 - sp10) * temp_v0_4) >> 0xC) + sp10;
            temp_s1->vz = (((temp_s0_2 - var_fp) * temp_v0_4) >> 0xC) + var_fp;
        }

        temp_s1->vy = 0;

        if (arg1->flags & 0x40000) {
            vs_gte_rotate_to(&arg1->aimPoint, &view, temp_s1);
            temp_s1->vx = arg1->aimPoint.vx;
            temp_s1->vy = arg1->aimPoint.vy;
            temp_s1->vz = arg1->aimPoint.vz;
        }
        temp_s1->vx += arg1->position.vx;
        temp_s1->vy += arg1->position.vy;
        temp_s1->vz += arg1->position.vz;
    }
}

void VS_PARTICLE_TARGET_FUNCTION(vs_effects_ParticleDefinition* arg0, vs_effects_ParticleEmitterScratch* arg1,
    vs_effects_EffectInstance* arg2, func_800FA098_arg3* arg3)
{
    int i;

    vs_battle_lerpSvector(
        arg0->vectorRanges[6], vs_battle_sampleCurve(arg0->attractionOffsetCurve, arg3->state.age), &arg1->attractionOffset);
    vs_battle_lerpSvector(
        arg0->vectorRanges[7], vs_battle_sampleCurve(arg0->attractionJitterCurve, arg3->state.age), &arg1->attractionJitter);

    switch (arg1->flags & 0x1C0) {
    case 0xC0:
        arg1->attractionOffset.vx += arg2->transforms[arg0->attractionTransform].world.t[0];
        arg1->attractionOffset.vy += arg2->transforms[arg0->attractionTransform].world.t[1];
        arg1->attractionOffset.vz += arg2->transforms[arg0->attractionTransform].world.t[2];
        break;
    case 0x80:
        arg1->attractionOffset.vx += vs_effects_actionRequest.position.vx;
        arg1->attractionOffset.vy += vs_effects_actionRequest.position.vy;
        arg1->attractionOffset.vz += vs_effects_actionRequest.position.vz;
        break;
    case 0:
        break;
    }

    for (i = 0; i < arg3->state.count; ++i) {
        SVECTOR* temp_s0 = &arg3->state.controlPoints[i * 4 + 3];
        temp_s0->vx =
            arg1->attractionOffset.vx + vs_battle_randUniformInt(arg1->attractionJitter.vx, -arg1->attractionJitter.vx);
        temp_s0->vy =
            arg1->attractionOffset.vy + vs_battle_randUniformInt(arg1->attractionJitter.vy, -arg1->attractionJitter.vy);
        temp_s0->vz =
            arg1->attractionOffset.vz + vs_battle_randUniformInt(arg1->attractionJitter.vz, -arg1->attractionJitter.vz);
    }
}

void VS_PARTICLE_CONTROL_FUNCTION(vs_effects_ParticleDefinition* arg0, vs_effects_ParticleEmitterScratch* arg1,
    vs_effects_EffectInstance* arg2, func_800FA098_arg3* arg3)
{
    vs_gte_view view;
    SVECTOR sp10;
    SVECTOR sp18;
    int i;
    int temp_s0;
    int var_s0;
    int var_s1;
    int var_s3;
    int var_s4;

    for (i = 0; i < arg3->state.count; ++i) {

        SVECTOR* temp_s5 = &arg3->state.controlPoints[i * 4];

        arg1->aimPoint.vx = temp_s5[3].vx - temp_s5[0].vx;
        arg1->aimPoint.vy = temp_s5[3].vy - temp_s5[0].vy;
        arg1->aimPoint.vz = temp_s5[3].vz - temp_s5[0].vz;

        temp_s0 = vs_gte_rsqrt((arg1->aimPoint.vx * arg1->aimPoint.vx)
                               + (arg1->aimPoint.vy * arg1->aimPoint.vy)
                               + (arg1->aimPoint.vz * arg1->aimPoint.vz));

        vs_battle_lerp2DVector(
            arg0->pairRanges[0], vs_battle_sampleCurve(arg0->massCurve, arg3->state.age), arg1->massRange);
        vs_battle_lerp2DVector(
            arg0->pairRanges[1], vs_battle_sampleCurve(arg0->gravityScaleCurve, arg3->state.age), arg1->gravityScaleRange);
        vs_battle_lerp2DVector(
            arg0->pairRanges[2], vs_battle_sampleCurve(arg0->speedCurve, arg3->state.age), arg1->speedRange);
        vs_battle_lerpVector(
            arg0->vectorRanges[1], vs_battle_sampleCurve(arg0->directionJitterCurve, arg3->state.age), &arg1->directionJitter);
        vs_battle_lerpVector(
            arg0->vectorRanges[0], vs_battle_sampleCurve(arg0->directionCurve, arg3->state.age), &arg1->baseDirection);
        vs_battle_lerpSvector(
            arg0->vectorRanges[2], vs_battle_sampleCurve(arg0->forceCurve, arg3->state.age), &arg1->forceMin);

        if (arg1->forceMin.vx != 0) {
            int var_v0_2 =
                (arg1->speedRange[0] + (vs_main_nextRandom15() % arg1->forceMin.vx)) - (arg1->forceMin.vx / 2);
            if (&arg1->aimPoint) {
                sp10.vz = (temp_s0 * var_v0_2) / 256;
            } else {
                sp10.vz = (temp_s0 * var_v0_2) / 256;
            }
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

        if (arg1->massRange[1] != 0) {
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
            var_s1 += (vs_main_nextRandom15() % (arg1->directionJitter.vy * 2)) - arg1->directionJitter.vy;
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
}
