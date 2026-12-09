#pragma once
#include <libgte.h>

typedef struct {
    int unk0;
    int unk4;
    int unk8;
    int unkC;
    int unk10;
    VECTOR unk14;
} func_800CFE98_t;

int vs_actors_findBoneIndex(int actorId, int, int);
int vs_actors_boneTagValue(int, int, int);
void func_800A1720(int, int, func_800CFE98_t*, void*);
void func_800A1AF8(int, int, SVECTOR*, int);
int func_800A1B9C(int arg0, int arg1, u_short* arg2, int arg3);
void vs_battle_finishEnemyCombatPose(int arg0, short arg1);
