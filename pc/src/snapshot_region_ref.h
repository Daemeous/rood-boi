#ifndef ROOD_SNAPSHOT_REGION_REF_H
#define ROOD_SNAPSHOT_REGION_REF_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    uintptr_t base;
    size_t bytes;
    uint32_t id;
} snapshot_region_ref;

/* Stable named region ID and a byte position. Used only for fields their
 * owner identifies as pointers, never for unidentified words in an image. */
static inline int snapshot_region_pointer(char* field, const snapshot_region_ref* ranges,
    size_t count, int encode)
{
    if (sizeof(uintptr_t) != sizeof(uint64_t))
        return 0;
    uintptr_t native;
    memcpy(&native, field, sizeof native);
    if (!native)
        return 1;
    uint64_t value = native;
    uint32_t id = value >> 32;
    uint32_t offset = (uint32_t)value;
    for (size_t i = 0; i < count; i++) {
        const snapshot_region_ref* r = &ranges[i];
        if (encode) {
            if (native < r->base || native - r->base >= r->bytes || native - r->base > UINT32_MAX)
                continue;
            value = (uint64_t)r->id << 32 | (native - r->base);
            native = (uintptr_t)value;
        } else {
            if (id != r->id || offset >= r->bytes)
                continue;
            native = r->base + offset;
        }
        memcpy(field, &native, sizeof native);
        return 1;
    }
    return 0;
}

#endif
