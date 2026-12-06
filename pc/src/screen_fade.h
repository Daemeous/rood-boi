/* The screen fade layer (T2, pc/docs/plans/2026-12-06-t2-native-ui.md): what a game frame publishes about the full-screen fade quads it drew, and
 * how the renderer evaluates it at an image of the display.
 *
 * Published per game frame (gpu_hw.c record_fade): `level`, the largest fade quad's amount (0..1; positive subtracts from the picture, negative
 * adds to it) and where the quads land. Every fade the game draws as a flat full-screen quad is covered: the title's, a door's, the credits' skip,
 * a Game Over exit. The game's own picture at a game frame is the quads at their amounts; an image between two game frames is the same picture at
 * the level the line between the two frames' levels has at that moment (a fade is a function of time: the game's steps are samples of it).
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

/* The level at `t` between the two frames' (a frame without a fade has 0). */
static inline float pc_screen_fade_level(float from, float to, float t)
{
    return from + (to - from) * t;
}

/* What the newer frame's fade quads (drawn at their own amounts: `drawn`, the frame's level) are scaled by to show `level` instead: 0 when the level
 * has the other sign (a quad subtracts or adds, and the line between the two crosses nothing in between). */
static inline float pc_screen_fade_gain(float drawn, float level)
{
    float gain = drawn != 0.0f ? level / drawn : 0.0f;
    return gain < 0.0f ? 0.0f : gain;
}

#endif
