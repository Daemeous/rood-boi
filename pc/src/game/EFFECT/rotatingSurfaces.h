/* Animated five-row rotating surface with radial, height, and twist acceleration. */
#include "pc/src/fixed_angle.h"
#include "pc/src/game_random.h"
#include "common.h"
#include "pc/src/gte_value.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/game/SLUS_010.40/32154.h"
#include "gpu.h"
#include "pc/src/game/EFFECT/effectItem.h"
#include "pc/src/game/EFFECT/payloadLayout.h"
#ifndef VS_ROTATING_SURFACE_TYPES
#define VS_ROTATING_SURFACE_TYPES
typedef struct {
    u_char lifetime, effect;
    short pad;
    int radius, radiusSpeed, height, heightSpeed, angle, age;
    int factors[5];
    func_800D6CF_t texture;
} vs_rotatingSurfaceState;
_Static_assert(__builtin_offsetof(vs_rotatingSurfaceState, texture) == PC_EFFECT_TEXTURE_AFTER(48) &&
                   sizeof(vs_rotatingSurfaceState) == PC_EFFECT_TEXTURE_AFTER(48) + sizeof(func_800D6CF_t),
    "vs_rotatingSurfaceState: a new field (its save-state shape, payloadLayout.h, is to be looked at again)");
#endif

#ifdef VS_ROTATING_SURFACE_REPEAT
#define VS_ROTATING_SURFACE_U_SEGMENTS 4
#define VS_ROTATING_SURFACE_U_INDEX(column) ((column) & 3)
#else
#define VS_ROTATING_SURFACE_U_SEGMENTS 16
#define VS_ROTATING_SURFACE_U_INDEX(column) (column)
#endif

int VS_ROTATING_SURFACE_FUNCTION(func_800D4910_t* arg0, u_int arg1, int arg2)
{
    vs_gte_view view;
    vs_gte_result projected;
    SVECTOR vertices[5][16];
    int screen[5][16];
    int ringRadius[5];
    int ringHeight[5];
    int ringTwist[5];
    int depths[5][16];
    CVECTOR colors[5];
    int maxFactor;
    u_char u[VS_ROTATING_SURFACE_U_SEGMENTS + 1];
    u_char v[5];
    vs_rotatingSurfaceState* state;
    vs_effects_ParticleEmitterScratch* scratch = &pc_effect_scratch;
    vs_effects_ParticleDefinition* effect;
    vs_effects_EffectInstance* battle;
    int alive;
    int heightPosition;
    int heightValue;
    int heightStep;
    int radiusValue;
    int radiusStep;
    int baseAngle;
    int angleSpeed;
    int angleAccel;
    int row, column, quadrant;
    int sample;
    int depth;
    int curveIndex;
    int initIndex, tempHeight, tempRadius, heightBase;
    int speed, oldAngle, radiusBase;
    int cosAngle, sinAngle;
    MATRIX* actorMatrix;
    pc_item* prim;
    pFileBlock1Data* texture;

    alive = 1;
    state = arg0->state;
    battle = vs_effects_currentInstance;
    switch (arg1) {
    case 1:
        state = VS_HEAP_NEW_R(vs_rotatingSurfaceState);
        arg0->state = state;
        state->effect = arg2 >> 8;
        state->lifetime = arg2;
        state->radiusSpeed = 0;
        state->radius = 0;
        state->heightSpeed = 0;
        state->height = 0;
        state->angle = 0;
        state->age = 0;
        effect = &vs_effects_package->block5Data->definitions[state->effect];
        curveIndex = effect->transparencyCurve;
        if (curveIndex) {
            sample = vs_effects_package->curveBlock->curveSizes[curveIndex];
            if (sample >= 2)
                --sample;
            for (initIndex = 0; initIndex < 5; ++initIndex) {
                state->factors[initIndex] =
                    vs_effects_package
                            ->curves[effect->transparencyCurve][sample * initIndex / 4]
                    * 2;
                if (state->factors[initIndex] == 256)
                    state->factors[initIndex] = 255;
            }
        } else {
            maxFactor = 255;
            for (initIndex = 4; initIndex >= 0; --initIndex)
                state->factors[initIndex] = maxFactor;
        }
        vs_effects_clearTextureAnimation((int*)&state->texture);
        vs_effects_restartTextureAnimation(&state->texture, effect->ringSegments, effect->ringPositions);
        break;
    case 2: {
        effect = &vs_effects_package->block5Data->definitions[state->effect];
        scratch->flags = effect->flags;
        actorMatrix = &battle->transforms[effect->transformIndex].world;
        vs_battle_lerpVector(effect->positionRange,
            vs_battle_sampleCurve(effect->positionCurve, state->age), &scratch->position);
        switch (scratch->flags & 7) {
        case 0:
            break;
        case 1:
            vs_battle_addVecToSvec(&scratch->position, vs_effects_effectOrigin, &scratch->position);
            break;
        case 2:
            scratch->position.vx += actorMatrix->t[0];
            scratch->position.vy += actorMatrix->t[1];
            scratch->position.vz += actorMatrix->t[2];
            break;
        }
        vs_battle_lerpVector(effect->extentRange,
            vs_battle_sampleCurve(effect->extentCurve, state->age), &scratch->extent);
        sample = vs_battle_sampleCurve(effect->forceCurve, state->age);
        vs_battle_lerpSvector(effect->vectorRanges[2], sample, &scratch->forceMin);
        vs_battle_lerpSvector(effect->vectorRanges[3], sample, &scratch->forceMax);
        sample = vs_battle_sampleCurve(effect->accelerationCurve, state->age);
        vs_battle_lerpSvector(effect->vectorRanges[4], sample, &scratch->accelerationMin);
        vs_battle_lerpSvector(effect->vectorRanges[5], sample, &scratch->accelerationMax);
        vs_battle_lerpVector(effect->vectorRanges[1],
            vs_battle_sampleCurve(effect->directionJitterCurve, state->age), &scratch->directionJitter);
        vs_battle_lerp2DVector(effect->pairRanges[2],
            vs_battle_sampleCurve(effect->speedCurve, state->age), scratch->speedRange);
        state->heightSpeed += scratch->accelerationMin.vy;
        tempHeight = state->height += scratch->forceMin.vy + state->heightSpeed;
        heightBase = scratch->extent.vy;
        state->radiusSpeed += scratch->accelerationMin.vx;
        tempRadius = state->radius += scratch->forceMin.vx + state->radiusSpeed;
        radiusBase = scratch->extent.vx;
        heightValue = tempHeight + heightBase;
        radiusValue = tempRadius + radiusBase;
        oldAngle = state->angle;
        if (scratch->speedRange[0] != scratch->speedRange[1]) {
            if (scratch->speedRange[1] < scratch->speedRange[0]) {
                speed = vs_main_nextRandom15() % (scratch->speedRange[0] - scratch->speedRange[1] + 1)
                      + scratch->speedRange[1];
            } else {
                speed = vs_main_nextRandom15() % (scratch->speedRange[1] - scratch->speedRange[0] + 1)
                      + scratch->speedRange[0];
            }
        } else {
            speed = scratch->speedRange[0];
        }
        baseAngle = state->angle = oldAngle + speed;
        angleAccel = 0;
        angleSpeed = 0;
        heightStep = 0;
        radiusStep = 0;
        heightPosition = 0;
        for (row = 0; row < 5; ++row) {
            ringRadius[row] = radiusValue, ringHeight[row] = heightPosition, ringTwist[row] = baseAngle;
            for (column = 0, quadrant = 0; column < 4; ++column, ++quadrant) {
                vertices[row][quadrant].vx =
                    (cosAngle = (radiusValue * vs_core_mathCosineQ12(baseAngle + column * 256)) >> 12);
                vertices[row][column + 12].vz = vertices[row][column + 8].vx =
                    -(vertices[row][column + 4].vz = cosAngle);
                sinAngle = vs_core_mathSineQ12(baseAngle + column * 256);
                sinAngle = (radiusValue * sinAngle) >> 12;
                vertices[row][quadrant].vz = sinAngle;
                vertices[row][column + 12].vx = sinAngle;
                vertices[row][column + 8].vz = -sinAngle;
                vertices[row][column + 4].vx = -sinAngle;
            }
            for (column = 0; column < 16; ++column) {
                vertices[row][column].vx += scratch->position.vx;
                vertices[row][column].vy = scratch->position.vy + heightPosition;
                vertices[row][column].vz += scratch->position.vz;
            }
            heightStep += scratch->accelerationMax.vy;
            heightValue += heightStep + scratch->forceMax.vy;
            heightPosition += heightValue;
            radiusStep += scratch->accelerationMax.vx;
            radiusValue += radiusStep + scratch->forceMax.vx;
            angleAccel += scratch->directionJitter.vz;
            angleSpeed += angleAccel + scratch->directionJitter.vy;
            baseAngle += angleSpeed + scratch->directionJitter.vx;
            if (effect->rCurve)
                colors[row].r = state->factors[row]
                              * vs_battle_sampleCurve(effect->rCurve, state->age) / 128;
            else
                colors[row].r = state->factors[row];
            if (effect->gCurve)
                colors[row].g = state->factors[row]
                              * vs_battle_sampleCurve(effect->gCurve, state->age) / 128;
            else
                colors[row].g = state->factors[row];
            if (effect->bCurve)
                colors[row].b = state->factors[row]
                              * vs_battle_sampleCurve(effect->bCurve, state->age) / 128;
            else
                colors[row].b = state->factors[row];
        }
        if (scratch->flags & 0x20000) {
            view = vs_gte_view_of(&battle->transforms[effect->transformIndex].view, vs_gte_screen_current());
        } else {
            view = vs_gte_view_of(&vs_view.viewMatrix, vs_gte_screen_current());
        }
        for (row = 0; row < 5; ++row) {
            for (column = 0; column < 16; ++column) {
                projected = vs_gte_project(&view, &vertices[row][column]);
                screen[row][column] = projected.sxy;
                depths[row][column] = projected.otz;
            }
        }
        vs_effects_advanceTextureAnimation(&state->texture);
        texture =
            &vs_effects_package->block1Data[state->texture.textureInfo->dataIndex];
        for (sample = 0; sample < VS_ROTATING_SURFACE_U_SEGMENTS + 1; ++sample)
            u[sample] =
                texture->u0 + texture->u1 * sample / VS_ROTATING_SURFACE_U_SEGMENTS;
        for (sample = 0; sample < 5; ++sample)
            v[sample] = texture->v0 + texture->v1 * sample / 4;
        {
            unsigned char ua[16], ub[16], va[4], vb[4];
            int rowRgb[5];
            pc_patch patch;
            for (column = 0; column < 16; ++column)
                ua[column] = u[VS_ROTATING_SURFACE_U_INDEX(column)], ub[column] = u[VS_ROTATING_SURFACE_U_INDEX(column) + 1];
            for (row = 0; row < 4; ++row)
                va[row] = v[row], vb[row] = v[row + 1];
            for (row = 0; row < 5; ++row)
                rowRgb[row] = *(int*)&colors[row];
            patch = (pc_patch) { 5, 16, 16, &screen[0][0], &depths[0][0], 1, 0, 0, rowRgb, ua, ub, va, vb,
                texture->tpage, texture->clut, 0, 0, vs_main_nearClip };
            vs_effect_patch_twisted(&patch, &vertices[0][0], &view, state, &scratch->position, ringRadius, ringHeight, ringTwist);
        }
        ++state->age;
        if (state->lifetime) {
            --state->lifetime;
            if (!state->lifetime)
                alive = 0;
        }
        break;
    }
    case 3:
        state->lifetime = 1;
        break;
    case 4:
        alive = 0;
        break;
    }
    return alive;
}
PC_EFFECT_PAYLOAD_TEXTURED(VS_ROTATING_SURFACE_FUNCTION, vs_rotatingSurfaceState);
#undef VS_ROTATING_SURFACE_FUNCTION
#undef VS_ROTATING_SURFACE_VERTICES

#undef VS_ROTATING_SURFACE_U_SEGMENTS
#undef VS_ROTATING_SURFACE_U_INDEX
#undef VS_ROTATING_SURFACE_REPEAT
