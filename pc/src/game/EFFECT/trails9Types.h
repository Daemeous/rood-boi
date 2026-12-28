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
    SVECTOR splineSamples[9];
    int splineProgress;
    int speed;
    int unk;
} vs_trail9;
_Static_assert(__builtin_offsetof(vs_trail9, splineSamples) == 36 &&
                   sizeof(vs_trail9) == 36 + sizeof(((vs_trail9*)0)->splineSamples) + 3 * sizeof(int),
    "vs_trail9: a new field (a trail block holds no pointer: payloadLayout.h's trail shape is to be looked at again)");

typedef struct {
    u_char lifetime;
    u_char effect;
    u_char trailcount;
    u_char initialized;
    vs_trail9* trails;
    int curveSampleDistance;
    func_800D6CF_t texture;
    u_char sampledTransparencyCurve[0];
} vs_trail9State;
_Static_assert(__builtin_offsetof(vs_trail9State, trails) == 8 && __builtin_offsetof(vs_trail9State, texture) == 24,
    "vs_trail9State: a new field (its save-state shape, payloadLayout.h, is to be looked at again)");
