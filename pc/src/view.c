/* The viewport record's live value (view.h): from the aspect setting (settings key view_aspect) and the window.
 *
 *   view_aspect 4:3 | 16:9 | auto | W:H | a number     what the picture is shaped like; auto: the window's shape
 *   view_aspect_min, view_aspect_max                    the clamp on the shape (data: a window wider than the max shows bars)
 *
 * Narrower than 4:3 clamps to 4:3 with bars (the picture widens, it never narrows: no Vert+). The old key `widescreen 0 | 1` reads as
 * `view_aspect 4:3 | 16:9`, so an existing settings file keeps its picture. */
#include "view.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int pc_screen_owner = 1;
int pc_screen_owner_fill[3];

/* The setting, with ROOD_SCREEN_OWNER=0 / 1 over it (comparisons of builds: build_compare --new-env). */
int pc_screen_owner_on(void)
{
    static int env = -2;
    if (env == -2)
        env = getenv("ROOD_SCREEN_OWNER") && *getenv("ROOD_SCREEN_OWNER") ? atoi(getenv("ROOD_SCREEN_OWNER")) != 0 : -1;
    return env >= 0 ? env : pc_screen_owner != 0;
}

enum { MODE_4_3, MODE_16_9, MODE_AUTO, MODE_RATIO };
int pc_view_mode = MODE_4_3;
float pc_view_ratio = 16.0f / 9.0f;                 /* MODE_RATIO */
float pc_view_aspect_min = 4.0f / 3.0f, pc_view_aspect_max = 32.0f / 9.0f;
int pc_view_live;                                    /* the present header's copy (present_header.c fills it) */

static int window_w = 4, window_h = 3;               /* the picture's area in the window (pc_view_window) */
static struct { int mode, w, h; float ratio, lo, hi; int n; double aspect; } cache = { -1 };

/* The aspect the picture has now, in w / h. */
static double wanted_aspect(void)
{
    switch (pc_view_mode) {
    case MODE_16_9: return 16.0 / 9.0;
    case MODE_AUTO: return (double)window_w / (double)(window_h > 0 ? window_h : 1);
    case MODE_RATIO: return pc_view_ratio;
    default: return 4.0 / 3.0;
    }
}
static void refresh(void)
{
    if (cache.mode == pc_view_mode && cache.w == window_w && cache.h == window_h && cache.ratio == pc_view_ratio
        && cache.lo == pc_view_aspect_min && cache.hi == pc_view_aspect_max)
        return;
    double a = wanted_aspect(), lo = pc_view_aspect_min > 4.0 / 3.0 ? pc_view_aspect_min : 4.0 / 3.0; /* (never narrower than 4:3) */
    double hi = pc_view_aspect_max > lo ? pc_view_aspect_max : lo;
    if (!(a > lo))
        a = lo; /* (also a NaN) */
    if (a > hi)
        a = hi;
    cache.mode = pc_view_mode, cache.w = window_w, cache.h = window_h, cache.ratio = pc_view_ratio, cache.lo = pc_view_aspect_min, cache.hi = pc_view_aspect_max;
    cache.aspect = a;
    cache.n = a <= 4.0 / 3.0 + 1e-9 ? 0 : (int)llround((double)PC_VIEW_ONE * (1.0 - (4.0 / 3.0) / a));
}
int pc_view_n(void)
{
    refresh();
    return cache.n;
}
/* Convert the narrowed map projection to the centered 2D layer's coordinates.
 * Preserve the map's integer rounding at either side of the projection center. */
int pc_view_overlay_x(int x)
{
    extern int pc_widescreen_layout __attribute__((weak));
    int narrowing = pc_view_n();
    if (!narrowing || (&pc_widescreen_layout && pc_widescreen_layout == 0))
        return x;

    const int center = PC_VIEW_BASE_W / 2;
    const long long scale = PC_VIEW_ONE - narrowing;
    const long long distance = x - center;
    const long long magnitude = distance < 0 ? -distance : distance;
    int offset = (int)((magnitude * PC_VIEW_ONE + scale / 3) / scale);
    return center + (distance < 0 ? -offset : offset);
}
double pc_view_aspect(void)
{
    refresh();
    return cache.aspect;
}
void pc_view_area(int width, int height, const int inset[4], int area[4])
{
    area[0] = inset[0];
    area[1] = inset[1];
    area[2] = width - inset[0] - inset[2];
    area[3] = height - inset[1] - inset[3];
    if (area[2] < 64 || area[3] < 48) {
        area[0] = area[1] = 0;
        area[2] = width;
        area[3] = height;
    }
}

static void fit_picture(const int area[4], int narrowing, int integer_scale, int rect[4])
{
    const int width = area[2], height = area[3];
    const long long aspect_w = 4LL * PC_VIEW_ONE;
    const long long aspect_h = 3LL * (PC_VIEW_ONE - narrowing);
    int w = width;
    int h = (int)((width * aspect_h + aspect_w / 2) / aspect_w);
    if (h > height) {
        h = height;
        w = (int)((height * aspect_w + aspect_h / 2) / aspect_h);
    }
    if (integer_scale) {
        const int base_h = 240;
        const int base_w = (int)((base_h * aspect_w + aspect_h - 1) / aspect_h);
        const int scale_x = w / base_w, scale_y = h / base_h;
        const int scale = scale_x < scale_y ? scale_x : scale_y;
        if (scale > 0) {
            w = base_w * scale;
            h = base_h * scale;
        }
    }
    rect[0] = area[0] + (width - w) / 2;
    rect[1] = area[1] + (height - h) / 2;
    rect[2] = w;
    rect[3] = h;
}

static void crop_movie(int width, int height, float uv[2])
{
    if (width <= 0 || height <= 0)
        return;
    const float relative_aspect = ((float)width / (float)height) * (3.0f / 4.0f);
    uv[0] = fminf(relative_aspect, 1.0f);
    uv[1] = fminf(1.0f / relative_aspect, 1.0f);
}

int pc_view_place_picture(const int area[4], const int inset[4], int mode, int narrowing,
    pc_view_picture picture, int rect[4], float crop[2])
{
    if (picture == PC_VIEW_MOVIE_FIT) {
        narrowing = 0;
        if (mode == 1)
            mode = 0;
    }

    /* The editor panel always keeps the image's aspect. */
    const int in_panel = (inset[0] | inset[1] | inset[2] | inset[3]) != 0;
    if (mode == 0 || mode == 2 || in_panel)
        fit_picture(area, narrowing, mode == 2, rect);
    else
        memcpy(rect, area, 4 * sizeof *rect);

    crop[0] = crop[1] = 1.0f;
    if (picture == PC_VIEW_MOVIE_FILL)
        crop_movie(rect[2], rect[3], crop);
    return narrowing;
}

int pc_view_square = 1;
int pc_view_margin_now(void) { return pc_view_margin(pc_view_n()); }
void pc_view_world_span_now(int x[2]) { pc_view_world_span(pc_view_n(), x); }
/* The window area the picture fills (the present header's fill, on the game thread, passes the window's size less the editor's docks). */
void pc_view_window(int w, int h)
{
    if (w > 0 && h > 0)
        window_w = w, window_h = h;
}

/* Settings text: `4:3`, `16:9`, `auto`, `W:H` or a decimal ratio (2.39). Returns 1 when it was understood. */
int pc_view_parse(const char* text)
{
    char name[40] = "";
    double w, h, x;
    if (sscanf(text, "%39s", name) != 1)
        return 0;
    if (!strcmp(name, "auto"))
        pc_view_mode = MODE_AUTO;
    else if (sscanf(name, "%lf:%lf", &w, &h) == 2 && w > 0 && h > 0)
        x = w / h, pc_view_mode = fabs(x - 4.0 / 3.0) < 1e-3 ? MODE_4_3 : fabs(x - 16.0 / 9.0) < 1e-3 ? MODE_16_9 : MODE_RATIO, pc_view_ratio = (float)x;
    else if (sscanf(name, "%lf", &x) == 1 && x > 0.5 && x < 20)
        pc_view_mode = fabs(x - 4.0 / 3.0) < 1e-3 ? MODE_4_3 : fabs(x - 16.0 / 9.0) < 1e-3 ? MODE_16_9 : MODE_RATIO, pc_view_ratio = (float)x;
    else
        return 0;
    return 1;
}
/* The setting as the file writes it. */
void pc_view_text(char* out, int size)
{
    if (pc_view_mode == MODE_AUTO)
        snprintf(out, (size_t)size, "auto");
    else if (pc_view_mode == MODE_16_9)
        snprintf(out, (size_t)size, "16:9");
    else if (pc_view_mode == MODE_RATIO)
        snprintf(out, (size_t)size, "%g", (double)pc_view_ratio);
    else
        snprintf(out, (size_t)size, "4:3");
}
/* ROOD_WIDESCREEN (1 is 16:9, 0 is 4:3, or any of the above). */
void pc_view_set_env(const char* value)
{
    if (!strcmp(value, "1"))
        value = "16:9";
    else if (!strcmp(value, "0"))
        value = "4:3";
    pc_view_parse(value);
}
