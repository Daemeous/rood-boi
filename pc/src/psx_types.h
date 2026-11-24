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

/* The heap and port arena share a mapping. These are the default addresses
 * for a normal boot. A stack-free field resume can choose fresh addresses. */
#define ROOD_ARENA_BASE 0x100000000ull
#define ROOD_ARENA_SIZE 0x200000
#define ROOD_STACK_BASE (ROOD_ARENA_BASE + 0x4000000ull)
#define ROOD_STACK_SIZE (64u << 20)
/* The game heap uses the original capacity. Its mapping is owned by the host. */
extern __UINTPTR_TYPE__ pc_game_arena_base __attribute__((weak));
#define ROOD_HEAP_BASE (&pc_game_arena_base ? pc_game_arena_base : ROOD_ARENA_BASE)
#define ROOD_HEAP_SIZE 0xF2000
/* The port arena (memory lane S6): the decoded file objects live here, never in the game heap, so decoding does not
 * change the game's allocation pattern. game/common/port_arena.zig is the allocator (header, roots, size-class free
 * lists). The snapshot saves all of it as the "port" range, so its size is a deliberate setting (a snapshot only loads
 * into a build with the same range). */
#define ROOD_PORT_BASE (ROOD_HEAP_BASE + 0x100000)
#define ROOD_PORT_SIZE 0x40000
/* Whether [address, address + size) lies in the game's arenas (heap and port), as a host bridge needs. */
static inline int rood_guest_memory(__UINTPTR_TYPE__ address, __UINTPTR_TYPE__ size)
{
    __UINTPTR_TYPE__ in_arena = address - ROOD_HEAP_BASE;
    return in_arena < ROOD_ARENA_SIZE && size <= ROOD_ARENA_SIZE - in_arena;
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
#define PSX_OFFSET(T, field, n) (n)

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
