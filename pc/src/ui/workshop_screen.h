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

void pc_ws_set_provider(const pc_ws_provider* p);

/* The pad's edges go to the plugin (1, the default) or are kept from it (0: a list of the game's own has the pad). Reset when the
 * screen closes. */
void pc_ws_buttons(int on);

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

#ifdef __cplusplus
}
#endif
#endif
