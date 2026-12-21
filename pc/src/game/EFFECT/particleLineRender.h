/* Shared untextured spline-particle line renderer. */
#include "pc/src/game_random.h"
#include "pc/src/gte_value.h"
#include "gpu.h"
#include "pc/src/game/EFFECT/effectItem.h"

void VS_PARTICLE_RENDER_FUNCTION(vs_effects_ParticleDefinition* arg0, vs_effects_ParticleEmitterScratch* arg1,
    vs_effects_EffectInstance* arg2, func_800FA098_arg3* arg3, int newlyBorn)
{
    vs_gte_view view;
    vs_gte_result projected;
    SVECTOR held[9]; /* the line's points without the jitter of the curve's samples, in the space `view` takes to the camera: what blends between game frames */
    int screen[9]; /* ... and where this game frame drew them (the GTE's screen words) */
    pc_ribbon_sample samples[9];
    int slot[8];
    int depths[9];
    CVECTOR color;
    int blendMode = (((u_int*)arg0)[1] >> 26) & 3;
    int particleIndex;
    int segment;
    int width;
    SVECTOR* controlPoints;
    (void)newlyBorn;
    width = vs_core_mathInterpolateShortPairQ7(arg0->innerExtentRange, vs_battle_sampleCurve(arg0->innerExtentCurve, arg3->state.age));
    if (!width)
        width = 1;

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

    for (particleIndex = 0; particleIndex < arg3->state.count; ++particleIndex) {
        /* The spline as eight lines (its ends and seven samples between, each moved along the curve at random by up to `width`): a line is a ribbon of
         * half a pixel each side, untextured, each segment its own direction; the renderer makes them, at the slots of the means of their ends' depths. */
        pc_ribbon line = { &view, samples, 9, slot, 0, VS_EFFECT_LINE, blendMode << 5, 0, 0, 0 };
        controlPoints = &arg3->state.controlPoints[particleIndex * 4];
        projected = vs_gte_project(&view, controlPoints);
        held[0] = controlPoints[0];
        screen[0] = projected.sxy;
        depths[0] = projected.otz;
        for (segment = 1; segment < 8; ++segment) {
            vs_battle_splineInterpolate(controlPoints, controlPoints + 1,
                controlPoints + 2, controlPoints + 3,
                (segment * 0x600) - 0x1000 + vs_main_nextRandom15() % width - width / 2, &arg1->vector);
            projected = vs_gte_project(&view, &arg1->vector);
            screen[segment] = projected.sxy;
            depths[segment] = projected.otz;
            vs_battle_splineInterpolate(controlPoints, controlPoints + 1,
                controlPoints + 2, controlPoints + 3, (segment * 0x600) - 0x1000, &held[segment]);
        }
        projected = vs_gte_project(&view, controlPoints + 3);
        depths[segment] = projected.otz;
        held[segment] = controlPoints[3];
        screen[segment] = projected.sxy;
        for (segment = 0; segment < 9; ++segment) {
            samples[segment].point = &held[segment].vx;
            samples[segment].sxy = screen[segment];
            samples[segment].width = 0.5f;
            samples[segment].rgb = *(int*)&color;
            samples[segment].u = 0;
        }
        for (segment = 0; segment < 8; ++segment)
            slot[segment] = vs_effect_segment_depth((depths[segment] + depths[segment + 1]) / 2, arg0->vectorRanges[5][0], vs_main_nearClip);
        vs_effect_ribbon(&line);
    }
    vs_effect_stage_end_world(arg3);
}
