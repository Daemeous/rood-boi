#ifndef ROOD_GAME_CD_QUEUE_H
#define ROOD_GAME_CD_QUEUE_H

#define VS_CD_QUEUE_COUNT 32

enum vs_main_CdQueueState {
    vs_main_CdQueueStateFree = 0,
    vs_main_CdQueueStateAllocated = 1,
    vs_main_CdQueueStateReading = 2,
    vs_main_CdQueueStateEnqueued = 3,
    vs_main_CdQueueStateLoaded = 4,
    vs_main_CdQueueStateDispatched = 7,
};

typedef struct {
    short state;
    int asset; /* the disc file the read is of (a catalog id, asset_catalog.c) */
    int sector; /* the read's first sector, counted from the file's start */
    int size;   /* bytes */
    int when;   /* the queue pass the slot is read at (Enqueued) or becomes Loaded at (Reading); passes are counted by main.c */
    int module; /* the overlay module the file is (pc_overlay_module_of: row + 1), 0 for any other file */
    void* dest; /* where the read goes (the game's buffer, or an overlay slot's token) */
} vs_main_CdQueueSlot;

#endif
