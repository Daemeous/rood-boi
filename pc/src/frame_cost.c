/* Frame cost (frame_cost.h): wall-clock sections and counters per vsync. */
#define _POSIX_C_SOURCE 200809L
#include "frame_cost.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int pc_cost_on;
static uint64_t sums[PC_COST_SECTIONS], counts[PC_COUNTERS];
static uint64_t vsyncs, game_from;
static int redrawing; /* pc_cost_redrawing (the presenter's thread) */
/* This vsync's sections: a frame whose game and presenting took more than
 * SLOW_NS is logged with them (ROOD_PERF), to see what a hitch was doing. */
static uint64_t frame[PC_COST_SECTIONS];
#define SLOW_NS 12000000u
static const char* const section_names[PC_COST_SECTIONS] = { "game", "host", "draw", "fill", "emissive", "upload",
    "readback", "gpu_copy", "fence_wait", "present", "debug_ppm", "acquire", "submit", "queue_present", "gpu_alloc",
    "pipeline", "idle", "pool_reset", "swapchain", "overlay" };
static const char* const counter_names[PC_COUNTERS] = { "upload_kb", "uploads", "readbacks", "gpu_copies", "hashed_texels",
    "debug_ppm", "passes", "barriers", "file_stats" };

__attribute__((constructor)) static void cost_init(void) { pc_cost_on = getenv("ROOD_PERF") != NULL; }
uint64_t pc_cost_clock(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
void pc_cost_end(int section, uint64_t start)
{
    if (pc_cost_on && start) {
        uint64_t spent = pc_cost_clock() - start;
        sums[section] += spent;
        frame[section] += spent;
    }
}
void pc_cost_count(int counter, unsigned n)
{
    if (pc_cost_on && !redrawing)
        counts[counter] += n;
}
void pc_cost_redrawing(int on) { redrawing = on; }
void pc_cost_vsync(void)
{
    if (!pc_cost_on)
        return;
    if (game_from) {
        uint64_t spent = pc_cost_clock() - game_from;
        sums[PC_COST_GAME] += spent;
        frame[PC_COST_GAME] += spent;
        ++vsyncs;
    }
    game_from = 0;
}
void pc_cost_game_resumes(uint64_t start)
{
    if (!pc_cost_on)
        return;
    game_from = pc_cost_clock();
    if (start)
        sums[PC_COST_HOST] += game_from - start;
    if (frame[PC_COST_GAME] + frame[PC_COST_PRESENT] > SLOW_NS) {
        fprintf(stderr, "[perf] slow frame %llu:", (unsigned long long)vsyncs);
        for (int i = 0; i < PC_COST_SECTIONS; i++)
            if (i != PC_COST_HOST && frame[i] >= 100000u)
                fprintf(stderr, " %s %.1f", section_names[i], (double)frame[i] * 1e-6);
        fprintf(stderr, " ms\n");
    }
    for (int i = 0; i < PC_COST_SECTIONS; i++)
        frame[i] = 0;
}
/* The marks' totals since the last reset (RPC perf "cpu_marks": ms per presented image, by part). */
#define MARK_NAMES 64
static struct {
    const char* name;
    uint64_t ns;
} mark_sums[MARK_NAMES];
static int mark_name_count;
static uint64_t mark_images;
static void mark_add(const char* name, uint64_t ns)
{
    for (int i = 0; i < mark_name_count; i++)
        if (mark_sums[i].name == name || !strcmp(mark_sums[i].name, name)) {
            mark_sums[i].ns += ns;
            return;
        }
    if (mark_name_count < MARK_NAMES) {
        mark_sums[mark_name_count].name = name;
        mark_sums[mark_name_count++].ns = ns;
    }
}
int pc_cost_json(char* out, int size, int reset, const char* extra)
{
    if (size <= 0)
        return 0;
    double per = vsyncs ? 1e-6 / (double)vsyncs : 0.0;
    int n = snprintf(out, (size_t)size, ",\"cpu_vsyncs\":%llu,\"cpu_sections\":{\"vsync\":%.4f",
        (unsigned long long)vsyncs, (double)(sums[PC_COST_GAME] + sums[PC_COST_HOST]) * per);
    for (int i = 0; i < PC_COST_SECTIONS && n < size; i++)
        n += snprintf(out + n, (size_t)(size - n), ",\"%s\":%.4f", section_names[i], (double)sums[i] * per);
    if (extra && *extra && n < size)
        n += snprintf(out + n, (size_t)(size - n), ",%s", extra);
    if (n < size)
        n += snprintf(out + n, (size_t)(size - n), "},\"cpu_counts\":{");
    for (int i = 0; i < PC_COUNTERS && n < size; i++)
        n += snprintf(out + n, (size_t)(size - n), "%s\"%s\":%.2f", i ? "," : "", counter_names[i],
            (double)counts[i] * per * 1e6);
    if (n < size)
        n += snprintf(out + n, (size_t)(size - n), "}");
    if (n < size) {
        double images = mark_images ? 1e-6 / (double)mark_images : 0.0;
        n += snprintf(out + n, (size_t)(size - n), ",\"cpu_marks\":{\"images\":%llu", (unsigned long long)mark_images);
        for (int i = 0; i < mark_name_count && n < size; i++)
            n += snprintf(out + n, (size_t)(size - n), ",\"%s\":%.4f", mark_sums[i].name, (double)mark_sums[i].ns * images);
        if (n < size)
            n += snprintf(out + n, (size_t)(size - n), "}");
    }
    if (reset) {
        mark_images = 0;
        for (int i = 0; i < mark_name_count; i++)
            mark_sums[i].ns = 0;
        for (int i = 0; i < PC_COST_SECTIONS; i++)
            sums[i] = 0;
        for (int i = 0; i < PC_COUNTERS; i++)
            counts[i] = 0;
        vsyncs = 0;
    }
    return n < size ? n : size - 1;
}

/* ---- where a long image went (frame_cost.h) ---- */
#define MARKS 48
static struct {
    const char* name;
    uint64_t ns;
} marks[MARKS];
static int mark_count, stall_printed;
static uint64_t mark_start, mark_last;
static uint64_t stall_ns;
void pc_cost_marks_begin(void)
{
    if (!pc_cost_on || redrawing)
        return;
    if (!stall_ns) {
        const char* v = getenv("ROOD_PERF_STALL_MS");
        double ms = v ? atof(v) : 12.0;
        stall_ns = (uint64_t)((ms > 0 ? ms : 12.0) * 1e6);
    }
    mark_count = 0;
    mark_start = mark_last = pc_cost_clock();
}
void pc_cost_mark(const char* name)
{
    if (!pc_cost_on || !mark_start)
        return;
    uint64_t now = pc_cost_clock();
    if (mark_count < MARKS) {
        marks[mark_count].name = name;
        marks[mark_count++].ns = now - mark_last;
    }
    mark_last = now;
}
void pc_cost_marks_end(void)
{
    if (!pc_cost_on || !mark_start)
        return;
    uint64_t total = pc_cost_clock() - mark_start, named = 0;
    mark_start = 0;
    ++mark_images;
    for (int i = 0; i < mark_count; i++)
        mark_add(marks[i].name, marks[i].ns);
    if (total < stall_ns || stall_printed >= 300)
        return;
    ++stall_printed;
    fprintf(stderr, "[perf] present image %.1f ms:", (double)total * 1e-6);
    int shown = 0;
    for (int i = 0; i < mark_count; i++) {
        named += marks[i].ns;
        if (marks[i].ns >= 200000u)
            fprintf(stderr, "%s %s %.1f", shown++ ? "," : "", marks[i].name, (double)marks[i].ns * 1e-6);
    }
    if (total > named && total - named >= 200000u)
        fprintf(stderr, "%s after the last mark %.1f", shown ? "," : "", (double)(total - named) * 1e-6);
    fprintf(stderr, "\n");
}
