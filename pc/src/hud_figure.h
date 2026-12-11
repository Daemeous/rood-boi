/* Ashley's body-part figure of the battle HUD as his shaded model (pc/docs/plans/2026-12-10-ashley-status-figure.md; hud_figure.c). */
#ifndef ROOD_HUD_FIGURE_H
#define ROOD_HUD_FIGURE_H
#ifdef __cplusplus
extern "C" {
#endif

enum { PC_FIGURE_AUTO = 0, PC_FIGURE_SPRITE = 1, PC_FIGURE_MODEL = 2 };
enum { PC_FIGURE_PARTS = 5 /* the game's limbs */, PC_FIGURE_BONES = 32 };

/* Settings (project_settings.cpp hud_figure*; the dev tools panel; RPC settings). */
extern int pc_hud_figure_mode;                 /* PC_FIGURE_*: auto follows the modern menus (ui_menus) */
extern float pc_hud_figure_pose[2];       /* the animation number and the frame (168, 1: Ashley's battle stance) */
extern float pc_hud_figure_bones[PC_FIGURE_BONES]; /* the limb (0..4: the game's order, the arm on the viewer's left, the other arm, head, body, legs) each bone of Ashley's model belongs to (-1: the body) */
extern float pc_hud_figure_view[3];       /* the model's turn about the vertical (degrees), its tilt (degrees), and its size (1: the sprites' height) */
extern float pc_hud_figure_offset[2];     /* from the sprites' box: game pixels (x, y), + right and down */
extern float pc_hud_figure_key[3], pc_hud_figure_fill[3]; /* the lights: azimuth (degrees, + toward the viewer's right), elevation, strength */
extern float pc_hud_figure_fill_color[3]; /* the fill light's colour (cool) */
extern float pc_hud_figure_rim[2];        /* the rim light's strength and sharpness */
extern float pc_hud_figure_ambient, pc_hud_figure_wrap;  /* the light everywhere, and how far the key's light wraps past the terminator (0 hard .. 1 soft) */
extern float pc_hud_figure_saturation, pc_hud_figure_brightness; /* applied to the game's condition colours */
extern float pc_hud_figure_colors[5][3];  /* >= 0: a condition's colour (0..1), instead of the game's (index = the game's condition: 0 Critical .. 4 Excellent) */
extern float pc_hud_figure_hem;           /* where the skirt's hem is, a fraction of the model's height from the top: the body above, the legs below */
extern float pc_hud_figure_edge;          /* the soft edge's width, window pixels (0 hard) */
extern float pc_hud_figure_outline;       /* the outline around the silhouette: its width in game pixels (0 off) */
extern float pc_hud_figure_outline_color[3]; /* and its colour (r g b, 0..1; black) */

/* Whether the figure is drawn as the model now: the setting (auto: the modern menus on), the hardware renderer on Vulkan. */
int pc_hud_figure_native(void);
/* Game thread: the game's colour table (vs_battle_limbStatusColors, the condition's index) and the model's build (the first time, and after a change of the pose, the view or the bones). */
void pc_hud_figure_game_colors(const unsigned* words, int count);
void pc_hud_figure_prepare(void);

typedef struct {
    float xy[3][2];
    unsigned char rgb[3][3];
    short cover[3]; /* the soft edge's triangles: each corner's coverage, 0..256 */
    unsigned char soft;    /* drawn by its coverage (the soft edge's) */
    unsigned char outline; /* the outline's, drawn before the figure (under it) */
} pc_figure_tri;
/* The renderer's: the model's triangles for the conditions, placed in the box (x scaled by `k`: the view's), back to front, in game pixels: the faces
 * (*opaque of them), then the soft edge's, along the outer outline, `soft_x` and `soft_y` game pixels wide (0: none), then the outline's (the `outline` ones: a black rim of
 * pc_hud_figure_outline game pixels round the silhouette, to be drawn first). Returns the count (0: none built). */
int pc_hud_figure_triangles(const unsigned char status[5], float x, float y, float w, float h, float k, float soft_x, float soft_y, pc_figure_tri* out,
    int max, int* opaque);
enum { PC_FIGURE_TRIANGLES = 8192 };

#ifdef __cplusplus
}
#endif
#endif
