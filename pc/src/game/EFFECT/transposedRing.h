/* The transposed ring's state, the payload of every transposed-ring renderer (a heap block its node holds): numbers, then
 * its animated texture. Its save-state shape is PC_EFFECT_PAYLOAD_TEXTURED (payloadLayout.h). */
#ifndef ROOD_EFFECT_TRANSPOSED_RING_H
#define ROOD_EFFECT_TRANSPOSED_RING_H
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/game/EFFECT/payloadLayout.h"

typedef struct {
    u_char lifetime;
    u_char effect;
    short pad;
    int radius;
    int radiusSpeed;
    int height;
    int heightSpeed;
    int angle;
    int age;
    func_800D6CF_t texture;
} vs_transposedRingState;
_Static_assert(__builtin_offsetof(vs_transposedRingState, texture) == PC_EFFECT_TEXTURE_AFTER(28) &&
                   sizeof(vs_transposedRingState) == PC_EFFECT_TEXTURE_AFTER(28) + sizeof(func_800D6CF_t),
    "vs_transposedRingState: a new field (its save-state shape, payloadLayout.h, is to be looked at again)");
#endif
