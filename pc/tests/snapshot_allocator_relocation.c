/* Loaded by snapshot_resume_smoke.py in separate source and destination processes. */
#define _GNU_SOURCE
#include "pc/src/snapshot_heap.h"
#include "pc/src/psx_types.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

static void* map_at(uintptr_t address, size_t size)
{
    void* mapping = mmap((void*)address, size, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    assert(mapping == (void*)address);
    return mapping;
}

int main(int argc, char** argv)
{
    assert(argc == 6); /* heap base, sentinel, image, the heap's capacity (the state's header), the heap chunk's bytes (its used extent) */
    uintptr_t base = strtoull(argv[1], NULL, 16);
    uintptr_t head = strtoull(argv[2], NULL, 16);
    size_t capacity = strtoull(argv[4], NULL, 16), bytes = strtoull(argv[5], NULL, 16);
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    size_t mapped = (capacity + page - 1) & ~(page - 1);
    assert(capacity >= ROOD_HEAP_ORIGINAL && bytes <= mapped);
    size_t units = capacity / VS_HEAP_UNIT - 1;
    char* arena = map_at(base, mapped); /* (zero past the used extent, as a resume leaves it) */
    map_at(head & ~(uintptr_t)(page - 1), page);
    vs_main_HeapHeader* root = (void*)head;

    FILE* file = fopen(argv[3], "rb");
    assert(file && fread(arena, bytes, 1, file) == 1);
    assert(fread(root, sizeof(*root), 1, file) == 1);
    assert(fclose(file) == 0);
    assert(snapshot_heap_list(arena, (char*)root, units, base, head, 0));

    const vs_main_HeapHeader* next_free = root->next;
    const vs_main_HeapHeader* prev = root;
    for (size_t index = 0; index < units;) {
        const vs_main_HeapHeader* node = (const void*)(arena + index * VS_HEAP_UNIT);
        assert(node->blockSz && node->blockSz <= units - index);
        int is_free = node == next_free;
        if (is_free) {
            assert(node->prev == prev);
            prev = node;
            next_free = node->next;
        }
        printf("block %zu size %u %s\n", index + 1, node->blockSz,
            is_free ? "free" : "occupied");
        index += node->blockSz;
    }
    assert(next_free == root && prev == root->prev);
    return 0;
}
