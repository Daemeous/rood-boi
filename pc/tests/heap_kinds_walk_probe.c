/* The heap walked by kind (heap_kinds_walk.c) on made-up heap images: a save's walk refuses a live block of no kind or
 * of an unknown one, and a raw address into each range (heap, port, statics, stack, image) in an 8-aligned word of a
 * block of a pointers kind, naming the block, the word and the range; it passes the same address in a plain block or a
 * free one, two 4-byte fields that only read as an address across an 8-byte boundary, and numbers that read as one in a
 * word their type declares as numbers (heap_kind_numbers.h: a particle's, where the image was placed over them). A load's walk refuses a block
 * the free list does not hold whose kind is none or unknown, and leaves a broken list to the allocator links' check. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "game_heap.h"
#include "heap_kinds_walk.h"

static int failures;

static void check(int ok, const char* what, const char* got)
{
    printf("%s %s%s%s\n", ok ? "ok:  " : "FAIL:", what, got ? ": " : "", got ? got : "");
    failures += !ok;
}

#define UNITS 16
static _Alignas(8) char heap[UNITS * VS_HEAP_UNIT];
static _Alignas(8) char port[256], stack[256], statics[256], image[256];

static void header(size_t unit, unsigned bsize, unsigned kind, uintptr_t prev, uintptr_t next)
{
    vs_main_HeapHeader h = { 0 };
    memcpy(&h.prev, &prev, sizeof prev);
    memcpy(&h.next, &next, sizeof next);
    h.blockSz = bsize, h.kind = kind;
    memcpy(heap + unit * VS_HEAP_UNIT, &h, sizeof h);
}

/* Three blocks: a pointers block (units 0-3), a plain block (4-7), a free one (8-11), the free end (12: its size the
 * rest). */
static unsigned char is_free[UNITS / 8 + 1];
static void reset(void)
{
    memset(heap, 0, sizeof heap);
    header(0, 4, VS_HEAP_KIND_vs_battle_actor_dat, 0, 0);
    header(4, 4, VS_HEAP_KIND_menu_text_file, 0, 0);
    header(8, 4, 0, UINTPTR_MAX, 13);
    header(12, UNITS - 12, 0, 9, UINTPTR_MAX);
    memset(is_free, 0, sizeof is_free);
    is_free[1] = 1u << 0 | 1u << 4; /* (units 8 and 12) */
}

static void word_at(size_t unit, size_t at, uintptr_t word) { memcpy(heap + (unit + 1) * VS_HEAP_UNIT + at, &word, sizeof word); }

static const char* saved(char* why, size_t size)
{
    const heap_walk_range targets[] = { { heap, sizeof heap, "heap" }, { port, sizeof port, "port" },
        { statics, sizeof statics, "state_data" }, { stack, sizeof stack, "stack" }, { image, sizeof image, "image" } };
    return heap_kinds_walk_saved(heap, sizeof heap, is_free, targets, 5, why, size);
}

/* A pool of three particles whose numbers read as an address: mass 4096, gravity scale 7288 and x 21946 are one word,
 * 0x55ba1c781000, and the image lies over it (where the system placed it in one run in some hundreds). */
#define PARTICLE 144
static void particles(void)
{
    enum { POOL = (3 * PARTICLE + VS_HEAP_UNIT - 1) / VS_HEAP_UNIT + 1 };
    static _Alignas(8) char pool[(POOL + 1) * VS_HEAP_UNIT];
    static const unsigned char none_free[(POOL + 1) / 8 + 1];
    const struct { short mass, gravity_scale; int x; } numbers = { 4096, 7288, 21946 };
    const uintptr_t start = 0x55ba05e40000, inside = 0x55ba1c781000;
    const heap_walk_range over[] = { { (const char*)start, 0x19010340, "image" } };
    char why[200];
    const char* got;
    uintptr_t word;
    memcpy(&word, &numbers, sizeof word);
    check(word == inside, "a particle's mass, gravity scale and x read as 0x55ba1c781000", NULL);

    /* One word of the pool, `at` in its payload, the rest zero; its block of `kind`. */
#define POOL_WITH(block_kind, at) do { \
        const vs_main_HeapHeader h = { .blockSz = POOL, .kind = block_kind }; \
        memset(pool, 0, sizeof pool); \
        memcpy(pool, &h, sizeof h); \
        memcpy(pool + VS_HEAP_UNIT + (at), &word, sizeof word); \
        got = heap_kinds_walk_saved(pool, sizeof pool, none_free, over, 1, why, sizeof why); \
    } while (0)
    static const struct { size_t at; int numbers; const char* what; } places[] = {
        { 16, 1, "in the first particle's mass, gravity scale and x" }, { 2 * PARTICLE + 16, 1, "in the last one's" },
        { PARTICLE, 0, "in the second particle's previous" }, { 2 * PARTICLE + 8, 0, "in the last one's next" },
        { 96, 0, "in the first one's sprite, a pointer" },
    };
    for (size_t i = 0; i < sizeof places / sizeof *places; i++) {
        char what[120];
        POOL_WITH(VS_HEAP_KIND_func_800D2904_t, places[i].at);
        snprintf(what, sizeof what, "that word %s %s", places[i].what, places[i].numbers ? "saves" : "refuses");
        check(places[i].numbers ? !got : got && strstr(got, "a func_800D2904_t block (unit 0) holds a raw address at +"), what, got);
    }
    static const struct { size_t at; int numbers; } words[] = { { 32, 1 }, { 36, 1 }, { 168 * PARTICLE + 32, 1 }, { 12, 0 }, { 92, 0 }, { 140, 0 } };
    for (size_t i = 0; i < sizeof words / sizeof *words; i++) {
        char what[120];
        snprintf(what, sizeof what, "the 8 bytes at %zu of a pool of particles are %s", words[i].at, words[i].numbers ? "numbers" : "not all numbers");
        check(heap_walk_numbers_at(VS_HEAP_KIND_func_800D2904_t, words[i].at) == words[i].numbers, what, NULL);
    }
    POOL_WITH(VS_HEAP_KIND_vs_ringState, PARTICLE);
    check(got && strstr(got, "a vs_ringState block"), "that word past the type of a block refuses (nothing declares it)", got);
    POOL_WITH(VS_HEAP_KIND_event_skip_handlers, 16);
    check(got && strstr(got, "a event_skip_handlers block"), "that word in a pointers kind of bytes refuses (it has no type)", got);
    POOL_WITH(250, 16);
    check(got && strstr(got, "of an unknown kind 250"), "a block of an unknown kind refuses, whatever it holds", got);
#undef POOL_WITH
}

int main(void)
{
    char why[200];
    const char* got;
    _Static_assert(VS_HEAP_KIND_vs_battle_actor_dat && VS_HEAP_KIND_menu_text_file, "the probe's kinds");
    check(heap_walk_kind_holds(VS_HEAP_KIND_vs_battle_actor_dat) == VS_HEAP_HOLDS_pointers
        && heap_walk_kind_holds(VS_HEAP_KIND_menu_text_file) == VS_HEAP_HOLDS_plain, "the probe's kinds hold pointers, plain", NULL);

    reset();
    got = saved(why, sizeof why);
    check(!got, "the heap as made saves", got);

    reset();
    header(4, 4, 0, 0, 0);
    got = saved(why, sizeof why);
    check(got && strstr(got, "(unit 4) of no kind 0"), "a live block of no kind refuses", got);

    reset();
    header(4, 4, 250, 0, 0);
    got = saved(why, sizeof why);
    check(got && strstr(got, "(unit 4) of an unknown kind 250"), "a live block of an unknown kind refuses", got);

    reset();
    header(4, 4, 52, 0, 0);
    got = saved(why, sizeof why);
    check(got && strstr(got, "unknown kind 52"), "a block of the retired kind 52 refuses", got);

    const struct { const char* name; const char* start; } ranges[] = { { "heap", heap }, { "port", port },
        { "state_data", statics }, { "stack", stack }, { "image", image } };
    for (int i = 0; i < 5; i++) {
        char what[80], want[120];
        reset();
        word_at(0, 0x40, (uintptr_t)(ranges[i].start + 16));
        got = saved(why, sizeof why);
        snprintf(what, sizeof what, "an address into the %s in a pointers block refuses, naming the kind", ranges[i].name);
        snprintf(want, sizeof want, "a vs_battle_actor_dat block (unit 0) holds a raw address at +0x40 (0x10, into the %s)", ranges[i].name);
        check(got && strstr(got, want), what, got);
    }

    reset();
    word_at(0, 0x3C, (uintptr_t)(image + 16)); /* (the low half ends +0x3F, the high half starts +0x40, a pointer's place) */
    got = saved(why, sizeof why);
    check(!got, "two 4-byte fields across an 8-byte boundary that read as an address save (no pointer sits there)", got);

    reset();
    word_at(4, 0x28, (uintptr_t)(heap + 16));
    got = saved(why, sizeof why);
    check(!got, "a heap address in a plain block saves (the kind says it holds none)", got);

    reset();
    word_at(8, 0x28, (uintptr_t)(heap + 16));
    got = saved(why, sizeof why);
    check(!got, "a heap address in a free block saves", got);

    particles();

    /* The load's walk: the root's next is block 9 (unit 8), whose next is block 13 (unit 12), the list's end. */
    const uintptr_t root[2] = { 13, 9 };
    reset();
    got = heap_kinds_walk_loaded(heap, sizeof heap, root, why, sizeof why);
    check(!got, "a loaded heap as made loads", got);

    reset();
    header(4, 4, 52, 0, 0);
    got = heap_kinds_walk_loaded(heap, sizeof heap, root, why, sizeof why);
    check(got && strstr(got, "(unit 4) of an unknown kind 52"), "a loaded block of the retired kind 52 refuses", got);

    reset();
    header(0, 4, 0, 0, 0);
    got = heap_kinds_walk_loaded(heap, sizeof heap, root, why, sizeof why);
    check(got && strstr(got, "(unit 0) of no kind 0"), "a loaded block of no kind refuses", got);

    reset();
    header(4, 4, 0, 0, 0);
    const uintptr_t broken[2] = { 13, 6 }; /* (a next that is no block's) */
    got = heap_kinds_walk_loaded(heap, sizeof heap, broken, why, sizeof why);
    check(!got, "a free list that does not reach its end is left to the allocator links' check", got);

    /* The image's headers: whether it moves between processes. */
    static _Alignas(8) char headers[512];
    memset(headers, 0, sizeof headers);
    memcpy(headers, "\x7f" "ELF", 4);
    headers[16] = 3; /* (ET_DYN: a position-independent executable) */
    check(heap_walk_image_moves(headers), "an ELF of type ET_DYN moves", NULL);
    headers[16] = 2; /* (ET_EXEC: linked at fixed addresses) */
    check(!heap_walk_image_moves(headers), "an ELF of type ET_EXEC stays at its link address", NULL);
    memset(headers, 0, sizeof headers);
    memcpy(headers, "MZ", 2);
    headers[0x3C] = 0x80;
    memcpy(headers + 0x80, "PE\0\0", 4);
    headers[0x80 + 4 + 20 + 70] = 0x40; /* (DYNAMIC_BASE) */
    check(heap_walk_image_moves(headers), "a PE with DYNAMIC_BASE moves", NULL);
    headers[0x80 + 4 + 18] = 0x01; /* (its relocations stripped) */
    check(!heap_walk_image_moves(headers), "a PE with its relocations stripped stays at its base", NULL);
    headers[0x80 + 4 + 18] = 0;
    headers[0x80 + 4 + 20 + 70] = 0;
    check(!heap_walk_image_moves(headers), "a PE without DYNAMIC_BASE stays at its base", NULL);
    memset(headers, 0, sizeof headers);
    check(heap_walk_image_moves(headers), "headers of neither kind: the image moves", NULL);

    printf("%s (%d failed)\n", failures ? "FAIL" : "PASS", failures);
    return failures != 0;
}
