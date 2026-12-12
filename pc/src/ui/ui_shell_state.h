#ifndef PC_UI_SHELL_STATE_H
#define PC_UI_SHELL_STATE_H

#include "ui/ui_shell.h"

namespace pc_ui {

constexpr int PC_UI_SHELL_TABS = 7;

struct Equip {
    int sub = 0;        // 0 Gear, 1 Quick swap
    int mode = PC_UI_EQ_GEAR;
    int slot = 0;       // focused gear slot (PC_UI_SLOT_*)
    int quick = 0;      // focused quick slot 0..7
    int cursor = -1;    // pick list row; -1 = not placed yet (the list has not arrived)
    int pending_weapon = -1; // quick: the weapon picked before the shield step
    int prefer = -2;    // where the cursor goes when the list arrives (inventory); -2 = what is in place
    bool has_pending = false; // quick shield step: pending_item is the weapon picked (for drawing)
    pc_ui_item pending_item = {};
};
// The pointer between two ticks (pc_ui_shell_mouse).
struct Mouse {
    int hover_kind = PC_UI_MOUSE_NONE, hover_index = 0;
    int click_kind = PC_UI_MOUSE_NONE, click_index = 0;
    float wheel = 0;
    // System: a value the pointer changed (pc_ui_shell_system_value)
    bool value = false, value_set = false, value_preview = false;
    int value_row = 0, value_delta = 0;
    double value_number = 0;
};

// Abilities screen: sub-tabs Chain / Defense / Break Arts (PC_UI_AB_*), modes PC_UI_ABM_*.
struct Abil {
    int kind = PC_UI_AB_CHAIN;            // the sub-tab (kept as its kind: the shown set changes)
    int mode = PC_UI_ABM_SLOTS;
    int slot[2] = {0, 0};                 // chain / defense: focused button 0..2
    int cursor[2] = {0, 0};               // chain / defense: list row
    int category = 0;                     // Break Arts: focused category 1..10, 0 = the equipped one when placed
    int art = 0;                          // focused art 0..3
};

// Magick screen: sub-tabs PC_UI_SCHOOL_* / PC_UI_MG_TELEPORT, one list each.
struct Magic {
    int kind = PC_UI_SCHOOL_WARLOCK;      // the sub-tab (kept as its kind: the shown set changes)
    int cursor[PC_UI_SCHOOLS + 1] = {};   // each list's row
    int level = 0;                        // the LV picker's level (one for every levelled spell)
    bool placed = false;                  // Teleport's cursor was put on the current circle since the open
    bool seeded = false;                  // level was taken from the game's (level_memory) since the open
};

// Items screen: the category, each category's row, the mode and its menus' state.
struct It {
    int category = PC_UI_IC_WEAPON;
    int cursor[PC_UI_ITEM_CATEGORIES] = {};
    int mode = PC_UI_IT_LIST;
    int action = 0;                       // the action menu's row
    int confirm_kind = PC_UI_ITA_DISCARD; // what the Yes / No confirms
    int confirm = 1;                      // 0 Yes, 1 No (it opens on No, as _discardMenu's Yes / No does)
    int count = 0, count_max = 0, step = 0; // the quantity picker
    int sort = 0;                         // the sort list's row
    int move_from = -1;                   // MOVE: the row being moved
    bool ws = false;                      // the Workshop sub-tab (after misc; ui_workshop.cpp) is the current one
};

const int QUEUE = 16;
struct State {
    bool visible = false;
    bool holding = false; // closed, a result held by the bridge: still drawn
    int tab = 0;
    int row[PC_UI_SHELL_TABS] = {};
    pc_ui_commands commands = {0, 0, 0};
    Equip eq;
    pc_ui_equipment model = {};
    pc_ui_request queue[QUEUE] = {};
    int q_head = 0, q_count = 0;
    Mouse mouse;
    pc_ui_ashley ash = {};
    int ash_row = 0;         // PC_UI_ASH_*
    int ash_limb = -1;       // on the Condition row: the body part focused, -1 the panel (pc_ui_shell_ashley_limb)
    bool ash_popup = false;  // the Ashley card's pop-up is open (ui_ashley_card 2 at a large Interface size)
    struct {
        int item = 0;  // focused list entry
        int page = -1; // the entered settings page; -1: the list has the focus
        // The pages as last seen (pc_ui_settings_generation): a plugin's page coming
        // or going renumbers them; the focus stays on its page by id.
        unsigned generation = 0;
        int quit_focus = 1;       // "Unsaved progress will be lost": 0 Yes, 1 No (it opens on No)
        bool quit_seen = false;   // the question is up (its focus starts on No each time)
        int confirm_focus = 0;    // "Keep these settings?": 0 Keep, 1 Revert
        bool confirm_seen = false; // the modal is up (its focus starts on Keep each time)
    } sys;
    Abil ab;
    pc_ui_abilities ab_model = {};
    Magic mg;
    pc_ui_magick mg_model = {};
    It it;
    pc_ui_items it_model = {};
    int ash_shown = -1;      // effect chips the drawing fits, -1 all
    float drag_x = 0, drag_y = 0; // model drag since the bridge last took it
};

extern "C" State pc_ui_shell_state;

} // namespace pc_ui

#endif
