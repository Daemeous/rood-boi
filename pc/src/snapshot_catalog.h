#ifndef ROOD_SNAPSHOT_CATALOG_H
#define ROOD_SNAPSHOT_CATALOG_H

#include "game_cd_queue.h"
#include <stdint.h>
#include <string.h>

typedef struct {
    int count;
    const char* (*path)(int);
} snapshot_catalog;

static inline uint32_t snapshot_catalog_id(const char* path)
{
    uint32_t hash = 2166136261u;
    for (; *path; path++)
        hash = (hash ^ (unsigned char)*path) * 16777619u;
    /* Zero denotes an absent reference. */
    return hash % UINT32_MAX + 1;
}

static inline int snapshot_catalog_row(snapshot_catalog catalog, uint32_t id)
{
    int found = -1;
    for (int i = 0; i < catalog.count; i++) {
        const char* path = catalog.path(i);
        if (!path || snapshot_catalog_id(path) != id)
            continue;
        if (found >= 0)
            return -1;
        found = i;
    }
    return found;
}

/* The asset index is zero-based, while the module index is one-based. */
static inline int snapshot_catalog_link(int* value, snapshot_catalog catalog, int index_base, int encode)
{
    uint32_t id;
    int missing = index_base - 1;
    _Static_assert(sizeof id == sizeof *value, "asset IDs occupy the native queue fields");
    if (encode) {
        if (*value == missing) {
            id = 0;
        } else {
            if (*value < index_base || *value - index_base >= catalog.count)
                return 0;
            int row = *value - index_base;
            const char* path = catalog.path(row);
            if (!path)
                return 0;
            id = snapshot_catalog_id(path);
            if (snapshot_catalog_row(catalog, id) != row)
                return 0;
        }
        memcpy(value, &id, sizeof id);
        return 1;
    }
    memcpy(&id, value, sizeof id);
    if (!id) {
        *value = missing;
        return 1;
    }
    int row = snapshot_catalog_row(catalog, id);
    if (row < 0)
        return 0;
    *value = row + index_base;
    return 1;
}

static inline int snapshot_queue_catalog(char* image, snapshot_catalog assets, snapshot_catalog modules, int encode)
{
    vs_main_CdQueueSlot requests[VS_CD_QUEUE_COUNT];
    memcpy(requests, image, sizeof requests);
    for (size_t i = 0; i < VS_CD_QUEUE_COUNT; i++) {
        vs_main_CdQueueSlot* request = &requests[i];
        if (request->state == vs_main_CdQueueStateFree)
            continue;
        if (!snapshot_catalog_link(&request->asset, assets, 0, encode) ||
            !snapshot_catalog_link(&request->module, modules, 1, encode))
            return 0;
    }
    memcpy(image, requests, sizeof requests);
    return 1;
}

#endif
