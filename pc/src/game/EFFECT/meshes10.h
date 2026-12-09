/* Ten-vertex textured effect with independently scaled vertex groups. */
#include "common.h"
#include "pc/src/gte_value.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/game/SLUS_010.40/32154.h"
#include "gpu.h"
#include "pc/src/game/EFFECT/effectItem.h"
#ifndef VS_MESH10_TYPES
#define VS_MESH10_TYPES
typedef struct {
    u_char lifetime, effect;
    short pad;
    int age;
    func_800D6CF_t texture;
    SVECTOR rotation;
} vs_mesh10State;
typedef struct {
    u_char u, v;
} vs_mesh10UV;
#endif
extern SVECTOR VS_MESH10_VERTICES[];
extern u_char VS_MESH10_FACES[][6];

int VS_MESH10_FUNCTION(func_800D4910_t* arg0, u_int arg1, int arg2)
{
    vs_gte_view view;
    vs_gte_result projected;
    vs_gte_result transformed;
    SVECTOR vertices[10];
    int screen[10];
    int depths[10];
    CVECTOR colors[2];
    vs_mesh10UV uv[6];
    func_800FB4C0_t child = { 0 }; /* (variant, the draw order the children take: 0, their own) */
    vs_mesh10State* state;
    vs_effects_ParticleEmitterScratch* scratch = &pc_effect_scratch;
    vs_effects_ParticleDefinition* effect;
    vs_effects_EffectInstance* battle;
    int alive;
    MATRIX* actorMatrix;
    int color, index, depth;
    pFileBlock1Data* texture;
    u_char* face;
    pc_item* prim;
    alive = 1;
    state = arg0->state;
    battle = vs_effects_currentInstance;
    switch (arg1) {
    case 1:
        state = vs_main_allocHeapR(sizeof *state);
        arg0->state = state;
        state->effect = arg2 >> 8;
        state->lifetime = arg2;
        *(int*)&state->rotation.vx = 0;
        *(int*)&state->rotation.vz = 0;
        state->age = 0;
        effect = &vs_effects_package->block5Data->definitions[state->effect];
        vs_effects_clearTextureAnimation((int*)&state->texture);
        vs_effects_restartTextureAnimation(&state->texture, effect->textureIndex, effect->animationId);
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
        vs_battle_lerpSvector(effect->vectorRanges[7],
            vs_battle_sampleCurve(effect->attractionJitterCurve, state->age), &scratch->attractionJitter);
        if (effect->rCurve) {
            index = vs_battle_sampleCurve(effect->rCurve, state->age) * 2;
            color = index;
            if (color >= 256)
                color = 255;
            colors[0].r = color;
        } else
            colors[0].r = 128;
        if (effect->gCurve) {
            index = vs_battle_sampleCurve(effect->gCurve, state->age) * 2;
            color = index;
            if (color >= 256)
                color = 255;
            colors[0].g = color;
        } else
            colors[0].g = 128;
        if (effect->bCurve) {
            index = vs_battle_sampleCurve(effect->bCurve, state->age) * 2;
            color = index;
            if (color >= 256)
                color = 255;
            colors[0].b = color;
        } else
            colors[0].b = 128;
        if (effect->vectorRanges[2][0]) {
            index = vs_battle_sampleCurve(effect->vectorRanges[2][0], state->age) * 2;
            color = index;
            if (index >= 256)
                color = 255;
            colors[1].r = color;
        } else
            colors[1].r = 128;
        if (effect->vectorRanges[2][2]) {
            index = vs_battle_sampleCurve(effect->vectorRanges[2][2], state->age) * 2;
            color = index;
            if (index >= 256)
                color = 255;
            colors[1].g = color;
        } else
            colors[1].g = 128;
        if (effect->vectorRanges[2][4]) {
            index = vs_battle_sampleCurve(effect->vectorRanges[2][4], state->age) * 2;
            color = index;
            if (index >= 256)
                color = 255;
            colors[1].b = color;
        } else
            colors[1].b = 128;
        do {
            for (index = 0; index < 4; ++index) {
                vertices[index].vx =
                    (VS_MESH10_VERTICES[index].vx * scratch->extent.vx) >> 12;
                vertices[index].vy =
                    (VS_MESH10_VERTICES[index].vy * scratch->extent.vy) >> 12;
                vertices[index].vz =
                    (VS_MESH10_VERTICES[index].vz * scratch->extent.vz) >> 12;
            }
        } while (0);
        for (index = 4; index < 10; ++index) {
            vertices[index].vx =
                (VS_MESH10_VERTICES[index].vx * scratch->attractionJitter.vx) >> 12;
            vertices[index].vy =
                (VS_MESH10_VERTICES[index].vy * scratch->attractionJitter.vy) >> 12;
            vertices[index].vz =
                (VS_MESH10_VERTICES[index].vz * scratch->attractionJitter.vz) >> 12;
        }
        vs_battle_lerpVector(effect->vectorRanges[0],
            vs_battle_sampleCurve(effect->directionCurve, state->age), &scratch->baseDirection);
        vs_battle_lerpVector(effect->vectorRanges[1],
            vs_battle_sampleCurve(effect->directionJitterCurve, state->age), &scratch->directionJitter);
        scratch->vector.vx = (state->rotation.vx += scratch->directionJitter.vx) + scratch->baseDirection.vx;
        scratch->vector.vy = (state->rotation.vy += scratch->directionJitter.vy) + scratch->baseDirection.vy;
        scratch->vector.vz = (state->rotation.vz += scratch->directionJitter.vz) + scratch->baseDirection.vz;
        vs_core_mathRotationXYZ(&scratch->vector, &scratch->aimMatrix);
        scratch->aimMatrix.t[0] = scratch->position.vx;
        scratch->aimMatrix.t[1] = scratch->position.vy;
        scratch->aimMatrix.t[2] = scratch->position.vz;
        view = vs_gte_view_of(&scratch->aimMatrix, VS_GTE_NO_SCREEN);
        for (index = 0; index < 10; ++index) {
            transformed = vs_gte_transform(&view, &vertices[index]);
            vs_gte_ir_to_svector(&vertices[index], &transformed);
        }
        if (scratch->flags & 0x20000) {
            view = vs_gte_view_of(&battle->transforms[effect->transformIndex].view, vs_gte_screen_current());
        } else {
            view = vs_gte_view_of(&vs_view.viewMatrix, vs_gte_screen_current());
        }
        for (index = 0; index < 10; ++index) {
            projected = vs_gte_project(&view, &vertices[index]);
            screen[index] = projected.sxy;
            depths[index] = projected.otz;
        }
        vs_effects_advanceTextureAnimation(&state->texture);
        texture =
            &vs_effects_package->block1Data[state->texture.textureInfo->dataIndex];
        uv[1].u = texture->u0 + texture->u1 / 4;
        uv[2].u = texture->u0 + texture->u1 * 3 / 4;
        uv[0].u = uv[4].u = texture->u0 + texture->u1 / 2;
        uv[3].u = texture->u0;
        uv[5].u = uv[3].u + texture->u1;
        uv[1].v = uv[2].v = texture->v0 + texture->v1 / 2;
        uv[0].v = texture->v0;
        uv[3].v = uv[4].v = uv[5].v = uv[0].v + texture->v1;
        for (index = 0; index < 16; ++index) {
            depth = (depths[VS_MESH10_FACES[index][0]] + depths[VS_MESH10_FACES[index][1]]
                        + depths[VS_MESH10_FACES[index][2]])
                  / 3;
            if (depth < 0x800 && vs_main_nearClip < depth) {
                prim = vs_effect_stage(PC_ITEM_POLY, 3, VS_EFFECT_GT3, depth);
                pc_prim_stage_identity(prim, VS_MESH10_FACES, (unsigned)index, state->age == 0);
                vs_effect_xy(prim, 0, screen[VS_MESH10_FACES[index][0]]);
                vs_effect_xy(prim, 1, screen[VS_MESH10_FACES[index][1]]);
                vs_effect_xy(prim, 2, screen[VS_MESH10_FACES[index][2]]);
                vs_effect_corner(prim, 0, &view, &vertices[VS_MESH10_FACES[index][0]], prim->x[0], prim->y[0]);
                vs_effect_corner(prim, 1, &view, &vertices[VS_MESH10_FACES[index][1]], prim->x[1], prim->y[1]);
                vs_effect_corner(prim, 2, &view, &vertices[VS_MESH10_FACES[index][2]], prim->x[2], prim->y[2]);
                vs_effect_rgb(prim, 0, *(int*)&colors[VS_MESH10_VERTICES[VS_MESH10_FACES[index][0]].pad]);
                vs_effect_rgb(prim, 1, *(int*)&colors[VS_MESH10_VERTICES[VS_MESH10_FACES[index][1]].pad]);
                vs_effect_rgb(prim, 2, *(int*)&colors[VS_MESH10_VERTICES[VS_MESH10_FACES[index][2]].pad]);
                vs_effect_uv(prim, 0, *(u_short*)((u_char*)uv + VS_MESH10_FACES[index][3]));
                vs_effect_uv(prim, 1, *(u_short*)((u_char*)uv + VS_MESH10_FACES[index][4]));
                vs_effect_uv(prim, 2, *(u_short*)((u_char*)uv + VS_MESH10_FACES[index][5]));
                prim->mode = texture->tpage;
                prim->clut = texture->clut;
            }
        }
        vs_effect_stage_end_world(state);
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

#undef VS_MESH10_FUNCTION
#undef VS_MESH10_VERTICES
#undef VS_MESH10_FACES
