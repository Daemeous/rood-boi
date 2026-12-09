/* Shared segmented particle ribbon renderer. */
#include "pc/src/fixed_angle.h"
#include "pc/src/game_random.h"
#include "pc/src/gte_value.h"
#include "gpu.h"
#include "pc/src/game/EFFECT/effectItem.h"

#ifndef VS_PARTICLE_PRIM_TYPE
#define VS_PARTICLE_PRIM_TYPE

#endif

void VS_PARTICLE_RENDER_FUNCTION(vs_effects_ParticleDefinition* arg0, vs_effects_ParticleEmitterScratch* arg1,
    vs_effects_EffectInstance* arg2, func_800FA098_arg3* arg3, int newlyBorn)
{
    vs_gte_view view;
    vs_gte_result projected;
    pc_item quad;
    DVECTOR screenPoints[10];
    SVECTOR held[10]; /* the ribbon's points without the jitter of the curve's samples, in the space `view` takes to the camera: what the ribbon's pixels are measured from */
    int depths[10];
    int angles[8];
    CVECTOR color;
    int curveSamples[10];
    DVECTOR* screenStart;
    int particleIndex;
    int topV;
    int bottomV;
    SVECTOR* controlPoints;
    int offsetY;
    int offsetX;
    int angleOrDepth;
    int segment;
    pc_item* prim;
    pFileBlock1Data* texture;
    DVECTOR* point;
    int width;

    width = vs_core_mathInterpolateShortPairQ7(arg0->innerExtentRange, vs_battle_sampleCurve(arg0->innerExtentCurve, arg3->state.age));
    if (!width)
        width = 1;

    vs_battle_lerpSvector(
        arg0->vectorRanges[4], vs_battle_sampleCurve(arg0->accelerationCurve, arg3->state.age), &arg1->accelerationMin);

    if (arg0->rCurve != 0) {
        segment = vs_battle_sampleCurve(arg0->rCurve, arg3->state.age) * 2;
        color.r = segment <= 255 ? segment : 255;
    } else {
        color.r = 128;
    }

    if (arg0->gCurve != 0) {
        segment = vs_battle_sampleCurve(arg0->gCurve, arg3->state.age) * 2;
        color.g = segment <= 255 ? segment : 255;
    } else {
        color.g = 128;
    }

    if (arg0->bCurve != 0) {
        segment = vs_battle_sampleCurve(arg0->bCurve, arg3->state.age) * 2;
        color.b = segment <= 255 ? segment : 255;
    } else {
        color.b = 128;
    }


    if (arg1->flags & 0x20000) {
        view = vs_gte_view_of(&arg2->transforms[arg0->transformIndex].view, vs_gte_screen_current());
    } else {
        view = vs_gte_view_of(&vs_view.viewMatrix, vs_gte_screen_current());
    }

    vs_effects_advanceTextureAnimation(&arg3->textureAnimation);

    texture = &vs_effects_package->block1Data[arg3->textureAnimation.textureInfo->dataIndex];

    for (particleIndex = 0; particleIndex < arg3->state.count; ++particleIndex) {

        controlPoints = &arg3->state.controlPoints[particleIndex * 4];
        projected = vs_gte_project(&view, controlPoints);
        held[0] = controlPoints[0];
        screenPoints[0].vx = projected.sx;
        screenPoints[0].vy = projected.sy;
        depths[0] = projected.otz;
        curveSamples[0] = 0;
        for (segment = 1; segment < 8; ++segment) {
            /* `width` is also each ribbon's width below, so from the second
             * particle on it holds the previous one's, which can be 0
             * (Thunderwave, PLG140). The PS1's div does not trap on 0: the
             * remainder is the dividend. */
            int jitter = vs_main_nextRandom15();
            if (width != 0)
                jitter %= width;
            curveSamples[segment] = segment * 0x600 + jitter - width / 2;
            vs_battle_splineInterpolate(controlPoints, controlPoints + 1,
                controlPoints + 2, controlPoints + 3, curveSamples[segment] - 0x1000,
                &arg1->vector);
            projected = vs_gte_project(&view, &arg1->vector);
            vs_battle_splineInterpolate(controlPoints, controlPoints + 1,
                controlPoints + 2, controlPoints + 3, segment * 0x600 - 0x1000, &held[segment]);
            screenPoints[segment].vx = projected.sx;
            screenPoints[segment].vy = projected.sy;
            depths[segment] = projected.otz;
        }
        projected = vs_gte_project(&view, controlPoints + 3);
        held[segment] = controlPoints[3];
        screenPoints[segment].vx = projected.sx;
        screenPoints[segment].vy = projected.sy;
        depths[segment] = projected.otz;
        curveSamples[segment] = 0x3000;

        for (segment = 0; segment < 8; ++segment) {
            DVECTOR* p = &screenPoints[segment];
            angles[segment] = vs_core_mathAtan2Angle(p[1].vy - p[0].vy, p[1].vx - p[0].vx);
            angles[segment] -= 0x400;
        }

        width = arg1->accelerationMin.vx / 2;
        screenStart = screenPoints;
        if (arg1->accelerationMin.vy)
            width += (vs_main_nextRandom15() % arg1->accelerationMin.vy) / 2;
        offsetX = (vs_core_mathCosineQ12(angles[0]) * width) >> 0xC;
        offsetY = (vs_core_mathSineQ12(angles[0]) * width) >> 0xC;
        quad.x[0] = screenStart[0].vx + offsetX;
        quad.y[0] = screenStart[0].vy + offsetY;
        quad.x[2] = screenStart[0].vx - offsetX;
        quad.y[2] = screenStart[0].vy - offsetY;

        quad.u[0] = quad.u[2] = texture->u0;
        topV = texture->v0;
        bottomV = topV + texture->v1;
        quad.v[0] = topV;
        quad.v[2] = bottomV;
        for (segment = 0; segment < 7; ++segment) {
            width = arg1->accelerationMin.vx / 2;
            if (arg1->accelerationMin.vy)
                width += (vs_main_nextRandom15() % arg1->accelerationMin.vy) / 2;
            angleOrDepth = (angles[segment] + angles[segment + 1]) / 2;
            offsetX = (vs_core_mathCosineQ12(angleOrDepth) * width) >> 0xC;
            offsetY = (vs_core_mathSineQ12(angleOrDepth) * width) >> 0xC;
            point = &screenStart[segment];
            quad.x[1] = point[1].vx + offsetX;
            quad.y[1] = point[1].vy + offsetY;
            quad.x[3] = point[1].vx - offsetX;
            quad.y[3] = point[1].vy - offsetY;

            quad.u[1] = quad.u[3] =
                texture->u0 + ((texture->u1 * curveSamples[segment + 1]) / 0x3000);
            quad.v[1] = topV;
            quad.v[3] = bottomV;
            angleOrDepth = (depths[segment] + depths[segment + 1]) / 2;

            if ((angleOrDepth < 0x800) && (vs_main_nearClip < angleOrDepth)) {
                switch (arg0->vectorRanges[5][0]) {
                case 0:
                    break;
                case 1:
                    angleOrDepth = 0x7FE;
                    break;
                case 2:
                    angleOrDepth = -15;
                    break;
                case 3:
                    angleOrDepth = -13;
                    break;
                case 4:
                    angleOrDepth = -11;
                    break;
                case 5:
                    if (vs_main_nearClip < angleOrDepth - 16)
                        angleOrDepth -= 16;
                    break;
                }
                prim = vs_effect_stage(PC_ITEM_POLY, 4, VS_EFFECT_GT4, angleOrDepth);
                pc_prim_stage_identity(prim, controlPoints, (unsigned)segment, newlyBorn);
                vs_effect_quad(prim, &quad, texture->tpage, texture->clut);
                vs_effect_rgb(prim, 0, *(int*)&color);
                vs_effect_rgb(prim, 1, *(int*)&color);
                vs_effect_rgb(prim, 2, *(int*)&color);
                vs_effect_rgb(prim, 3, *(int*)&color);
                vs_effect_ribbon(prim, &quad, &view, &held[segment], &held[segment + 1]);
            }
            vs_effect_advance(&quad, 0, 1);
            vs_effect_advance(&quad, 2, 3);
        }

        width = arg1->accelerationMin.vx / 2;
        if (arg1->accelerationMin.vy)
            width += (vs_main_nextRandom15() % arg1->accelerationMin.vy) / 2;
        offsetX = (vs_core_mathCosineQ12(angles[segment]) * width) >> 0xC;
        offsetY = (vs_core_mathSineQ12(angles[segment]) * width) >> 0xC;
        quad.x[1] = ((u_short*)screenStart)[segment * 2 + 2] + offsetX;
        quad.y[1] = ((u_short*)screenStart)[segment * 2 + 3] + offsetY;
        quad.x[3] = ((u_short*)screenStart)[segment * 2 + 2] - offsetX;
        quad.y[3] = ((u_short*)screenStart)[segment * 2 + 3] - offsetY;
        quad.u[1] = quad.u[3] = texture->u0 + texture->u1;
        quad.v[1] = topV;
        quad.v[3] = bottomV;
        angleOrDepth = (depths[segment] + depths[segment + 1]) / 2;

        if ((angleOrDepth < 0x800) && (vs_main_nearClip < angleOrDepth)) {
            switch (arg0->vectorRanges[5][0]) {
            case 0:
                break;
            case 1:
                angleOrDepth = 0x7FE;
                break;
            case 2:
                angleOrDepth = -15;
                break;
            case 3:
                angleOrDepth = -13;
                break;
            case 4:
                angleOrDepth = -11;
                break;
            case 5:
                if (vs_main_nearClip < angleOrDepth - 16)
                    angleOrDepth -= 16;
                break;
            }
            prim = vs_effect_stage(PC_ITEM_POLY, 4, VS_EFFECT_GT4, angleOrDepth);
            pc_prim_stage_identity(prim, controlPoints, (unsigned)segment, newlyBorn);
            vs_effect_quad(prim, &quad, texture->tpage, texture->clut);
            vs_effect_rgb(prim, 0, *(int*)&color);
            vs_effect_rgb(prim, 1, *(int*)&color);
            vs_effect_rgb(prim, 2, *(int*)&color);
            vs_effect_rgb(prim, 3, *(int*)&color);
            vs_effect_ribbon(prim, &quad, &view, &held[segment], &held[segment + 1]);
        }
    }
    vs_effect_stage_end_world(arg3);
}
