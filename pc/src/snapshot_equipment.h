#ifndef ROOD_SNAPSHOT_EQUIPMENT_H
#define ROOD_SNAPSHOT_EQUIPMENT_H

#include "snapshot_heap.h"

#define SNAPSHOT_WEAPON_SLOTS 20
#define SNAPSHOT_COMMON_WEAPON_BUFFERS 2

typedef struct {
    size_t bytes;
    size_t offsets;
    size_t seq;
    size_t offsets_header_bytes;
    size_t common_offsets_bytes;
} snapshot_weapon_layout;

/* The weapon roster points into the owning actor allocation, or into a
 * menu's optional model storage. Different slots can share geometry. */
static inline int snapshot_weapon_models(char* arena, const char* free_root,
    char* slots, char* common_offsets, uintptr_t base, size_t units,
    snapshot_weapon_layout layout, int active, int encode)
{
    for (size_t i = 0; i < SNAPSHOT_COMMON_WEAPON_BUFFERS; i++) {
        uintptr_t id;
        if (!snapshot_heap_payload_id(common_offsets + i * sizeof(uintptr_t), base, units, encode, &id))
            return 0;
        if (active && id &&
            snapshot_heap_payload_size(arena, free_root, units, id) < layout.common_offsets_bytes)
            return 0;
    }

    size_t seen[SNAPSHOT_WEAPON_SLOTS];
    size_t seen_count = 0;
    for (size_t i = 0; i < SNAPSHOT_WEAPON_SLOTS; i++) {
        char* field = slots + i * sizeof(uintptr_t);
        uintptr_t saved, none;
        if (snapshot_heap_payload_taken(field, 0, &none))
            continue;
        memcpy(&saved, field, sizeof saved);
        if (!saved)
            continue;
        size_t offset = encode ? saved - base : saved - 1;
        if ((encode && saved < base) || offset >= units * VS_HEAP_UNIT) {
            if (snapshot_heap_payload_taken(field, 1, &none))
                continue; /* (a restarted heap's scrub took it) */
            return 0;
        }
        saved = encode ? offset + 1 : base + offset;
        memcpy(field, &saved, sizeof saved);
        if (!active)
            continue;

        size_t j = 0;
        while (j < seen_count && seen[j] != offset)
            j++;
        if (j != seen_count)
            continue;
        seen[seen_count++] = offset;
        if (snapshot_heap_payload_remaining(arena, free_root, units, offset) < layout.bytes)
            return 0;

        uintptr_t geometry, seq;
        if (!snapshot_heap_payload_id(arena + offset + layout.offsets, base, units, encode, &geometry) ||
            !snapshot_heap_payload_id(arena + offset + layout.seq, base, units, encode, &seq))
            return 0;
        if ((geometry && snapshot_heap_payload_size(arena, free_root, units, geometry) < layout.offsets_header_bytes) ||
            (seq && !snapshot_heap_payload_size(arena, free_root, units, seq)))
            return 0;
    }
    return 1;
}

#endif
