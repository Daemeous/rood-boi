#ifndef ROOD_SNAPSHOT_EVENTS_H
#define ROOD_SNAPSHOT_EVENTS_H

#include <stdint.h>
#include <string.h>

typedef int (*snapshot_event_handler)(unsigned char*, short);
#define SNAPSHOT_EVENT_OPCODES (UINT8_MAX + 1)

_Static_assert(sizeof(uintptr_t) == sizeof(snapshot_event_handler),
    "event opcode IDs occupy the native dispatch entries");

/* A script byte identifies an entry in the battle module's dispatch table.
 * Rebind that opcode to the destination module's currently linked handler. */
static inline int snapshot_event_opcodes(char* image, const snapshot_event_handler* linked, int encode)
{
    for (size_t opcode = 0; opcode < SNAPSHOT_EVENT_OPCODES; opcode++) {
        char* entry = image + opcode * sizeof(*linked);
        uintptr_t id = opcode + 1;
        if (encode) {
            snapshot_event_handler handler;
            memcpy(&handler, entry, sizeof handler);
            if (handler != linked[opcode])
                return 0;
            memcpy(entry, &id, sizeof id);
        } else {
            uintptr_t saved;
            memcpy(&saved, entry, sizeof saved);
            if (saved != id)
                return 0;
            memcpy(entry, &linked[opcode], sizeof linked[opcode]);
        }
    }
    return 1;
}

#endif
