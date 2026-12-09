#pragma once
#include "../../SLUS_010.40/main.h"
#include "pc/src/psx_types.h"

typedef struct {
    u_char unk0;
    u_char unk1;
    u_short unk2;
    short unk4;
    short unk6;
    int vignetteEnabled;
    vs_main_CdQueueSlot* slot;
} D_800EB9B4_t;

#ifdef ROOD_PC
/* This overlay shares guest addresses with unrelated effect plugins. */
#define func_800F9800 pc_screff2_start
#define vs_effects_drawScreenBlur pc_screff2_tiles
#define vs_effects_setScreenLensDistortion pc_screff2_set_warp
#define func_800F9BD8 pc_screff2_warp
#define vs_effects_setScreenEdgeGlow pc_screff2_set_border
#define vs_effects_drawScreenEdgeGlow pc_screff2_border
#endif

void func_800F9800(int);
void vs_effects_drawScreenBlur(void);
void func_800F9BD8(void);
void vs_effects_setScreenEdgeGlow(int);
void vs_effects_drawScreenEdgeGlow(void);

extern D_800EB9B4_t* vs_effects_screenEffectOverlay;
