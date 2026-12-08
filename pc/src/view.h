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
typedef enum {
    PC_VIEW_BACKGROUND_HELD,
    PC_VIEW_BACKGROUND_SKY,
} pc_view_background;

/* The settings (project_settings.cpp reads and writes them; pc_view_parse / pc_view_text are the key `view_aspect`'s text). */
extern int pc_view_mode; /* 0 4:3, 1 16:9, 2 auto (the window's shape), 3 a ratio (pc_view_ratio) */
extern float pc_view_ratio, pc_view_aspect_min, pc_view_aspect_max;
int pc_view_parse(const char* text);
void pc_view_text(char* out, int size);
void pc_view_set_env(const char* value); /* ROOD_WIDESCREEN */
void pc_view_window(int w, int h); /* feed auto aspect the drawable area on the game thread */
double pc_view_aspect(void); /* the picture's shape now, w / h */
int pc_view_margin_now(void);
void pc_view_world_span_now(int x[2]);
/* The drawable area in window pixels, with the editor's reserved insets removed. */
void pc_view_area(int width, int height, const int inset[4], int area[4]);
/* The presented image in window pixels, with a top-left origin. */
void pc_view_fit(const int area[4], int narrowing, int integer_scale, int rect[4]);
/* Centred source UV scale for filling a destination viewport. */
void pc_view_cover_uv(int width, int height, int narrowing, float uv[2]);
/* Sharp at any shape (V4): the scale (internal resolution) is chosen from the view's height over the display's (vertical need); a wider
 * picture also needs the view's width over the display's, or its columns are wider than its rows. This returns the height whose vertical
 * need equals the larger of the two, so every caller of the scale rule gets both. pc_view_square 0 gives the height as given (settings key
 * view_square). 4:3 is unchanged: its width need is 7% below its height need. */
extern int pc_view_square;
int pc_view_need_h(int view_w, int view_h, int display_w, int display_h);
/* The game thread's live narrowing (what is set now); the renderer's copies travel in the stream and the present header. */
int pc_view_n(void);
/* The squeeze k = 1 - n: 1 at 4:3, 3/4 at 16:9. */
static inline float pc_view_k(int n) { return (float)(PC_VIEW_ONE - n) / (float)PC_VIEW_ONE; }
/* A distance from the screen centre, narrowed (truncating, as the GTE's integer arithmetic does: d * 3 / 4 at 16:9). */
static inline int pc_view_narrow(int d, int n) { return (int)((long long)d * (PC_VIEW_ONE - n) / PC_VIEW_ONE); }
/* The pixels (4:3 screen's, 320 wide) the view shows beyond each side of the 4:3 screen, rounded up: 54 at 16:9, 0 at 4:3. */
static inline int pc_view_margin(int n) { return (int)(((long long)(PC_VIEW_BASE_W / 2) * n + (PC_VIEW_ONE - n) - 1) / (PC_VIEW_ONE - n)); }
/* Horizontal edges in the unnarrowed projection's units. */
static inline void pc_view_world_span(int n, int x[2])
{
    int margin = pc_view_margin(n);
    x[0] = -margin;
    x[1] = PC_VIEW_BASE_W + margin;
}
/* The same margin, truncated (the classic menus' edge shifts: 53 at 16:9). */
static inline int pc_view_half_extra(int n) { return (int)((long long)(PC_VIEW_BASE_W / 2) * n / (PC_VIEW_ONE - n)); }
/* The layout width in logical UI pixels at the fixed 720 height: 960 at 4:3, 1280 at 16:9. */
static inline float pc_view_logical_w(int n) { return 960.0f / pc_view_k(n); }
#ifdef __cplusplus
}
#endif
#endif
