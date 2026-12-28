/* Shared three-row textured ring effect. The overlay supplies its entry point and color
 * table. */
#include "pc/src/fixed_angle.h"
#include "pc/src/game_random.h"
#include "common.h"
#include "pc/src/gte_value.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/game/SLUS_010.40/32154.h"
#include "gpu.h"
#include "pc/src/game/EFFECT/effectItem.h"
#include "pc/src/game/EFFECT/payloadLayout.h"
#ifndef VS_RING_TYPES
#define VS_RING_TYPES
typedef struct {
    u_char lifetime, effect;
    short pad;
    int radius, radiusSpeed, height, heightSpeed, angle, age;
    func_800D6CF_t texture;
} vs_ringState;
_Static_assert(__builtin_offsetof(vs_ringState, texture) == PC_EFFECT_TEXTURE_AFTER(28) &&
                   sizeof(vs_ringState) == PC_EFFECT_TEXTURE_AFTER(28) + sizeof(func_800D6CF_t),
    "vs_ringState: a new field (its save-state shape, payloadLayout.h, is to be looked at again)");
#endif
extern u_char VS_RING_COLORS[][4];

int VS_RING_FUNCTION(func_800D4910_t* arg0, u_int arg1, int arg2)
{
    vs_gte_view view;
    vs_gte_result projected;
    int radius[3];
    int height[3];
    SVECTOR vertices[3][9];
    int screen[3][9];
    int depths[3][9];
    int columnAngles[9]; /* each column's angle (Q12), kept as the ring's state */
    int factors[3];
    CVECTOR colors[3];
    u_char u[9];
    u_char v[3];
    func_800FB4C0_t child = { 0 }; /* (variant, the draw order the children take: 0, their own) */
    vs_effects_EffectInstance* battle;
    int alive;
    MATRIX* actorMatrix;
    int fraction;
    int radiusValue;
    int baseAngle;
    u_char* factorBytes;
    int baseAngleCopy;
    int angle;
    int angleA, angleB;
    int cosAngle;
    int sinAngle;
    int speed;
    int maxSpeed;
    int row;
    int column;
    int depth;
    int drawRow;
    int drawColumn;
    int* factor;
    u_char* colorStart;
    u_char* color;
    pc_item* prim;
    pFileBlock1Data* texture;
    vs_effects_ParticleDefinition* effect;
    vs_ringState* state;
    vs_effects_ParticleEmitterScratch* scratch = &pc_effect_scratch;

    alive = 1;
    state = arg0->state;
    battle = vs_effects_currentInstance;
    switch (arg1) {
    case 1:
        state = vs_main_allocHeapR(sizeof *state);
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
        vs_effects_clearTextureAnimation((int*)&state->texture);
        vs_effects_restartTextureAnimation(&state->texture, effect->textureIndex, effect->animationId);
        break;
    case 2: {
        effect = &vs_effects_package->block5Data->definitions[state->effect];
        scratch->flags = effect->flags;
        actorMatrix = &battle->transforms[effect->transformIndex].world;
        effect = &vs_effects_package->block5Data->definitions[state->effect];
        fraction = vs_core_mathInterpolateShortPairQ7(
            effect->innerExtentRange, vs_battle_sampleCurve(effect->innerExtentCurve, state->age));
        column = ((u_char*)effect)[7];
        factorBytes = (u_char*)VS_RING_COLORS + (column & 0x1C);
        factors[0] = factorBytes[0];
        factors[1] = factorBytes[1];
        factors[2] = factorBytes[2];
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
        column = vs_battle_sampleCurve(effect->forceCurve, state->age);
        vs_battle_lerpSvector(effect->vectorRanges[2], column, &scratch->forceMin);
        vs_battle_lerpSvector(effect->vectorRanges[3], column, &scratch->forceMax);
        column = vs_battle_sampleCurve(effect->accelerationCurve, state->age);
        vs_battle_lerpSvector(effect->vectorRanges[4], column, &scratch->accelerationMin);
        vs_battle_lerpSvector(effect->vectorRanges[5], column, &scratch->accelerationMax);
        vs_battle_lerpVector(effect->vectorRanges[0],
            vs_battle_sampleCurve(effect->directionCurve, state->age), &scratch->baseDirection);
        vs_battle_lerp2DVector(effect->pairRanges[2],
            vs_battle_sampleCurve(effect->speedCurve, state->age), scratch->speedRange);
        state->radiusSpeed += scratch->accelerationMin.vx;
        radiusValue = state->radius += scratch->forceMin.vx + state->radiusSpeed;
        height[0] = 0;
        radius[0] = radiusValue + scratch->extent.vx;
        state->heightSpeed += scratch->accelerationMin.vy;
        state->height += scratch->forceMin.vy + state->heightSpeed;
        radius[2] = state->height + scratch->extent.vy;
        column = vs_core_mathSineQ12(scratch->baseDirection.vx);
        height[2] = (radius[2] * column) >> 12;
        radius[1] = (radius[2] * fraction) >> 12;
        height[1] = (radius[1] * column) >> 12;
        row = vs_core_mathCosineQ12(scratch->baseDirection.vx);
        radius[1] = ((radius[1] * row) >> 12) + radius[0];
        radius[2] = ((radius[2] * row) >> 12) + radius[0];
        do {
            speed = scratch->speedRange[0];
            maxSpeed = scratch->speedRange[1];
        } while (0);
        row = state->angle;
        if (speed != maxSpeed) {
            if (maxSpeed < speed) {
                speed = vs_main_nextRandom15() % (scratch->speedRange[0] - scratch->speedRange[1] + 1)
                      + scratch->speedRange[1];
            } else {
                speed = vs_main_nextRandom15() % (scratch->speedRange[1] - scratch->speedRange[0] + 1)
                      + scratch->speedRange[0];
            }
        }
        maxSpeed = row + speed;
        baseAngle = state->angle = maxSpeed;
        vs_battle_lerpVector(effect->vectorRanges[1],
            vs_battle_sampleCurve(effect->directionJitterCurve, state->age), &scratch->directionJitter);
        column = 0;
        do {
            baseAngleCopy = baseAngle;
            angleA = baseAngleCopy + (scratch->directionJitter.vx * column) / 8;
            angleB = -scratch->directionJitter.vy / 2 + ((angle = scratch->directionJitter.vy) * column) / 8;
            angle = angleA + angleB;
            columnAngles[column] = angle;
            cosAngle = vs_core_mathCosineQ12(angle);
            sinAngle = vs_core_mathSineQ12(angle);
            for (row = 0; row < 3; ++row) {
                vertices[row][column].vx =
                    scratch->position.vx + ((radius[row] * cosAngle) >> 12);
                vertices[row][column].vz =
                    scratch->position.vz + ((radius[row] * sinAngle) >> 12);
                vertices[row][column].vy = height[row] + scratch->position.vy;
            }
            ++column;
        } while (column < 9);
        colorStart = (u_char*)colors;
        color = colorStart;
        factor = &factors[0];
        do {
            if (effect->rCurve)
                maxSpeed =
                    *factor * vs_battle_sampleCurve(effect->rCurve, state->age) / 128;
            else
                maxSpeed = (u_char)*factor;
            color[0] = maxSpeed;
            if (effect->gCurve)
                maxSpeed =
                    *factor * vs_battle_sampleCurve(effect->gCurve, state->age) / 128;
            else
                maxSpeed = (u_char)*factor;
            color[1] = maxSpeed;
            if (effect->bCurve)
                maxSpeed =
                    *factor * vs_battle_sampleCurve(effect->bCurve, state->age) / 128;
            else
                maxSpeed = (u_char)*factor;
            color[2] = maxSpeed;
            {
                *(color++ + 3) = primPolyGT4SemiTrans;
                color += 3;
            }
            ++factor;
#ifdef ROOD_PC_LP64
            /* The original compares the addresses as ints; column is reassigned
             * before its next read. */
        } while (color < colorStart + 12);
#else
        } while ((column = (int)color) < (int)(colorStart + 12));
#endif
        if (scratch->flags & 0x20000) {
            view = vs_gte_view_of(&battle->transforms[effect->transformIndex].view, vs_gte_screen_current());
        } else {
            view = vs_gte_view_of(&vs_view.viewMatrix, vs_gte_screen_current());
        }
        for (drawRow = 0; drawRow < 3; ++drawRow) {
            for (drawColumn = 0; drawColumn < 9; ++drawColumn) {
                projected = vs_gte_project(&view, &vertices[drawRow][drawColumn]);
                screen[drawRow][drawColumn] = projected.sxy;
                depths[drawRow][drawColumn] = projected.otz;
            }
        }
        vs_effects_advanceTextureAnimation(&state->texture);
        texture =
            &vs_effects_package->block1Data[state->texture.textureInfo->dataIndex];
#ifdef VS_RING_TRANSPOSED
        for (column = 0; column < 9; ++column)
            u[column] = texture->v0 + texture->v1 * column / 8;
        v[0] = texture->u0;
        v[2] = v[0] + texture->u1;
        v[1] = texture->u0 + ((texture->u1 * fraction) >> 12);
#else
        for (column = 0; column < 9; ++column)
            u[column] = texture->u0 + texture->u1 * column / 8;
        v[0] = texture->v0;
        v[2] = v[0] + texture->v1;
        v[1] = texture->v0 + ((texture->v1 * fraction) >> 12);
#endif
        {
            unsigned char ua[8], ub[8], va[2], vb[2];
            int rowRgb[3];
            pc_patch patch;
            for (drawColumn = 0; drawColumn < 8; ++drawColumn)
                ua[drawColumn] = u[drawColumn], ub[drawColumn] = u[drawColumn + 1];
            for (drawRow = 0; drawRow < 2; ++drawRow)
                va[drawRow] = v[drawRow], vb[drawRow] = v[drawRow + 1];
            for (drawRow = 0; drawRow < 3; ++drawRow)
                rowRgb[drawRow] = *(int*)&colors[drawRow];
#ifdef VS_RING_TRANSPOSED
            patch = (pc_patch) { 3, 9, 9, &screen[0][0], &depths[0][0], 0, 1, 0, rowRgb, ua, ub, va, vb,
                texture->tpage, texture->clut, 0, 0, vs_main_nearClip };
#else
            patch = (pc_patch) { 3, 9, 9, &screen[0][0], &depths[0][0], 0, 0, 0, rowRgb, ua, ub, va, vb,
                texture->tpage, texture->clut, 0, 0, vs_main_nearClip };
#endif
            vs_effect_patch_ring(&patch, &vertices[0][0], &view, state, &scratch->position, radius, height, columnAngles, 9);
        }
        if (effect->tickEvent) {
            child.transparency = 0;
            if (effect->flags & 0x20000) {
                view = vs_gte_view_of(actorMatrix, VS_GTE_NO_SCREEN);
                setVector(&scratch->vector, scratch->position.vx, scratch->position.vy,
                    scratch->position.vz);
                vs_gte_transform_to(&scratch->aimPoint, &view, &scratch->vector);
                setVector(&child.position, scratch->aimPoint.vx * ONE, scratch->aimPoint.vy * ONE,
                    scratch->aimPoint.vz * ONE);
            } else {
                setVector(&child.position, scratch->position.vx * ONE, scratch->position.vy * ONE,
                    scratch->position.vz * ONE);
            }
            vs_effects_emitParticleEvent(battle, effect->tickEvent - 1, 0, 0, &child);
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
PC_EFFECT_PAYLOAD_TEXTURED(VS_RING_FUNCTION, vs_ringState);
#undef VS_RING_FUNCTION
#undef VS_RING_COLORS

#undef VS_RING_TRANSPOSED
