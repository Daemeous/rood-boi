#ifndef ROOD_GAME_HEAP_H
#define ROOD_GAME_HEAP_H

/* A block's header. `kind` says what a handed-out block holds (game_heap_kinds.h): the allocation sets it from the
 * allocated type (VS_HEAP_NEW) or a named kind of bytes (VS_HEAP_BYTES), and a free block's is none. The original's
 * word here (unkC) had no reader or writer. A state from before the kinds holds none in every block. */
typedef struct vs_main_HeapHeader {
    struct vs_main_HeapHeader* prev;
    struct vs_main_HeapHeader* next;
    unsigned int blockSz;
    unsigned int kind;
} vs_main_HeapHeader;
/* The heap's unit: blockSz counts these, and a block's header is one. */
#define VS_HEAP_UNIT sizeof(vs_main_HeapHeader)

#include "game_heap_kinds.h"

/* A block of `size` bytes holding `kind` (main.c): from the heap's start, or (R) from its end. */
void* vs_main_allocHeapKind(unsigned int size, unsigned int kind);
void* vs_main_allocHeapKindR(unsigned int size, unsigned int kind);
/* A kind's name (none: 0, an id no entry has: NULL). */
const char* vs_main_heapKindName(unsigned int kind);
/* What a kind's blocks hold: VS_HEAP_HOLDS_plain or _pointers (0: none, or an id no entry has). */
unsigned int vs_main_heapKindHolds(unsigned int kind);

/* A block holding one T (or n), its kind T's own entry: a type with no entry fails the build. The result is a T*, so a
 * site that keeps it as another type does not build either (-Werror=incompatible-pointer-types). */
#define VS_HEAP_NEW(T) ((T*)vs_main_allocHeapKind(sizeof(T), VS_HEAP_KIND_##T))
#define VS_HEAP_NEW_R(T) ((T*)vs_main_allocHeapKindR(sizeof(T), VS_HEAP_KIND_##T))
#define VS_HEAP_ARRAY(T, n) ((T*)vs_main_allocHeapKind(sizeof(T) * (n), VS_HEAP_KIND_##T))
#define VS_HEAP_ARRAY_R(T, n) ((T*)vs_main_allocHeapKindR(sizeof(T) * (n), VS_HEAP_KIND_##T))
/* A T whose block is longer than the type (a record with its trailing room, a file read into its header's type). */
#define VS_HEAP_SIZED(T, size) ((T*)vs_main_allocHeapKind((size), VS_HEAP_KIND_##T))
#define VS_HEAP_SIZED_R(T, size) ((T*)vs_main_allocHeapKindR((size), VS_HEAP_KIND_##T))
/* Bytes of a named kind with no type of their own (a file, a text buffer, a primitive buffer). */
#define VS_HEAP_BYTES(kind, size) vs_main_allocHeapKind((size), VS_HEAP_KIND_##kind)
#define VS_HEAP_BYTES_R(kind, size) vs_main_allocHeapKindR((size), VS_HEAP_KIND_##kind)

#endif
