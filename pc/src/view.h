/* The viewport record (T6, pc/docs/plans/2026-12-05-t6-display.md): the one number that says how much wider than 4:3 the picture is, from which
 * the projection's squeeze, the culling margin and the layout width derive. Nothing else in the engine says "16:9".
 *
 * The record is the NARROWING `n`, in millionths: how much the horizontal projection is squeezed about the screen centre so that the 320-wide
 * display area (stretched to the window's shape) keeps square pixels. 0 is 4:3 (zero-filled records mean 4:3); 16:9 is 250000 (a squeeze of
 * 3/4); 21:9 is 428571 (4/7). A nonzero n is "wider than 4:3", so the flag's old tests stay true. n = 1e6 * (1 - (4/3) / aspect). */
#ifndef ROOD_VIEW_H
#define ROOD_VIEW_H
#define PC_VIEW_ONE 1000000
#define PC_VIEW_BASE_W 320 /* width of the game's projection space */
#define PC_VIEW_BASE_H 224 /* height of the game's display source */
#ifdef __cplusplus
extern "C" {
#endif
/* Coordinate spaces for native scene and cutscene layers, stored in the item's placement byte.
 * The low values remain available for saved items with classic layout anchors. */
typedef enum {
    PC_LAYER_DEFAULT = 0,
    PC_LAYER_COVER_IMAGE = 8,
    PC_LAYER_WORLD,
    PC_LAYER_VIEW_PIXELS,
    PC_LAYER_CENTERED_IMAGE,
    PC_LAYER_PROJECTED,
    PC_LAYER_SLIDING_MENU,
    PC_LAYER_MENU_LEFT,
    PC_LAYER_MENU_RIGHT,
    PC_LAYER_MENU_CENTER,
    PC_LAYER_MINIMAP,
    PC_LAYER_FIXED_CENTER, /* unconditional HUD placement, including inside a larger HUD run */
    PC_LAYER_FIXED_LEFT,
    PC_LAYER_FIXED_RIGHT,
    PC_LAYER_CLASSIC_LEFT, /* plugin placement with no geometry heuristics */
    PC_LAYER_CLASSIC_RIGHT,
    PC_LAYER_EXACT_COVER_IMAGE,
    PC_LAYER_EXACT_WORLD,
    PC_LAYER_EXACT_VIEW_PIXELS,
    PC_LAYER_EXACT_PROJECTED,
    PC_LAYER_EXACT_SLIDING_MENU,
    /* Saved geometry bytes 0x20 through 0x27 are reserved by the restore decoder. */
} pc_view_layer;
/* Geometry understood by the rasterizers. Keep these values for stream digests and classic parity. */
typedef enum {
    PC_VIEW_UNPLACED = -1,
    PC_VIEW_CENTER,
    PC_VIEW_LEFT,
    PC_VIEW_RIGHT,
    PC_VIEW_FILL,
    PC_VIEW_WORLD,
    PC_VIEW_PIXELS,
    PC_VIEW_PROJECTED,
    PC_VIEW_SLIDE,
} pc_view_geometry;

typedef struct {
    pc_view_geometry geometry;
    unsigned char exact;
} pc_view_placement;

static inline pc_view_placement pc_view_layer_geometry(pc_view_layer layer)
{
    switch (layer) {
    case PC_LAYER_CENTERED_IMAGE: return (pc_view_placement) { PC_VIEW_CENTER, 1 };
    case PC_LAYER_CLASSIC_LEFT: return (pc_view_placement) { PC_VIEW_LEFT, 1 };
    case PC_LAYER_CLASSIC_RIGHT: return (pc_view_placement) { PC_VIEW_RIGHT, 1 };
    case PC_LAYER_EXACT_COVER_IMAGE: return (pc_view_placement) { PC_VIEW_FILL, 1 };
    case PC_LAYER_EXACT_WORLD: return (pc_view_placement) { PC_VIEW_WORLD, 1 };
    case PC_LAYER_EXACT_VIEW_PIXELS: return (pc_view_placement) { PC_VIEW_PIXELS, 1 };
    case PC_LAYER_EXACT_PROJECTED: return (pc_view_placement) { PC_VIEW_PROJECTED, 1 };
    case PC_LAYER_EXACT_SLIDING_MENU: return (pc_view_placement) { PC_VIEW_SLIDE, 1 };
    case PC_LAYER_MENU_LEFT:
    case PC_LAYER_FIXED_LEFT: return (pc_view_placement) { PC_VIEW_LEFT, 0 };
    case PC_LAYER_MENU_RIGHT:
    case PC_LAYER_FIXED_RIGHT:
    case PC_LAYER_MINIMAP: return (pc_view_placement) { PC_VIEW_RIGHT, 0 };
    case PC_LAYER_MENU_CENTER:
    case PC_LAYER_FIXED_CENTER: return (pc_view_placement) { PC_VIEW_CENTER, 0 };
    case PC_LAYER_COVER_IMAGE: return (pc_view_placement) { PC_VIEW_FILL, 0 };
    case PC_LAYER_WORLD: return (pc_view_placement) { PC_VIEW_WORLD, 0 };
    case PC_LAYER_VIEW_PIXELS: return (pc_view_placement) { PC_VIEW_PIXELS, 0 };
    case PC_LAYER_PROJECTED: return (pc_view_placement) { PC_VIEW_PROJECTED, 0 };
    case PC_LAYER_SLIDING_MENU: return (pc_view_placement) { PC_VIEW_SLIDE, 0 };
    default: return (pc_view_placement) { PC_VIEW_UNPLACED, 0 };
    }
}

typedef enum {
    PC_VIEW_BACKGROUND_HELD,
    PC_VIEW_BACKGROUND_SKY,
    PC_VIEW_BACKGROUND_SIDE_MATTE,
} pc_view_background;

/* Producers choose the background policy at submission. */
void pc_draw_area_background(pc_view_background background);
extern int pc_screen_owner, pc_screen_owner_fill[3];
int pc_screen_owner_on(void);

/* The settings (project_settings.cpp reads and writes them; pc_view_parse / pc_view_text are the key `view_aspect`'s text). */
extern int pc_view_mode; /* 0 4:3, 1 16:9, 2 auto (the window's shape), 3 a ratio (pc_view_ratio) */
extern float pc_view_ratio, pc_view_aspect_min, pc_view_aspect_max;
int pc_view_parse(const char* text);
void pc_view_text(char* out, int size);
void pc_view_set_env(const char* value); /* ROOD_WIDESCREEN */
void pc_view_window(int w, int h); /* feed auto aspect the drawable area on the game thread */
double pc_view_aspect(void); /* the picture's shape now, w / h */
int pc_view_margin_now(void);
int pc_view_overlay_x(int x);
void pc_view_world_span_now(int x[2]);
/* The drawable area in window pixels, with the editor's reserved insets removed. */
void pc_view_area(int width, int height, const int inset[4], int area[4]);
/* Rectangle of the picture supplied to the viewport for this present. */
typedef struct { int x, y, w, h; } pc_view_source;

/* Source placement in the game viewport. The movie's display aspect is 4:3. */
typedef enum {
    PC_VIEW_GAME,
    PC_VIEW_MOVIE_FIT,
    PC_VIEW_MOVIE_FILL,
} pc_view_picture;

static inline pc_view_picture pc_view_picture_for(int movie, int fill)
{
    return !movie ? PC_VIEW_GAME : fill ? PC_VIEW_MOVIE_FILL : PC_VIEW_MOVIE_FIT;
}

/* The image's window rectangle (top-left origin), projection narrowing, and centered source crop. */
int pc_view_place_picture(const int area[4], const int inset[4], int mode, int narrowing,
    pc_view_picture picture, int rect[4], float crop[2]);
/* The viewport and source rectangles determine target sampling per axis. */
typedef struct {
    int view_w, view_h, source_w, source_h;
    int match_width;
    float ssaa;
} pc_view_sampling;
typedef struct { int output, source; } pc_sampling_axis;
extern int pc_view_square;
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
