/* The screen fade layer (T2, pc/docs/plans/2026-12-06-t2-native-ui.md): what a game frame publishes about the full-screen fades it
 * draws (PC_UI_SCREEN_FADE, draw_items.c pc_screen_fade, pc_screen_fade_step, pc_screen_fade_immediate), and how the renderer evaluates it at an
 * image of the display.
 *
 * Published per game frame: a `level` (0..255; or, for a screen that keeps its picture, the `step` it subtracts a frame), its sign and its place
 * in the draw order. The sites: the transition, the credits' skip, Game Over's exit, the file menu's fade-out, the title's and the soft reset's
 * steps. The renderer never reads a level off the quads the game draws. An image between two game frames is the same picture at the level the
 * line between the two frames' levels has at that moment (a fade is a function of time: the game's steps are samples of it).
 *
 * Nothing here looks at a drawn picture: it takes the published numbers and the time. */
#ifndef ROOD_SCREEN_FADE_H
#define ROOD_SCREEN_FADE_H

/* Where an image lies between the game frame it follows and the one it is shown with: `since` vsyncs after the newer frame arrived, `phase` of a
 * vsync more (the display's own images between vsyncs), the game frame `interval` vsyncs long. 0 at the older frame's picture, 1 at the newer's. */
static inline float pc_screen_fade_time(int since, float phase, unsigned interval)
{
    float t = ((float)since + phase) / (float)(interval ? interval : 1);
    return t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
}

/* The level at `t` between the two frames' (a frame without a fade has 0). Levels of opposite signs (a black that turns to white, or white to
 * black) have no line between them: it would pass 0, the picture shown as drawn, which the game never shows there. The older frame's level
 * holds until the newer's. */
static inline float pc_screen_fade_level(float from, float to, float t)
{
    if (from * to < 0.0f)
        return t < 1.0f ? from : to;
    return from + (to - from) * t;
}

#endif
