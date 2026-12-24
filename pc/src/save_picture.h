/* The picture a save keeps of its room (pc/src/save_picture.cpp), and the small copy of it the file screens'
 * rows draw. The game's own screens call these (MENU7 260.c, TITLE 22C.c); the settings are data
 * (save_picture* keys: the settings RPC, the developer overlay's Saves panel). */
#ifndef ROOD_SAVE_PICTURE_H
#define ROOD_SAVE_PICTURE_H
#ifdef __cplusplus
extern "C" {
#endif

/* Settings. */
extern int pc_save_picture;        /* 1: a save keeps a picture of the room (0: the game's own place picture only) */
extern int pc_save_picture_ashley; /* 1: Ashley stays in it (enemies and characters never do), 0: a clean place */
extern int pc_save_picture_size[2]; /* the stored picture's size in pixels (width, height; its framing is their ratio), captured at this size whatever the window */
extern int pc_save_picture_settle; /* game frames the hidden room draws (offscreen) before the capture is taken */
extern int pc_save_picture_hold;   /* game frames the capture may take before the save goes without a picture */
extern int pc_save_picture_still_frames; /* game frames in a row the menu's view stands still (MAINMENU pc_mainmenu_still) before the capture starts */
extern int pc_save_picture_still_wait;   /* game frames the menu may take to stand still: the capture starts then whatever */
extern float pc_save_picture_zoom;   /* 1: the widest such frame the view holds; 2: half as wide, nearer */
extern float pc_save_picture_dx, pc_save_picture_dy; /* the frame's place in the room for the view, -1..1 */
extern float pc_save_picture_light_radius;   /* world units around the save point's sigil within which its baked light is left out of the capture */
extern float pc_save_picture_light_strength; /* 0..1: how much of it (1: the floor there takes the room's own floor colour) */
extern int pc_save_picture_vram[2];  /* where the rows' small pictures are put in VRAM (x, y: a 128 x 96 area) */

/* The row pictures: this many small pictures at a time (one per list row element), each 64 x 32 15-bit texels
 * the file element draws as a sprite. */
enum { PC_SAVE_PICTURE_CELLS = 5, PC_SAVE_PICTURE_W = 64, PC_SAVE_PICTURE_H = 32 };

/* The room's picture for a save at this save location (the save point's id, point + 1): asks for it (the HUD, the
 * game's 2D layer, the save point and the characters hidden meanwhile; drawn from the location's camera in
 * pc/assets/save_pictures/cameras.json, the player's own where the table has none) and keeps it for the next save.
 * Poll each game frame until it returns 1 (taken, or given up on). */
void pc_save_picture_begin(int location);
/* DATA chosen at a save point (MAINMENU C48.c): 1 when a picture would be taken (the setting on, and a Vulkan window to draw the capture),
 * so the menu's fade holds where it covers the field for it (58EC.c pc_mainmenu_picture_hold). */
int pc_save_picture_wanted(void);
/* After pc_save_picture_poll returned 1: the game frames the capture's last presents still go offscreen (the fade holds through them). */
int pc_save_picture_tail_frames(void);
/* The game's state was put back (a rewind or a save state: state_rewind.c, snapshot.c): a picture asked for or
 * under way is dropped, and what it hid comes back. */
void pc_save_picture_restored(void);
/* BATTLE's view matrix: the capture's camera (position and look-at, world units << 12), 1 while one is in force. */
int pc_save_picture_camera(int* position, int* look_at);
/* The same camera's yaw in the game's angles (the room's cut-away walls follow it), 1 while the capture's camera is in force. */
int pc_save_picture_yaw(int* vy);
/* The developer panel: set a location's camera, hold or drop its preview, write the table to its file (1, else why). */
void pc_save_picture_view_set(int location, int zone, int room, const float position[3], const float target[3], float zoom);
int pc_save_picture_preview_get(void);
void pc_save_picture_preview_set(int on, int location);
int pc_save_picture_view_write(char* why, int size);
/* A location's camera (the developer panel): 1 when the table has one. */
int pc_save_picture_view_get(int location, int* zone, int* room, float position[3], float target[3], float* zoom);
int pc_save_picture_offscreen(int* w, int* h); /* while a capture waits: the size its presents draw at, none to the window */
int pc_save_picture_poll(void);
int pc_save_picture_ready(void); /* a picture is kept */
void pc_save_picture_clear(void);

/* A save's picture file, written beside its JSON before it: 1 when there is one (the size), 0 when the save has none
 * (a file of an earlier save there is removed). */
int pc_save_picture_commit(int slot, int file, unsigned short* width, unsigned short* height);

/* The save's JSON then failed to write: the picture file as it was before the commit comes back. */
void pc_save_picture_revert(void);

/* A row's small picture (64 x 32, 0x8000 | RGB 5-5-5): 1, or 0 when the file has none (or cannot be read). */
int pc_save_picture_row(int slot, int file, unsigned short* out);
int pc_save_picture_pending_row(unsigned short* out);
void pc_save_picture_cache_clear(void);

/* A cell's picture at the stored size and full colour, for the renderer to draw in place of the 64 x 32 copy: a sprite with the CLUT word
 * PC_SAVE_PICTURE_CLUT(cell) shows it (the copy stays its texels where the renderer has none). 1 when it was handed over. */
int pc_save_picture_show(int cell, int slot, int file);
int pc_save_picture_show_pending(int cell);
void pc_save_picture_hide(int cell);
#define PC_SAVE_PICTURE_CLUT(cell) (0x8000 | (cell))

/* Where the cell is in VRAM: its texture page word's low bits (page x, 15-bit), u and v of its first texel. */
void pc_save_picture_cell(int cell, int* xy, int* page, int* u, int* v);

#ifdef __cplusplus
}
#endif
#endif
