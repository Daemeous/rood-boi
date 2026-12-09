#ifndef ROOD_SNAPSHOT_NAVIGATION_H
#define ROOD_SNAPSHOT_NAVIGATION_H

#include "snapshot_heap.h"

#define SNAPSHOT_AI_ACTOR_SLOTS 16
#define SNAPSHOT_AI_ACTION_SLOTS 16
#define SNAPSHOT_AI_ROOM_REGISTRY 4

typedef struct {
    size_t actor_bytes, room_bytes;
    size_t actor_links[8];
    size_t candidates;
    size_t engaged[2];
    size_t registered;
    size_t callbacks[2];
} snapshot_ai_layout;

static inline int snapshot_ai_state_links(char* record, snapshot_ai_layout layout,
    int (*link)(void*, char*), int (*callback)(void*, char*), void* context)
{
    for (size_t i = 0; i < sizeof layout.actor_links / sizeof *layout.actor_links; i++)
        if (!link(context, record + layout.actor_links[i]))
            return 0;
    for (size_t i = 0; i < SNAPSHOT_AI_ACTION_SLOTS; i++)
        if (!link(context, record + layout.candidates + i * sizeof(uintptr_t)))
            return 0;
    for (size_t i = 0; i < sizeof layout.callbacks / sizeof *layout.callbacks; i++)
        if (!callback(context, record + layout.callbacks[i]))
            return 0;
    return 1;
}

static inline int snapshot_ai_room_links(char* record, snapshot_ai_layout layout,
    int (*link)(void*, char*), void* context)
{
    for (size_t i = 0; i < sizeof layout.engaged / sizeof *layout.engaged; i++)
        if (!link(context, record + layout.engaged[i]))
            return 0;
    for (size_t i = 0; i < SNAPSHOT_AI_ROOM_REGISTRY; i++)
        if (!link(context, record + layout.registered + i * sizeof(uintptr_t)))
            return 0;
    return 1;
}

/* The roster and the room AI grid own their blocks in the game heap. The
 * references stored in these records can point into other actors' blocks,
 * into the scene data, or into a candidate within the same record. */
static inline int snapshot_ai_objects(char* arena, const char* head, size_t units,
    char* roster, char* room, uintptr_t base, snapshot_ai_layout layout, int active,
    int encode, int (*link)(void*, char*), int (*callback)(void*, char*), void* context)
{
    uintptr_t ids[SNAPSHOT_AI_ACTOR_SLOTS];
    for (size_t i = 0; i < SNAPSHOT_AI_ACTOR_SLOTS; i++) {
        if (!snapshot_heap_payload_id(roster + i * sizeof(uintptr_t), base, units, encode, &ids[i]))
            return 0;
        if (!active || !ids[i])
            continue;
        size_t j = 0;
        while (j < i && ids[j] != ids[i])
            j++;
        if (j != i)
            continue;
        if (snapshot_heap_payload_size(arena, head, units, ids[i]) < layout.actor_bytes ||
            !snapshot_ai_state_links(arena + ids[i] * VS_HEAP_UNIT, layout, link, callback, context))
            return 0;
    }
    uintptr_t grid;
    if (!snapshot_heap_payload_id(room, base, units, encode, &grid))
        return 0;
    return !active || !grid ||
        (snapshot_heap_payload_size(arena, head, units, grid) >= layout.room_bytes &&
            snapshot_ai_room_links(arena + grid * VS_HEAP_UNIT, layout, link, context));
}

#endif
