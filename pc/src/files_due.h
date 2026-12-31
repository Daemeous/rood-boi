/* Whether files asked about every frame or batch are due a look: at most four times a second (stat is cheap on Linux, not on Windows,
 * and a draw list asks per list). `last_at` < 0 means look now; it is the caller's own clock. ROOD_FILE_WATCH_MS sets the interval
 * (default 250; 0 looks at every ask, as before the throttle: tests compare the two). */
#ifndef ROOD_FILES_DUE_H
#define ROOD_FILES_DUE_H
#include <stdlib.h>
#include <time.h>
/* Whether files are watched for edits made outside the game (live reload of lighting, materials, emissive, plugins, the UI
 * theme...): the setting watch_files (default off on Windows, where each look is slow; on elsewhere), always while the
 * developer overlay (F1), the editor or rood-studio is open; ROOD_WATCH_FILES=1/0 stands in for the setting (tests that edit
 * files set 1). What is read the first time is read whatever this says, and so is what a Reload asks for. A watcher keeps the
 * version it read, so an edit made while nothing watched is found at the first look after. dev_overlay.cpp; without it (tools)
 * files are watched. */
#ifdef __cplusplus
extern "C"
#endif
    int
    pc_watch_files(void) __attribute__((weak));
static inline int pc_files_watched(void) { return !pc_watch_files || pc_watch_files(); }
static inline int pc_files_due(long long* last_at)
{
    if (*last_at >= 0 && !pc_files_watched())
        return 0;
    static long long interval = -1;
    if (interval < 0) {
        const char* v = getenv("ROOD_FILE_WATCH_MS");
        interval = v && *v ? atoll(v) : 250;
    }
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    const long long now_ms = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    if (*last_at >= 0 && now_ms - *last_at < interval)
        return 0;
    *last_at = now_ms;
    return 1;
}
#endif
