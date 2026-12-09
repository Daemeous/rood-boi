#ifndef ROOD_SNAPSHOT_HEAP_H
#define ROOD_SNAPSHOT_HEAP_H

#include "game_heap.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* A link identifies a header by its one-based heap unit, or the named list
 * head. Zero is reserved for a list that has yet to be initialized. */
#define HEAP_HEAD_ID UINTPTR_MAX

typedef struct {
    uintptr_t prev;
    uintptr_t next;
} snapshot_heap_links;

_Static_assert(sizeof(snapshot_heap_links) == offsetof(vs_main_HeapHeader, blockSz),
    "snapshot heap links must occupy the allocator's pointer fields");

static inline uintptr_t snapshot_heap_link(uintptr_t value, uintptr_t base,
    uintptr_t head, size_t units, int encode)
{
    if (!encode)
        return value <= units || value == HEAP_HEAD_ID ? value : 0;
    if (value == head)
        return HEAP_HEAD_ID;
    if (value < base || (value - base) % VS_HEAP_UNIT != 0)
        return 0;
    uintptr_t index = (value - base) / VS_HEAP_UNIT;
    return index < units ? index + 1 : 0;
}

static inline uintptr_t snapshot_heap_address(uintptr_t id, uintptr_t base, uintptr_t head)
{
    return id == HEAP_HEAD_ID ? head : base + (id - 1) * VS_HEAP_UNIT;
}

/* Work on private images. Only the headers in the free list have live link
 * fields. Bytes in occupied blocks and in free-block payloads are opaque. */
static inline int snapshot_heap_list_transform(char* arena, char* root, size_t units,
    uintptr_t base, uintptr_t head, int encode, int rewrite)
{
    snapshot_heap_links links;
    memcpy(&links, root, sizeof links);
    if (!links.prev && !links.next)
        return 1;

    uintptr_t first = snapshot_heap_link(links.next, base, head, units, encode);
    uintptr_t last = snapshot_heap_link(links.prev, base, head, units, encode);
    if (!first || !last)
        return 0;

    uintptr_t prev = HEAP_HEAD_ID;
    size_t end = 0;
    for (uintptr_t id = first; id != HEAP_HEAD_ID;) {
        size_t index = id - 1;
        char* node = arena + index * VS_HEAP_UNIT;
        unsigned size;
        memcpy(&links, node, sizeof links);
        memcpy(&size, node + offsetof(vs_main_HeapHeader, blockSz), sizeof size);
        uintptr_t back = snapshot_heap_link(links.prev, base, head, units, encode);
        uintptr_t next = snapshot_heap_link(links.next, base, head, units, encode);
        if (back != prev || !next || index < end || !size || size > units - index)
            return 0;
        end = index + size;
        if (rewrite) {
            links.prev = encode ? prev : snapshot_heap_address(prev, base, head);
            links.next = encode ? next : snapshot_heap_address(next, base, head);
            memcpy(node, &links, sizeof links);
        }
        prev = id;
        id = next;
    }
    if (prev != last)
        return 0;
    if (rewrite) {
        links.prev = encode ? last : snapshot_heap_address(last, base, head);
        links.next = encode ? first : snapshot_heap_address(first, base, head);
        memcpy(root, &links, sizeof links);
    }
    return 1;
}

static inline int snapshot_heap_list(char* arena, char* root, size_t units,
    uintptr_t base, uintptr_t head, int encode)
{
    return snapshot_heap_list_transform(arena, root, units, base, head, encode, 1);
}

static inline int snapshot_heap_list_check(char* arena, char* root, size_t units)
{
    return snapshot_heap_list_transform(arena, root, units, 0, 0, 0, 0);
}

#undef HEAP_HEAD_ID
#endif
