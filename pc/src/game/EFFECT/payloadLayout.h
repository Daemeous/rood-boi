/* An effect renderer's payload (the heap block its node's `state` holds) as a save state names it: its size and the
 * fields that hold pointers. One line beside a renderer, at file scope, by the payload's shape:
 *     PC_EFFECT_PAYLOAD_TEXTURED(<renderer>, vs_tiledRingState);   (Solid Shock's first renderer, PLG044)
 * defines `<renderer>_payload`, which build_boot.py puts in pc_plg_entry_payloads beside the renderer's entry in the
 * plug-in catalog (pc_plg_entry_points): snapshot_effect_layout.c names a payload only for a renderer of the catalog
 * with such a line. Each shape is tied to its struct when it is compiled, so a struct that changes fails the build. */
#ifndef ROOD_EFFECT_PAYLOAD_LAYOUT_H
#define ROOD_EFFECT_PAYLOAD_LAYOUT_H
#include "pc/src/snapshot_effect_layout.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"

/* The animated texture every textured shape keeps: two pointers (its program and its texture's indices), last. */
_Static_assert(__builtin_offsetof(func_800D6CF_t, textureInfo) + sizeof(void*) == sizeof(func_800D6CF_t) &&
                   __builtin_offsetof(func_800D6CF_t, program) + sizeof(void*) ==
                       __builtin_offsetof(func_800D6CF_t, textureInfo),
    "func_800D6CF_t: its pointers are program and textureInfo, last");

/* Where the texture lies after `bytes` bytes of numbers (aligned for its pointers). */
#define PC_EFFECT_TEXTURE_AFTER(bytes) (((bytes) + _Alignof(func_800D6CF_t) - 1) & ~(_Alignof(func_800D6CF_t) - 1))

#define PC_EFFECT_PAYLOAD_IS(type, member, member_type) \
    __builtin_types_compatible_p(__typeof__(((type*)0)->member), member_type)

/* No pointer at all (the grids): its size only. */
#define PC_EFFECT_PAYLOAD_PLAIN(renderer, type) PC_EFFECT_PAYLOAD_PLAIN_(renderer, type)
#define PC_EFFECT_PAYLOAD_PLAIN_(renderer, type) \
    const snapshot_effect_payload_layout renderer##_payload = { .bytes = sizeof(type) }

/* The textured shapes (rings, tiled rings, closed rings, rotating surfaces, surfaces, mirrored surfaces, ten-point meshes):
 * numbers and the texture, its only pointers. (Each struct's own header asserts its size and where its fields lie, so a
 * field added to it, a pointer or not, fails the build until its shape here is looked at again. Each macro expands its
 * arguments first: a template's renderer is a macro.) */
#define PC_EFFECT_PAYLOAD_TEXTURED(renderer, type) PC_EFFECT_PAYLOAD_TEXTURED_(renderer, type)
#define PC_EFFECT_PAYLOAD_TEXTURED_(renderer, type) \
    _Static_assert(PC_EFFECT_PAYLOAD_IS(type, texture, func_800D6CF_t), #type ": its texture is the animated texture"); \
    const snapshot_effect_payload_layout renderer##_payload = { \
        .bytes = sizeof(type), \
        .count = 2, \
        .links = { __builtin_offsetof(type, texture.program), __builtin_offsetof(type, texture.textureInfo) }, \
    }

/* The trails (trails.h, trails9Types.h): their block of `trailcount` trails (a heap block of its own, no pointer in a
 * trail), the texture, then the sampled transparency curve's bytes past the struct. */
#define PC_EFFECT_PAYLOAD_TRAIL(renderer, type) PC_EFFECT_PAYLOAD_TRAIL_(renderer, type)
#define PC_EFFECT_PAYLOAD_TRAIL_(renderer, type) \
    _Static_assert(PC_EFFECT_PAYLOAD_IS(type, texture, func_800D6CF_t) && \
                       __builtin_offsetof(type, texture) + sizeof(func_800D6CF_t) == __builtin_offsetof(type, sampledTransparencyCurve) && \
                       __builtin_offsetof(type, sampledTransparencyCurve) == sizeof(type), \
        #type ": trails, the texture, then the curve's bytes"); \
    const snapshot_effect_payload_layout renderer##_payload = { \
        .bytes = sizeof(type), \
        .count = 3, \
        .links = { __builtin_offsetof(type, trails), __builtin_offsetof(type, texture.program), \
                   __builtin_offsetof(type, texture.textureInfo) }, \
    }

/* The particles (particleSetup.h): their block of control points (a heap block of its own, no pointer in it) and, but for
 * the untextured kind, the texture after the state. */
#define PC_EFFECT_PAYLOAD_PARTICLES(renderer, type) PC_EFFECT_PAYLOAD_PARTICLES_(renderer, type)
#define PC_EFFECT_PAYLOAD_PARTICLES_(renderer, type) \
    _Static_assert(PC_EFFECT_PAYLOAD_IS(type, controlPoints, SVECTOR*), #type ": its control points"); \
    const snapshot_effect_payload_layout renderer##_payload = { \
        .bytes = sizeof(type), \
        .count = 1, \
        .links = { __builtin_offsetof(type, controlPoints) }, \
    }
#define PC_EFFECT_PAYLOAD_TEXTURED_PARTICLES(renderer, type) PC_EFFECT_PAYLOAD_TEXTURED_PARTICLES_(renderer, type)
#define PC_EFFECT_PAYLOAD_TEXTURED_PARTICLES_(renderer, type) \
    _Static_assert(PC_EFFECT_PAYLOAD_IS(type, state.controlPoints, SVECTOR*) && \
                       PC_EFFECT_PAYLOAD_IS(type, textureAnimation, func_800D6CF_t), \
        #type ": its control points, then the texture"); \
    const snapshot_effect_payload_layout renderer##_payload = { \
        .bytes = sizeof(type), \
        .count = 3, \
        .links = { __builtin_offsetof(type, state.controlPoints), __builtin_offsetof(type, textureAnimation.program), \
                   __builtin_offsetof(type, textureAnimation.textureInfo) }, \
    }
#endif
