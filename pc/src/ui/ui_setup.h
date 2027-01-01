/* The first-run setup screen (ui_setup.cpp the steps, ui_setup_draw.cpp the picture): choose the disc image, unpack it, choose how the game
 * looks. It runs before the game when there are no game files (pc_setup_run, called by boot_runtime.c game_start), on the window that is
 * already open. Its words, layout sizes, the Original and Enhanced sets and the Custom pages are data: pc/assets/ui/setup.json.
 * pc/docs/plans/2026-12-11-first-run-setup-design.md */
#ifndef PC_UI_SETUP_H
#define PC_UI_SETUP_H
#ifdef __cplusplus
extern "C" {
#endif
enum pc_setup_mode { SETUP_FIRST_RUN, SETUP_FROM_OPTIONS };

/* Whether this start should open the screen. No with ROOD_ASSETS set, without a window, or with a whole unpacked tree. A player's start
 * (player_start.h) without one: yes, unless ROOD_DISC names an image that passes the check. A launcher's: when there is nothing to read the
 * game from. A test's (ROOD_TEST) never does. ROOD_SETUP=1 always opens it, 0 never. */
int pc_setup_needed(void);
/* The first run's own loop: returns when the player finished it; closing the window or QUIT ends the program. Game thread. */
void pc_setup_run(void);

int pc_setup_active(void);  /* it shows: it takes the keyboard, the mouse and the pad */
int pc_setup_typing(void);  /* its path field takes text */
/* The pad this vsync (PAD_*), from boot_window.c: what is left for the game, nothing while the screen shows and never a button still held from
 * then. */
unsigned pc_setup_buttons(unsigned held);
void pc_setup_open(void); /* Options > Display > Setup: over the running game's menu */
/* A key (SDL's keycode; ctrl: held with Control) and typed text, from dev_overlay.cpp: 1 when the screen used it. armed: no key is held since the
 * path field opened. */
int pc_setup_key(int key, int down, int repeat, int ctrl, int armed);
void pc_setup_text(const char* text);

/* The set the settings match now: "original", "enhanced", or "custom". */
const char* pc_setup_look(void);
/* RPC `setup` {action: state | open | check_again | image {path} | next | back | cancel | display {fullscreen, width, height} | look {choice} | apply |
 * option {key, value} | page {id} | finish}: the reply's length; negative: `out` is why not. */
int pc_setup_rpc(const char* params, char* out, int size);
#ifdef __cplusplus
}
#endif
#endif
