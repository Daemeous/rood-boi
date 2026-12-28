#ifndef ROOD_GAME_CD_QUEUE_H
#define ROOD_GAME_CD_QUEUE_H

#define VS_CD_QUEUE_COUNT 32

enum vs_main_CdQueueState {
    vs_main_CdQueueStateFree = 0,
    vs_main_CdQueueStateAllocated = 1, /* held: read when it was enqueued (no poll asks whether it is in) */
    vs_main_CdQueueStateDispatched = 7,
};

/* A disc read the game holds: its slot in the read pool and the slot's generation, so a handle kept past the slot's free names no
 * read (and a later read in the same slot is not taken for it). 0 is no read. A plain number: a save state holds it as it is. */
typedef unsigned int vs_main_DiscRead;
#define VS_DISC_READ_NONE 0u

/* A slot of the read pool (main.c). The read happens when it is enqueued, so a slot keeps no destination. */
typedef struct {
    short state;
    unsigned short generation; /* a handle's high bits; bumped at each allocation */
    int asset; /* the disc file the read is of (a catalog id, asset_catalog.c) */
    int sector; /* the read's first sector, counted from the file's start */
    int size;   /* bytes */
} vs_main_CdQueueSlot;

#endif
