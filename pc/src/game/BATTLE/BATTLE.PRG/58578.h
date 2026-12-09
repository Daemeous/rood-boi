#pragma once
#include <stddef.h>
#include <libgte.h>

typedef struct {
    u_int unk0 : 8;
    u_int unk1 : 8;
    u_int unk2 : 8;
    u_int unk3 : 8;
} func_800C1564_flags;

typedef struct {
    u_char kind;
    u_char rangeKind;
    short angle;
    union {
        func_800C1564_flags flags;
        u_char values[4];
    } scale;
    SVECTOR position;
} func_800C1564_t;

int vs_battle_mapStickDeadZone(int);
int vs_battle_isPointInTargetVolume(func_800C1564_t* arg0, u_short* arg1);
void vs_battle_clearSphereTargetCount();
int vs_battle_sphereInteractionMode(void);
void vs_battle_drawSphere(void);
