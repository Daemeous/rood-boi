#pragma once
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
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
