#pragma once
#include "../../SLUS_010.40/main.h"
#include "pc/src/psx_types.h"

typedef struct {
    u_char loading;
    u_char blurActive;
    u_short blurDepth;
    short lensZoom;
    short lensDistortion;
    int vignetteEnabled;
    vs_main_CdQueueSlot* slot;
} D_800EB9B4_t;

/* This overlay shares guest addresses with unrelated effect plugins. */
#define vs_setScreenBlurDepth pc_screff2_start
#define vs_effects_drawScreenBlur pc_screff2_tiles
#define vs_effects_setScreenLensDistortion pc_screff2_set_warp
#define vs_effects_setScreenEdgeGlow pc_screff2_set_border
#define vs_effects_drawScreenEdgeGlow pc_screff2_border

void vs_setScreenBlurDepth(int);
void vs_effects_drawScreenBlur(void);
void pc_screff2_warp(void);
void vs_effects_setScreenEdgeGlow(int);
void vs_effects_drawScreenEdgeGlow(void);

extern D_800EB9B4_t* vs_effects_screenEffectOverlay;
