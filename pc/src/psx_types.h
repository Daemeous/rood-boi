/* Layout helpers and the guest memory's extents for the 64-bit (LP64) port.
 *
 * Structs that overlay PS1 data (disc files, save data) keep the PS1 layout; a pointer in a struct the game builds itself is a native
 * pointer. PSX_SIZE supplies the native size of a runtime struct, and
 * PSX_ASSERT_SIZE/OFFSET check layouts used by disc and save data:
 *
 *   PSX_ASSERT_SIZE(Node, 8);
 *   PSX_ASSERT_OFFSET(Node, x, 4);
 *   vs_main_bzero(state, PSX_SIZE(State, 0xC4));        // runtime struct
 *
 * The header includes nothing, because src/ is preprocessed with -nostdinc against the PS1 SDK headers.
 */
#ifndef ROOD_PSX_TYPES_H
#define ROOD_PSX_TYPES_H

/* The game's memory: the heap, the port arena and the game stack, each its own mapping (boot_runtime.c). These are their
 * default addresses; when one is taken the system places that mapping (a save state names its ranges, so a field state
 * still loads), and a stack-free field resume can choose fresh addresses. */
#define ROOD_HEAP_DEFAULT 0x100000000ull
#define ROOD_PORT_DEFAULT (ROOD_HEAP_DEFAULT + ROOD_HEAP_RESERVE)
#define ROOD_STACK_BASE (ROOD_HEAP_DEFAULT + 0x14000000ull)
#define ROOD_STACK_SIZE (64u << 20)
/* The game heap: a reservation of ROOD_HEAP_RESERVE bytes, of which the host makes the first rood_heap_committed usable.
 * Its capacity is game state (vs_main_heapCapacity, main.h): it starts at the original's (ROOD_HEAP_ORIGINAL) and never
 * passes the reservation. */
/* boot_runtime.c defines the three arena variables and says so before its includes (ROOD_ARENA_DEFINITIONS): there they
 * must not be weak. On Windows a weak definition stays a weak external, so the other units' weak references kept their own
 * default of 0 and rood_guest_memory refused every pointer (the HUD's player query and the state RPC found no player). */
#ifdef ROOD_ARENA_DEFINITIONS
#define ROOD_ARENA_WEAK_
#else
#define ROOD_ARENA_WEAK_ __attribute__((weak))
#endif
extern __UINTPTR_TYPE__ rood_heap_base ROOD_ARENA_WEAK_;
extern __UINTPTR_TYPE__ rood_heap_committed ROOD_ARENA_WEAK_;
#define ROOD_HEAP_BASE (&rood_heap_base ? rood_heap_base : ROOD_HEAP_DEFAULT)
#define ROOD_HEAP_ORIGINAL 0xF2000
#define ROOD_HEAP_RESERVE 0x10000000ull /* 256 MB */
/* The port arena (memory lane S6): the decoded file objects live here, never in the game heap, so decoding does not
 * change the game's allocation pattern. game/common/port_arena.zig is the allocator (header, roots, size-class free
 * lists). The snapshot saves all of it as the "port" range, so its size is a deliberate setting (a snapshot only loads
 * into a build with the same range). */
extern __UINTPTR_TYPE__ rood_port_base ROOD_ARENA_WEAK_;
#define ROOD_PORT_BASE (&rood_port_base ? rood_port_base : ROOD_PORT_DEFAULT)
#define ROOD_PORT_SIZE 0x40000
/* A 32-bit identity for a place the game only compares (boot_runtime.c): the same for the same place in any process,
 * wherever the arenas are. 1 + the offset in the heap, 0x20000000 + the offset in the port arena, else the low 32 bits
 * of the address (the pinned image and its statics); 0 for NULL. */
unsigned int rood_address_token(const void* place);
/* Whether [address, address + size) lies in the game's arenas (the heap's usable part, the port arena), as a host bridge
 * needs. */
static inline int rood_guest_memory(__UINTPTR_TYPE__ address, __UINTPTR_TYPE__ size)
{
    __UINTPTR_TYPE__ heap = address - ROOD_HEAP_BASE, port = address - ROOD_PORT_BASE;
    __UINTPTR_TYPE__ usable = &rood_heap_committed ? rood_heap_committed : 0;
    return (heap < usable && size <= usable - heap) || (port < ROOD_PORT_SIZE && size <= ROOD_PORT_SIZE - port);
}

/* The SDK's long: 32 bits on the PS1. The 64-bit build reads the SDK headers
 * with long spelled int (pc/include/psx_sdk_long_begin.h), so port code that
 * defines or calls an SDK function spells the type psx_long to match the
 * prototype on every build. */
#if defined(ROOD_PC_LP64) /* only the PC passes it */
typedef int psx_long;
typedef unsigned int psx_ulong;
#else
typedef long psx_long;
typedef unsigned long psx_ulong;
#endif

#ifdef ROOD_PC

#ifdef __cplusplus
#define PSX_STATIC_ASSERT_ static_assert
#else
#define PSX_STATIC_ASSERT_ _Static_assert
#endif

/* Load-bearing PS1 layouts (data overlays): fail the build, not memory. */
#define PSX_ASSERT_SIZE(T, n)                                                  \
    PSX_STATIC_ASSERT_(sizeof(T) == (n), "PS1 layout: sizeof(" #T ") != " #n)
#define PSX_ASSERT_OFFSET(T, field, n)                                         \
    PSX_STATIC_ASSERT_(__builtin_offsetof(T, field) == (n),                    \
                       "PS1 layout: offsetof(" #T ", " #field ") != " #n)

/* Use the native size as an int and check the literal when pointers are four bytes. */
#define PSX_CHECK_ILP32_(actual, n)                                            \
    (0 * sizeof(char[(sizeof(void*) != 4 || (actual) == (n)) ? 1 : -1]))
#define PSX_SIZE(T, n) ((int)(sizeof(T) + PSX_CHECK_ILP32_(sizeof(T), n)))

#else /* PS1: the original literal, so matched objects do not change. */

/* A declaration, so the trailing semicolon stays valid at file scope. */
#define PSX_ASSERT_SIZE(T, n) extern int psx_assert_unused_
#define PSX_ASSERT_OFFSET(T, field, n) extern int psx_assert_unused_
#define PSX_SIZE(T, n) (n)

/* The decompilation's src/ (built by `make` for the PS1, not by the port) still spells its
 * pointer fields through these; on the PS1 they were always the plain accesses. */
#define psx_ptr(T) T*
#define psx_get(field) (field)
#define psx_set(field, pointer) ((field) = (pointer))
#define psx_copy(dst, src) ((dst) = (src))
#define psx_raw(field) ((unsigned long)(field))
#define psx_postinc(field) ((field)++)
#define psx_add(field, n) ((field) += (n))
#define psx_set_raw(field, T, value) ((field) = (T)(value))
#define psx_to_ptr(T, value) ((T)(value))
#define psx_to_int(T, pointer) ((T)(pointer))
#define psx_load(T, address) ((T)(*(const unsigned long*)(const void*)(address)))
#define psx_store(address, pointer) ((void)(*(unsigned long*)(void*)(address) = (unsigned long)(pointer)))
#define psx_slot_get(T, base, k) (((T*)(base))[k])
#define psx_slot_set(T, base, k, value) (((T*)(base))[k] = (value))

#endif

#endif

/* An index the data supplies for a table declared with the extent the data needs: 1 when 0 <= index < length, else it is logged once per table
 * (boot_runtime.c, with where and two numbers of context) and the caller refuses the access: no silent clamp to a wrong entry. */
int pc_table_index_ok(const char* table, long index, long length, const char* where, unsigned long first, unsigned long second);
