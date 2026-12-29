// Modern menus: the Workshop sub-tab's view (ui_workshop.cpp), saved game state. Its storage is ui_shell_state.cpp's,
// a unit the host owns: the engine library (build_boot.py --engine-library) holds no saved state.
#ifndef PC_UI_WORKSHOP_STATE_H
#define PC_UI_WORKSHOP_STATE_H

#include "ui/ui_workshop.h"

namespace pc_ui {

struct WorkshopView {
    int mode = PC_UI_WS_ROWS;
    int flow = -1;
    int row = 0;                // the command list
    int cursor = 0;             // the open list's or slot menu's row; CONFIRM: 0 Yes, 1 No
    int target_cursor = 0;      // TARGET's row, kept while deeper
    int target_list = -1, target = -1; // the record a flow works on (SLOTS, NAME, CONFIRM)
    int blade = -1, grip = -1, gems[3] = {-1, -1, -1}; // ASSEMBLE: records
    int combine = 0, first = -1, second = -1;          // COMBINE: category, records
    int pending[3] = {-1, -1, -1};                     // SLOTS: gem records per slot
    int pick = PC_UI_WSP_BLADE, pick_slot = 0, owner_cursor = 0; // PICK: what it fills, where it came from
    int confirm_kind = -1;
    unsigned char field[PC_UI_WS_NAME_LEN] = {};
    int name_cursor = 0, grid_row = 0, grid_col = 0;
    bool keyboard = false, assembling = false;
    bool gems_edited = false;   // SLOTS: a slot was changed on this visit (the original attaches and re-equips live)
    int message = 0;            // ticks left of the refused line
};

extern "C" WorkshopView pc_ui_workshop_view;
// the view before the last change request was sent (ui_workshop.cpp: a refused request comes back to it)
extern "C" WorkshopView pc_ui_workshop_before;
extern "C" bool pc_ui_workshop_before_valid;

} // namespace pc_ui

#endif
