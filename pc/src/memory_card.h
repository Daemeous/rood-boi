#pragma once

typedef enum {
    PC_SAVE_CARD_ABSENT,
    PC_SAVE_CARD_READY,
    PC_SAVE_CARD_UNFORMATTED,
} pc_save_card_status;

int pc_save_card_probe(int slot);
pc_save_card_status pc_save_card_get_status(int slot);
int pc_save_card_format(int slot);
int pc_save_slot_count(int slot);
