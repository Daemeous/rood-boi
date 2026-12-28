/* Animated nine-by-nine textured effect grid. */
#include "pc/src/fixed_angle.h"
#include "common.h"
#include "pc/src/gte_value.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/game/SLUS_010.40/main.h"
#include "gpu.h"
#include "pc/src/game/EFFECT/effectItem.h"
#include "pc/src/game/EFFECT/payloadLayout.h"

typedef struct {
    u_char lifetime, effect, u, v, uScroll, vScroll;
    short tpage, clut;
    short xSpacing, xSpeed, zSpacing, zSpeed, xPhase, zPhase;
    int age;
} vs_gridState;
_Static_assert(__builtin_offsetof(vs_gridState, age) == 24 && sizeof(vs_gridState) == 28,
    "vs_gridState: a new field (its save-state shape, payloadLayout.h, is to be looked at again)");

int VS_GRID_FUNCTION(func_800D4910_t* arg0, u_int arg1, int arg2)
{
    vs_gte_view view;
    vs_gte_result projected;
    int x[9];
    int z[9];
    SVECTOR vertices[9][9];
    int screen[9][9];
    int depths[9][9];
    CVECTOR color;
    u_char u[9];
    u_char v[9];
    vs_effects_EffectInstance* battle;
    int alive;
    int depthMode;
    int xPhase;
    int zPhase;
    int row;
    int column;
    int xSpacing;
    int zSpacing;
    int acceleration;
    int zAcceleration;
    int uvBase;
    int angleX;
    int angleZ;
    int sample;
    int scroll;
    int depth;
    vs_gridState* state;
    vs_effects_ParticleEmitterScratch* scratch = &pc_effect_scratch;
    vs_effects_ParticleDefinition* effect;
    MATRIX* matrix;
    pc_grid grid;
    alive = 1;
    state = arg0->state;
    battle = vs_effects_currentInstance;
    switch (arg1) {
    case 1:
        state = arg0->state = vs_main_allocHeapR(sizeof(*state));
        state->effect = arg2 >> 8;
        state->lifetime = arg2;
        state->age = 0;
        state->xSpacing = state->xSpeed = 0;
        state->zSpacing = state->zSpeed = 0;
        state->xPhase = state->zPhase = 0;
        effect = &vs_effects_package->block5Data->definitions[state->effect];
        state->tpage =
            ((effect->ringSegments & 7) | ((((u_int*)effect)[1] >> 21) & 0xE0)) + 0x18;
        state->clut = ((effect->ringPositions & 7) << 6) | 0x3C30;
        state->u = ((u_char*)effect)[0xAC];
        state->v = ((u_char*)effect)[0xB0];
        state->uScroll = state->vScroll = 0;
        break;
    case 2:
        effect = &vs_effects_package->block5Data->definitions[state->effect];
        scratch->flags = effect->flags;
        matrix = &battle->transforms[effect->transformIndex].world;
        vs_battle_lerpVector(effect->positionRange,
            vs_battle_sampleCurve(effect->positionCurve, state->age), &scratch->position);
        switch (scratch->flags & 7) {
        case 0:
            break;
        case 1:
            vs_battle_addVecToSvec(&scratch->position, vs_effects_effectOrigin, &scratch->position);
            break;
        case 2:
            scratch->position.vx += matrix->t[0];
            scratch->position.vy += matrix->t[1];
            scratch->position.vz += matrix->t[2];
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
        vs_battle_lerpVector(effect->vectorRanges[0],
            vs_battle_sampleCurve(effect->directionCurve, state->age), &scratch->baseDirection);
        vs_battle_lerpVector(effect->vectorRanges[1],
            vs_battle_sampleCurve(effect->directionJitterCurve, state->age), &scratch->directionJitter);
        vs_battle_lerp2DVector(effect->pairRanges[2],
            vs_battle_sampleCurve(effect->speedCurve, state->age), scratch->speedRange);
        vs_battle_lerp2DVector(effect->pairRanges[0],
            vs_battle_sampleCurve(effect->massCurve, state->age), scratch->massRange);
        vs_battle_lerp2DVector(effect->pairRanges[1],
            vs_battle_sampleCurve(effect->gravityScaleCurve, state->age), scratch->gravityScaleRange);
        depthMode = vs_core_mathInterpolateShortPairQ7(
            effect->innerExtentRange, vs_battle_sampleCurve(effect->innerExtentCurve, state->age));
        state->xSpeed += scratch->accelerationMin.vx;
        state->xSpacing += scratch->forceMin.vx + state->xSpeed;
        xSpacing = scratch->extent.vx + state->xSpacing;
        state->zSpeed += scratch->accelerationMin.vy;
        state->zSpacing += scratch->forceMin.vy + state->zSpeed;
        zSpacing = scratch->extent.vy + state->zSpacing;
        xPhase = state->xPhase += scratch->directionJitter.vx;
        zPhase = state->zPhase += scratch->directionJitter.vy;
        column = acceleration = 0;
        for (sample = 0; sample < 5; ++sample) {
            x[4 - sample] = scratch->position.vx - column;
            x[4 + sample] = column + scratch->position.vx;
            column += xSpacing;
            xSpacing += acceleration + scratch->forceMax.vx;
            acceleration += scratch->accelerationMax.vx;
        }
        row = zAcceleration = 0;
        for (sample = 0; sample < 5; ++sample) {
            z[4 - sample] = scratch->position.vz - row;
            z[4 + sample] = row + scratch->position.vz;
            row += zSpacing;
            zSpacing += zAcceleration + scratch->forceMax.vy;
            zAcceleration += scratch->accelerationMax.vy;
        }
        for (sample = 0; sample < 9; ++sample)
            grid.x[sample] = x[sample], grid.z[sample] = z[sample];
        grid.y = scratch->position.vy;
        grid.amplitude[0] = scratch->baseDirection.vx, grid.amplitude[1] = scratch->baseDirection.vy;
        grid.phase[0] = xPhase, grid.phase[1] = zPhase;
        grid.row_step[0] = scratch->speedRange[0], grid.row_step[1] = scratch->speedRange[1];
        grid.column_step[0] = scratch->directionJitter.vx, grid.column_step[1] = scratch->directionJitter.vy;
        for (row = 0; row < 9; ++row) {
            angleX = xPhase;
            angleZ = zPhase;
            xPhase += scratch->speedRange[0];
            zPhase += scratch->speedRange[1];
            for (column = 0; column < 9; ++column) {
                vertices[row][column].vx =
                    x[column] + ((vs_core_mathSineQ12(angleX) * scratch->baseDirection.vx) >> 12);
                vertices[row][column].vz =
                    z[row] + ((vs_core_mathCosineQ12(angleZ) * scratch->baseDirection.vy) >> 12);
                vertices[row][column].vy = scratch->position.vy;
                angleX += scratch->directionJitter.vx;
                angleZ += scratch->directionJitter.vy;
            }
        }
        if (effect->rCurve) {
            sample = vs_battle_sampleCurve(effect->rCurve, state->age) * 2;
            if (sample < 256)
                color.r = sample;
            else
                color.r = 255;
        } else
            color.r = 128;
        if (effect->gCurve) {
            sample = vs_battle_sampleCurve(effect->gCurve, state->age) * 2;
            if (sample < 256)
                color.g = sample;
            else
                color.g = 255;
        } else
            color.g = 128;
        if (effect->bCurve) {
            sample = vs_battle_sampleCurve(effect->bCurve, state->age) * 2;
            if (sample < 256)
                color.b = sample;
            else
                color.b = 255;
        } else
            color.b = 128;
        scroll = state->uScroll;
        state->uScroll = (scroll + scratch->gravityScaleRange[0]) % effect->pairRanges[0][0];
        uvBase = state->u + scroll;
        for (sample = 0; sample < 9; ++sample)
            u[sample] = uvBase + effect->pairRanges[0][0] * sample / 8;
        scroll = state->vScroll;
        state->vScroll = (scroll + scratch->gravityScaleRange[1]) % effect->pairRanges[0][2];
        uvBase = state->v + scroll;
        for (sample = 0; sample < 9; ++sample)
            v[sample] = uvBase + effect->pairRanges[0][2] * sample / 8;
        if (scratch->flags & 0x20000) {
            view = vs_gte_view_of(&battle->transforms[effect->transformIndex].view, vs_gte_screen_current());
        } else {
            view = vs_gte_view_of(&vs_view.viewMatrix, vs_gte_screen_current());
        }
        for (row = 0; row < 9; ++row) {
            for (column = 0; column < 9; ++column) {
                projected = vs_gte_project(&view, &vertices[row][column]);
                screen[row][column] = projected.sxy;
                depths[row][column] = projected.otz;
            }
        }
        {
            unsigned char ua[8], ub[8], va[8], vb[8];
            int rowColor = *(int*)&color;
            pc_patch patch;
            for (column = 0; column < 8; ++column) {
                ua[column] = u[column], ub[column] = u[column + 1];
                va[column] = v[column], vb[column] = v[column + 1];
            }
            patch = (pc_patch) { 9, 9, 9, &screen[0][0], &depths[0][0], 0, 0, 1, &rowColor, ua, ub, va, vb,
                state->tpage, state->clut, scratch->extent.vz, depthMode, vs_main_nearClip };
            vs_effect_patch_grid(&patch, &vertices[0][0], &view, state, &grid);
        }
        ++state->age;
        if (state->lifetime) {
            --state->lifetime;
            if (!state->lifetime)
                alive = 0;
        }
        break;
    case 3:
        state->lifetime = 1;
        break;
    case 4:
        alive = 0;
        break;
    }
    return alive;
}
PC_EFFECT_PAYLOAD_PLAIN(VS_GRID_FUNCTION, vs_gridState);
#undef VS_GRID_FUNCTION
