#pragma once

#include "game/BATTLE/BATTLE.PRG/3A1A0.h"

typedef struct {
    u_char boneCount;
    u_char vertexGroupCount;
    u_short triangleCount;
    u_short quadCount;
    u_short otherPolygonCount;
} vs_actors_ModelGeometryCounts;

/* C's named view of the packed model words and draw colors. */
typedef struct __attribute__((may_alias)) {
    vs_actors_ModelGeometryCounts geometry;
    union {
        u_int motionFlags;
        struct {
            u_char isSkipped : 1;
            u_char isVisible : 1;
            u_char isFrozen : 1;
            u_char uvLayout : 1;
            u_char textureSlotCountMinusOne : 3;
            u_char isParsed : 1;
            u_char actionAnimationState : 4;
            u_char isPreviewModel : 1;
            u_char isAttached : 1;
            u_char movementPending : 1;
            u_char soundEnabled : 1;
        };
    };
    u_int supportFlags;
    u_char beforeColor[__builtin_offsetof(vs_actors_ModelInstance, baseColor) - 0x10];
    CVECTOR baseColor;
    CVECTOR tint;
    u_char currentTileX;
    u_char currentTileLayer;
    u_char currentTileZ;
} vs_actors_ModelDrawState;

#define VS_MODEL_CHECK(name, field) \
    _Static_assert(__builtin_offsetof(vs_actors_ModelDrawState, name) == \
        __builtin_offsetof(vs_actors_ModelInstance, field), "actor model layout: " #name)
VS_MODEL_CHECK(geometry.otherPolygonCount, nOther);
VS_MODEL_CHECK(baseColor, baseColor);
VS_MODEL_CHECK(tint, tint);
VS_MODEL_CHECK(currentTileX, currentTileX);
VS_MODEL_CHECK(currentTileLayer, currentTileLayer);
VS_MODEL_CHECK(currentTileZ, currentTileZ);
#undef VS_MODEL_CHECK
_Static_assert(__builtin_offsetof(vs_actors_ModelDrawState, motionFlags) == 8,
    "actor motion flags follow the primitive counts");
_Static_assert(__builtin_offsetof(vs_actors_ModelDrawState, supportFlags) == 0xC,
    "actor support flags follow the motion flags");
