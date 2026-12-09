#ifndef ROOD_GAME_HEAP_H
#define ROOD_GAME_HEAP_H

typedef struct vs_main_HeapHeader {
    struct vs_main_HeapHeader* prev;
    struct vs_main_HeapHeader* next;
    unsigned int blockSz;
    int unkC;
} vs_main_HeapHeader;
/* The heap's unit: blockSz counts these, and a block's header is one. */
#define VS_HEAP_UNIT sizeof(vs_main_HeapHeader)

#endif
