/* Shared segmented particle ribbon renderer. */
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
    SVECTOR held[9]; /* the ribbon's points without the jitter of the curve's samples, in the space `view` takes to the camera: what blends between game frames */
    int screen[9]; /* ... and where this game frame drew them (the curve's samples, jittered at random): the GTE's screen words */
    pc_ribbon_sample samples[9];
    int slot[8];
    int depths[9];
    CVECTOR color;
    int curveSamples[9];
    int particleIndex;
    SVECTOR* controlPoints;
    int segment;
    pFileBlock1Data* texture;
    int width;

    (void)newlyBorn;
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
        /* The ribbon along the particle's spline: nine samples (its ends and seven between, each moved along the curve at random by up to `width`),
         * each its own random width; the renderer makes the eight quads, at the slots of the means of their samples' depths. */
        pc_ribbon ribbon = { &view, samples, 9, slot, PC_RIBBON_MEAN | PC_RIBBON_WHOLE, VS_EFFECT_GT4, texture->tpage, texture->clut, texture->v0,
            (u_char)(texture->v0 + texture->v1) };
        controlPoints = &arg3->state.controlPoints[particleIndex * 4];
        projected = vs_gte_project(&view, controlPoints);
        held[0] = controlPoints[0];
        screen[0] = projected.sxy;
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
            screen[segment] = projected.sxy;
            vs_battle_splineInterpolate(controlPoints, controlPoints + 1,
                controlPoints + 2, controlPoints + 3, segment * 0x600 - 0x1000, &held[segment]);
            depths[segment] = projected.otz;
        }
        projected = vs_gte_project(&view, controlPoints + 3);
        held[segment] = controlPoints[3];
        screen[segment] = projected.sxy;
        depths[segment] = projected.otz;
        curveSamples[segment] = 0x3000;

        for (segment = 0; segment < 9; ++segment) {
            width = arg1->accelerationMin.vx / 2;
            if (arg1->accelerationMin.vy)
                width += (vs_main_nextRandom15() % arg1->accelerationMin.vy) / 2;
            samples[segment].point = &held[segment].vx;
            samples[segment].sxy = screen[segment];
            samples[segment].width = width;
            samples[segment].rgb = *(int*)&color;
            samples[segment].u = segment == 8 ? texture->u0 + texture->u1 : texture->u0 + ((texture->u1 * curveSamples[segment]) / 0x3000);
        }
        for (segment = 0; segment < 8; ++segment)
            slot[segment] = vs_effect_segment_depth((depths[segment] + depths[segment + 1]) / 2, arg0->vectorRanges[5][0], vs_main_nearClip);
        vs_effect_ribbon(&ribbon);
    }
    vs_effect_stage_end_world(arg3);
}
