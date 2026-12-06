/* The viewport record (T6, pc/docs/plans/2026-12-05-t6-display.md): the one number that says how much wider than 4:3 the picture is, from which
 * the projection's squeeze, the culling margin and the layout width derive. Nothing else in the engine says "16:9".
 *
 * The record is the NARROWING `n`, in millionths: how much the horizontal projection is squeezed about the screen centre so that the 320-wide
 * display area (stretched to the window's shape) keeps square pixels. 0 is 4:3 (zero-filled records mean 4:3); 16:9 is 250000 (a squeeze of
 * 3/4); 21:9 is 428571 (4/7). A nonzero n is "wider than 4:3", so the flag's old tests stay true. n = 1e6 * (1 - (4/3) / aspect). */
#ifndef ROOD_VIEW_H
#define ROOD_VIEW_H
#define PC_VIEW_ONE 1000000
#define PC_VIEW_BASE_W 320 /* the display area's width (the original's) */
#ifdef __cplusplus
extern "C" {
#endif
/* The game thread's live narrowing (what is set now); the renderer's copies travel in the stream and the present header. */
int pc_view_n(void);
/* The squeeze k = 1 - n: 1 at 4:3, 3/4 at 16:9. */
static inline float pc_view_k(int n) { return (float)(PC_VIEW_ONE - n) / (float)PC_VIEW_ONE; }
/* A distance from the screen centre, narrowed (truncating, as the GTE's integer arithmetic does: d * 3 / 4 at 16:9). */
static inline int pc_view_narrow(int d, int n) { return (int)((long long)d * (PC_VIEW_ONE - n) / PC_VIEW_ONE); }
/* The pixels (4:3 screen's, 320 wide) the view shows beyond each side of the 4:3 screen, rounded up: 54 at 16:9, 0 at 4:3. */
static inline int pc_view_margin(int n) { return (int)(((long long)(PC_VIEW_BASE_W / 2) * n + (PC_VIEW_ONE - n) - 1) / (PC_VIEW_ONE - n)); }
/* The same, truncated (the classic menus' edge shifts: 53 at 16:9). */
static inline int pc_view_half_extra(int n) { return (int)((long long)(PC_VIEW_BASE_W / 2) * n / (PC_VIEW_ONE - n)); }
/* The layout width in logical UI pixels at the fixed 720 height: 960 at 4:3, 1280 at 16:9. */
static inline float pc_view_logical_w(int n) { return 960.0f / pc_view_k(n); }
#ifdef __cplusplus
}
#endif
#endif
