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
void vs_actors_readAttachmentMatrix(int, int, func_800CFE98_t*, void*);
void vs_actors_getBoneEndpointByIndex(int, int, SVECTOR*, int);
int vs_actors_getBoneEndpointByLimb(int arg0, int arg1, u_short* arg2, int arg3);
void vs_battle_finishEnemyCombatPose(int arg0, short arg1);
