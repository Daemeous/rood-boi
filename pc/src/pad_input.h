#ifndef PAD_INPUT_H
#define PAD_INPUT_H
/* The pad as the game reads it: one snapshot per game field. The host writes it at each vertical blank (boot_window.c pc_window_sample_pad: the
 * buttons and sticks of the gamepad or keyboard) and reads the game's rumble from it; the game reads it at its pad poll (main.c
 * vs_main_processPadState). It is the game's own data (main.c vs_main_padInput), so a save state holds it and a resumed game polls
 * what it was given; the next vertical blank refreshes it. */
typedef struct {
    unsigned short buttons; /* the 16 buttons, a bit set while one is held (the PADL.. bits of the pad library) */
    unsigned char lStickX, lStickY, rStickX, rStickY; /* 0..255, 128 centred (the sticks of an analog pad) */
    char connected; /* a pad answers on the port */
    char analog; /* the pad's sticks are live (the original's mode 7). Deliberately 0 (owner, 2026-12-06): the host's analog move, camera stick and
                  * map stick own the sticks, so the game's own analog paths stay unused; do not "fix" it by filling the sticks here */
    unsigned char smallMotor, largeMotor; /* the game's rumble (host reads): the small motor on or off, the large 0..255 */
    char resetPending; /* the game's: clear the rumble at the next poll after a disconnect */
} vs_main_PadInput;
#endif
