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
double pc_view_aspect(void)
{
    refresh();
    return cache.aspect;
}
int pc_view_square = 1;
int pc_view_need_h(int view_w, int view_h, int display_w, int display_h)
{
    if (!pc_view_square || view_w <= 0 || view_h <= 0 || display_w <= 0 || display_h <= 0)
        return view_h;
    long long wide = ((long long)view_w * display_h + display_w - 1) / display_w; /* the height whose need per display row is the width's per display column */
    return wide > view_h ? (int)wide : view_h;
}
int pc_view_margin_now(void) { return pc_view_margin(pc_view_n()); } /* (the Zig game's read: psx.viewMargin) */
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
