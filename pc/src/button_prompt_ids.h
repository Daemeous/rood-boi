/* The PS1 buttons' ids (PC_PROMPT_*): each is its button's bit index, so its pad bit (pad_input.h PAD_*) is 1 << id. With their names
 * (PC_PROMPT_NAMES: the settings', the RPC's, Lua's and the bindings' spelling), the one table of the buttons. No includes: the game's
 * units (-nostdinc) take it too. */
#ifndef ROOD_BUTTON_PROMPT_IDS_H
#define ROOD_BUTTON_PROMPT_IDS_H

enum {
    PC_PROMPT_L2, PC_PROMPT_R2, PC_PROMPT_L1, PC_PROMPT_R1, PC_PROMPT_TRIANGLE, PC_PROMPT_CIRCLE, PC_PROMPT_CROSS,
    PC_PROMPT_SQUARE, PC_PROMPT_SELECT, PC_PROMPT_L3, PC_PROMPT_R3, PC_PROMPT_START, PC_PROMPT_UP, PC_PROMPT_RIGHT,
    PC_PROMPT_DOWN, PC_PROMPT_LEFT, PC_PROMPT_TRAVEL /* binding slot 16 (boot_controller.h PC_BIND_TRAVEL) */
};
/* The 16 buttons' names by id (an initializer: `const char* const names[] = { PC_PROMPT_NAMES };`). */
#define PC_PROMPT_NAMES \
    "l2", "r2", "l1", "r1", "triangle", "circle", "cross", "square", "select", "l3", "r3", "start", "up", "right", "down", "left"

#endif
