#ifndef PAD_INPUT_H
#define PAD_INPUT_H
/* The pad as the game reads it: one snapshot per game field. The host writes it at each vertical blank (boot_window.c pc_window_sample_pad: the
 * buttons and sticks of the gamepad or keyboard) and reads the game's rumble from it; the game reads it at its pad poll (main.c
 * vs_main_processPadState). It is the game's own data (main.c vs_main_padInput), so a save state holds it and a resumed game polls
 * what it was given; the next vertical blank refreshes it. */

/* The 16 buttons, a bit each (vs_main_PadInput.buttons, the game's vs_main_buttons* words, input recordings, the RPC and the host's
 * tables): the one table, C and C++, game and host. A button's bit index is its id in button_prompt_ids.h (PC_PROMPT_*), which is also
 * its place in the host's name tables (boot_controller.c pc_pad_button_names). The values are the PS1 pad library's and are frozen:
 * recordings and save states hold them (checked below, and against libetc.h's PAD bits in psx_sdk_layout.c). ps1_address_lint's
 * pad_bits rule fails a button table or a raw button mask anywhere else. */
#include "button_prompt_ids.h"
enum {
    PAD_L2 = 1 << PC_PROMPT_L2,
    PAD_R2 = 1 << PC_PROMPT_R2,
    PAD_L1 = 1 << PC_PROMPT_L1,
    PAD_R1 = 1 << PC_PROMPT_R1,
    PAD_TRIANGLE = 1 << PC_PROMPT_TRIANGLE,
    PAD_CIRCLE = 1 << PC_PROMPT_CIRCLE,
    PAD_CROSS = 1 << PC_PROMPT_CROSS,
    PAD_SQUARE = 1 << PC_PROMPT_SQUARE,
    PAD_SELECT = 1 << PC_PROMPT_SELECT,
    PAD_L3 = 1 << PC_PROMPT_L3,
    PAD_R3 = 1 << PC_PROMPT_R3,
    PAD_START = 1 << PC_PROMPT_START,
    PAD_UP = 1 << PC_PROMPT_UP,
    PAD_RIGHT = 1 << PC_PROMPT_RIGHT,
    PAD_DOWN = 1 << PC_PROMPT_DOWN,
    PAD_LEFT = 1 << PC_PROMPT_LEFT,
};
#ifdef __cplusplus
#define PAD_FROZEN(bit, value) static_assert((bit) == (value), #bit " keeps the PS1 pad's bit")
#else
#define PAD_FROZEN(bit, value) _Static_assert((bit) == (value), #bit " keeps the PS1 pad's bit")
#endif
PAD_FROZEN(PAD_L2, 0x1);
PAD_FROZEN(PAD_R2, 0x2);
PAD_FROZEN(PAD_L1, 0x4);
PAD_FROZEN(PAD_R1, 0x8);
PAD_FROZEN(PAD_TRIANGLE, 0x10);
PAD_FROZEN(PAD_CIRCLE, 0x20);
PAD_FROZEN(PAD_CROSS, 0x40);
PAD_FROZEN(PAD_SQUARE, 0x80);
PAD_FROZEN(PAD_SELECT, 0x100);
PAD_FROZEN(PAD_L3, 0x200);
PAD_FROZEN(PAD_R3, 0x400);
PAD_FROZEN(PAD_START, 0x800);
PAD_FROZEN(PAD_UP, 0x1000);
PAD_FROZEN(PAD_RIGHT, 0x2000);
PAD_FROZEN(PAD_DOWN, 0x4000);
PAD_FROZEN(PAD_LEFT, 0x8000);
#undef PAD_FROZEN
#define PAD_DPAD (PAD_UP | PAD_RIGHT | PAD_DOWN | PAD_LEFT)
#define PAD_FACE (PAD_TRIANGLE | PAD_CIRCLE | PAD_CROSS | PAD_SQUARE)
#define PAD_ALL 0xFFFF /* any of the 16 */

typedef struct {
    unsigned short buttons; /* the 16 buttons, a bit set while one is held (PAD_* above) */
    unsigned char lStickX, lStickY, rStickX, rStickY; /* 0..255, 128 centred (the sticks of an analog pad) */
    char connected; /* a pad answers on the port */
    char analog; /* the pad's sticks are live (the original's mode 7). Deliberately 0 (owner, 2026-12-06): the host's analog move, camera stick and
                  * map stick own the sticks, so the game's own analog paths stay unused; do not "fix" it by filling the sticks here */
    unsigned char smallMotor, largeMotor; /* the game's rumble (host reads): the small motor on or off, the large 0..255 */
    char resetPending; /* the game's: clear the rumble at the next poll after a disconnect */
} vs_main_PadInput;
#endif
