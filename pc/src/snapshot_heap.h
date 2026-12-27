#ifndef ROOD_SNAPSHOT_HEAP_H
#define ROOD_SNAPSHOT_HEAP_H

#include "game_heap.h"
#include "psx_types.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* A link identifies a header by its one-based heap unit, or the named list
 * head. Zero is reserved for a list that has yet to be initialized. */
#define HEAP_HEAD_ID UINTPTR_MAX

/* The heap's capacity (main.c vs_main_heapCapacity, game state). Weak: the studio links the snapshot code without the game. */
extern unsigned int vs_main_heapCapacity __attribute__((weak));
static inline size_t snapshot_heap_capacity(void)
{
    return &vs_main_heapCapacity ? vs_main_heapCapacity : ROOD_HEAP_ORIGINAL;
}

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

/* Set while snapshot.c scrubs the heap's old places (scrub_old_heap): each payload link is shown to it before it is
 * read (refused 0) and again if it does not encode (refused 1); a link it takes (1) is read as none, so the walk goes
 * on and finds every one. (static: snapshot.c's own.) */
static _Thread_local int (*snapshot_heap_scrub)(char* field, int refused);

static inline int snapshot_heap_payload_taken(char* field, int refused, uintptr_t* id)
{
    if (!snapshot_heap_scrub || !snapshot_heap_scrub(field, refused))
        return 0;
    const uintptr_t none = 0;
    memcpy(field, &none, sizeof none);
    *id = 0;
    return 1;
}

static inline int snapshot_heap_payload_id(char* field, uintptr_t base, size_t units, int encode, uintptr_t* id)
{
    uintptr_t value;
    if (snapshot_heap_payload_taken(field, 0, id))
        return 1;
    memcpy(&value, field, sizeof value);
    *id = value;
    if (encode && value) {
        if (value <= base || (value - base) % VS_HEAP_UNIT)
            return snapshot_heap_payload_taken(field, 1, id);
        *id = (value - base) / VS_HEAP_UNIT;
    }
    if (*id >= units)
        return snapshot_heap_payload_taken(field, 1, id);
    value = encode || !*id ? *id : base + *id * VS_HEAP_UNIT;
    memcpy(field, &value, sizeof value);
    return 1;
}

static inline size_t snapshot_heap_payload_size(const char* arena, const char* free_root, size_t units, uintptr_t id)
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

/* Bytes remaining at an interior pointer into a live allocation. The free
 * list is in ID form, and has already been checked. An allocation header
 * or a pointer into a free block has no readable payload. */
static inline size_t snapshot_heap_payload_remaining(const char* arena, const char* free_root,
    size_t units, size_t offset)
{
    snapshot_heap_links free_links;
    memcpy(&free_links, free_root, sizeof free_links);
    for (size_t index = 0; index < units && index * VS_HEAP_UNIT <= offset;) {
        const char* header = arena + index * VS_HEAP_UNIT;
        unsigned size;
        memcpy(&size, header + offsetof(vs_main_HeapHeader, blockSz), sizeof size);
        if (!size || size > units - index)
            return 0;
        if (index + 1 == free_links.next)
            memcpy(&free_links, header, sizeof free_links);
        else if ((index + 1) * VS_HEAP_UNIT <= offset && offset < (index + size) * VS_HEAP_UNIT)
            return (index + size) * VS_HEAP_UNIT - offset;
        index += size;
    }
    return 0;
}

#undef HEAP_HEAD_ID
#endif
