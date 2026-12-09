/* Native equivalents of the actor motion-request routines that BATTLE.PRG
 * 4A0A8.c keeps as original inline assembly (excluded under ROOD_PC).
 * Model layout offsets follow the original (vs_actors_actorRecords entries). Branch
 * delay slots are executed, as in the byte-matched original. */
#include "common.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/3A1A0.h"

extern void vs_actors_beginActorJumpToTile(void*, void*, int, int);
extern int vs_actors_playActorAnimation(int, int, int, int);
extern void vs_actors_turnActorToAtRate(int, int, int);
extern void vs_actors_playActorTurnAnimation(int, int);
extern void vs_actors_turnActorToAtAngularSpeed(int, int, int);

/* Clear the motion flags (0xA bits 5-6) and set bit 6, then hand the target
 * to vs_actors_beginActorJumpToTile. */
/* Play animation 0x1F (blend 8) before moving: sets motion bits 5-6. */
static void motion_animated(int id, D_800F4538_t* model, int* target, int speed, int facing)
{
    ((unsigned char*)&model->instance)[0xa] |= 0x60; /* the header's flag bytes */
    vs_actors_playActorAnimation(id, 0x1f, 0, 8);
    vs_actors_beginActorJumpToTile(model, target, speed, facing);
}
/* 4A0A8.c vs_actors_beginTileJump: start a move; actors already moving restart it
 * (bit 6) or animate first (bit 5); otherwise mark state 0x5B0 = 1. */
void vs_actors_beginTileJump(int id, int* target, int speed, int facing);

void vs_actors_beginAirborneTileJump(int id, int* target, int speed, int facing);

void vs_actors_beginNavigationJump(int id, int* target, int speed, int facing)
{
    motion_animated(id, vs_actors_actorRecords[id], target, speed, facing);
}
typedef struct __attribute__((may_alias)) {
    u_char mode;
    u_char reserved1;
    u_char reserved2;
    u_char reserved3;
    u_short direction;
    short facing;
    u_int distance;
    int reservedC;
    SVECTOR step;
} vs_actors_MovementRequest;

#define VS_MOTION_FIELD(name, field) \
    _Static_assert(__builtin_offsetof(vs_actors_MovementRequest, name) \
        == __builtin_offsetof(D_800F4538_unk1848, field), "movement request layout: " #name)
VS_MOTION_FIELD(mode, mode);
VS_MOTION_FIELD(reserved1, reserved1);
VS_MOTION_FIELD(reserved2, reserved2);
VS_MOTION_FIELD(reserved3, reserved3);
VS_MOTION_FIELD(direction, direction);
VS_MOTION_FIELD(facing, facing);
VS_MOTION_FIELD(distance, distance);
VS_MOTION_FIELD(reservedC, reserved0c);
VS_MOTION_FIELD(step, step);
#undef VS_MOTION_FIELD
_Static_assert(sizeof(vs_actors_MovementRequest) == sizeof(D_800F4538_unk1848),
    "movement request size");

void vs_actors_queueDirectionalMovement(int id, int direction, int distance, int facing)
{
    vs_actors_MovementRequest* request = (void*)&vs_actors_actorRecords[id]->turnState;
    /* The high half of direction is ORed into facing by the original packed write. */
    unsigned orientation = ((unsigned)facing << 16) | (unsigned)direction;
    request->direction = (u_short)orientation;
    request->facing = (short)(orientation >> 16);
    request->distance = (u_int)distance;
    request->mode = 1;
    request->reserved1 = 0;
    request->reserved2 = 0;
    request->reserved3 = 0;
}
void vs_actors_setDirectMovement(int id, int a, int b);

void vs_actors_queueGroundOffset(int id, unsigned* position);

void vs_actors_queueFlightMovement(int id, unsigned* position, int b, int c);

void vs_actors_queueMovementVector(int id, unsigned* position, int b);

/* Start a turn toward position[0] at rate b unless one is pending (0xB low
 * nibble); also applies to the linked actor 0x17FD when its id is >= 2. */
void vs_actors_beginTeleport(int id, int* position, int b);

void vs_actors_queueLookAtPosition(int id, int* position, int b);

void vs_actors_queueFastLookAtPosition(int id, int* position, int b);

/* Walk (0x20) or run (0x80, when 0x63C >= 0x80), then vs_actors_playActorTurnAnimation. */
void vs_actors_turnNavigationActor(int id, int a)
{
    D_800F4538_t* model = vs_actors_actorRecords[id];
    vs_actors_turnActorToAtRate(id, a, model->collisionRadius < 0x80 ? 0x20 : 0x80);
    vs_actors_playActorTurnAnimation(id, a);
}
void vs_actors_turnActorAtSpeed(int id, short a, int b);

