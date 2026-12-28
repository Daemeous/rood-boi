/* Save states (snapshot.c). */
#ifndef PC_SNAPSHOT_H
#define PC_SNAPSHOT_H
/* A host unit's static that is game state after all (its value ends up in
 * guest memory, e.g. a counter written into the game's packets): saved and
 * restored with the game's own statics (the section rood_state_data; on
 * Windows the grouped .data$rood.state.m between snapshot.c's markers, so
 * give it an initialiser: it must not be a .bss). */
#ifdef _WIN32
#define PC_SAVED_STATE __attribute__((section(".data$rood.state.m")))
#else
#define PC_SAVED_STATE __attribute__((section("rood_state_data")))
#endif

/* pc_snapshot_point's answer when the game is outside the field wait (the title's and a load's moments, D4): no state is
 * taken there, and a caller that saves for the session tries again at the next vsync. The error text says so. */
#define PC_SNAPSHOT_NOT_NOW (-2)
#define PC_SNAPSHOT_NOT_HERE "not at the field wait: a state is taken where the field waits (not mid-title or mid-load)"

/* A saved static its owner identifies as `count` native pointers (into the heap, the port arena or the saved
 * statics; null allowed): a state file holds each as a named region and an offset, so it resumes with the arenas
 * elsewhere. One line beside the static, at file scope:
 *     static mcdata_t* _mcData;
 *     PC_SNAPSHOT_POINTERS(_mcData, 1);
 * PC_SNAPSHOT_FIELD_POINTERS: a pointer member of `count` structs, `stride` bytes apart (the first's member).
 * PC_SNAPSHOT_FIELD_IDS_OR_POINTERS: the same for a member of `count` structs, `stride` bytes apart.
 * PC_SNAPSHOT_ID_OR_POINTER: a word that holds either a small id or an address (its owner says which by what it
 * stores, as a sound command's argument): an address in a saved region is encoded, any other value kept.
 * snapshot.c walks the list (the section between its markers). Only for fields that are pointers: a number is never
 * encoded by its value alone (the census, RPC snapshot census, finds the pointers that lack a line). */
typedef struct {
    const void* field;
    unsigned count, stride, id_or_pointer;
} __attribute__((aligned(32))) pc_snapshot_pointer_field; /* (its size is its alignment: the compiler may align each entry to 32,
                                                            * and the walk steps by the size) */
#ifdef _WIN32
#define PC_SNAPSHOT_POINTER_SECTION ".roodptr$m" /* (kept by build_boot.py's rood_pointers.ld: --gc-sections drops it otherwise) */
#else
#define PC_SNAPSHOT_POINTER_SECTION "rood_pointer_fields"
#endif
#define PC_SNAPSHOT_POINTER_LINE(first, n, stride, either, k) PC_SNAPSHOT_POINTER_NAMED(first, n, stride, either, k)
#define PC_SNAPSHOT_POINTER_NAMED(first, n, stride, either, k) \
    __attribute__((used, section(PC_SNAPSHOT_POINTER_SECTION))) static const pc_snapshot_pointer_field \
        pc_snapshot_pointer_##k = { &(first), (n), (stride), (either) }
#define PC_SNAPSHOT_POINTERS(var, n) PC_SNAPSHOT_POINTER_LINE(var, n, sizeof(void*), 0, __COUNTER__)
#define PC_SNAPSHOT_FIELD_POINTERS(first, n, stride) PC_SNAPSHOT_POINTER_LINE(first, n, stride, 0, __COUNTER__)
#define PC_SNAPSHOT_ID_OR_POINTER(var) PC_SNAPSHOT_POINTER_LINE(var, 1, sizeof(void*), 1, __COUNTER__)
#define PC_SNAPSHOT_FIELD_IDS_OR_POINTERS(first, n, stride) PC_SNAPSHOT_POINTER_LINE(first, n, stride, 1, __COUNTER__)
#endif
