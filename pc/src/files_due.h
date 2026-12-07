/* Whether files asked about every frame or batch are due a look: at most four times a second (stat is cheap on Linux, not on Windows,
 * and a draw list asks per list). `last_at` < 0 means look now; it is the caller's own clock. ROOD_FILE_WATCH_MS sets the interval
 * (default 250; 0 looks at every ask, as before the throttle: tests compare the two). */
#ifndef ROOD_FILES_DUE_H
#define ROOD_FILES_DUE_H
#include <stdlib.h>
#include <time.h>
static inline int pc_files_due(long long* last_at)
{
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
