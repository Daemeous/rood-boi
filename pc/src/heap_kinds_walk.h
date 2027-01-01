#ifndef ROOD_HEAP_KINDS_WALK_H
#define ROOD_HEAP_KINDS_WALK_H

#include <stddef.h>

/* The heap walked by kind (pc/src/game_heap_kinds.h), on an image of it: a save's, its codecs done, or a loaded
 * state's, its links still encoded (snapshot.c). Each walk returns NULL when the heap may be saved or loaded, else its
 * reason, written to `why`. */

/* A range a word may point into, each one placed by the system where a process loads it: the saved regions (the heap,
 * the port's region, the statics, the overlays' data), the game stack and the image (those in an image that does not
 * move left out: heap_walk_image_moves). A raw word into any of them points at the saving process's copy after a
 * resume elsewhere. */
typedef struct {
    const char* start;
    size_t size;
    const char* name;
} heap_walk_range;

/* Whether the image whose headers start at `image` (an ELF or a PE file's) is placed by the system where it loads
 * (ELF ET_DYN; PE with DYNAMIC_BASE and its relocations kept), and so moves between processes. A position-dependent
 * executable (ELF ET_EXEC: the split host, linked at fixed addresses; PE without DYNAMIC_BASE) sits at its link
 * address in every process: a raw word into it reads the same after a resume elsewhere, and small numbers, such as
 * 16 MiB from four bytes of an actor's grip, fall in its low range. Headers of neither kind: it moves. */
int heap_walk_image_moves(const char* image);

/* What each kind holds: VS_HEAP_HOLDS_plain or _pointers; 0 for none or an id no kind has (a retired one too). */
unsigned heap_walk_kind_holds(unsigned kind);
/* A kind's name ("?" for an id no kind has). */
const char* heap_walk_kind_name(unsigned kind);
/* Whether a kind's type declares the 8 bytes at `at` of its block as numbers, each shorter than an address
 * (heap_kind_numbers.h). Two of them can read as one: a particle's mass, gravity scale and x, with the image placed there. */
int heap_walk_numbers_at(unsigned kind, size_t at);

/* A save's heap (`extent` bytes): every block not marked in `is_free` (a bit per unit: the unit of a free block's
 * header) has a kind of the table, and no block of a pointers kind holds an 8-aligned word into one of `targets`, but
 * for words its type declares as numbers shorter than an address (heap_kind_numbers.h): those only read as one. A word of
 * a type's byte array, past the type's end or of a kind of bytes has no such declaration, and is looked at. */
const char* heap_kinds_walk_saved(const char* heap, size_t extent, const unsigned char* is_free,
    const heap_walk_range* targets, int count, char* why, size_t size);

/* A loaded state's heap: its free list, from `free_root` (prev and next, block ids: a block's payload id is its
 * header's unit + 1, the list's end UINTPTR_MAX), holds the free blocks, and every other block has a kind of the
 * table. A list that does not reach its end is not this walk's to refuse (the allocator links' check names it). */
const char* heap_kinds_walk_loaded(const char* heap, size_t extent, const void* free_root, char* why, size_t size);

#endif
