#ifndef ROOD_SNAPSHOT_EVENTS_H
#define ROOD_SNAPSHOT_EVENTS_H

#include "psx_types.h"
#include "snapshot_heap.h"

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

/* The three persistent event allocations are installed together by INITBTL.
 * The alternate dispatch table is the only one with pointer-bearing bytes. */
static inline int snapshot_event_buffers(char* arena, const char* free_root,
    char* script, char* vibration, char* skip, uintptr_t base,
    const snapshot_event_handler* handlers, int active, int encode)
{
    const size_t units = snapshot_heap_capacity() / VS_HEAP_UNIT - 1;
    char* roots[] = { script, vibration, skip };
    const size_t minimum[] = { 0x1800, 0x80, SNAPSHOT_EVENT_OPCODES * sizeof(*handlers) };
    uintptr_t ids[3];
    for (size_t i = 0; i < sizeof roots / sizeof *roots; i++) {
        if (!snapshot_heap_payload_id(roots[i], base, units, encode, &ids[i]))
            return 0;
        if (active && ids[i] && snapshot_heap_payload_size(arena, free_root, units, ids[i]) < minimum[i])
            return 0;
    }
    return !active || !ids[2] ||
        snapshot_event_opcodes(arena + ids[2] * VS_HEAP_UNIT, handlers, encode);
}

#define SNAPSHOT_EVENT_THREADS 4
#define SNAPSHOT_EVENT_SCRIPT_STYLE_FIRST 9
#define SNAPSHOT_EVENT_SCRIPT_STYLES 7
#define SNAPSHOT_EVENT_VIBRATION_PATTERNS 8
#define SNAPSHOT_EVENT_SUBROUTINE_BYTES 132

/* A cursor can be in the regular script, a room's copied door script, or
 * the battle module's built-in subroutine. An inactive thread can retain
 * its cursor after the room script is freed. Arena offsets preserve those
 * positions without treating the inactive cursor as a live allocation. */
static inline int snapshot_event_cursor(char* field, uintptr_t heap, size_t heap_bytes,
    uintptr_t subroutine, int encode)
{
    const uintptr_t module_flag = UINTPTR_MAX / 2 + 1;
    uintptr_t value, none;
    if (snapshot_heap_payload_taken(field, 0, &none))
        return 1; /* (a restarted heap's scrub took it: an inactive thread's cursor goes to none, 0) */
    memcpy(&value, field, sizeof value);
    if (!value)
        return 1;
    if (encode) {
        if (value >= heap && value - heap < heap_bytes)
            value = value - heap + 1;
        else if (value >= subroutine && value - subroutine < SNAPSHOT_EVENT_SUBROUTINE_BYTES)
            value = module_flag | (value - subroutine);
        else
            return snapshot_heap_payload_taken(field, 1, &none);
    } else if (value & module_flag) {
        value &= ~module_flag;
        if (value >= SNAPSHOT_EVENT_SUBROUTINE_BYTES)
            return 0;
        value += subroutine;
    } else {
        if (value > heap_bytes)
            return 0;
        value = heap + value - 1;
    }
    memcpy(field, &value, sizeof value);
    return 1;
}

static inline int snapshot_event_cursors(char* array, size_t count, uintptr_t heap,
    size_t bytes, uintptr_t subroutine, int encode)
{
    for (size_t i = 0; i < count; i++)
        if (!snapshot_event_cursor(array + i * sizeof(uintptr_t), heap, bytes, subroutine, encode))
            return 0;
    return 1;
}

#endif
