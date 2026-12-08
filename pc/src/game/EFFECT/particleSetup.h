/* Shared particle origin, target, and control-point generation.
 * The including effect supplies its original function and state symbols. */
#include "pc/src/fixed_angle.h"
#include "pc/src/game_random.h"
#include "common.h"
#include "pc/src/gte_value.h"
#include "pc/src/game/SLUS_010.40/32154.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/6E644.h"

#ifndef VS_PARTICLE_SETUP_TYPES
#define VS_PARTICLE_SETUP_TYPES

typedef struct {
    short unk0;
    short unk2;
} func_800FA098_arg3_2;

typedef struct {
    u_char lifetime;
    u_char definitionIndex;
    short count;
    SVECTOR* controlPoints;
    int cooldown;
    int age;
    func_800D6CF_t textureAnimation;
} func_800FA098_arg3;

#endif

extern int VS_PARTICLE_CORNER_STATE;

void VS_PARTICLE_RENDER_FUNCTION(
    vs_effects_ParticleDefinition*, vs_effects_ParticleEmitterScratch*, vs_effects_EffectInstance*, func_800FA098_arg3*);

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
        arg0->unk18, vs_battle_sampleCurve(arg0->unk8, arg3->age), &arg1->unk98);
    temp_s0 = &arg2->unk1C[arg0->unkC8].unk38;

    switch (arg1->flags & 7) {
    case 0:
        break;
    case 1:
        vs_battle_addVecToSvec(&arg1->unk98, vs_effects_effectOrigin, &arg1->unk98);
        break;
    case 2:
        arg1->unk98.vx += temp_s0->t[0];
        arg1->unk98.vy += temp_s0->t[1];
        arg1->unk98.vz += temp_s0->t[2];
        break;
    }

    vs_battle_lerpVector(
        arg0->unk24, vs_battle_sampleCurve(arg0->unk9, arg3->age), &arg1->unkA8);
    view = vs_gte_view_rotation(temp_s0, VS_GTE_NO_SCREEN);

    switch (arg1->flags & 0x38) {
    case 0:
        for (i = 0; i < arg3->count; ++i) {

            temp_s1 = arg3->controlPoints + (i * 4);

            temp_v0 = vs_main_nextRandom15();
            arg1->unk170 = vs_core_mathSineQ12(temp_v0);
            arg1->unk178 = vs_core_mathCosineQ12(temp_v0);

            temp_v0 = vs_main_nextRandom15();
            arg1->unk174 = vs_core_mathSineQ12(temp_v0);
            arg1->cosAngle1 = vs_core_mathCosineQ12(temp_v0);

            temp_s1->vx =
                (((arg1->unkA8.vx * arg1->unk178) >> 0xC) * arg1->cosAngle1) >> 0xC;
            temp_s1->vy =
                (((arg1->unkA8.vy * arg1->unk178) >> 0xC) * arg1->unk174) >> 0xC;
            temp_s1->vz = (arg1->unkA8.vz * arg1->unk170) >> 0xC;

            if (arg1->flags & 0x40000) {
                vs_gte_rotate_to(&arg1->unk34, &view, temp_s1);
                temp_s1->vx = arg1->unk34.vx;
                temp_s1->vy = arg1->unk34.vy;
                temp_s1->vz = arg1->unk34.vz;
            }

            temp_s1->vx += arg1->unk98.vx;
            temp_s1->vy += arg1->unk98.vy;
            temp_s1->vz += arg1->unk98.vz;
        }
        return;

    case 8:
        for (i = 0; i < arg3->count; ++i) {

            temp_s1 = arg3->controlPoints + i * 4;

            switch (arg1->flags & 0x1800) {
            case 0x0:
            case 0x800:
                switch (vs_main_nextRandom15() % 6) {
                case 0:
                    temp_s1->vx = arg1->unkA8.vx;
                    goto jump1;

                case 1:
                    temp_s1->vx = -arg1->unkA8.vx;
                jump1:
                    temp_s1->vy =
                        vs_battle_randUniformInt(arg1->unkA8.vy, -arg1->unkA8.vy);
                    temp_s1->vz =
                        vs_battle_randUniformInt(arg1->unkA8.vz, -arg1->unkA8.vz);
                    break;

                case 2:
                    temp_s1->vy = arg1->unkA8.vy;
                    goto jump2;

                case 3:
                    temp_s1->vy = -arg1->unkA8.vy;
                jump2:
                    temp_s1->vx =
                        vs_battle_randUniformInt(arg1->unkA8.vx, -arg1->unkA8.vx);
                    temp_s1->vz =
                        vs_battle_randUniformInt(arg1->unkA8.vz, -arg1->unkA8.vz);
                    break;

                case 4:
                    temp_s1->vz = arg1->unkA8.vz;
                    goto jump3;

                case 5:
                    temp_s1->vz = -arg1->unkA8.vz;
                jump3:
                    temp_s1->vx =
                        vs_battle_randUniformInt(arg1->unkA8.vx, -arg1->unkA8.vx);
                    temp_s1->vy =
                        vs_battle_randUniformInt(arg1->unkA8.vy, -arg1->unkA8.vy);
                    break;
                }
                break;

            case 0x1000:
                temp_a1 = VS_PARTICLE_CORNER_STATE + 1;
                VS_PARTICLE_CORNER_STATE = temp_a1 & 7;

                var_a0_2 = arg1->unkA8.vx;
                if (!(VS_PARTICLE_CORNER_STATE & 1)) {
                    var_a0_2 = -var_a0_2;
                }
                temp_s1->vx = var_a0_2;

                var_v1 = arg1->unkA8.vy;
                if (!(VS_PARTICLE_CORNER_STATE & 2)) {
                    var_v1 = -var_v1;
                }
                temp_s1->vy = var_v1;

                var_v1_2 = arg1->unkA8.vz;
                if (!(VS_PARTICLE_CORNER_STATE & 4)) {
                    var_v1_2 = -var_v1_2;
                }
                temp_s1->vz = var_v1_2;

                break;
            }

            if (arg1->flags & 0x40000) {
                vs_gte_rotate_to(&arg1->unk34, &view, temp_s1);
                temp_s1->vx = arg1->unk34.vx;
                temp_s1->vy = arg1->unk34.vy;
                temp_s1->vz = arg1->unk34.vz;
            }

            temp_s1->vx = temp_s1->vx + arg1->unk98.vx;
            temp_s1->vy = temp_s1->vy + arg1->unk98.vy;
            temp_s1->vz = temp_s1->vz + arg1->unk98.vz;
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
        arg1->ringSegments = arg0->unkCA;

        if (arg1->ringSegments == 0) {
            arg1->ringSegments = 1;
        }

        arg1->ringPositions = arg0->unkCB;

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
        sp10 = (vs_core_mathCosineQ12(temp_s0_2) * arg1->unkA8.vx) >> 0xC;
        var_fp = (vs_core_mathSineQ12(temp_s0_2) * arg1->unkA8.vz) >> 0xC;
    }

    for (i = 0; i < arg3->count; ++i) {
        temp_s1 = arg3->controlPoints + (i * 4);
        VS_PARTICLE_CORNER_STATE = (VS_PARTICLE_CORNER_STATE + 1) % arg1->ringPositions;
        temp_s0_2 = (VS_PARTICLE_CORNER_STATE * temp_lo) + 0x200;
        temp_s3 = (vs_core_mathCosineQ12(temp_s0_2) * arg1->unkA8.vx) >> 0xC;
        temp_s0_2 = (vs_core_mathSineQ12(temp_s0_2) * arg1->unkA8.vz) >> 0xC;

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
            vs_gte_rotate_to(&arg1->unk34, &view, temp_s1);
            temp_s1->vx = arg1->unk34.vx;
            temp_s1->vy = arg1->unk34.vy;
            temp_s1->vz = arg1->unk34.vz;
        }
        temp_s1->vx += arg1->unk98.vx;
        temp_s1->vy += arg1->unk98.vy;
        temp_s1->vz += arg1->unk98.vz;
    }
}

void VS_PARTICLE_TARGET_FUNCTION(vs_effects_ParticleDefinition* arg0, vs_effects_ParticleEmitterScratch* arg1,
    vs_effects_EffectInstance* arg2, func_800FA098_arg3* arg3)
{
    int i;

    vs_battle_lerpSvector(
        arg0->unk34[6], vs_battle_sampleCurve(arg0->unkF, arg3->age), &arg1->attractionOffset);
    vs_battle_lerpSvector(
        arg0->unk34[7], vs_battle_sampleCurve(arg0->unk10, arg3->age), &arg1->attractionJitter);

    switch (arg1->flags & 0x1C0) {
    case 0xC0:
        arg1->attractionOffset.vx += arg2->unk1C[arg0->unkC9].unk38.t[0];
        arg1->attractionOffset.vy += arg2->unk1C[arg0->unkC9].unk38.t[1];
        arg1->attractionOffset.vz += arg2->unk1C[arg0->unkC9].unk38.t[2];
        break;
    case 0x80:
        arg1->attractionOffset.vx += vs_effects_actionRequest.unkE0.vx;
        arg1->attractionOffset.vy += vs_effects_actionRequest.unkE0.vy;
        arg1->attractionOffset.vz += vs_effects_actionRequest.unkE0.vz;
        break;
    case 0:
        break;
    }

    for (i = 0; i < arg3->count; ++i) {
        SVECTOR* temp_s0 = &arg3->controlPoints[i * 4 + 3];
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

    for (i = 0; i < arg3->count; ++i) {

        SVECTOR* temp_s5 = &arg3->controlPoints[i * 4];

        arg1->unk34.vx = temp_s5[3].vx - temp_s5[0].vx;
        arg1->unk34.vy = temp_s5[3].vy - temp_s5[0].vy;
        arg1->unk34.vz = temp_s5[3].vz - temp_s5[0].vz;

        temp_s0 = vs_gte_rsqrt((arg1->unk34.vx * arg1->unk34.vx)
                               + (arg1->unk34.vy * arg1->unk34.vy)
                               + (arg1->unk34.vz * arg1->unk34.vz));

        vs_battle_lerp2DVector(
            arg0->pairRanges[0], vs_battle_sampleCurve(arg0->unk12, arg3->age), arg1->unk124);
        vs_battle_lerp2DVector(
            arg0->pairRanges[1], vs_battle_sampleCurve(arg0->unk13, arg3->age), arg1->unk12C);
        vs_battle_lerp2DVector(
            arg0->pairRanges[2], vs_battle_sampleCurve(arg0->unkC, arg3->age), arg1->speedRange);
        vs_battle_lerpVector(
            arg0->unk34[1], vs_battle_sampleCurve(arg0->unkB, arg3->age), &arg1->unkC8);
        vs_battle_lerpVector(
            arg0->unk34[0], vs_battle_sampleCurve(arg0->unkA, arg3->age), &arg1->unkE8);
        vs_battle_lerpSvector(
            arg0->unk34[2], vs_battle_sampleCurve(arg0->unkD, arg3->age), &arg1->forceMin);

        if (arg1->forceMin.vx != 0) {
            int var_v0_2 =
                (arg1->speedRange[0] + (vs_main_nextRandom15() % arg1->forceMin.vx)) - (arg1->forceMin.vx / 2);
            if (&arg1->unk34) {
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

        var_s3 = arg1->unk124[0];

        if (arg1->unk124[1] != 0) {
            var_s3 += vs_main_nextRandom15() % arg1->unk124[1];
        }

        var_s4 = arg1->unk12C[0];

        if (arg1->unk12C[1] != 0) {
            var_s4 += vs_main_nextRandom15() % arg1->unk12C[1];
        }

        var_s0 = arg1->unkE8.vx;

        if (arg1->unkC8.vx != 0) {
            var_s0 += (vs_main_nextRandom15() % (arg1->unkC8.vx * 2)) - arg1->unkC8.vx;
        }

        var_s1 = arg1->unkE8.vy;

        if (arg1->unkC8.vy != 0) {
            var_s1 += (vs_main_nextRandom15() % (arg1->unkC8.vy * 2)) - arg1->unkC8.vy;
        }

        sp10.vx = (vs_core_mathCosineQ12(var_s0) * var_s3) >> 0xC;
        sp10.vy = (vs_core_mathSineQ12(var_s0) * var_s3) >> 0xC;
        sp18.vx = (vs_core_mathCosineQ12(var_s1) * var_s4) >> 0xC;
        sp18.vy = (vs_core_mathSineQ12(var_s1) * var_s4) >> 0xC;

        vs_battle_svecToVec(temp_s5, &arg1->unk34);
        vs_battle_svecToVec(temp_s5 + 3, &arg1->unk44);
        vs_battle_lookAt(&arg1->unk34, &arg1->unk44, &arg1->unk64);
        view = vs_gte_view_at(&arg1->unk64, &arg1->unk34, VS_GTE_NO_SCREEN);
        vs_gte_transform_to(&arg1->unk34, &view, &sp10);
        vs_battle_vecToSvec(&arg1->unk34, temp_s5 + 1);
        vs_gte_transform_to(&arg1->unk44, &view, &sp18);
        vs_battle_vecToSvec(&arg1->unk44, temp_s5 + 2);
    }
}
