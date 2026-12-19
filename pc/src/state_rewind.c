/* In-process oracle checkpoint at the vsync boundary (snapshot.c). Host
 * allocations stay outside snapshot ranges; restoration runs on a side stack
 * because the game stack itself is restored. Slots: 0 the RPC's (snapshot
 * mark / rewind: the RPC pauses at the rewound vsync and the hardware target
 * is rebuilt by the renderer), and
 * PC_REWIND_TAKE_FIRST.. the cutscene player's ring (cutscene.cpp; restored
 * like the RPC's). A slot's bookkeeping is allocated on first use. */
#include "snapshot_context.h"
#include "movie.h"
#include "state_cells.h"
#include "state_diff.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !(defined(__i386__) || defined(__x86_64__)) || (defined(_WIN32) && !defined(__x86_64__))
int pc_snapshot_mark_point(char* error, int size)
{
    snprintf(error, (size_t)size, "rewind needs x86 (Linux or 64-bit Windows)");
    return -1;
}
int pc_snapshot_rewind(char* error, int size) { return pc_snapshot_mark_point(error, size); }
int pc_snapshot_mark_slot(int slot, char* error, int size) { return (void)slot, pc_snapshot_mark_point(error, size); }
int pc_snapshot_rewind_slot(int slot, char* error, int size) { return (void)slot, pc_snapshot_mark_point(error, size); }
void pc_snapshot_drop_slot(int slot) { (void)slot; }
void pc_snapshot_invalidate_slot(int slot) { (void)slot; }
int pc_snapshot_slot_valid(int slot) { return (void)slot, 0; }
size_t pc_snapshot_slot_bytes(int slot) { return (void)slot, 0; }
#else
/* snapshot.c: the game side of the current vsync's boundary, and entering
 * the game there (a resume uses the same pair). */
extern snap_context pc_snap_boundary;
extern void pc_rpc_rewound(void);  /* dev_rpc.c: reply from the resumed vsync */
extern char* pc_game_stack(size_t*);
extern void pc_sound_lock(void) __attribute__((weak)), pc_sound_unlock(void) __attribute__((weak)); /* audio_output.c */
extern int pc_spu_state_size(void) __attribute__((weak));
extern void pc_spu_state_save(void*) __attribute__((weak));
extern int pc_spu_state_load(const void*, int) __attribute__((weak));
extern int pc_fog_state_size(void) __attribute__((weak));
extern void pc_fog_state_save(void*) __attribute__((weak));
extern int pc_fog_state_load(const void*, int) __attribute__((weak));
extern int pc_ui_text_calls_size(void) __attribute__((weak)); /* ui_text.c: the printers' characters */
extern void pc_ui_text_calls_save(void*) __attribute__((weak));
extern int pc_ui_text_calls_load(const void*, int) __attribute__((weak));
extern void pc_scene_camera_state_save(void*) __attribute__((weak)); /* scene_capture.c: the camera of the moment */
extern void pc_scene_camera_state_load(const void*) __attribute__((weak));
extern int pc_camera_stick_state_size(void) __attribute__((weak)); /* camera_stick.c: the stick's easing, which places the camera each tick */
extern void pc_camera_stick_state_save(void*) __attribute__((weak));
extern void pc_camera_stick_state_load(const void*) __attribute__((weak));
extern void pc_stream_release(void) __attribute__((weak));
extern void pc_movie_restore(void) __attribute__((weak)); /* movie.c: the movie's ring and pictures from its stream position */
extern const uint16_t* pc_texmem_state_view(void) __attribute__((weak));          /* boot_runtime.c: the game's texture memory (not one of the ranges) */
extern void pc_texmem_state_restore(const uint16_t* image) __attribute__((weak)); /* boot_runtime.c */
extern void pc_hwc_resync(void) __attribute__((weak));
extern void pc_hwc_resync_picture(const uint16_t* picture) __attribute__((weak));
extern void pc_hwc_resync_texmem(const uint16_t* image, const uint16_t* picture) __attribute__((weak)); /* hw_cmd.c */
extern int pc_hwc_capture_picture(uint16_t* rgba) __attribute__((weak)); /* hw_cmd.c: the target's own pixels (RGBA 16-bit floats, 1024 x 512) */
extern void pc_hw_forget_timeline(void) __attribute__((weak)); /* gpu_hw.c: the host held for the frame the game was in */
extern void pc_hw_photo_rewind_mark(void) __attribute__((weak));
extern void pc_hw_photo_rewind_restore(void) __attribute__((weak));
extern void pc_hw_photo_rewind_drop(void) __attribute__((weak));
extern void pc_scene_rebuild_room(void) __attribute__((weak));
extern void pc_photo_state_replaced(void) __attribute__((weak));
extern void pc_input_rewound(void) __attribute__((weak));
#define MAX_RANGES 170
#define PC_REWIND_TAKE_FIRST 1   /* cutscene.cpp's slots: PC_REWIND_TAKE_FIRST .. + PC_REWIND_TAKE_SLOTS - 1 */
#define PC_REWIND_TAKE_SLOTS 512
#define SLOTS (PC_REWIND_TAKE_FIRST + PC_REWIND_TAKE_SLOTS) /* slot 0 is the explicit RPC mark */
static struct rewind_mark {
    int valid, count, spu_size, fog_size, text_size;
    unsigned gen; /* a new number each time the slot is marked (the write tracking's pair cache is keyed by it) */
    char camera[256];
    char stick[1024]; /* camera_stick.c's state (pc_camera_stick_state_size bytes) */
    snap_context context;
    pc_state_range ranges[MAX_RANGES];
    char *memory, *stack, *spu, *fog, *text;
    uint8_t* picture; /* the renderer's target as it was (RGBA 16-bit floats, 1024 x 512), cell-sparse (state_cells.h); NULL when none was read */
    size_t picture_size;
    int has_picture;
    uint8_t* texmem; /* the game's texture memory (16-bit 1024 x 512), cell-sparse; NULL when the game has no such view (unit tests) */
    size_t texmem_size, texmem_cap;
    uintptr_t sp;
    size_t stack_bytes, bytes;
    size_t memory_cap, stack_cap, spu_cap, fog_cap, text_cap; /* kept between marks of a slot (no fresh pages to fault in) */
} * marks[SLOTS];
/* A slot's buffer at least `need` bytes: the one it has when it is big enough. */
static int reserve(char** buffer, size_t* capacity, size_t need)
{
    if (*buffer && *capacity >= need)
        return 1;
    free(*buffer);
    *buffer = malloc(need ? need : 1);
    *capacity = *buffer ? need : 0;
    return *buffer != NULL;
}
static int restoring; /* the slot restore() puts back */

/* ---- Write tracking: a restore of a few pages, not of the whole state ----
 * The state ranges are about 10 MB; a photo render restores them twice, and comparing every byte of them with the
 * mark's image (what copy_changed does) was 40% of a picture's CPU time. The kernel can say which pages were written
 * since it was last asked (a userfaultfd in write-protect async mode, read with the pagemap scan ioctl, Linux 6.7;
 * unprivileged, no signals, kernel-side writes are seen too, and a scan fails if the pages were remapped). So the
 * memory is kept as "the image of slot `known`, but for the pages written since" (`dirty`): a restore of that slot
 * compares and copies only those pages; a restore of another slot also those where the two images differ (compared
 * once, kept while neither is re-marked). Anything it cannot vouch for (no kernel support, a changed range list, a
 * failed scan) is the full compare as before. ROOD_REWIND_TRACK=0 turns it off; ROOD_REWIND_VERIFY=1 compares the
 * whole state after every tracked restore and aborts on a page the tracking missed. */
#ifdef __linux__
#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <linux/userfaultfd.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#define TRK_PAGE 4096u
struct trk_span { uintptr_t lo, hi; size_t first; };
static struct {
    int uffd, pm, state; /* state: 0 not tried, 1 ready, -1 unavailable (this run) */
    int count;
    pc_state_range ranges[MAX_RANGES]; /* the list the spans were made from */
    struct trk_span spans[MAX_RANGES];
    int span_of[MAX_RANGES], nspans;
    size_t npages;
    uint8_t *dirty, *scratch; /* a byte per page */
    int known;                /* the slot the memory equals but for `dirty`, -1 none */
    unsigned known_gen;
    int pair_a, pair_b;       /* the slots whose differing pages `pair` holds (-1 none) */
    unsigned pair_gen_a, pair_gen_b;
    uint8_t* pair;
} trk = { .uffd = -1, .pm = -1, .known = -1, .pair_a = -1 };
static int trk_same_ranges(const pc_state_range* a, int na, const pc_state_range* b, int nb)
{
    if (na != nb)
        return 0;
    for (int i = 0; i < na; i++)
        if (a[i].start != b[i].start || a[i].size != b[i].size)
            return 0;
    return 1;
}
static void trk_unregister(void)
{
    for (int i = 0; i < trk.nspans && trk.uffd >= 0; i++) {
        struct uffdio_range r = { trk.spans[i].lo, trk.spans[i].hi - trk.spans[i].lo };
        ioctl(trk.uffd, UFFDIO_UNREGISTER, &r);
    }
    trk.nspans = 0, trk.count = 0, trk.known = -1, trk.pair_a = -1;
}
/* Pages of the ranges: scan (and, `rearm`, write-protect again) them, marking the written ones in `out` (a byte per page). */
static int trk_scan(uint8_t* out, int rearm)
{
    struct page_region regions[256];
    for (int s = 0; s < trk.nspans; s++) {
        uint64_t at = trk.spans[s].lo;
        while (at < trk.spans[s].hi) {
            struct pm_scan_arg arg = { .size = sizeof arg, .flags = (rearm ? PM_SCAN_WP_MATCHING : 0) | PM_SCAN_CHECK_WPASYNC,
                .start = at, .end = trk.spans[s].hi, .vec = (uintptr_t)regions, .vec_len = 256,
                .category_mask = PAGE_IS_WRITTEN, .return_mask = PAGE_IS_WRITTEN };
            long n = ioctl(trk.pm, PAGEMAP_SCAN, &arg);
            if (n < 0)
                return -1;
            for (long i = 0; i < n; i++)
                for (uint64_t a = regions[i].start; a < regions[i].end; a += TRK_PAGE)
                    out[trk.spans[s].first + (a - trk.spans[s].lo) / TRK_PAGE] = 1;
            if (arg.walk_end <= at)
                return -1;
            at = arg.walk_end;
        }
    }
    return 0;
}
/* The tracking set up for `ranges` (re-made when the list changed); 1 when it can be used. */
static int trk_setup(const pc_state_range* ranges, int count)
{
    if (trk.state < 0)
        return 0;
    if (trk.state == 1 && trk_same_ranges(trk.ranges, trk.count, ranges, count))
        return 1;
    if (trk.state == 0) {
        const char* off = getenv("ROOD_REWIND_TRACK");
        if (off && off[0] == '0')
            return trk.state = -1, 0;
        trk.uffd = (int)syscall(SYS_userfaultfd, O_CLOEXEC | O_NONBLOCK | UFFD_USER_MODE_ONLY);
        trk.pm = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
        struct uffdio_api api = { .api = UFFD_API,
            .features = UFFD_FEATURE_WP_ASYNC | UFFD_FEATURE_PAGEFAULT_FLAG_WP | UFFD_FEATURE_WP_UNPOPULATED };
        if (trk.uffd < 0 || trk.pm < 0 || ioctl(trk.uffd, UFFDIO_API, &api) || !(api.ioctls & (1ull << _UFFDIO_REGISTER))) {
            if (trk.uffd >= 0) close(trk.uffd);
            if (trk.pm >= 0) close(trk.pm);
            trk.uffd = trk.pm = -1;
            return trk.state = -1, 0;
        }
        trk.state = 1;
    }
    trk_unregister();
    /* the pages the ranges lie on, merged into spans */
    struct trk_span raw[MAX_RANGES];
    int nraw = 0;
    for (int i = 0; i < count && i < MAX_RANGES; i++) {
        if (!ranges[i].size)
            continue;
        uintptr_t lo = (uintptr_t)ranges[i].start & ~(uintptr_t)(TRK_PAGE - 1);
        uintptr_t hi = ((uintptr_t)ranges[i].start + ranges[i].size + TRK_PAGE - 1) & ~(uintptr_t)(TRK_PAGE - 1);
        int at = nraw++;
        while (at && raw[at - 1].lo > lo)
            raw[at] = raw[at - 1], --at;
        raw[at] = (struct trk_span) { lo, hi, 0 };
    }
    size_t pages = 0;
    for (int i = 0; i < nraw; i++) {
        if (trk.nspans && raw[i].lo <= trk.spans[trk.nspans - 1].hi) {
            if (raw[i].hi > trk.spans[trk.nspans - 1].hi) {
                pages += (raw[i].hi - trk.spans[trk.nspans - 1].hi) / TRK_PAGE;
                trk.spans[trk.nspans - 1].hi = raw[i].hi;
            }
            continue;
        }
        trk.spans[trk.nspans] = (struct trk_span) { raw[i].lo, raw[i].hi, pages };
        pages += (raw[i].hi - raw[i].lo) / TRK_PAGE;
        ++trk.nspans;
    }
    int ok = 1;
    for (int i = 0; i < trk.nspans && ok; i++) {
        struct uffdio_register reg = { .range = { trk.spans[i].lo, trk.spans[i].hi - trk.spans[i].lo }, .mode = UFFDIO_REGISTER_MODE_WP };
        struct uffdio_writeprotect wp = { .range = reg.range, .mode = UFFDIO_WRITEPROTECT_MODE_WP };
        if (ioctl(trk.uffd, UFFDIO_REGISTER, &reg) || ioctl(trk.uffd, UFFDIO_WRITEPROTECT, &wp)) {
            trk.nspans = i + (errno != EBUSY ? 0 : 1); /* (what was registered is unregistered below) */
            ok = 0;
        }
    }
    free(trk.dirty), free(trk.scratch), free(trk.pair);
    trk.dirty = calloc(pages ? pages : 1, 1), trk.scratch = calloc(pages ? pages : 1, 1), trk.pair = calloc(pages ? pages : 1, 1);
    if (!ok || !trk.dirty || !trk.scratch || !trk.pair) {
        trk_unregister();
        return trk.state = -1, 0; /* (this run: the kernel or the memory is not for it) */
    }
    trk.npages = pages;
    for (int i = 0; i < count && i < MAX_RANGES; i++) {
        trk.span_of[i] = -1;
        for (int s = 0; s < trk.nspans; s++)
            if ((uintptr_t)ranges[i].start >= trk.spans[s].lo && (uintptr_t)ranges[i].start < trk.spans[s].hi)
                trk.span_of[i] = s;
    }
    memcpy(trk.ranges, ranges, (size_t)count * sizeof *ranges);
    trk.count = count, trk.known = -1, trk.pair_a = -1;
    return 1;
}
/* The pages of range `i` a byte at `a` (page number from the span's start) falls in. */
#define TRK_PAGES_OF(range, span, first_pg, last_pg)                                                                      \
    do {                                                                                                                  \
        (first_pg) = ((uintptr_t)(range).start - trk.spans[span].lo) / TRK_PAGE;                                          \
        (last_pg) = ((uintptr_t)(range).start + (range).size - 1 - trk.spans[span].lo) / TRK_PAGE;                        \
    } while (0)
/* The pages where the images of slots `a` and `b` (the same ranges) differ, in trk.pair. */
static int trk_pair(int a, int b)
{
    if (a > b) { int t = a; a = b; b = t; } /* (the differing pages are the same either way: one entry for the pair, not one per order) */
    if (trk.pair_a == a && trk.pair_b == b && trk.pair_gen_a == marks[a]->gen && trk.pair_gen_b == marks[b]->gen)
        return 1;
    memset(trk.pair, 0, trk.npages);
    const char *pa = marks[a]->memory, *pb = marks[b]->memory;
    for (int i = 0; i < trk.count; i++) {
        const pc_state_range* r = &trk.ranges[i];
        if (r->size && trk.span_of[i] >= 0 && memcmp(pa, pb, r->size)) {
            size_t first, last;
            TRK_PAGES_OF(*r, trk.span_of[i], first, last);
            for (size_t pg = first; pg <= last; pg++) {
                uintptr_t lo = trk.spans[trk.span_of[i]].lo + pg * TRK_PAGE;
                uintptr_t from = lo > (uintptr_t)r->start ? lo : (uintptr_t)r->start;
                uintptr_t to = lo + TRK_PAGE < (uintptr_t)r->start + r->size ? lo + TRK_PAGE : (uintptr_t)r->start + r->size;
                if (memcmp(pa + (from - (uintptr_t)r->start), pb + (from - (uintptr_t)r->start), to - from))
                    trk.pair[trk.spans[trk.span_of[i]].first + pg] = 1;
            }
        }
        pa += r->size, pb += r->size;
    }
    trk.pair_a = a, trk.pair_b = b, trk.pair_gen_a = marks[a]->gen, trk.pair_gen_b = marks[b]->gen;
    return 1;
}
#endif

extern int pc_snapshot_field_live(void) __attribute__((weak));
extern int pc_snapshot_field_owned_safe(void) __attribute__((weak));
extern void pc_hwc_drain(void) __attribute__((weak)); /* hw_cmd.c */
__attribute__((noinline)) int pc_snapshot_mark_slot(int slot, char* error, int size)
{
    if (pc_hwc_drain)
        pc_hwc_drain(); /* (the checkpoint reads the game's state after the renderer's work on it has finished) */
    if (slot < 0 || slot >= SLOTS) {
        snprintf(error, (size_t)size, "no slot %d", slot);
        return -1;
    }
    if (!marks[slot] && !(marks[slot] = calloc(1, sizeof *marks[slot]))) {
        snprintf(error, (size_t)size, "cannot allocate checkpoint");
        return -1;
    }
    struct rewind_mark* m = marks[slot];
#define mark (*m)
    if (pc_snapshot_field_live && !pc_snapshot_field_live()) {
        snprintf(error, (size_t)size, "no suspended game field");
        return -1;
    }
    if (pc_snapshot_field_owned_safe && !pc_snapshot_field_owned_safe()) {
        snprintf(error, (size_t)size, "mark refused: owned frame live or incomplete unwind");
        return -1;
    }
    /* Invalidate before replacing: an allocation failure must not leave a
     * context paired with an older image. The mark is the current vsync's
     * boundary (the game side only); a rewind re-enters the game there. */
    mark.valid = 0;
    mark.context = pc_snap_boundary;
    size_t stack_size;
    char* stack = pc_game_stack(&stack_size);
    uintptr_t sp = CTX_SP(&mark.context);
    uintptr_t top = (uintptr_t)stack + stack_size;
    if (!stack || sp < (uintptr_t)stack || sp >= top) {
        snprintf(error, (size_t)size, "not on the game stack");
        return -1;
    }
    mark.count = pc_state_ranges(mark.ranges, MAX_RANGES);
    if (mark.count <= 0 || mark.count > MAX_RANGES) {
        snprintf(error, (size_t)size, "invalid state ranges");
        return -1;
    }
    if (pc_texmem_state_view) { /* the texture memory is held as its own sparse blob, not as a range (the oracle's range list still names it) */
        int kept = 0;
        for (int i = 0; i < mark.count; i++)
            if (strcmp(mark.ranges[i].name, "vram"))
                mark.ranges[kept++] = mark.ranges[i];
        mark.count = kept;
    }
    size_t bytes = 0;
    for (int i = 0; i < mark.count; i++) {
        if (mark.ranges[i].size > SIZE_MAX - bytes)
            goto oom;
        bytes += mark.ranges[i].size;
    }
    mark.spu_size = pc_spu_state_size ? pc_spu_state_size() : 0;
    mark.fog_size = pc_fog_state_size ? pc_fog_state_size() : 0;
    mark.text_size = pc_ui_text_calls_size ? pc_ui_text_calls_size() : 0;
    if (mark.spu_size < 0 || mark.fog_size < 0 || mark.text_size < 0)
        goto oom;
    mark.stack_bytes = top - sp;
    size_t kept_cap = mark.memory_cap;
    char* kept_memory = mark.memory; /* (the image the last mark of this slot left, if the buffer is still the one) */
    if (!reserve(&mark.memory, &mark.memory_cap, bytes) || !reserve(&mark.stack, &mark.stack_cap, mark.stack_bytes)
        || (mark.spu_size && !reserve(&mark.spu, &mark.spu_cap, (size_t)mark.spu_size))
        || (mark.fog_size && !reserve(&mark.fog, &mark.fog_cap, (size_t)mark.fog_size + 1))
        || (mark.text_size && !reserve(&mark.text, &mark.text_cap, (size_t)mark.text_size)))
        goto oom;
    if (pc_sound_lock)
        pc_sound_lock(); /* the audio thread ticks the driver: not while its state is copied */
    char* p = mark.memory;
    unsigned old_gen = mark.gen;
    ++mark.gen;
#ifdef __linux__
    int tracked = trk_setup(mark.ranges, mark.count);
    int incremental = 0;
    if (tracked) { /* (what is written from here on is not in the image: the pages written meanwhile are found by the next scan) */
        memset(trk.scratch, 0, trk.npages);
        if (trk_scan(trk.scratch, 1) < 0)
            tracked = 0, trk.count = 0;
        else {
            /* The slot's image kept from its last mark (a re-mark of the held moment each render) and memory the image but for the
             * pages written since: only those are copied (and the pair it forms with another slot is the same but for them). */
            for (size_t i = 0; i < trk.npages; i++)
                trk.dirty[i] |= trk.scratch[i];
            incremental = trk.known == slot && trk.known_gen == old_gen && kept_memory == mark.memory && kept_cap >= bytes && old_gen;
        }
    }
    if (!tracked && trk.known == slot)
        trk.known = -1;
    if (incremental) {
        for (int i = 0; i < mark.count; i++) {
            const pc_state_range* r = &mark.ranges[i];
            if (r->size && trk.span_of[i] >= 0) {
                size_t first, last;
                TRK_PAGES_OF(*r, trk.span_of[i], first, last);
                for (size_t pg = first; pg <= last; pg++) {
                    if (!trk.dirty[trk.spans[trk.span_of[i]].first + pg])
                        continue;
                    uintptr_t lo = trk.spans[trk.span_of[i]].lo + pg * TRK_PAGE;
                    uintptr_t from = lo > (uintptr_t)r->start ? lo : (uintptr_t)r->start;
                    uintptr_t to = lo + TRK_PAGE < (uintptr_t)r->start + r->size ? lo + TRK_PAGE : (uintptr_t)r->start + r->size;
                    memcpy(p + (from - (uintptr_t)r->start), (char*)from, to - from);
                }
            }
            p += r->size;
        }
        if (trk.pair_a == slot || trk.pair_b == slot) { /* (the differing pages of the pair: those it had and those just copied) */
            for (size_t i = 0; i < trk.npages; i++)
                trk.pair[i] |= trk.dirty[i];
            if (trk.pair_a == slot) trk.pair_gen_a = mark.gen; else trk.pair_gen_b = mark.gen;
        }
        memset(trk.dirty, 0, trk.npages);
        trk.known = slot, trk.known_gen = mark.gen;
    } else
#endif
    {
        for (int i = 0; i < mark.count; i++) {
            memcpy(p, mark.ranges[i].start, mark.ranges[i].size);
            p += mark.ranges[i].size;
        }
#ifdef __linux__
        if (tracked) {
            memset(trk.dirty, 0, trk.npages);
            trk.known = slot, trk.known_gen = mark.gen;
            if (trk.pair_a == slot || trk.pair_b == slot)
                trk.pair_a = -1;
        }
#endif
    }
    if (mark.spu_size) pc_spu_state_save(mark.spu);
    if (pc_sound_unlock)
        pc_sound_unlock();
    if (mark.fog_size) pc_fog_state_save(mark.fog);
    if (mark.text_size) pc_ui_text_calls_save(mark.text);
    if (pc_scene_camera_state_save) pc_scene_camera_state_save(mark.camera);
    if (pc_camera_stick_state_save && pc_camera_stick_state_size() <= (int)sizeof mark.stick) pc_camera_stick_state_save(mark.stick);
    mark.texmem_size = 0;
    if (pc_texmem_state_view) {
        if (!reserve((char**)&mark.texmem, &mark.texmem_cap, state_cells_worst(2)))
            goto oom;
        mark.texmem_size = state_cells_pack(pc_texmem_state_view(), 2, mark.texmem); /* (only the pages written are touched) */
    }
    mark.sp = sp;
    memcpy(mark.stack, (void*)sp, mark.stack_bytes);
    mark.bytes = bytes + mark.stack_bytes + (size_t)mark.spu_size + (size_t)mark.fog_size + (size_t)mark.text_size + mark.texmem_size;
    /* The renderer draws every pixel of the frame (T5-6): what a primitive drew lives in the target and the game's array lacks it, so the
     * mark keeps the target's own pixels too and the rewind puts them back (the opening's card stays where a rewind to a mark after it lands). */
    mark.has_picture = 0;
    if (pc_hwc_capture_picture) {
        static uint16_t* rgba; /* the capture (4 MB), packed into the slot's own sparse blob */
        if (!rgba)
            rgba = malloc((size_t)1024 * 512 * SC_PICTURE_BPP);
        if (rgba && (mark.picture || (mark.picture = malloc(state_cells_worst(SC_PICTURE_BPP)))) && pc_hwc_capture_picture(rgba)) {
            mark.picture_size = state_cells_pack(rgba, SC_PICTURE_BPP, mark.picture);
            mark.has_picture = 1, mark.bytes += mark.picture_size;
        }
    }
    if (slot == 0 && pc_hw_photo_rewind_mark)
        pc_hw_photo_rewind_mark();
    mark.valid = 1;
    return 0;
oom:
    snprintf(error, (size_t)size, "cannot allocate checkpoint");
    return -1;
#undef mark
}
__attribute__((noinline)) int pc_snapshot_mark_point(char* error, int size) { return pc_snapshot_mark_slot(0, error, size); }
/* Invalidate a mark while keeping its allocated buffers for reuse. */
void pc_snapshot_invalidate_slot(int slot)
{
    if (slot >= 0 && slot < SLOTS && marks[slot])
        marks[slot]->valid = 0;
}
/* Give back the memory allocated to this mark. */
void pc_snapshot_drop_slot(int slot)
{
    if (slot < 0 || slot >= SLOTS || !marks[slot])
        return;
    struct rewind_mark* m = marks[slot];
    m->valid = 0;
    if (slot == 0 && pc_hw_photo_rewind_drop)
        pc_hw_photo_rewind_drop();
#ifdef __linux__
    if (trk.known == slot)
        trk.known = -1;
    if (trk.pair_a == slot || trk.pair_b == slot)
        trk.pair_a = -1;
#endif
    free(m->memory); free(m->stack); free(m->spu); free(m->fog); free(m->text); free(m->picture); free(m->texmem);
    m->memory = m->stack = m->spu = m->fog = m->text = NULL;
    m->picture = m->texmem = NULL, m->has_picture = 0;
    m->bytes = m->memory_cap = m->stack_cap = m->spu_cap = m->fog_cap = m->text_cap = m->texmem_cap = m->texmem_size = m->picture_size = 0;
}
int pc_snapshot_slot_valid(int slot) { return slot >= 0 && slot < SLOTS && marks[slot] && marks[slot]->valid; }
/* The memory a valid slot holds (cutscene.cpp's budget). */
size_t pc_snapshot_slot_bytes(int slot) { return pc_snapshot_slot_valid(slot) ? marks[slot]->bytes : 0; }

__attribute__((noreturn)) void pc_rewind_call_on_stack(void*, void (*)(void));
#ifdef _WIN32
__asm__(".text\n.globl pc_rewind_call_on_stack\n.def pc_rewind_call_on_stack; .scl 2; .type 32; .endef\n"
        "pc_rewind_call_on_stack:\n movq %rcx,%rsp\n andq $-16,%rsp\n subq $32,%rsp\n callq *%rdx\n ud2\n");
#elif defined(__x86_64__)
__asm__(".text\n.globl pc_rewind_call_on_stack\n.type pc_rewind_call_on_stack,@function\n"
        "pc_rewind_call_on_stack:\n movq %rdi,%rsp\n andq $-16,%rsp\n callq *%rsi\n ud2\n"
        ".size pc_rewind_call_on_stack,.-pc_rewind_call_on_stack\n");
#else
__asm__(".text\n.globl pc_rewind_call_on_stack\n.type pc_rewind_call_on_stack,@function\n"
        "pc_rewind_call_on_stack:\n movl 4(%esp),%eax\n movl 8(%esp),%ecx\n"
        " movl %eax,%esp\n andl $-16,%esp\n calll *%ecx\n ud2\n"
        ".size pc_rewind_call_on_stack,.-pc_rewind_call_on_stack\n");
#endif
/* Copy only the 4 KB blocks whose contents differ from the mark. */
static void copy_changed(void* dst, const void* src, size_t size)
{
    enum { BLOCK = 4096 };
    char* d = dst;
    const char* s = src;
    for (size_t at = 0; at < size; at += BLOCK) {
        size_t n = size - at < BLOCK ? size - at : BLOCK;
        if (memcmp(d + at, s + at, n))
            memcpy(d + at, s + at, n);
    }
}
/* The state ranges put back to slot `slot`'s image: only the pages that can differ when the write tracking vouches for them, else all (copy_changed). */
static void restore_ranges(struct rewind_mark* m, int slot)
{
    const char* p = m->memory;
#ifdef __linux__
    int tracked = 0;
    if (trk_setup(m->ranges, m->count)) {
        memset(trk.scratch, 0, trk.npages);
        if (trk_scan(trk.scratch, 1) < 0)
            trk.known = -1, trk.count = 0; /* (the registration is gone: the full compare, and the next mark sets it up again) */
        else {
            for (size_t i = 0; i < trk.npages; i++)
                trk.dirty[i] |= trk.scratch[i];
            if (trk.known == slot && trk.known_gen == m->gen)
                tracked = 1;
            else if (trk.known >= 0 && trk.known != slot && marks[trk.known] && marks[trk.known]->valid && marks[trk.known]->gen == trk.known_gen
                && trk_same_ranges(marks[trk.known]->ranges, marks[trk.known]->count, m->ranges, m->count)) {
                trk_pair(trk.known, slot);
                for (size_t i = 0; i < trk.npages; i++)
                    trk.dirty[i] |= trk.pair[i];
                tracked = 1;
            }
        }
    }
    if (tracked) {
        for (int i = 0; i < m->count; i++) {
            const pc_state_range* r = &m->ranges[i];
            if (r->size && trk.span_of[i] >= 0) {
                size_t first, last;
                TRK_PAGES_OF(*r, trk.span_of[i], first, last);
                for (size_t pg = first; pg <= last; pg++) {
                    if (!trk.dirty[trk.spans[trk.span_of[i]].first + pg])
                        continue;
                    uintptr_t lo = trk.spans[trk.span_of[i]].lo + pg * TRK_PAGE;
                    uintptr_t from = lo > (uintptr_t)r->start ? lo : (uintptr_t)r->start;
                    uintptr_t to = lo + TRK_PAGE < (uintptr_t)r->start + r->size ? lo + TRK_PAGE : (uintptr_t)r->start + r->size;
                    copy_changed((char*)from, p + (from - (uintptr_t)r->start), to - from);
                }
            }
            p += r->size;
        }
        static int verify = -1;
        if (verify < 0)
            verify = getenv("ROOD_REWIND_VERIFY") != NULL;
        if (verify) {
            p = m->memory;
            for (int i = 0; i < m->count; i++) {
                if (memcmp(m->ranges[i].start, p, m->ranges[i].size)) {
                    fprintf(stderr, "[rewind] VERIFY: the write tracking missed a change in %s (slot %d, known %d)\n", m->ranges[i].name, slot, trk.known);
                    abort();
                }
                p += m->ranges[i].size;
            }
        }
        /* (the pages this copy wrote are reported by the next scan: a superset of what changed, never less) */
        memset(trk.dirty, 0, trk.npages);
        trk.known = slot, trk.known_gen = m->gen;
        return;
    }
#endif
    for (int i = 0; i < m->count; i++) {
        copy_changed(m->ranges[i].start, p, m->ranges[i].size);
        p += m->ranges[i].size;
    }
#ifdef __linux__
    if (trk.state == 1 && trk.count) { /* (memory is the image now: tracked from here) */
        memset(trk.dirty, 0, trk.npages);
        trk.known = slot, trk.known_gen = m->gen;
    }
#endif
}

static __attribute__((noreturn)) void restore(void)
{
    struct rewind_mark* m = marks[restoring];
#define mark (*m)
    if (pc_sound_lock)
        pc_sound_lock(); /* the audio thread ticks the driver: not while its state is copied */
    restore_ranges(m, restoring);
    memcpy((void*)mark.sp, mark.stack, mark.stack_bytes);
    static uint16_t image[1024 * 512]; /* (on the side stack's behalf: a static, the side stack is 1 MB) */
    int have_image = 0;
    if (mark.texmem_size && pc_texmem_state_restore) {
        have_image = state_cells_unpack(mark.texmem, mark.texmem_size, 2, image);
        if (have_image)
            pc_texmem_state_restore(image);
    }
    if (mark.spu_size) pc_spu_state_load(mark.spu, mark.spu_size);
    if (pc_stream_release)
        pc_stream_release(); /* refresh stream resources with the restored position */
    if (pc_sound_unlock)
        pc_sound_unlock();
    if (pc_movie_restore)
        pc_movie_restore();
    if (mark.fog_size) pc_fog_state_load(mark.fog, mark.fog_size);
    if (mark.text_size && pc_ui_text_calls_load) pc_ui_text_calls_load(mark.text, mark.text_size);
    if (pc_scene_camera_state_load) pc_scene_camera_state_load(mark.camera);
    if (pc_camera_stick_state_load && pc_camera_stick_state_size() <= (int)sizeof mark.stick) pc_camera_stick_state_load(mark.stick);
    if (pc_input_rewound) pc_input_rewound();
    if (pc_photo_state_replaced) pc_photo_state_replaced();
    if (pc_hw_forget_timeline) pc_hw_forget_timeline();
    static uint16_t rgba[1024 * 512 * 4];
    int have_rgba = mark.has_picture && state_cells_unpack(mark.picture, mark.picture_size, SC_PICTURE_BPP, rgba);
    if (have_image && pc_hwc_resync_texmem) /* (the renderer's store is rebuilt from the mark's cells, not from the game's array) */
        pc_hwc_resync_texmem(image, have_rgba ? rgba : NULL);
    else if (have_rgba && pc_hwc_resync_picture)
        pc_hwc_resync_picture(rgba);
    else if (pc_hwc_resync) pc_hwc_resync();
    if (restoring == 0) {
        if (pc_scene_rebuild_room)
            pc_scene_rebuild_room();
        if (pc_hw_photo_rewind_restore)
            pc_hw_photo_rewind_restore();
    }
    pc_rpc_rewound();
    /* Same process/thread: the TLS stack canary has not changed. The rest of
     * the marked vsync runs again from the boundary, as after a resume. */
    pc_snap_resume_field(&mark.context);
#undef mark
}
int pc_snapshot_rewind_slot(int slot, char* error, int size)
{
    static char* side;
    enum { SIDE = 1 << 20 };
    if (!pc_snapshot_slot_valid(slot)) {
        snprintf(error, (size_t)size, "no mark (snapshot mark first)");
        return -1;
    }
    if (!side && !(side = malloc(SIDE))) {
        snprintf(error, (size_t)size, "cannot allocate rewind stack");
        return -1;
    }
    restoring = slot;
    pc_rewind_call_on_stack(side + SIDE, restore);
}
int pc_snapshot_rewind(char* error, int size) { return pc_snapshot_rewind_slot(0, error, size); }
#endif
