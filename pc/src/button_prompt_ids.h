/* The PS1 buttons' ids (PC_PROMPT_*): each is its button's libetc PAD bit index, so a pad bit is 1u << id. No
 * includes: the game's units (-nostdinc) take it too (ui/workshop_screen.c checks the order against libetc.h). */
#ifndef ROOD_BUTTON_PROMPT_IDS_H
#define ROOD_BUTTON_PROMPT_IDS_H

enum {
    PC_PROMPT_L2, PC_PROMPT_R2, PC_PROMPT_L1, PC_PROMPT_R1, PC_PROMPT_TRIANGLE, PC_PROMPT_CIRCLE, PC_PROMPT_CROSS,
    PC_PROMPT_SQUARE, PC_PROMPT_SELECT, PC_PROMPT_L3, PC_PROMPT_R3, PC_PROMPT_START, PC_PROMPT_UP, PC_PROMPT_RIGHT,
    PC_PROMPT_DOWN, PC_PROMPT_LEFT, PC_PROMPT_TRAVEL /* binding slot 16 (boot_controller.h PC_BIND_TRAVEL) */
};

#endif
