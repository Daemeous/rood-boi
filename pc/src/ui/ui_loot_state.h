// Modern menus: the Loot screen's view (ui_loot.cpp), saved game state. Its storage is ui_shell_state.cpp's, a unit
// the host owns: the engine library (build_boot.py --engine-library) holds no saved state.
#ifndef PC_UI_LOOT_STATE_H
#define PC_UI_LOOT_STATE_H

#include "ui/ui_shell.h"

namespace pc_ui {

constexpr int PC_UI_LOOT_QUEUE = 16;

struct LootMouse {
    int hover_kind = PC_UI_MOUSE_NONE, hover_index = 0;
    int click_kind = PC_UI_MOUSE_NONE, click_index = 0;
    float wheel = 0;
};

struct LootView {
    bool visible = false;
    int mode = PC_UI_LOOT_LIST;
    int cursor = 0;
    int menu = 0;          // ORGANIZE entry / CONFIRM 0 Yes 1 No
    int ask = PC_UI_LOOT_ASK_LEAVE;
    int bag_category = PC_UI_IC_WEAPON;
    int bag_cursor[PC_UI_ITEM_CATEGORIES] = {};
    int bag_record = -1;   // BAG_CONFIRM: the record asked about
    int bag_menu = 0;      // BAG_ACTIONS: the focused action
    int confirm_kind = PC_UI_ITA_DISCARD; // BAG_CONFIRM: what it confirms
    int count = 0, count_max = 0, step = 0; // BAG_QUANTITY: the quantity picker
    int sort = 0;          // BAG_SORT: the stat's row
    int move_from = -1;    // BAG_MOVE: the row being moved
    bool emptied = false;  // the empty message was shown (the list came empty)
    pc_ui_request queue[PC_UI_LOOT_QUEUE] = {};
    int q_head = 0, q_count = 0;
    LootMouse mouse;
};

extern "C" LootView pc_ui_loot_view;

} // namespace pc_ui

#endif
