#pragma once
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/game/EFFECT/payloadLayout.h"
#include <stddef.h>
#include <libgte.h>

typedef struct {
    SVECTOR splinePoints[4];
    u_char stepCount;
    u_char splineSampleCount;
    u_char trailCollapseCounter;
    u_char currentSplineSample;
    SVECTOR splineSamples[TRAIL_SAMPLE_COUNT];
    int splineProgress;
    int speed;
    int unk;
} _trail;
_Static_assert(__builtin_offsetof(_trail, splineSamples) == 36 &&
                   sizeof(_trail) == 36 + sizeof(((_trail*)0)->splineSamples) + 3 * sizeof(int),
    "_trail: a new field (a trail block holds no pointer: payloadLayout.h's trail shape is to be looked at again)");

typedef struct {
    u_char lifetime;
    u_char effect;
    u_char trailcount;
    u_char initialized;
    _trail* trails;
    int curveSampleDistance;
    func_800D6CF_t texture;
    u_char sampledTransparencyCurve[0];
} func_800FA76C_arg3;
_Static_assert(__builtin_offsetof(func_800FA76C_arg3, trails) == 8 && __builtin_offsetof(func_800FA76C_arg3, texture) == 24,
    "func_800FA76C_arg3: a new field (its save-state shape, payloadLayout.h, is to be looked at again)");
