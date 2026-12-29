/* The workshop screen a plugin may take over (registry kind menu.workshop_screen, pc/docs/Extensions.md "Menu extensions").
 * Setup > Combine (MENUC, 168.c, the original look) and the modern Workshop's Combine command open the plugin's screen
 * instead of the Combine top menu while a loaded plugin has registered one. The core owns the pad and the frame: the
 * plugin gets the pad's pressed edges (every button but Triangle, which leaves the menu as it does everywhere) and one
 * tick a frame, and says what happens next: keep running, go back to the Setup list (the Workshop's commands), or hand
 * the screen back to the original Combine. While it is open the plugin may run the core's effects (rood.game.effect.run).
 * Without a registered screen, every call below says "none" and the menus are the original's. Game thread only. */
#ifndef ROOD_UI_WORKSHOP_SCREEN_H
#define ROOD_UI_WORKSHOP_SCREEN_H

#ifdef __cplusplus
extern "C" {
#endif

enum { PC_WS_RUNNING = 0, PC_WS_BACK = 1, PC_WS_CLASSIC = 2 };
enum { PC_WS_LOOK_CLASSIC = 0, PC_WS_LOOK_MODERN = 1 };

/* The Lua host's side (NULL members: nothing). */
typedef struct {
    int (*held)(void);                /* a loaded plugin registered the screen */
    void (*open)(int look);
    void (*button)(const char* name); /* PS1 button names, edges only: "cross", "circle", "up", ... */
    int (*tick)(void);                /* PC_WS_* */
    void (*close)(void);              /* the menu left by any path, the plugin unloaded */
} pc_ws_provider;

const pc_ws_provider* pc_ws_host_provider(void); /* the Lua host's (lua_api_menu_ext.cpp) */

/* The pad's edges go to the plugin (1, the default) or are kept from it (0: a list of the game's own has the pad). Reset when the
 * screen closes. */
void pc_ws_buttons(int on);
/* A footer prompt was clicked: its button (PC_PROMPT_*, the PAD bit's index) is pressed for the next tick, as the pad's edge is.
 * Dropped while the plugin gets no edges; a button the plugin never gets (Triangle) does nothing. */
void pc_ws_screen_press(int prompt);

/* A plugin's screen replaces Combine now. */
int pc_ws_screen_held(void);
/* One frame of the open screen (the first call opens it): feeds the pad's pressed edges, returns PC_WS_*. A plugin that
 * went away while it was open ends it: PC_WS_BACK. */
int pc_ws_screen_tick(int look);
/* The screen is open now. */
int pc_ws_screen_open(void);
/* The menu left the screen by any path (back, the original Combine, Triangle, the menu closing): the plugin's close runs
 * once; nothing when it is not open. */
void pc_ws_screen_close(void);

/* What the modern hand-off (ui_workshop_draw.cpp, the plugin branch of draw_workshop) shares with the plugin, read by
 * rood.game.workshop_screen.frame / prompts. All of it is cleared when the screen closes. */
#define PC_WS_PROMPTS 5 /* footer prompts a plugin may add (Triangle follows them) */
#define PC_WS_CRUMBS 3  /* crumb parts after "Combine" */
/* The layout frame the branch drew in: window = (ox, oy) + layout * k, the layout W x H, the body's top in layout units. */
void pc_ws_modern_frame(float ox, float oy, float k, float W, float H, float top);
/* The last frame as out[6] = ox, oy, k, W, H, top; 0 when the branch did not draw in the last two presented frames. */
int pc_ws_modern_frame_get(float out[6]);
/* The plugin's footer prompts: n of them (PC_PROMPT_* in b0, b1 or -1, a verb each) and crumbs parts; strings are copied (31 bytes). n = 0 clears. */
void pc_ws_prompts_set(int n, const int* b0, const int* b1, const char* const* verbs, int crumbs, const char* const* crumb);
/* Prompt i (0 .. n - 1): 1 and its buttons and verb, 0 past the end. */
int pc_ws_prompts_get(int i, int* b0, int* b1, const char** verb);
/* Crumb part i, NULL past the end. */
const char* pc_ws_crumb_get(int i);

#ifdef __cplusplus
}
#endif
#endif
