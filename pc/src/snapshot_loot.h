#ifndef ROOD_SNAPSHOT_LOOT_H
#define ROOD_SNAPSHOT_LOOT_H

#include "psx_types.h"
#include "snapshot_heap.h"
#include <stdlib.h>

/* A loot node occupies its own reverse allocation. The ID names that
 * allocation's header; the next field links to the payload one unit later. */
#define LOOT_HEAP_UNITS (snapshot_heap_capacity() / VS_HEAP_UNIT - 1)
typedef struct {
    size_t size;
    size_t next;
} snapshot_loot_layout;

static inline uintptr_t snapshot_loot_id(uintptr_t address, uintptr_t base, int encode)
{
    if (!encode || !address)
        return address;
    if (address <= base || (address - base) % VS_HEAP_UNIT)
        return UINTPTR_MAX;
    return (address - base) / VS_HEAP_UNIT;
}

static inline int snapshot_loot_link(char* link, uintptr_t base, int encode, uintptr_t* id)
{
    uintptr_t value;
    if (snapshot_heap_payload_taken(link, 0, id))
        return 1;
    memcpy(&value, link, sizeof value);
    *id = snapshot_loot_id(value, base, encode);
    if (*id >= LOOT_HEAP_UNITS && snapshot_heap_payload_taken(link, 1, id))
        return 1;
    if (*id >= LOOT_HEAP_UNITS)
        return 0;
    value = encode || !*id ? *id : base + *id * VS_HEAP_UNIT;
    memcpy(link, &value, sizeof value);
    return 1;
}

/* The menu's alias can outlive the list, as can the owner while the title
 * or ending owns the arena. Translate those slots without following them. */
static inline int snapshot_loot_list(char* arena, const char* free_root, char* owner,
    char* menu_alias, uintptr_t base, snapshot_loot_layout layout, int active, int encode)
{
    uintptr_t id, ignored;
    if (!snapshot_loot_link(menu_alias, base, encode, &ignored)
        || !snapshot_loot_link(owner, base, encode, &id))
        return 0;
    if (!active || !id)
        return 1;

    /* The free list is in its serialized form in both directions. Record
     * allocation starts whose payload size could hold exactly a loot node. */
    size_t node_units = (layout.size + VS_HEAP_UNIT - 1) / VS_HEAP_UNIT + 1;
    snapshot_heap_links free_links;
    memcpy(&free_links, free_root, sizeof free_links);
    uintptr_t next_free = free_links.next;
    /* (a bit for each unit of the heap's current capacity: on the heap, as the capacity can grow) */
    unsigned char* starts = calloc((LOOT_HEAP_UNITS + 7) / 8, 1);
    int ok = starts != NULL;
    for (size_t index = 0; ok && index < LOOT_HEAP_UNITS;) {
        unsigned units;
        const char* header = arena + index * VS_HEAP_UNIT;
        memcpy(&units, header + offsetof(vs_main_HeapHeader, blockSz), sizeof units);
        if (!units || units > LOOT_HEAP_UNITS - index) {
            ok = 0;
            break;
        }
        if (index + 1 == next_free) {
            memcpy(&free_links, header, sizeof free_links);
            next_free = free_links.next;
        } else if (units == node_units) {
            starts[index / 8] |= 1u << (index % 8);
        }
        index += units;
    }
    ok = ok && next_free == UINTPTR_MAX;

    while (ok && id) {
        size_t index = id - 1;
        unsigned mask = 1u << (index % 8);
        if (!(starts[index / 8] & mask)) {
            ok = 0;
            break;
        }
        starts[index / 8] &= ~mask;
        char* next = arena + id * VS_HEAP_UNIT + layout.next;
        ok = snapshot_loot_link(next, base, encode, &id);
    }
    free(starts);
    return ok;
}

#undef LOOT_HEAP_UNITS
#endif
