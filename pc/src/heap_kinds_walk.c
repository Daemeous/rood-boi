/* The heap walked by kind on an image of it (heap_kinds_walk.h): snapshot.c's save and load checks, and their probe. */
#include "heap_kinds_walk.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "game_heap.h"
#ifdef VS_BIG_INVENTORY
#include "heap_kind_numbers_bag.h" /* (the bigger bag: a longer MenuHeap) */
#else
#include "heap_kind_numbers.h"
#endif

int heap_walk_numbers_at(unsigned kind, size_t at)
{
    static const struct { unsigned short first, stride; } shapes[] = {
#define NUMBER_SHAPE(name, first, stride) [VS_HEAP_KIND_##name] = { first, stride },
        VS_HEAP_NUMBER_SHAPES(NUMBER_SHAPE)
#undef NUMBER_SHAPE
    };
    static const struct { unsigned short kind, at, bytes; } runs[] = {
#define NUMBER_RUN(name, at, bytes) { VS_HEAP_KIND_##name, at, bytes },
        VS_HEAP_NUMBER_RUNS(NUMBER_RUN)
#undef NUMBER_RUN
    };
    if (kind >= sizeof shapes / sizeof *shapes)
        return 0;
    if (at >= shapes[kind].first) {
        if (!shapes[kind].stride)
            return 0; /* (past the type: no declaration says what it is) */
        at = shapes[kind].first + (at - shapes[kind].first) % shapes[kind].stride;
    }
    for (size_t i = 0; i < sizeof runs / sizeof *runs; i++)
        if (runs[i].kind == kind && at >= runs[i].at && at + 8 <= (size_t)runs[i].at + runs[i].bytes)
            return 1;
    return 0;
}

unsigned heap_walk_kind_holds(unsigned kind)
{
    static const unsigned char holds[] = {
#define WALK_KIND_HOLDS(name, id, what_holds, what) [id] = VS_HEAP_HOLDS_##what_holds,
        VS_HEAP_KINDS(WALK_KIND_HOLDS)
#undef WALK_KIND_HOLDS
    };
    return kind < sizeof holds ? holds[kind] : 0;
}

const char* heap_walk_kind_name(unsigned kind)
{
    static const char* const names[] = {
#define WALK_KIND_NAME(name, id, what_holds, what) [id] = #name,
        VS_HEAP_KINDS(WALK_KIND_NAME)
#undef WALK_KIND_NAME
    };
    return kind < sizeof names / sizeof *names && names[kind] ? names[kind] : "?";
}

/* A header's block size and kind. */
static void header_at(const char* heap, size_t index, unsigned* bsize, unsigned* kind)
{
    memcpy(bsize, heap + index * VS_HEAP_UNIT + offsetof(vs_main_HeapHeader, blockSz), sizeof *bsize);
    memcpy(kind, heap + index * VS_HEAP_UNIT + offsetof(vs_main_HeapHeader, kind), sizeof *kind);
}

int heap_walk_image_moves(const char* image)
{
    uint16_t u16;
    uint32_t u32;
    if (!memcmp(image, "\x7f" "ELF", 4)) {
        memcpy(&u16, image + 16, sizeof u16); /* (e_type) */
        return u16 != 2;                      /* (ET_EXEC) */
    }
    if (!memcmp(image, "MZ", 2)) {
        memcpy(&u32, image + 0x3C, sizeof u32); /* (e_lfanew: the PE signature, the COFF header, the optional one) */
        const char* pe = image + u32;
        if (memcmp(pe, "PE\0\0", 4))
            return 1;
        memcpy(&u16, pe + 4 + 18, sizeof u16); /* (Characteristics) */
        const int stripped = u16 & 0x0001;     /* (IMAGE_FILE_RELOCS_STRIPPED) */
        memcpy(&u16, pe + 4 + 20 + 70, sizeof u16); /* (DllCharacteristics: at 70 in PE32 and PE32+ alike) */
        return !stripped && (u16 & 0x0040);         /* (IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE) */
    }
    return 1;
}

const char* heap_kinds_walk_saved(const char* heap, size_t extent, const unsigned char* is_free,
    const heap_walk_range* targets, int count, char* why, size_t size)
{
    const size_t units = extent / VS_HEAP_UNIT;
    uintptr_t low = UINTPTR_MAX, high = 0; /* (the places' bounds: most words, small numbers and encoded links, fall
                                            * outside them, and the ranges are not looked at) */
    for (int t = 0; t < count; t++)
        if (targets[t].size) {
            low = (uintptr_t)targets[t].start < low ? (uintptr_t)targets[t].start : low;
            const uintptr_t end = (uintptr_t)targets[t].start + targets[t].size;
            high = end > high ? end : high;
        }
    for (size_t index = 0; index < units;) {
        unsigned bsize, kind;
        header_at(heap, index, &bsize, &kind);
        if (!bsize || bsize > units - index)
            break; /* (the used extent's end: its last free block's header) */
        if (!(is_free && is_free[index / 8] & (1u << (index % 8)))) {
            const unsigned holds = heap_walk_kind_holds(kind);
            if (!holds) {
                snprintf(why, size, "a heap block (unit %zu) of %s kind %u", index, kind ? "an unknown" : "no", kind);
                return why;
            }
            if (holds == VS_HEAP_HOLDS_pointers) {
                const char* payload = heap + (index + 1) * VS_HEAP_UNIT;
                const size_t bytes = (size_t)(bsize - 1) * VS_HEAP_UNIT;
                for (size_t at = 0; at + 8 <= bytes; at += 8) { /* (a pointer of a pointers kind is 8-aligned: its type's
                                                                  * layout, or its writer's for a kind of bytes) */
                    uintptr_t word;
                    memcpy(&word, payload + at, sizeof word);
                    if (word < low || word >= high)
                        continue;
                    for (int t = 0; t < count; t++)
                        if (word >= (uintptr_t)targets[t].start && word - (uintptr_t)targets[t].start < targets[t].size) {
                            if (heap_walk_numbers_at(kind, at))
                                break;
                            snprintf(why, size, "a %s block (unit %zu) holds a raw address at +%#zx (%#jx, into the %s): "
                                "no codec encoded it", heap_walk_kind_name(kind), index, at,
                                (uintmax_t)(word - (uintptr_t)targets[t].start), targets[t].name);
                            return why;
                        }
                }
            }
        }
        index += bsize;
    }
    return NULL;
}

const char* heap_kinds_walk_loaded(const char* heap, size_t extent, const void* free_root, char* why, size_t size)
{
    uintptr_t links[2]; /* (prev, next) */
    memcpy(links, free_root, sizeof links);
    const size_t units = extent / VS_HEAP_UNIT;
    const char* result = NULL;
    for (size_t index = 0; index < units;) {
        unsigned bsize, kind;
        header_at(heap, index, &bsize, &kind);
        if (!bsize || bsize > units - index)
            break;
        if (index + 1 == links[1])
            memcpy(links, heap + index * VS_HEAP_UNIT, sizeof links);
        else if (!result && !heap_walk_kind_holds(kind)) {
            snprintf(why, size, "the state's heap has a block (unit %zu) of %s kind %u", index, kind ? "an unknown" : "no", kind);
            result = why;
        }
        index += bsize;
    }
    /* A free list that does not end at its last block is the allocator links' to refuse (memory_links, by its own
     * reason): a block it skipped is a free block, not one of no kind. */
    return links[1] == UINTPTR_MAX ? result : NULL;
}
