#ifndef ROOD_SNAPSHOT_ACTOR_H
#define ROOD_SNAPSHOT_ACTOR_H

#include "psx_types.h"
#include "snapshot_heap.h"

#define SNAPSHOT_ACTOR_SLOTS 16
#define SNAPSHOT_ACTOR_ANIMATION_LINKS 9

typedef struct {
    size_t bytes;
    size_t next;
    size_t stats;
    size_t model;
    size_t equipment[2];
    size_t shape;
    size_t shape_bytes;
    size_t animation[SNAPSHOT_ACTOR_ANIMATION_LINKS];
    size_t allegiance;
    size_t second_part; /* in a two-part enemy's block (kind two_part_actor): its second part's object, a model */
    size_t object_region; /* the room an object takes in a block of objects (VS_OBJECT_REGION) */
} snapshot_actor_layout;

typedef struct {
    uintptr_t id;
    size_t bytes;
} snapshot_actor_allocation;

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

/* Battle actors embed this record, while menu previews allocate it separately. */
static inline int snapshot_actor_model_data(char* arena, const char* free_root, size_t units,
    uintptr_t base, char* model, size_t bytes, snapshot_actor_layout layout, int full, int encode)
{
    if (bytes < layout.shape + sizeof(uintptr_t))
        return 0;

    /* SHP payloads already keep their sections as relative file offsets. */
    uintptr_t id;
    if (!snapshot_heap_payload_id(model + layout.shape, base, units, encode, &id) ||
        (id && snapshot_heap_payload_size(arena, free_root, units, id) < layout.shape_bytes))
        return 0;
    if (!full)
        return 1;

    /* Animation sequences may be shared between actors. Their pose event
     * cursors can be unaligned and can outlive the sequence after a swap. */
    for (size_t i = 0; i < SNAPSHOT_ACTOR_ANIMATION_LINKS; i++) {
        size_t link = layout.animation[i];
        if (bytes < link + sizeof(uintptr_t) ||
            !snapshot_actor_relative(model + link, base, units * VS_HEAP_UNIT, encode))
            return 0;
    }
    return 1;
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

    /* An auxiliary actor holds the instance and eight matrices. */
    uint16_t allegiance;
    memcpy(&allegiance, actor + layout.allegiance, sizeof allegiance);
    return snapshot_actor_model_data(arena, free_root, units, base, actor + offset,
        object.bytes - offset, layout, !(allegiance & 0x10), encode);
}

/* The roster, the player root and a room's pending spawns (an enemy's, vs_actors_spawnRoomEnemy, and an object's waiting
 * for its data slot, vs_field_spawnRoomActors) may alias the same actor allocation. The model,
 * stats and equipment pointers in the actor header are interior links to
 * that allocation. The model's own links have separate owners. */
static inline int snapshot_actor_links(char* arena, const char* free_root, char* roster,
    char* player, char* pending, char* pending_object, uintptr_t base, snapshot_actor_layout layout, int active, int encode)
{
    size_t units = snapshot_heap_capacity() / VS_HEAP_UNIT - 1;
    snapshot_actor_allocation actors[SNAPSHOT_ACTOR_SLOTS + 3];
    size_t count = 0;
    for (size_t i = 0; i <= SNAPSHOT_ACTOR_SLOTS + 2; i++) {
        char* field = i < SNAPSHOT_ACTOR_SLOTS ? roster + i * sizeof(uintptr_t)
            : i == SNAPSHOT_ACTOR_SLOTS        ? player
            : i == SNAPSHOT_ACTOR_SLOTS + 1    ? pending
                                               : pending_object;
        uintptr_t id;
        if (!snapshot_heap_payload_id(field, base, units, encode, &id))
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
            !snapshot_heap_payload_id(actor + layout.next, base, units, encode, &next))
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
        /* A two-part enemy's block (vs_actors_spawnRoomEnemy) holds, where another enemy's weapon records are, its second
         * part's object: a model like the actor's own (its shape, sequences and pose scripts). */
        unsigned kind;
        memcpy(&kind, actor - VS_HEAP_UNIT + offsetof(vs_main_HeapHeader, kind), sizeof kind);
        if (kind == VS_HEAP_KIND_two_part_actor &&
            (actors[i].bytes < layout.second_part ||
                !snapshot_actor_model_data(arena, free_root, units, base, actor + layout.second_part,
                    actors[i].bytes - layout.second_part, layout, 1, encode)))
            return 0;
        const size_t inline_links[] = { layout.stats, layout.equipment[0], layout.equipment[1] };
        for (size_t j = 0; j < sizeof inline_links / sizeof *inline_links; j++)
            if (!snapshot_actor_relative(actor + inline_links[j], base + offset, actors[i].bytes, encode))
                return 0;
    }
    return 1;
}

#endif
