/* The mouse cursor hides while the gamepad is the last device used (pc/src/cursor_autohide.c).
 *
 * Setting cursor_autohide (project_settings.cpp): 0 off (the cursor is as the
 * window system has it), 1 controller (default): hidden from the gamepad's
 * last button or stick push until the mouse moves, clicks or scrolls, or a
 * key is pressed. boot_window.c feeds it every SDL event and applies its
 * answer with SDL_HideCursor / SDL_ShowCursor. The F1 overlay (and the
 * editor in it) always shows the cursor while it is open. */
#ifndef PC_CURSOR_AUTOHIDE_H
#define PC_CURSOR_AUTOHIDE_H
#ifdef __cplusplus
extern "C" {
#endif

enum { PC_CURSOR_OFF = 0, PC_CURSOR_CONTROLLER = 1, PC_CURSOR_MODES = 2 };
enum { PC_CURSOR_DEVICE_NONE = 0, PC_CURSOR_DEVICE_PAD = 1, PC_CURSOR_DEVICE_MOUSE = 2, PC_CURSOR_DEVICE_KEYBOARD = 3 };

extern int pc_cursor_autohide; /* PC_CURSOR_* */
extern int pc_cursor_motion_px; /* mouse movement (pixels from where it was) that counts as use of the mouse */
extern int pc_cursor_pad_axis; /* stick / trigger travel (of 32767) that counts as use of the gamepad */

/* Device events (boot_window.c, every SDL event before the overlay's filter). */
void pc_cursor_note_pad(int axis_value); /* a button press, or an axis value (0 for a button: always counts) */
void pc_cursor_note_key(void);
void pc_cursor_note_mouse(float x, float y, int moved_only); /* motion (moved_only 1) or a click / wheel (0) */
/* 1 when the cursor should be hidden now (the overlay open: never). */
int pc_cursor_hidden_wanted(int overlay_open);
int pc_cursor_last_device(void);
/* RPC: {"autohide": 1, "last_device": "pad", "hidden": true, "motion_px": 4, "pad_axis": 16000}; hidden_now: what SDL
 * shows (boot_window.c reads it on the window thread), so anything else showing the cursor is seen. */
int pc_cursor_json(char* out, int size, int hidden_now);

#ifdef __cplusplus
}
#endif
#endif
