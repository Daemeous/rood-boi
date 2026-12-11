#include "pc/src/fixed_angle.h"
#include "pc/src/game_random.h"
#include "common.h"
#include "pc/src/gte_value.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/game/SLUS_010.40/32154.h"
#include "gpu.h"
#include "pc/src/game/EFFECT/effectItem.h"

#define VS_MIRROR_SURFACE_FUNCTION vs_effect_plg300_0
#define VS_MIRROR_SURFACE_VERTICES vs_effects_plg300MirrorSurfaceVertices
#include "pc/src/game/EFFECT/mirroredSurfaces.h"

#define VS_PARTICLE_ORIGIN_FUNCTION vs_effects_plg300TexturedParticlesSetOrigin
#define VS_PARTICLE_TARGET_FUNCTION vs_effects_plg300TexturedParticlesSetTarget
#define VS_PARTICLE_CONTROL_FUNCTION vs_effects_plg300TexturedParticlesSetControl
#define VS_PARTICLE_RENDER_FUNCTION vs_effects_plg300DrawTexturedParticles
#define VS_PARTICLE_DISPATCH_FUNCTION vs_effect_plg300_1
#define VS_PARTICLE_CORNER_STATE vs_effects_plg300ParticleEmissionCounter
#include "pc/src/game/EFFECT/particleSetup.h"

#include "pc/src/game/EFFECT/particleRender.h"

#include "pc/src/game/EFFECT/particleDispatch.h"

typedef struct {
    u_char lifetime;
    u_char effect;
    short pad;
    int radius;
    int radiusSpeed;
    int height;
    int heightSpeed;
    int angle;
    int age;
    func_800D6CF_t texture;
} vs_closedRingState;
typedef struct {
    u_char u;
    u_char v;
} vs_closedRingUV;
extern u_char vs_effects_plg300RingColorFactors[][4];

int vs_effect_plg300_2(func_800D4910_t* arg0, u_int arg1, int arg2)
{
    vs_gte_view view;
    vs_gte_result projected;
    int radius[3];
    int height[3];
    SVECTOR vertices[3][16];
    int screen[3][16];
    int depths[3][16];
    int factors[3];
    CVECTOR colors[3];
    u_char u[5];
    u_char v[3];
    MATRIX unusedTransform;
    func_800FB4C0_t child = { 0 }; /* (variant, the draw order the children take: 0, their own) */
    vs_closedRingState* state;
    vs_effects_ParticleEmitterScratch* scratch = &pc_effect_scratch;
    vs_effects_ParticleDefinition* effect;
    vs_effects_EffectInstance* battle;
    int alive;
    MATRIX* actorMatrix;
    int fraction;
    int radiusValue;
    int baseAngle;
    u_char* factorBytes;
    int cosAngle;
    int sinAngle;
    int speed;
    int maxSpeed;
    int row;
    int oldAngle;
    int column;
    int depth;
    int drawRow;
    int drawColumn;
    pc_item* prim;
    pFileBlock1Data* texture;
    alive = 1;
    state = arg0->state;
    battle = vs_effects_currentInstance;
    switch (arg1) {
    case 1:
        state = vs_main_allocHeapR(sizeof(*state));
        arg0->state = state;
        state->lifetime = arg2;
        state->effect = arg2 >> 8;
        state->radiusSpeed = 0;
        state->radius = 0;
        state->heightSpeed = 0;
        state->height = 0;
        state->angle = 0;
        state->age = 0;
        effect = &vs_effects_package->block5Data->definitions[state->effect];
        vs_effects_clearTextureAnimation((int*)(&state->texture));
        vs_effects_restartTextureAnimation(&state->texture, effect->ringSegments, effect->ringPositions);
        break;

    case 2: {
        effect = &vs_effects_package->block5Data->definitions[state->effect];
        scratch->flags = effect->flags;
        actorMatrix = &battle->transforms[effect->transformIndex].world;
        effect = &vs_effects_package->block5Data->definitions[state->effect];
        column = vs_battle_sampleCurve(effect->innerExtentCurve, state->age);
        fraction = vs_core_mathInterpolateShortPairQ7(effect->innerExtentRange, column);
        column = ((u_char*)effect)[7];
        factorBytes = ((u_char*)vs_effects_plg300RingColorFactors) + (column & 0x1C);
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

        radiusValue = (state->radius += scratch->forceMin.vx + state->radiusSpeed);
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
        oldAngle = state->angle;
        if (scratch->speedRange[0] != scratch->speedRange[1]) {
            if (scratch->speedRange[1] < scratch->speedRange[0]) {
                speed = (vs_main_nextRandom15() % ((scratch->speedRange[0] - scratch->speedRange[1]) + 1))
                      + scratch->speedRange[1];
            } else {
                speed = (vs_main_nextRandom15() % ((scratch->speedRange[1] - scratch->speedRange[0]) + 1))
                      + scratch->speedRange[0];
            }
        } else {
            speed = scratch->speedRange[0];
        }
        maxSpeed = oldAngle + speed;
        baseAngle = (state->angle = maxSpeed);
        for (column = 0; column < 4; ++column) {
            for (row = 0; row < 3; ++row) {
                cosAngle = (radius[row] * vs_core_mathCosineQ12(baseAngle + (column * 256))) >> 12;
                vertices[row][column + 12].vz = vertices[row][column + 8].vx =
                    -(vertices[row][column + 4].vz = vertices[row][column].vx = cosAngle);
                sinAngle = (radius[row] * vs_core_mathSineQ12(baseAngle + (column * 256))) >> 12;
                vertices[row][column].vz = sinAngle;
                vertices[row][column + 12].vx = sinAngle;
                vertices[row][column + 8].vz = -sinAngle;
                vertices[row][column + 4].vx = -sinAngle;
                vertices[row][column].vy = height[row];
                vertices[row][column + 4].vy = height[row];
                vertices[row][column + 8].vy = height[row];
                vertices[row][column + 12].vy = height[row];
            }
        }

        for (drawRow = 0; drawRow < 3; ++drawRow) {
            for (drawColumn = 0; drawColumn < 16; ++drawColumn) {
                vertices[drawRow][drawColumn].vx += scratch->position.vx;
                vertices[drawRow][drawColumn].vy += scratch->position.vy;
                vertices[drawRow][drawColumn].vz += scratch->position.vz;
            }

            if (effect->rCurve) {
                colors[drawRow].r =
                    (factors[drawRow] * vs_battle_sampleCurve(effect->rCurve, state->age))
                    / 128;
            } else {
                colors[drawRow].r = factors[drawRow];
            }
            if (effect->gCurve) {
                colors[drawRow].g =
                    (factors[drawRow] * vs_battle_sampleCurve(effect->gCurve, state->age))
                    / 128;
            } else {
                colors[drawRow].g = factors[drawRow];
            }
            if (effect->bCurve) {
                colors[drawRow].b =
                    (factors[drawRow] * vs_battle_sampleCurve(effect->bCurve, state->age))
                    / 128;
            } else {
                colors[drawRow].b = factors[drawRow];
            }
        }

        if (scratch->flags & 0x20000) {
            view = vs_gte_view_of(&battle->transforms[effect->transformIndex].view, vs_gte_screen_current());
        } else {
            view = vs_gte_view_of(&vs_view.viewMatrix, vs_gte_screen_current());
        }
        for (drawRow = 0; drawRow < 3; ++drawRow) {
            for (drawColumn = 0; drawColumn < 16; ++drawColumn) {
                projected = vs_gte_project(&view, &vertices[drawRow][drawColumn]);
                screen[drawRow][drawColumn] = projected.sxy;
                depths[drawRow][drawColumn] = projected.otz;
            }
        }

        vs_effects_advanceTextureAnimation(&state->texture);
        texture =
            &vs_effects_package->block1Data[state->texture.textureInfo->dataIndex];
        for (column = 0; column < 5; ++column)
            u[column] = texture->u0 + ((texture->u1 * column) / 4);

        v[0] = texture->v0;
        v[2] = v[0] + texture->v1;
        v[1] = texture->v0 + ((texture->v1 * fraction) >> 12);
        {
            unsigned char ua[16], ub[16], va[2], vb[2];
            int rowRgb[3];
            pc_patch patch;
            for (drawColumn = 0; drawColumn < 16; ++drawColumn)
                ua[drawColumn] = u[drawColumn & 3], ub[drawColumn] = u[(drawColumn & 3) + 1];
            for (drawRow = 0; drawRow < 2; ++drawRow)
                va[drawRow] = v[drawRow], vb[drawRow] = v[drawRow + 1];
            for (drawRow = 0; drawRow < 3; ++drawRow)
                rowRgb[drawRow] = *(int*)&colors[drawRow];
            patch = (pc_patch) { 3, 16, 16, &screen[0][0], &depths[0][0], 1, 0, 0, rowRgb, ua, ub, va, vb,
                texture->tpage, texture->clut, 0, 0, vs_main_nearClip };
            vs_effect_patch_tiled(&patch, &vertices[0][0], &view, state, &scratch->position, radius, height, baseAngle);
        }

        if (effect->tickEvent) {
            child.transparency = 0;
            if (effect->flags & 0x20000) {
                view = vs_gte_view_of(actorMatrix, VS_GTE_NO_SCREEN);
                (&scratch->vector)->vx = scratch->position.vx,
                (&scratch->vector)->vy = scratch->position.vy,
                (&scratch->vector)->vz = scratch->position.vz;
                vs_gte_transform_to(&scratch->aimPoint, &view, &scratch->vector);
                (&child.position)->vx = scratch->aimPoint.vx * 4096,
                (&child.position)->vy = scratch->aimPoint.vy * 4096,
                (&child.position)->vz = scratch->aimPoint.vz * 4096;
            } else {
                (&child.position)->vx = scratch->position.vx * 4096,
                (&child.position)->vy = scratch->position.vy * 4096,
                (&child.position)->vz = scratch->position.vz * 4096;
            }
            vs_effects_emitParticleEvent(battle, effect->tickEvent - 1, 0, 0, &child);
        }
        ++state->age;
        if (state->lifetime) {
            --state->lifetime;
            if (!state->lifetime) {
                alive = 0;
            }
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

extern u_char vs_effects_plg300RingColorFactors2[][4];

int vs_effect_plg300_3(func_800D4910_t* arg0, u_int arg1, int arg2)
{
    vs_gte_view view;
    vs_gte_result projected;
    int radius[3];
    int height[3];
    SVECTOR vertices[3][16];
    int screen[3][16];
    int depths[3][16];
    int factors[3];
    CVECTOR colors[3];
    u_char u[5];
    u_char v[3];
    MATRIX unusedTransform;
    func_800FB4C0_t child = { 0 }; /* (variant, the draw order the children take: 0, their own) */
    vs_closedRingState* state;
    vs_effects_ParticleEmitterScratch* scratch = &pc_effect_scratch;
    vs_effects_ParticleDefinition* effect;
    vs_effects_EffectInstance* battle;
    int alive;
    MATRIX* actorMatrix;
    int fraction;
    int radiusValue;
    int baseAngle;
    u_char* factorBytes;
    int cosAngle;
    int sinAngle;
    int speed;
    int maxSpeed;
    int row;
    int oldAngle;
    int column;
    int depth;
    int drawRow;
    int drawColumn;
    pc_item* prim;
    pFileBlock1Data* texture;
    alive = 1;
    state = arg0->state;
    battle = vs_effects_currentInstance;
    switch (arg1) {
    case 1:
        state = vs_main_allocHeapR(sizeof(*state));
        arg0->state = state;
        state->lifetime = arg2;
        state->effect = arg2 >> 8;
        state->radiusSpeed = 0;
        state->radius = 0;
        state->heightSpeed = 0;
        state->height = 0;
        state->angle = 0;
        state->age = 0;
        effect = &vs_effects_package->block5Data->definitions[state->effect];
        vs_effects_clearTextureAnimation((int*)(&state->texture));
        vs_effects_restartTextureAnimation(&state->texture, effect->ringSegments, effect->ringPositions);
        break;

    case 2: {
        effect = &vs_effects_package->block5Data->definitions[state->effect];
        scratch->flags = effect->flags;
        actorMatrix = &battle->transforms[effect->transformIndex].world;
        effect = &vs_effects_package->block5Data->definitions[state->effect];
        column = vs_battle_sampleCurve(effect->innerExtentCurve, state->age);
        fraction = vs_core_mathInterpolateShortPairQ7(effect->innerExtentRange, column);
        column = ((u_char*)effect)[7];
        factorBytes = ((u_char*)vs_effects_plg300RingColorFactors2) + (column & 0x1C);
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

        radiusValue = (state->radius += scratch->forceMin.vx + state->radiusSpeed);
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
        oldAngle = state->angle;
        if (scratch->speedRange[0] != scratch->speedRange[1]) {
            if (scratch->speedRange[1] < scratch->speedRange[0]) {
                speed = (vs_main_nextRandom15() % ((scratch->speedRange[0] - scratch->speedRange[1]) + 1))
                      + scratch->speedRange[1];
            } else {
                speed = (vs_main_nextRandom15() % ((scratch->speedRange[1] - scratch->speedRange[0]) + 1))
                      + scratch->speedRange[0];
            }
        } else {
            speed = scratch->speedRange[0];
        }
        maxSpeed = oldAngle + speed;
        baseAngle = (state->angle = maxSpeed);
        for (column = 0; column < 4; ++column) {
            for (row = 0; row < 3; ++row) {
                cosAngle = (radius[row] * vs_core_mathCosineQ12(baseAngle + (column * 256))) >> 12;
                vertices[row][column + 12].vz = vertices[row][column + 8].vx =
                    -(vertices[row][column + 4].vz = vertices[row][column].vx = cosAngle);
                sinAngle = (radius[row] * vs_core_mathSineQ12(baseAngle + (column * 256))) >> 12;
                vertices[row][column].vz = sinAngle;
                vertices[row][column + 12].vx = sinAngle;
                vertices[row][column + 8].vz = -sinAngle;
                vertices[row][column + 4].vx = -sinAngle;
                vertices[row][column].vy = height[row];
                vertices[row][column + 4].vy = height[row];
                vertices[row][column + 8].vy = height[row];
                vertices[row][column + 12].vy = height[row];
            }
        }

        for (drawRow = 0; drawRow < 3; ++drawRow) {
            for (drawColumn = 0; drawColumn < 16; ++drawColumn) {
                vertices[drawRow][drawColumn].vx += scratch->position.vx;
                vertices[drawRow][drawColumn].vy += scratch->position.vy;
                vertices[drawRow][drawColumn].vz += scratch->position.vz;
            }

            if (effect->rCurve) {
                colors[drawRow].r =
                    (factors[drawRow] * vs_battle_sampleCurve(effect->rCurve, state->age))
                    / 128;
            } else {
                colors[drawRow].r = factors[drawRow];
            }
            if (effect->gCurve) {
                colors[drawRow].g =
                    (factors[drawRow] * vs_battle_sampleCurve(effect->gCurve, state->age))
                    / 128;
            } else {
                colors[drawRow].g = factors[drawRow];
            }
            if (effect->bCurve) {
                colors[drawRow].b =
                    (factors[drawRow] * vs_battle_sampleCurve(effect->bCurve, state->age))
                    / 128;
            } else {
                colors[drawRow].b = factors[drawRow];
            }
        }

        if (scratch->flags & 0x20000) {
            view = vs_gte_view_of(&battle->transforms[effect->transformIndex].view, vs_gte_screen_current());
        } else {
            view = vs_gte_view_of(&vs_view.viewMatrix, vs_gte_screen_current());
        }
        for (drawRow = 0; drawRow < 3; ++drawRow) {
            for (drawColumn = 0; drawColumn < 16; ++drawColumn) {
                projected = vs_gte_project(&view, &vertices[drawRow][drawColumn]);
                screen[drawRow][drawColumn] = projected.sxy;
                depths[drawRow][drawColumn] = projected.otz;
            }
        }

        vs_effects_advanceTextureAnimation(&state->texture);
        texture =
            &vs_effects_package->block1Data[state->texture.textureInfo->dataIndex];
        for (column = 0; column < 5; ++column)
            u[column] = texture->u0 + ((texture->u1 * column) / 4);

        v[0] = texture->v0;
        v[2] = v[0] + texture->v1;
        v[1] = texture->v0 + ((texture->v1 * fraction) >> 12);
        {
            unsigned char ua[16], ub[16], va[2], vb[2];
            int rowRgb[3];
            pc_patch patch;
            for (drawColumn = 0; drawColumn < 16; ++drawColumn)
                ua[drawColumn] = u[drawColumn & 3], ub[drawColumn] = u[(drawColumn & 3) + 1];
            for (drawRow = 0; drawRow < 2; ++drawRow)
                va[drawRow] = v[drawRow], vb[drawRow] = v[drawRow + 1];
            for (drawRow = 0; drawRow < 3; ++drawRow)
                rowRgb[drawRow] = *(int*)&colors[drawRow];
            patch = (pc_patch) { 3, 16, 16, &screen[0][0], &depths[0][0], 1, 0, 0, rowRgb, ua, ub, va, vb,
                texture->tpage, texture->clut, 0, 2, vs_main_nearClip };
            vs_effect_patch_tiled(&patch, &vertices[0][0], &view, state, &scratch->position, radius, height, baseAngle);
        }

        if (effect->tickEvent) {
            child.transparency = 0;
            if (effect->flags & 0x20000) {
                view = vs_gte_view_of(actorMatrix, VS_GTE_NO_SCREEN);
                (&scratch->vector)->vx = scratch->position.vx,
                (&scratch->vector)->vy = scratch->position.vy,
                (&scratch->vector)->vz = scratch->position.vz;
                vs_gte_transform_to(&scratch->aimPoint, &view, &scratch->vector);
                (&child.position)->vx = scratch->aimPoint.vx * 4096,
                (&child.position)->vy = scratch->aimPoint.vy * 4096,
                (&child.position)->vz = scratch->aimPoint.vz * 4096;
            } else {
                (&child.position)->vx = scratch->position.vx * 4096,
                (&child.position)->vy = scratch->position.vy * 4096,
                (&child.position)->vz = scratch->position.vz * 4096;
            }
            vs_effects_emitParticleEvent(battle, effect->tickEvent - 1, 0, 0, &child);
        }
        ++state->age;
        if (state->lifetime) {
            --state->lifetime;
            if (!state->lifetime) {
                alive = 0;
            }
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
