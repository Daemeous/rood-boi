/* The classic look drawn in Lua: captures and the parity gate (plan
 * pc/docs/plans/2026-10-20-classic-ui-in-lua.md, §3). Pure C: no game
 * headers, so the walker and the comparison are probed on synthetic items
 * (pc/tests/classic_parity_probe.c).
 *
 *   capture   a site's draw items (the PC_CLASSIC hook's range, classic_hook.h)
 *             walked in the order they are drawn, each as its records
 *             (classic_records.h): RPC items
 *   parity    with the parity mode on (RPC classic {parity}, or
 *             ROOD_CLASSIC_PARITY=1; dev mode only) the game's own drawing
 *             stays live and the Lua classic draw of the same element runs
 *             into a shadow slot that is never drawn; the records of both are
 *             compared, and each kind's counters (frames, mismatches by
 *             field, the first difference) are kept: RPC classic {parity}
 *
 * Text needs nothing more: a glyph is a sprite whose texels and palette are
 * its code, before ui_text, which restyles at raster time and never changes
 * an item. */
#ifndef PC_CLASSIC_PARITY_H
#define PC_CLASSIC_PARITY_H
#ifdef __cplusplus
extern "C" {
#endif

typedef struct pc_classic_list pc_classic_list; /* records being made (classic_records.h) */

/* The classic kinds: the HUD layer's (hud.h PC_HUD_*, same numbers) and the
 * sites only the classic layer has. */
enum {
    PC_CLASSIC_NONE = 0,
    PC_CLASSIC_STATUS = 1, /* the timing word (BATTLE.PRG vs_battle_drawAbilityTimingResult) */
    PC_CLASSIC_CHAIN = 2,  /* 3 CHAINS (vs_battle_drawChainCount) */
    PC_CLASSIC_BUFF = 3,   /* WEAPON HUMAN +1 (vs_battle_drawEquipmentStatChange) */
    PC_CLASSIC_DAMAGE = 4, /* a number over an actor (vs_battle_drawActorValueLabel) */
    PC_CLASSIC_GAUGES = 8, /* the HP / MP / RISK gauges, digits, labels or RISK ZERO inside the panel (hud.h PC_HUD_GAUGES) */
    PC_CLASSIC_FIGURE = 9, /* Ashley's five limb sprites (hud.h PC_HUD_FIGURE) */
    PC_CLASSIC_STATUS_ICONS = 10, /* status carousel and count indicators */
    PC_CLASSIC_BATTLE_MODE = 11, /* sliding BATTLE MODE notice */
    PC_CLASSIC_ABILITY_ICONS = 12, /* ability label groups, cross and face buttons */
    PC_CLASSIC_ACTOR_WORD = 13, /* MISS and the combat labels over the actors (vs_battle_drawLockedFloatingLabel, vs_battle_drawActorStatusLabel) */
    PC_CLASSIC_TIMER = 14, /* the time attack's timer (5BF94.c _renderTimer) */
    PC_CLASSIC_EMOTE = 15, /* the emote balloons over the actors (2842C.c vs_battle_drawActorMarker, vs_battle_drawDirectionalGroundMarker) */
    PC_CLASSIC_TEXT_FRAME = 16, /* a text box's frame: the talk bubbles' and the info box's (vs_menu_drawTextBoxFrame) */
    PC_CLASSIC_TEXT_BAND = 17, /* a text box's band: the name window's (vs_menu_drawInformationBoxBackdrop) */
    PC_CLASSIC_BOX_TEXT = 18, /* a text box's text as _printVariableWidthFont sets it (its glyphs) */
    PC_CLASSIC_IMAGE = 19, /* a portrait or still (vs_render_drawGimLayer) */
    PC_CLASSIC_TARGET_ROW = 20, /* a target row: a part's name and its plate (58578.c vs_battle_drawSphereTargetLabel) */
    PC_CLASSIC_TARGET_LINE = 21, /* a selected row's leader lines (vs_battle_drawRightTargetLabelLink, vs_battle_drawLeftTargetLabelLink) */
    PC_CLASSIC_TARGET_MARKER = 22, /* the area target's marker (vs_battle_drawSpherePositionCursor) */
    PC_CLASSIC_MENU_BACKGROUND = 23, /* MAINMENU's background (58EC.c _renderBackground) */
    PC_CLASSIC_MENU_COMMAND = 24, /* the command title's sprite (_renderMenuCommand) */
    PC_CLASSIC_MENU_ROW = 25, /* a menu row (_renderMenuItems' emit: its window, label, counts, icons) */
    PC_CLASSIC_MENU_CURSOR = 26, /* the pointing hand (vs_mainMenu_renderCursor) */
    PC_CLASSIC_MENU_TABS = 27, /* the tab arrows, L1 / R1 (vs_mainMenu_renderTabNavigation) */
    PC_CLASSIC_OPTION_VALUE = 28, /* a row's value in our Option pages (classic_options.c draw_values) */
    PC_CLASSIC_ITEMS_CATEGORY = 29, /* Items' category icons (MENU3 items0.h _renderItemCategory) */
    PC_CLASSIC_ITEMS_STATUS_BUTTON = 30, /* Items' STATUS strip (MENU3 16C.c: its button, window and word) */
    PC_CLASSIC_EQUIP_STATS = 31, /* the equipment stats panel (MAINMENU C48.c vs_mainMenu_renderEquipStats) */
    PC_CLASSIC_DP_PP_BARS = 32, /* the DP / PP bars (C48.c vs_mainMenu_renderDpPpBars) */
    PC_CLASSIC_GEM_SLOTS = 33, /* a grip's gem slots (MENU3 items1.h _gripStatusView) */
    PC_CLASSIC_STAT_PAGE = 34, /* the class / affinity / type table (C48.c _renderStatPage) */
    PC_CLASSIC_OK_MARK = 35, /* the pulsing OK beside a menu's last choice (MENUC _drawOk, MENUD's top menu) */
    PC_CLASSIC_STORAGE_BUTTONS = 36, /* Storage's button strip (MENUD vs_menuD_exec) */
    PC_CLASSIC_STORAGE_COUNTS = 37, /* Storage's category counts (MENUD vs_menu_containerDrawCapacityCount's callers) */
    PC_CLASSIC_LOOT_CAPACITIES = 38, /* Loot's capacities strip (MENUB _displayInventoryCapacities) */
    PC_CLASSIC_DISCARD_COUNT = 39, /* a misc item's discard amount (items1.h _discardMenu, MENUD's copy) */
    PC_CLASSIC_RENAME_GRID = 40, /* the rename grid (MENU8 _renderRenameMenu) */
    PC_CLASSIC_RENAME_BOX = 41, /* a highlight box on it (MENU8 _highlightSelection) */
    PC_CLASSIC_FILE_MENU = 42, /* MENU7's file menu's frame (_drawFileMenu: drawn at once, PC_CLASSIC_IMMEDIATE) */
    PC_CLASSIC_FILE_ELEMENT = 43, /* a card's or a file's panel in it (_drawFileMenuElement: at once) */
    PC_CLASSIC_MENUF = 44, /* MENUF's screens (3B8.c: their sprite leaves, draw areas and prompt; currentMenu 15) */
    PC_CLASSIC_MENUF_LOAD = 45, /* MENUF's VRAM uploads (its TIMs, the pulsed CLUT row: at once) */
    PC_CLASSIC_MAP_ROOMS = 46, /* the map's rooms and their markers (MENU5 4D8.c _renderMap's room loop) */
    PC_CLASSIC_MINIMAP = 47, /* the field's area map in the corner (146C.c vs_field_drawRoomScene: its rooms by vs_field_drawMinimapScene) */
    PC_CLASSIC_STATUS_PANEL = 48, /* the whole status display (vs_battle_drawBattleHud): captured only */
    PC_CLASSIC_KINDS = 49
};
const char* pc_classic_kind_name(int kind); /* "status", ...; "" for none */
int pc_classic_kind_of(const char* name);   /* 0 unknown */

/* How the walker anchors an item its placement does not: by its key (pc_frame_item_key: compared, never read). */
typedef struct {
    int (*anchor)(const unsigned* key, void* user);
    void* user;
} pc_classic_walker;
/* The game's: centred (its items carry their placement). */
pc_classic_walker pc_classic_guest(void); /* (made at the call: no host data points at the
                                              * engine library's functions, which reload in place) */

/* The runs placed at the slot `head` whose markers lie in [lo, hi) (the frame's tables hold no links: a screen is items a marker
 * places at a slot), in drawing order: their records added to the list. */
void pc_classic_walk(const pc_classic_walker* walker, const unsigned* head, const void* lo, const void* hi, pc_classic_list* out);
/* ROOD_CLASSIC_ITEMS=1 (dev): the claims of sites the game draws as packets draw as items too, so a display
 * comparison with it on and off covers the packets-to-items path (build_compare.py --new-env). */
int pc_classic_force_items(void);
void pc_classic_items_note(int converted, int type);
/* The items of [first, end) in drawing order: those no marker places in a table (a frame with no ordering table: ENDING's; items a marker
 * places are read by the walk above, where the marker is), or with `placed` every one. */
void pc_classic_walk_items(const pc_classic_walker* walker, int first, int end, int placed, pc_classic_list* out);
/* A draw at once's items, in the order they were made (as its run draws them: draw_items.c kept runs). */
void pc_classic_walk_made(const pc_classic_walker* walker, int first, int end, pc_classic_list* out);
/* The markers of [lo, hi) turned into no-ops (their length 0: the draw skips them) and their items not drawn; how many. */
int pc_classic_suppress(void* lo, void* hi);
/* The same for the runs placed at an ordering-table slot (head) whose markers lie in [lo, hi). */
int pc_classic_suppress_linked(const unsigned* head, void* lo, void* hi);

/* ---- capture and parity (game thread) ---- */
#define PC_CLASSIC_CAPTURE 2048 /* records kept per capture (MENUF's congratulations draw about 270 items, a bracketed one is three records) */
/* Sites capture only once asked (RPC items turns it on) or in parity. */
int pc_classic_capturing(void);
void pc_classic_capture_on(void);
/* A site drew (the game's items, live): their records kept as the kind's last capture. */
void pc_classic_capture_game(int kind, const pc_classic_list* made, unsigned vsync, const char* text);
/* The parity mode: settings-free, dev mode only (ROOD_RPC set or ROOD_DEV=1).
 * pc_classic_parity_on: the mode is on (ROOD_CLASSIC_PARITY=1 at start, RPC). */
int pc_classic_parity_on(void);
void pc_classic_parity_set(int on);
/* The Lua draw of the element just captured: compared with the game's
 * capture of the same kind (the same frame). */
void pc_classic_parity_compare(int kind, const pc_classic_list* lua, unsigned vsync);
/* The Lua draw could not run in parity (no classic claim, it failed): counted. */
void pc_classic_parity_skip(int kind, const char* why);
void pc_classic_parity_reset(void);
/* RPC: items {kind}: the last capture's records (and in parity the Lua one) as JSON;
 * classic {parity: true|false, reset}: the counters. The length, or < 0
 * with the error in out. */
int pc_classic_items_rpc(const char* kind, char* out, int size);
int pc_classic_parity_json(char* out, int size);

/* ---- immediate draws (classic_hook.h PC_CLASSIC_IMMEDIATE: DrawPrim / LoadImage at once, no ordering table) ----
 * A range's capture is the records of every item it draws and of every VRAM transfer (an upload with a hash of its pixels, a read), in
 * the order made. */
/* A range opens (one at a time) at the claim's site (its kind); hold: the game's draws and uploads are kept back (not done) until it
 * closes, in the same game frame: pc_classic_immediate_frame_close (draw_items.c, where the game frame closes) faults on a range open. */
void pc_classic_immediate_open(int site, int hold);
void pc_classic_immediate_frame_close(void);
/* A draw at once's items (draw_items.c immediate_kept) and boot_sdk.c's LoadImage, StoreImage: recorded while a range is
 * open; 1 when held back (not to be done now: items are drawn as a run, or left out, at the release). A read is always
 * done (the game reads it). */
int pc_classic_immediate_items(int first, int end);
int pc_classic_immediate_load(int x, int y, int w, int h, const void* pixels);
void pc_classic_immediate_store(int x, int y, int w, int h);
/* The range closes: its records, until the next opens. Then pc_classic_immediate_release: the held draws done now
 * (replay 1: no claim drew it) or dropped (0). */
const pc_classic_list* pc_classic_immediate_close(void);
void pc_classic_immediate_release(int replay);
/* Whether the range held everything back (0: it was not asked to, or too much: done at once from there on; a claim
 * may draw instead only when it did). */
int pc_classic_immediate_held(void);
/* The open range keeps its uploads' pixels (MENUF's: a claim uploads them with d.image_load's handle), and the
 * range's upload i (0..: in order; its rectangle, its pixels kept, else NULL), after it closed, until the next opens. */
void pc_classic_immediate_keep(void);
/* The arena a claim's immediate draw is made in (its packets, at once; 32-bit words): classic_parity.c's own. */
#define PC_CLASSIC_IMMEDIATE_ARENA_WORDS (32 * 1024)
void* pc_classic_immediate_arena(void);
int pc_classic_immediate_uploads(void); /* the uploads the range recorded */
const void* pc_classic_immediate_upload(int i, int* x, int* y, int* w, int* h);
/* MENUF's screens (3B8.c: the congratulations, the time attack's start and end, the cube puzzle's start, end and quit;
 * currentMenu 15), drawn through the ordering table by a few leaves (_renderTextureFadeIn and its kin, the stat
 * wheel's lines and draw areas, the PRESS BUTTON prompt). A frame's calls in the order made, each as the leaf was
 * called (before its own tests): op (PC_CLASSIC_MENUF_*), the _disMap entry it names (tex, and its texels u, v, w, h,
 * tpage, clut as C reads them), the place, and a / b and the two colour words (P_CODE: r, g, b, code) by op:
 *   FADE (_renderTextureFadeIn) a the brightness; FADE_CLUT (_renderTextureFadeInClut) a the brightness, b the CLUT;
 *   TINT (_renderTextureFadeInTint), POP (_renderTexturePopIn) the colours; WIPE (_renderTextureWipe) the colours,
 *   a the wipe's edge; WHEEL (_renderAnimatedStatWheel) the entry's lines; AREA (the stat wheel's DR_AREA) x, y, a w,
 *   b h; PROMPT (_renderPressButtonPrompt) a its slide step, b the blink timer, its words (the game's) in prompt; LINE (the rank
 *   screen's score, map and bonus lines, before their calls: nothing drawn) tex the line's first picture, x its centre, a the value
 *   it shows when done (the score, the map completion; the bonus: its wheel's speed, 0 at rest), b the bonus's picture it is
 *   centred by (the game's: AGL, with its sign and a figure). */
enum {
    PC_CLASSIC_MENUF_FADE = 1,
    PC_CLASSIC_MENUF_FADE_CLUT,
    PC_CLASSIC_MENUF_TINT,
    PC_CLASSIC_MENUF_POP,
    PC_CLASSIC_MENUF_WIPE,
    PC_CLASSIC_MENUF_WHEEL,
    PC_CLASSIC_MENUF_AREA,
    PC_CLASSIC_MENUF_PROMPT,
    PC_CLASSIC_MENUF_LINE
};
typedef struct {
    unsigned char op, tex;
    short u, v, w, h;
    unsigned short tpage, clut;
    short x, y;
    int a, b;
    unsigned colour[2];
    unsigned char layer; /* pc_view_layer for the piece this call draws */
} pc_classic_menuf_call;
#define PC_CLASSIC_MENUF_CALLS 128
#define PC_CLASSIC_MENUF_ENDING 16 /* (a screen: ENDING's, past MENUF's submenus 0..6) */
typedef struct {
    int screen, count; /* the submenu (menuFSubmenu; PC_CLASSIC_MENUF_ENDING: ENDING's MISSION COMPLETE screen, the
                        * same leaves: D4.c); count -1: more calls than the record holds */
    unsigned char prompt[2][8];
    pc_classic_menuf_call call[PC_CLASSIC_MENUF_CALLS];
} pc_classic_menuf;
/* MENUF's calls this frame (hud_bridge.c's copy of the game's record), kept out of the save state's sections. */
pc_classic_menuf* pc_classic_menuf_calls(void);
/* The classic draws' own VRAM buffer (d.image_store / d.image_restore): its 1024 pixels and rect (x, y, w, h). */
unsigned short* pc_classic_image_buffer(int** rect);

#ifdef __cplusplus
}
#endif
#endif
