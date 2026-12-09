#ifndef ROOD_SNAPSHOT_ACTOR_H
#define ROOD_SNAPSHOT_ACTOR_H

#include "psx_types.h"
#include "snapshot_heap.h"

#define SNAPSHOT_ACTOR_SLOTS 16

typedef struct {
    size_t bytes;
    size_t next;
    size_t stats;
    size_t model;
    size_t equipment[2];
    size_t shape;
    size_t shape_bytes;
} snapshot_actor_layout;

typedef struct {
    uintptr_t id;
    size_t bytes;
} snapshot_actor_allocation;

static inline int snapshot_actor_id(char* field, uintptr_t base, size_t units, int encode, uintptr_t* id)
{
    uintptr_t value;
    memcpy(&value, field, sizeof value);
    *id = value;
    if (encode && value) {
        if (value <= base || (value - base) % VS_HEAP_UNIT)
            return 0;
        *id = (value - base) / VS_HEAP_UNIT;
    }
    if (*id >= units)
        return 0;
    value = encode || !*id ? *id : base + *id * VS_HEAP_UNIT;
    memcpy(field, &value, sizeof value);
    return 1;
}

static inline int snapshot_actor_relative(char* field, uintptr_t base, size_t bytes, int encode)
{
    uintptr_t value;
    memcpy(&value, field, sizeof value);
    if (!value)
        return 1;
    if (encode) {
        if (value < base || value - base >= bytes)
            return 0;
        value = value - base + 1;
    } else {
        if (value > bytes)
            return 0;
        value = base + value - 1;
    }
    memcpy(field, &value, sizeof value);
    return 1;
}

static inline size_t snapshot_shape_allocation(const char* arena, const char* free_root, size_t units, uintptr_t id)
{
    snapshot_heap_links free_links;
    memcpy(&free_links, free_root, sizeof free_links);
    for (size_t index = 0; index < units && index < id;) {
        const char* header = arena + index * VS_HEAP_UNIT;
        unsigned size;
        memcpy(&size, header + offsetof(vs_main_HeapHeader, blockSz), sizeof size);
        if (!size || size > units - index)
            return 0;
        if (index + 1 == free_links.next)
            memcpy(&free_links, header, sizeof free_links);
        else if (index + 1 == id)
            return (size - 1) * VS_HEAP_UNIT;
        index += size;
    }
    return 0;
}

static inline int snapshot_actor_model(char* arena, const char* free_root, size_t units,
    uintptr_t base, char* actor, snapshot_actor_allocation object, snapshot_actor_layout layout, int encode)
{
    char* field = actor + layout.model;
    uintptr_t start = base + object.id * VS_HEAP_UNIT;
    uintptr_t model;
    if (encode)
        memcpy(&model, field, sizeof model);
    if (!snapshot_actor_relative(field, start, object.bytes, encode))
        return 0;
    if (!encode)
        memcpy(&model, field, sizeof model);
    if (!model)
        return 1;
    size_t offset = model - start;
    if (object.bytes - offset < layout.shape + sizeof(uintptr_t))
        return 0;

    /* SHP payloads already keep their sections as relative file offsets. */
    uintptr_t id;
    return snapshot_actor_id(actor + offset + layout.shape, base, units, encode, &id)
        && (!id || snapshot_shape_allocation(arena, free_root, units, id) >= layout.shape_bytes);
}

/* The roster and player root may alias the same actor allocation. The model,
 * stats and equipment pointers in the actor header are interior links to
 * that allocation. The model's own links have separate owners. */
static inline int snapshot_actor_links(char* arena, const char* free_root, char* roster,
    char* player, uintptr_t base, snapshot_actor_layout layout, int active, int encode)
{
    size_t units = ROOD_HEAP_SIZE / VS_HEAP_UNIT - 1;
    snapshot_actor_allocation actors[SNAPSHOT_ACTOR_SLOTS + 1];
    size_t count = 0;
    for (size_t i = 0; i <= SNAPSHOT_ACTOR_SLOTS; i++) {
        char* field = i == SNAPSHOT_ACTOR_SLOTS ? player : roster + i * sizeof(uintptr_t);
        uintptr_t id;
        if (!snapshot_actor_id(field, base, units, encode, &id))
            return 0;
        if (!id)
            continue;
        size_t j = 0;
        while (j < count && actors[j].id != id)
            j++;
        if (j == count)
            actors[count++] = (snapshot_actor_allocation) { id, 0 };
    }
    if (!active || !count)
        return 1;

    snapshot_heap_links free_links;
    memcpy(&free_links, free_root, sizeof free_links);
    for (size_t index = 0; index < units;) {
        const char* header = arena + index * VS_HEAP_UNIT;
        unsigned size;
        memcpy(&size, header + offsetof(vs_main_HeapHeader, blockSz), sizeof size);
        if (!size || size > units - index)
            return 0;
        if (index + 1 == free_links.next) {
            memcpy(&free_links, header, sizeof free_links);
        } else {
            for (size_t i = 0; i < count; i++)
                if (actors[i].id == index + 1)
                    actors[i].bytes = (size - 1) * VS_HEAP_UNIT;
        }
        index += size;
    }
    if (free_links.next != UINTPTR_MAX)
        return 0;

    for (size_t i = 0; i < count; i++) {
        size_t offset = actors[i].id * VS_HEAP_UNIT;
        char* actor = arena + offset;
        uintptr_t next;
        if (actors[i].bytes < layout.bytes ||
            !snapshot_actor_id(actor + layout.next, base, units, encode, &next))
            return 0;
        if (next) {
            size_t j = 0;
            while (j < count && actors[j].id != next)
                j++;
            if (j == count)
                return 0;
        }
        if (!snapshot_actor_model(arena, free_root, units, base, actor, actors[i], layout, encode))
            return 0;
        const size_t inline_links[] = { layout.stats, layout.equipment[0], layout.equipment[1] };
        for (size_t j = 0; j < sizeof inline_links / sizeof *inline_links; j++)
            if (!snapshot_actor_relative(actor + inline_links[j], base + offset, actors[i].bytes, encode))
                return 0;
    }
    return 1;
}

#endif
