#include "pc/src/snapshot.h"
#include "pc/src/item_catalog.h"
#include "C48.h"
#ifdef ROOD_PC
#include "pc/src/widescreen.h"
static int pcSlideMoving; /* the panel being drawn is sliding: set by its body */
#endif
#include "2D10.h"
#include "58EC.h"
#include "pc/src/game/SLUS_010.40/main.h"
#include "pc/src/game/menuItem.h"
#include "pc/src/game/MENU/MENUD.PRG/234.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/2842C.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/30DB0.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/44F14.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/573B8.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/func_8006B57C_t.h"
#include "pc/src/game/MENU/MENU0.PRG/15AC.h"
#include "pc/src/game/MENU/MENU1.PRG/30.h"
#include "pc/src/game/MENU/MENU2.PRG/64.h"
#include "pc/src/game/MENU/MENU2.PRG/143C.h"
#include "pc/src/game/MENU/MENU3.PRG/16C.h"
#include "pc/src/game/MENU/MENU4.PRG/120.h"
#include "pc/src/game/MENU/MENU5.PRG/4D8.h"
#include "pc/src/game/MENU/MENU7.PRG/260.h"
#include "pc/src/game/MENU/MENU8.PRG/88.h"
#include "pc/src/game/MENU/MENU8.PRG/21A0.h"
#include "pc/src/game/MENU/MENU9.PRG/238.h"
#include "pc/src/game/MENU/MENUB.PRG/260.h"
#include "pc/src/game/MENU/MENUC.PRG/168.h"
#include "pc/src/game/MENU/MENUD.PRG/234.h"
#include "pc/src/game/MENU/MENUE.PRG/494.h"
#include "pc/src/game/MENU/MENUF.PRG/3B8.h"
#include "build/assets/MENU/ITEMHELP.BIN.h"
#include "build/assets/BATTLE/BATTLE.PRG/menuStrings.h"
#include "gpu.h"
#include "vs_string.h"
#include "pc/src/pad_input.h"
#include "pc/src/save_place.h"
#include <limits.h>

#ifdef ROOD_PC
#include "pc/src/classic/classic_hook.h"
/* pc/src/ui/menu_bridge.c: the modern menus run a direct entry (the loot) */
extern int pc_ui_direct_tick(int selectedMenu, char* state, int* result);
/* pc/src/ui/data_bridge.c: the shell armed the native Data screen's frame */
extern int pc_ui_data_armed(void);
/* pc/src/fast_travel.c: the Magic title as the Magic command (MP 0 does not
 * grey it on a Circle while fast travel is free) */
extern unsigned pc_fast_travel_mask(unsigned bits);
/* pc/src/save_picture.cpp: DATA at a save point holds the fade for the save's picture */
extern int pc_save_picture_wanted(void) __attribute__((weak));
extern int pc_mainmenu_picture_hold; /* 58EC.c */
#define MAGIC_TITLE_MASK pc_fast_travel_mask(0xB7)
#else
#define MAGIC_TITLE_MASK 0xB7
#endif

vs_main_inventoryGem* vs_mainMenu_gems;
vs_menu_inventoryStorage_t* vs_menu_inventoryStorage;
vs_main_inventoryGrip* vs_mainMenu_grips;
vs_main_inventoryBlade* vs_mainMenu_blades;
vs_main_inventoryArmor* vs_mainMenu_armor;
vs_main_inventoryShield* vs_mainMenu_shields;
vs_main_inventoryWeapon* vs_mainMenu_weapons;
/* (vs_main_inventory's lists or the resident storage's: statics) */
PC_SNAPSHOT_POINTERS(vs_mainMenu_gems, 1);
PC_SNAPSHOT_POINTERS(vs_menu_inventoryStorage, 1);
PC_SNAPSHOT_POINTERS(vs_mainMenu_grips, 1);
PC_SNAPSHOT_POINTERS(vs_mainMenu_blades, 1);
PC_SNAPSHOT_POINTERS(vs_mainMenu_armor, 1);
PC_SNAPSHOT_POINTERS(vs_mainMenu_shields, 1);
PC_SNAPSHOT_POINTERS(vs_mainMenu_weapons, 1);

void vs_mainMenu_initInventory(void)
{
    int i;
    vs_battle_actor2* actor = vs_battle_actorStats(vs_battle_characterState);

    if (actor->weapon.index != 0) {
        vs_battle_copyUiWeaponStats(
            &vs_main_inventory.weapons[actor->weapon.index - 1], &actor->weapon);
    }

    if (actor->shield.index != 0) {
        vs_battle_copyUiShieldStats(
            &vs_main_inventory.shields[actor->shield.index - 1], &actor->shield);
    }

    for (i = 0; i < 6; ++i) {
        if (actor->limbs[i].armor.index != 0) {
            vs_battle_copyUiArmorStats(
                &vs_main_inventory.armor[actor->limbs[i].armor.index - 1],
                &actor->limbs[i].armor);
        }
    }

    if (actor->accessory.index != 0) {
        vs_battle_copyUiAccessoryStats(
            &vs_main_inventory.armor[actor->accessory.index - 1], &actor->accessory);
    }
}

static void _nop(void) __attribute__((unused));
static void _nop(void) { }

/**
 * Processes the object queue in the hope of finding a free slot.
 * Unused.
 */
static int _getNextEmptyObjectDataSlot(void) __attribute__((unused));
static int _getNextEmptyObjectDataSlot(void)
{
    vs_battle_processObjectDataQueue();
    return vs_battle_getEmptyObjectDataSlot();
}

int vs_mainMenu_getEquipmentMaxStats(void* item, u_int itemCategory)
{
    static short _weaponTitleSubmaxThresholds[] = { 10, 20, 30, 40, 50, 60, 70, 80, 90,
        100, SHRT_MAX };

    static short _weaponTitleMaxThresholds[] = { 50, 95, SHRT_MAX,
        8192 }; // Last one junk?

    int i;
    int subMaxRank;
    int maxRank;
    int isAffinity = 0;
    int param = 0;
    int maxParam = 0;
    int subMaxParam = 0;

    switch (itemCategory) {
    case 0:
        for (i = 0; i < 6; ++i) {
            if (maxParam
                < ((vs_battle_uiWeapon*)(item))->classAffinityCurrent.class[1][i]) {
                subMaxParam = maxParam;
                maxParam =
                    ((vs_battle_uiWeapon*)(item))->classAffinityCurrent.class[1][i];
                param = i;
            } else if (subMaxParam < ((vs_battle_uiWeapon*)(item))
                           ->classAffinityCurrent.class[1][i]) {
                subMaxParam =
                    ((vs_battle_uiWeapon*)(item))->classAffinityCurrent.class[1][i];
            }
        }

        for (i = 0; i < 7; ++i) {
            if (maxParam
                < ((vs_battle_uiWeapon*)(item))->classAffinityCurrent.affinity[1][i]) {
                subMaxParam = maxParam;
                maxParam =
                    ((vs_battle_uiWeapon*)(item))->classAffinityCurrent.affinity[1][i];
                param = i;
                isAffinity = 1;
            } else if (subMaxParam < ((vs_battle_uiWeapon*)(item))
                           ->classAffinityCurrent.affinity[1][i]) {
                subMaxParam =
                    ((vs_battle_uiWeapon*)(item))->classAffinityCurrent.affinity[1][i];
            }
        }

        break;

    case 1:
        for (i = 0; i < 6; ++i) {
            if (maxParam
                < ((vs_battle_uiShield*)(item))->classAffinityCurrent.class[1][i]) {
                subMaxParam = maxParam;
                maxParam =
                    ((vs_battle_uiShield*)(item))->classAffinityCurrent.class[1][i];
                param = i;
            } else if (subMaxParam < ((vs_battle_uiShield*)(item))
                           ->classAffinityCurrent.class[1][i]) {
                subMaxParam =
                    ((vs_battle_uiShield*)(item))->classAffinityCurrent.class[1][i];
            }
        }

        for (i = 0; i < 7; ++i) {
            if (maxParam
                < ((vs_battle_uiShield*)(item))->classAffinityCurrent.affinity[1][i]) {
                subMaxParam = maxParam;
                maxParam =
                    ((vs_battle_uiShield*)(item))->classAffinityCurrent.affinity[1][i];
                param = i;
                isAffinity = 1;
            } else if (subMaxParam < ((vs_battle_uiShield*)(item))
                           ->classAffinityCurrent.affinity[1][i]) {
                subMaxParam =
                    ((vs_battle_uiShield*)(item))->classAffinityCurrent.affinity[1][i];
            }
        }

        break;

    case 2:
    default:
        for (i = 0; i < 6; ++i) {
            if (maxParam
                < ((vs_battle_uiArmor*)(item))->classAffinityCurrent.class[1][i]) {
                subMaxParam = maxParam;
                maxParam = ((vs_battle_uiArmor*)(item))->classAffinityCurrent.class[1][i];
                param = i;
            } else if (subMaxParam
                       < ((vs_battle_uiArmor*)(item))->classAffinityCurrent.class[1][i]) {
                subMaxParam =
                    ((vs_battle_uiArmor*)(item))->classAffinityCurrent.class[1][i];
            }
        }

        for (i = 0; i < 7; ++i) {
            if (maxParam
                < ((vs_battle_uiArmor*)(item))->classAffinityCurrent.affinity[1][i]) {
                subMaxParam = maxParam;
                maxParam =
                    ((vs_battle_uiArmor*)(item))->classAffinityCurrent.affinity[1][i];
                param = i;
                isAffinity = 1;
            } else if (subMaxParam < ((vs_battle_uiArmor*)(item))
                           ->classAffinityCurrent.affinity[1][i]) {
                subMaxParam =
                    ((vs_battle_uiArmor*)(item))->classAffinityCurrent.affinity[1][i];
            }
        }

        break;
    }

    subMaxRank = 0;

    for (i = 0; i < 11; ++i) {
        if (subMaxParam < _weaponTitleSubmaxThresholds[i]) {
            subMaxRank = i;
            break;
        }
    }

    maxRank = 0;

    for (i = 0; i < 3; ++i) {
        if (maxParam < _weaponTitleMaxThresholds[i]) {
            maxRank = i;
            break;
        }
    }

    {
        int a = (isAffinity * 6) + param;
        int b = subMaxRank + (maxRank << 8);
        return b + (a << 16);
    }
}

void vs_mainMenu_menuItemFlyoutLeft(int row)
{
    vs_battle_menuItem_t* menuItem = vs_battle_getMenuItem(row + 32);

    if (menuItem->state != menuItemStateInactive) {
        menuItem->state = menuItemStateDismiss;
        menuItem->targetPosition0 = -menuItem->w;
    }
}

void vs_mainMenu_flyoutLeftExcept(int row)
{
    int i;

    for (i = 0; i < 8; ++i) {
        if (i != row) {
            vs_mainMenu_menuItemFlyoutLeft(i);
        }
    }
}

void vs_mainMenu_menuItemFlyoutRight(int row)
{
    vs_battle_menuItem_t* menuItem = vs_battle_getMenuItem(row);

    if (menuItem->state != menuItemStateInactive) {
        menuItem->state = menuItemStateSlideX;
        menuItem->targetPosition0 = 320;
    }
}

void vs_mainMenu_clearMenuExcept(enum vs_mainMenu_menuItemIds id)
{
    int i;

    for (i = 0; i < 32; ++i) {
        if (i != id) {
            vs_mainMenu_menuItemFlyoutRight(i);
        }
    }
}

void vs_mainMenu_flyoutMenuRightAndHoistSelection(int row, int offset)
{
    vs_battle_menuItem_t* menuItem;
    int i;

    for (i = offset * 10; i < 30; ++i) {
        vs_mainMenu_menuItemFlyoutRight(i);
    }

    menuItem = vs_battle_getMenuItem(row + (offset * 10));
    menuItem->state = 4;
    menuItem->targetPosition0 = 180;
    menuItem->targetPosition1 = (offset * 16) + 18;

    if (menuItem->backgroundWidth == 0) {
        menuItem->backgroundWidth = 1;
    }
}

int vs_mainmenu_ready(void)
{
    int i;
    vs_battle_menuItem_t* menuItem = vs_battle_getMenuItem(0);

    for (i = 0; i < 40; ++i) {
        if (menuItem->state > 1) {
            return 0;
        }
        ++menuItem;
    }
    return 1;
}

/**
 * Called when menu is closing to add a 4 frame delay before
 * relinquishing control.
 */
static int _quitDelay(void)
{
    static int delay = 0;

    int ret = ++delay;

    vs_mainMenu_clearMenuExcept(vs_mainMenu_menuItemIds_none);

    return ret == 5;
}

static int vs_menu_frameworkReturnFromSubmenu(int arg0)
{
    if (arg0 & menuStateOpenedFromMainMenu) {
        vs_battle_menuState.currentMenu = 0;

        vs_menu_frameworkUpdateMainMenuSelection(1);

        return 0;
    }

    if (vs_menu_frameworkStateOpened_without_main_menu == 0) {
        vs_render_retireTexturePages(26, 3, 6);
    }

    vs_battle_menuState.currentMenu = 0x7F;
    return 1;
}

void vs_mainMenu_exec(int arg0)
{
    static int (*submenuEntrypoints[])(u_char*) = { vs_menu0_exec, vs_menu1_exec,
        vs_menu2_exec, vs_menu3_exec, vs_menu4_exec, vs_menu5_exec, vs_menu7_dataMenu,
        vs_menu8_exec, vs_menu9_exec, vs_menuE_exec };

    int selectedMenu;
    int menuLoaded;
    int state;
    char* submenuState;
    vs_battle_menuState_t* menuState = &vs_battle_menuState;
    vs_battle_menuItem_t* menuItem = vs_battle_getMenuItem((arg0 - 1) & 0xF);
    int submenuReturn = 0;
    vs_main_inventory_t* inventory = &vs_main_inventory;

    vs_mainMenu_weapons = inventory->weapons;
    vs_mainMenu_blades = inventory->blades;
    vs_mainMenu_grips = inventory->grips;
    vs_mainMenu_shields = inventory->shields;
    vs_mainMenu_armor = inventory->armor;
    vs_mainMenu_gems = inventory->gems;

    submenuState = &vs_battle_submenuStates[arg0 & 0xF];
    menuLoaded = vs_battle_loadMenuPrg(arg0);
    selectedMenu = arg0 & 0x3F;

    if (selectedMenu != 0) {
        if (selectedMenu == 31) {
            submenuReturn = _quitDelay();
        } else if (vs_menu_frameworkActionRestrictions & 0x200) {
            if (menuLoaded) {
#ifdef ROOD_PC
                /* a direct entry the modern menus take over speaks the
                 * submenu's protocol in its place (menu_bridge.c) */
                if (pc_ui_direct_tick(selectedMenu, submenuState, &submenuReturn)) {
                } else
#endif
                    if (selectedMenu == 15) {
                    submenuReturn = vs_menuF_exec(submenuState);
                } else if (selectedMenu == 3) {
                    submenuReturn = vs_menu2_actionUnlock(submenuState);
                } else if (selectedMenu == 14) {
                    submenuReturn = vs_menuD_exec(submenuState);
                } else if (selectedMenu == 8) {
                    submenuReturn = vs_menu8_execRename(submenuState);
                } else if (selectedMenu == 13) {
                    submenuReturn = vs_menuC_exec(submenuState);
                } else if (selectedMenu == 12) {
                    submenuReturn = vs_menuB_exec(submenuState);
                } else if (selectedMenu == 7 && (vs_menu_frameworkActionRestrictions & 0x400)) {
                    submenuReturn = vs_menu7_saveContainerMenu(submenuState);
                } else if (selectedMenu == 7 && vs_main_stateFlags.gameOver == 1) {
                    submenuReturn = vs_menu7_gameOver(submenuState);
                } else {
                    vs_menu_frameworkActionRestrictions = 0;
                }
            }
        } else {

            switch (*submenuState) {
            case 0:
                if (!(arg0 & 0x40)) {

                    state = 0;

                    if (selectedMenu == 1) {
                        state = (vs_menu_frameworkActionRestrictions & MAGIC_TITLE_MASK) != 0;
                    }

                    if (selectedMenu == 2) {
                        state = (vs_menu_frameworkActionRestrictions & 0x15F) != 0;
                    }

                    vs_battle_setMenuItem(selectedMenu - 1, 320, 18, 140, 8,
                        (char*)&vs_battle_menuStrings[vs_battle_menuStrings[selectedMenu
                                                                            - 1]])
                        ->unselectable = state;
                }

                if (((selectedMenu - 4) < 2U) || (selectedMenu == 7)
                    || (selectedMenu == 9)) {
                    vs_mainMenu_toggleBackgroundFade(1);
                }
#ifdef ROOD_PC
                /* DATA where a save can be made: the fade holds once it covers the field, for the save's picture (save_picture.cpp) */
                if (selectedMenu == 7 && pc_save_picture_wanted != NULL && pc_save_picture_wanted()
                    && ((vs_field_currentSavePointId() != 0 && vs_main_stateFlags.saveDisabled == 0) || pc_save_anywhere_ok()))
                    pc_mainmenu_picture_hold = -1;
#endif

#ifdef ROOD_PC
                /* the native Data screen (data_bridge.c) has its own header:
                 * no "MENU" command title, the DATA title stays off screen
                 * (selectedMenu 7: submenuEntrypoints[6], vs_menu7_dataMenu) */
                if (selectedMenu == 7 && pc_ui_data_armed()) {
                    vs_mainMenu_setMenuCommand(menuActionNone);
                } else
#endif
                    vs_mainMenu_setMenuCommand(menuActionMenu);
                vs_mainMenu_clearMenuExcept(selectedMenu - 1);

                menuItem->state = menuItemStateSlideX;
                menuItem->targetPosition0 = 180;
                menuItem->selected = 1;
#ifdef ROOD_PC
                if (selectedMenu == 7 && pc_ui_data_armed()) {
                    menuItem->targetPosition0 = 320;
                }
#endif

                if (selectedMenu == 5) {

                    vs_mainMenu_setBackgroundRenderPriority(-2, 128);

                    menuItem->targetPosition0 = 320;
                }

                *submenuState = 1;
                break;

            case 1:
                state = menuItem->state;

                if (state != 1) {
                    break;
                }

                menuItem->state = menuItemStateSlideY;
                menuItem->targetPosition0 = 18;

                if (selectedMenu == 5) {
                    menuItem = vs_battle_setMenuItem(4, 320, 18, 140, 8,
                        vs_battle_actorStats(vs_battle_characterState)->name);
                    menuItem->state = 2;
                    menuItem->targetPosition0 = 0xB4;
                    menuItem->selected = state;
                }

                *submenuState = 3;
                // Fallthrough

            default:
                if (menuLoaded) {
                    submenuReturn = submenuEntrypoints[selectedMenu - 1](submenuState);
                }

                break;
            }
        }
    } else {
        vs_mainMenu_setMenuCommand(menuActionCommand);

        state = vs_menu_frameworkUpdateMainMenuSelection(0);

#ifdef ROOD_PC
        /* The modern menus handed a break art to the game and ended the menu
         * as MENU1's cast does (pc/src/ui/menu_bridge.c close_for_cast):
         * that frame's vs_menu_frameworkReturnFromSubmenu returns 1, nothing is rendered. */
        if (state == 0 && menuState->currentMenu == 0x7F) {
            return;
        }
#endif

        if (state != 0) {
            if (state > 0) {
                state |= menuStateOpenedFromMainMenu;
            } else {
                state = menuStateNoneClosing;
                vs_mainMenu_setMenuCommand(menuActionNone);
            }

            menuState->currentMenu = state;
        }
    }

    if ((submenuReturn == 0) || (vs_menu_frameworkReturnFromSubmenu(menuState->currentMenu) == 0)) {
        vs_mainMenu_renderScreen();
    }
}

#ifdef ROOD_PC
extern void pc_sort_name_text(char** label, char** help);
extern void pc_sort_stat_text(int stat, char** label);
extern void pc_bag_sort(int category, int row); /* pc/src/ui/items_bridge.c */
extern int pc_quick_sort_hint; /* settings quick_sort_hint (project_settings.cpp) */

/* The quick list's Square prompt: the Items menu's STATUS strip (MENU3 16C.c), the word SORT, on the information box's
 * title line, at the right, under the rows. */
static void _renderSortHint(void)
{
    PC_MENU_VIEW_LAYER(PC_LAYER_MENU_RIGHT, {
        vs_mainmenu_renderButtonBackground(256, 179, 64, 10);
        vs_mainmenu_renderButton(buttonIdSquare, 248, 177, NULL);
        vs_battle_renderTextRawColor("SORT", vs_getXY(268, 179), vs_getRGB888(128, 128, 128), NULL);
    });
}
#endif

void vs_mainMenu_miscItemsShortcutMenu(int initialize)
{
    enum state { init, waitTitle, initItemRows, waitForInput, quit
#ifdef ROOD_PC
        , sortInit, sortChoose, sortLeave
#endif
    };

#pragma vsstring(start)
    static char misc[] = "MISC\00000|0xF8|";
#pragma vsstring(end)

    static int _0 __attribute__((unused)); // Garbage, patched in MAINMENU_PRG.py
    static char actions[64];
    static int selectedRow;
    static char state;
    static char noItems;
    static char noForceCursorMemory;
    static char _1 __attribute__((unused));

    int j;
    int i;
    int rowCount;
    int* rowTypes;
    char** menuText;
    void* buf;
    vs_battle_menuItem_t* menuItem;

    if (initialize != 0) {
        vs_mainMenu_initInformationBox();

        if (initialize & 1) {
            noForceCursorMemory = 1;
        }

        state = init;
        return;
    }

    switch (state) {
    case init:
        menuItem = vs_battle_setMenuItem(0, 320, 18, 140, 8,
            (char*)&vs_battle_menuStrings
                [vs_battle_menuStrings[VS_menuStrings_INDEX_items]]);
        menuItem->state = menuItemStateSlideX;
        menuItem->selected = 1;
        menuItem->targetPosition0 = 180;
        menuItem->unselectable = (vs_menu_frameworkActionRestrictions & 7) != 0;
        state = waitTitle;

        vs_mainMenu_loadItemText(1);

        break;

    case waitTitle:
        if (!vs_mainmenu_ready() || !vs_mainMenu_loadItemText(0)) {
            break;
        }

        menuItem = vs_battle_setMenuItem(10, 320, 34, 140, 8, misc);
        menuItem->state = menuItemStateSlideX;
        menuItem->targetPosition0 = 180;
        menuItem->selected = 1;
        state = initItemRows;
        break;

    case initItemRows:
        buf = VS_HEAP_BYTES_R(menu_text_rows, 0x1900 + 0x80 * sizeof(char*));
        rowCount = 0;

        vs_mainMenu_rebuildInventory(itemCategoryMisc);

        rowTypes = buf + 0x1800;
        menuText = buf + 0x1900;

        for (i = 0; i < 64; ++i, ++rowCount) {

            vs_main_inventoryMisc* misc;
            int index = vs_main_inventoryIndices.misc[i];

            if (index == 0) {
                break;
            }

            misc = &vs_main_inventory.misc[index - 1];

            vs_mainMenu_setMiscRow(misc, &menuText[i * 2], rowTypes - -i, buf + i * 96);

            if (misc->id < bronzeKey) {

                u_int action = vs_mainMenu_miscItemToActionMap[misc->id - 323];

                if ((action - 106) < 28) {
                    for (j = 0; j < 3; ++j) {
                        if (vs_main_actions[action].unlocked) {
                            ++action;
                        }
                    }
                }

                actions[i] = action;
            }

            if ((vs_menu_frameworkActionRestrictions & 7) || (misc->id >= bronzeKey)
                || (vs_battle_getActionFlags(0, actions[i]) & 2)) {
                rowTypes[i] |= rowTypeDisabled;
            }
        }

        noItems = rowCount == 0;

        if (noItems != 0) {
            vs_mainmenu_setInformationMessage(
                pc_item_help_text(VS_ITEMHELP_BIN_INDEX_noItemsInCategory));
        } else {

            i = vs_main_settings.cursorMemory;

            if (noForceCursorMemory != 0) {
                noForceCursorMemory = 0;
            } else {
                vs_main_settings.cursorMemory = 1;
            }

#ifdef ROOD_PC
            vs_mainMenu_itemsListSquare = 1; /* Square on a row: Sort (sortInit) */
#endif
            vs_mainmenu_setMenuRows(
                rowCount, (25 << 12) | (2 << 8) | 36, menuText, rowTypes);

            vs_main_settings.cursorMemory = i;
        }

        vs_main_freeHeapR(buf);

        state = waitForInput;
        break;

    case waitForInput:
        if (noItems) {
            if (vs_main_buttonsPressed.all & (PAD_TRIANGLE | PAD_CIRCLE | PAD_CROSS)) {
                if (vs_main_buttonsPressed.all & PAD_CIRCLE) {

                    vs_battle_playInvalidSfx();

                } else {

                    vs_battle_playMenuLeaveSfx();
                    vs_mainMenu_clearMenuExcept(vs_mainMenu_menuItemIds_none);
                    vs_mainMenu_dismissInformationBox();

                    selectedRow = -1;
                    state = quit;
                }
            }
        } else {
#ifdef ROOD_PC
            if (pc_quick_sort_hint) {
                _renderSortHint();
            }
#endif
            selectedRow = vs_mainmenu_getSelectedRow() + 1;

            if (selectedRow != 0) {

#ifdef ROOD_PC
                if (vs_mainMenu_itemsListSquared) {
                    /* Square: the Items menu's Sort list, over the rows (pc_bag_sort: the same sorts) */
                    vs_mainMenu_itemsListSquared = 0;
                    vs_mainMenu_initInformationBox();
                    state = sortInit;
                    break;
                }
#endif
                vs_mainMenu_clearMenuExcept(vs_mainMenu_menuItemIds_none);
                vs_mainMenu_dismissInformationBox();

                if (selectedRow > 0) {
                    vs_battle_miscItemInvoked =
                        vs_main_inventoryIndices.misc[selectedRow - 1] - 1;
                    vs_menu_frameworkActionSelection.executeAbility.u16[0] = actions[selectedRow - 1];
                    vs_menu_frameworkActionSelection.executeAbility.u16[1] =
                        vs_main_inventory.misc[vs_battle_miscItemInvoked].id;
                }

                state = quit;
            }
        }
        break;

#ifdef ROOD_PC
    case sortInit:
        /* MENU3's _sortItems (items1.h) for the misc category: the same rows (ITEMHELP's sort stats 0 and 56)
         * and By name, the same flyout and cursor memory */
        if (vs_mainmenu_ready() != 0) {
            static const u_char miscSortStats[] = { 0, 56 };
            char* sortText[2 * 4];
            int sortRowTypes[4];

            for (i = 0; i < 2; ++i) {
                sortText[i * 2] = pc_item_help_text(miscSortStats[i] * 2 + VS_ITEMHELP_BIN_INDEX_sortRange - 4);
                sortText[i * 2 + 1] = pc_item_help_text(miscSortStats[i] * 2 + VS_ITEMHELP_BIN_INDEX_sortRangeDesc - 4);
                sortRowTypes[i] = 0;
                pc_sort_stat_text(miscSortStats[i], &sortText[i * 2]);
            }

            pc_sort_name_text(&sortText[i * 2], &sortText[i * 2 + 1]);
            sortRowTypes[i++] = 0;
            vs_mainMenu_addMenuActions(i, itemCategoryMisc + actionMenuSort, sortText, sortRowTypes);

            state = sortChoose;
        }
        break;

    case sortChoose:
        vs_mainMenu_renderItemActionMenu();

        i = vs_mainMenu_actionInputProcessed();

        if ((i + 1) != 0) {
            if (i >= 0) {
                vs_battle_playMenuSelectSfx();
                pc_bag_sort(itemCategoryMisc, i);
            } else {
                vs_battle_playMenuLeaveSfx();
            }

            if (i == -3) {
                /* Triangle (Cross, -2, goes back to the rows, as in the Items menu): out of the list */
                vs_mainMenu_flyoutLeftExcept(40);
                vs_mainMenu_clearMenuExcept(vs_mainMenu_menuItemIds_none);
                vs_mainMenu_dismissInformationBox();
                selectedRow = -1;
                state = quit;
                break;
            }

            /* the rows leave (the headers stay) and come back in the new order */
            vs_mainMenu_flyoutLeftExcept(40);
            for (j = 1; j < 32; ++j) {
                if (j != 10) {
                    vs_mainMenu_menuItemFlyoutRight(j);
                }
            }
            vs_mainMenu_initInformationBox();
            state = sortLeave;
        }
        break;

    case sortLeave:
        if (vs_mainmenu_ready()) {
            state = initItemRows;
        }
        break;
#endif

    case quit:
        if (!vs_mainmenu_ready() || !vs_mainMenu_ensureItemTextUnloaded()) {
            break;
        }

        if (selectedRow > 0) {
            vs_menu_frameworkActionSelection.selectionKind = 8;
        }

        vs_battle_menuState.currentMenu = menuStateNoneClosed;
        vs_menu_frameworkActionSelection.menuStatus = 2;
        return;
    }

    vs_mainMenu_renderScreen();

    return;
}

static inline int _subtract(int a0, int a1, int a2) { return (u_short)(a0 - (a1 - a2)); }

/**
 * Draws the class / affinity / type pages
 */
static void _renderStatPage(int xOffset)
{
    static char const* statHeaders[] = { "#HUMAN", "#BEAST", "#UNDEAD", "#PHANTOM",
        "#DRAGON", "#EVIL", NULL, NULL, "#PHYSICAL", "#AIR", "#FIRE", "#EARTH", "#WATER",
        "#LIGHT", "#DARK", NULL, "#BLUNT", "#EDGED", "#PIERCING" };
    static int positiveStatColors[] = { vs_getRGB0(primLineF2, 24, 115, 129),
        vs_getRGB0(primLineF2, 48, 224, 208), vs_getRGB0(primLineF2, 48, 224, 208),
        vs_getRGB0(primLineF2, 24, 115, 129) };
    static int negativeStatColors[] = { vs_getRGB0(primLineF2, 110, 63, 105),
        vs_getRGB0(primLineF2, 220, 120, 159), vs_getRGB0(primLineF2, 220, 120, 159),
        vs_getRGB0(primLineF2, 110, 63, 105) };
#pragma vsstring(start)
    static char pageHeader[] = "|f0|CLASS|f0|/|f0|AFFINITY|f0|/|f0|TYPE";
#pragma vsstring(end)

    int statPage;
    int barX;            // x of the stat bars (was sp14)
    int pageHeight;      // table height in pixels; the row loop's bound (was sp18)
    int maxAffinity;     // peak affinity value, highlighted on the affinity page (was sp1C)
    short* compareStats; // stats compared against for the colour (was sp20)
    short* thresholdStats; // stats the "+"/"*" mark diffs against (was sp24)
    int valueX;          // x of the value text (was sp28)
    short* stats;        // this page's stat base (was var_s7)
    int gridY;           // was temp_a0
    int gridYShifted;    // was temp_a0_2
    int i;
    int headerPos;       // was i_2
    int j;
    int barY;            // was temp_v0_2
    int negBarY;         // was temp_v0_3
    int gridOffset;      // was temp_v1_3
    int rowY;            // row offset, steps by 16 (was var_s6)
    int subtype;         // was a0

    u_long* before = vs_scratch_menu()->orderingTable - 0xC;
    statPage = vs_mainMenu_itemStatPage;

    switch (statPage) {
    case statPageClass:
        stats = vs_mainMenu_equipmentStats;
        compareStats = &stats[8];
        thresholdStats = &stats[0x30];
        pageHeight = 0x60;
        break;

    case statPageAffinity:
        stats = vs_mainMenu_equipmentStats + 16;
        compareStats = &stats[8];
        thresholdStats = &stats[0x28];
        pageHeight = 0x70;
        maxAffinity = stats[0];
        for (i = 0; i < 7; ++i) {
            if (maxAffinity < stats[i]) {
                maxAffinity = stats[i];
            }
        }
        break;

    case statPageType:
        stats = vs_mainMenu_equipmentStats + 33;
        compareStats = stats;
        pageHeight = 48;
        break;
    }

    for (rowY = 0; rowY < pageHeight; rowY += 16) {

        barX = (xOffset + 116) & 0xFFFF;
        valueX = (xOffset + 88) & 0xFFFF;

        j = rowY >> 4;

        if ((vs_mainMenu_equipmentStats[63] != 0)
            && ((vs_mainMenu_enabledStatPages == 7) && (statPage != 2))) {

            i = vs_mainMenu_renderIntWithThreshold(stats[j] - thresholdStats[j],
                ((xOffset + 0xA4) & 0xFFFF) | (0x400000 + rowY * 0x10000), 0, before);

            if (stats[j] > thresholdStats[j]) {
                vs_battle_renderTextRawColor("#+", i + 1, 0x804020, before);
            }

            if (stats[j] == thresholdStats[j]) {
                vs_battle_renderTextRawColor("#*", i + 1, 0x808080, before);
            }
        }

        i = 0x808080;
        subtype = vs_mainMenu_equipmentSubtype;

        if ((subtype == 1) && ((vs_mainMenu_enabledStatPages == 7) && (statPage != 0))) {
            if (statPage == subtype) {
                if (compareStats[j] != stats[j]) {
                    if (compareStats[j] < stats[j]) {
                        i = 0x804020;
                    } else {
                        i = 0x204080;
                    }
                } else {
                    i = 0x808080;
                    if (compareStats[j] != maxAffinity) {
                        i = 0x404040;
                    }
                }
                vs_mainMenu_renderIntColor(
                    stats[j], valueX | (0x400000 + rowY * 0x10000), i, before);
                i = 0x404040;
                if (stats[j] == maxAffinity) {
                    i = 0x808080;
                    maxAffinity = 0xFFFF;
                }
            } else {
                if (j != (vs_mainMenu_equipmentStats[36] - 1)) {
                    i = 0x404040;
                }
                vs_mainMenu_renderIntColor(
                    stats[j], valueX | (0x400000 + rowY * 0x10000), i, before);
            }
        } else {
            vs_mainMenu_renderIntWithThreshold(
                stats[j], valueX | (0x400000 + rowY * 0x10000), compareStats[j], before);
        }

        vs_battle_renderTextRawColor(statHeaders[j + (statPage * 8)],
            ((xOffset + 0x40) & 0xFFFF) | (0x400000 + rowY * 0x10000), i, before);
        vs_menu_line(vs_menu_depth(before), 0, 0, 0x40D0E030, barX | ((rowY + 0x42) << 0x10),
            barX | ((rowY + 0x45) << 0x10));
        vs_menu_line(vs_menu_depth(before), 0, 0, 0x40978918, barX | (0x400000 + rowY * 0x10000),
            barX | ((rowY + 0x47) << 0x10));

        j = (stats[j] * 24) / 100;

        if (j > 24) {
            j = 24;
        }

        if (j < -24) {
            j = -24;
        }

        if (j >= 0) {
            for (i = 0; i < 4; ++i) {

                barY = (rowY + i + 66) << 0x10;

                vs_menu_line(vs_menu_depth(before), 0, 0, positiveStatColors[i], barX | barY,
                    ((xOffset + j + 116) & 0xFFFF) | barY);

                if (j == (24 - i)) {
                    --j;
                }
            }
        } else {
            for (i = 0; i < 4; ++i) {

                negBarY = ((rowY - i) + 0x45) << 0x10;

                vs_menu_line(vs_menu_depth(before), 0, 0, negativeStatColors[i], barX | negBarY,
                    ((xOffset + j + 0x74) & 0xFFFF) | negBarY);

                if (j == (i - 24)) {
                    j = i - 23;
                }
            }
        }

        for (j = 2; j < 6; ++j) {
            vs_menu_line(vs_menu_depth(before), 0, 0, 0x40330500, _subtract(xOffset, j, 97) | ((rowY + j + 64) << 0x10),
                _subtract(xOffset, j, 142) | ((rowY + j + 64) << 0x10));
        }

        for (j = 0; j < 8; ++j) {
            vs_menu_line(vs_menu_depth(before), 0, 0, 0x405D3200, _subtract(xOffset, j, 97) | ((rowY + j + 64) << 0x10),
                _subtract(xOffset, j, 145) | ((rowY + j + 64) << 0x10));
        }

        vs_menu_mode(vs_menu_depth(before), vs_getTpage(0, 0, clut4Bit, semiTransparencyHalf, ditheringOff));

        for (j = 0; j < 11; ++j) {
            gridY = rowY + j;
            gridOffset = j - 0x60;
            gridYShifted = (gridY + 0x40) << 0x10;
            vs_menu_line_g(vs_menu_depth(before), 0, 0, 0, 0x330500, ((xOffset & 0xFFFF) | gridYShifted),
                0x5D3200, (((xOffset - gridOffset) & 0xFFFF) | gridYShifted));
        }

        vs_menu_mode(vs_menu_depth(before), vs_getTpage(0, 0, clut4Bit, semiTransparencyHalf, ditheringOn));
    }

    vs_mainmenu_renderButtonBackground(xOffset + 24, 48, 135, 12);
    vs_mainmenu_renderButton(buttonIdSquare, xOffset + 16, 46, before - 1);

    xOffset = (xOffset & 0xFFFF) + 0x22;

    // 0x180B01 holds the three page-header cells, one byte per page
    for (j = 0; j < 3; ++j) {
        pageHeader[(0x180B01 >> (j * 8)) & 0xFF] =
            ((vs_mainMenu_enabledStatPages >> j) & 1) ? 0 : 3;
    }

    pageHeader[(0x180B01 >> (vs_mainMenu_itemStatPage * 8)) & 0xFF] = 1;

    for (headerPos = 0; headerPos < 29; ++headerPos) {
        i = pageHeader[headerPos];
        if (i == 0xFB) {
            ++headerPos;
            vs_battle_setFontStyle(pageHeader[headerPos] + 4);
        } else {
            xOffset = vs_battle_printVariableWidthFontChar(i, xOffset, 0x30, before - 4);
        }
    }
}

/**
 * Cycles to the next available stat page.
 */
static int _getNextStatPage(int currentPage)
{
    do {
        currentPage = (currentPage + 1) & 3;
    } while (!((vs_mainMenu_enabledStatPages >> currentPage) & 1));

    return currentPage;
}

void vs_mainMenu_updateStatPage(int enabledPage)
{
    vs_mainMenu_enabledStatPages = enabledPage;

    if (!((enabledPage >> vs_mainMenu_itemStatPage) & 1)) {
        vs_mainMenu_itemStatPage = _getNextStatPage(vs_mainMenu_itemStatPage);
    }
}

#ifdef ROOD_PC
static void vs_mainMenu_drawClassAffinityTypeBody(int arg0)
#else
void vs_mainMenu_drawClassAffinityType(int arg0)
#endif
{
    static int vs_menu_frameworkStatPagePanelDirection = 0;
    static u_char vs_menu_frameworkStatPagePanelSlideStep = 0;

    int var_s1;
    int statPage;

    var_s1 = 1;

    if (arg0 != 0) {

        if (arg0 > 0) {
            vs_mainMenu_itemStatPage = statPageNone;
            vs_mainMenu_updateStatPage(arg0);
        }

        vs_menu_frameworkStatPagePanelDirection = arg0;
        vs_menu_frameworkStatPagePanelSlideStep = 10;

        return;
    }

    statPage = vs_mainMenu_itemStatPage;

    if (vs_menu_frameworkStatPagePanelDirection > 0) {

        var_s1 = -vs_battle_rowAnimationSteps[vs_menu_frameworkStatPagePanelSlideStep];

        if (vs_menu_frameworkStatPagePanelSlideStep != 0) {
            --vs_menu_frameworkStatPagePanelSlideStep;
        } else if (vs_main_buttonsPressed.all & PAD_SQUARE) {
            statPage = _getNextStatPage(statPage);
            if (statPage != vs_mainMenu_itemStatPage) {
                vs_main_playSfxDefault(0x7E, 14);
            } else {
                vs_battle_playInvalidSfx();
            }
        }
    } else {
        if (vs_menu_frameworkStatPagePanelSlideStep != 0) {
            --vs_menu_frameworkStatPagePanelSlideStep;
            var_s1 = (vs_menu_frameworkStatPagePanelSlideStep - 10) * 24;
        }
    }

#ifdef ROOD_PC
    pcSlideMoving = var_s1 != 0;
#endif
    if (var_s1 <= 0) {
#ifdef ROOD_PC
        /* PC_CLASSIC (classic_hook.h): the class / affinity / type table, from its slide,
         * its page, the pages enabled, the subtype and the stats it prints (copied). */
        pc_classic_stat_page pcPage = { var_s1, vs_mainMenu_itemStatPage,
            vs_mainMenu_enabledStatPages, vs_mainMenu_equipmentSubtype };
        vs_battle_memcpy(pcPage.stats, vs_mainMenu_equipmentStats, sizeof pcPage.stats);
        PC_CLASSIC_LAYER(PC_CLASSIC_SITE_STAT_PAGE, &pcPage, 0, 0, PC_LAYER_MENU_LEFT, {
#endif
        _renderStatPage(var_s1);
#ifdef ROOD_PC
        });
#endif
    }

    vs_mainMenu_itemStatPage = statPage;
}
#ifdef ROOD_PC
/* the panel's draw items are a slide while it is moving, clipped to the whole 16:9 view, not the
 * 4:3 screen it slides in from (the body notes it in pcSlideMoving where it steps the slide). */
void vs_mainMenu_drawClassAffinityType(int arg0)
{
    int first = pc_frame_count();
    pcSlideMoving = 0;
    vs_mainMenu_drawClassAffinityTypeBody(arg0);
    if (pcSlideMoving)
        pc_frame_view_layer(first, PC_LAYER_SLIDING_MENU);
}
#endif

void vs_mainMenu_setRangeRisk(int range, int risk, int arg2, int arg3)
{
    _rangeRiskData[0] = range;
    _rangeRiskData[1] = risk;
    _rangeRiskData[2] = arg2;
    _rangeRiskData[3] = arg3;
}

void vs_mainMenu_setStrIntAgi(
    int strength, int intelligence, int agility, int valuesKnown)
{
    vs_mainMenu_strIntAgi[0] = strength;
    vs_mainMenu_strIntAgi[1] = intelligence;
    vs_mainMenu_strIntAgi[2] = agility;
    vs_mainMenu_strIntAgi[3] = valuesKnown;
    vs_mainMenu_setRangeRisk(0, 0, 0, 0);
    vs_battle_memcpy(&vs_mainMenu_strIntAgi[4], &vs_mainMenu_strIntAgi[0], 8);
}

void vs_mainMenu_populateBaseStats(int actorId)
{
    vs_battle_actor2* temp_t0 = vs_battle_actorStats(vs_battle_actors[actorId & 0xF]);
    vs_menu_equipmentComparisonValues[3] = actorId & 0xF;
    vs_menu_frameworkComparisonAccessoryStats[0] = temp_t0->accessory.currentStr;
    vs_menu_frameworkComparisonAccessoryStats[1] = temp_t0->accessory.currentInt;
    vs_menu_frameworkComparisonAccessoryStats[2] = temp_t0->accessory.currentAgility;
    vs_menu_equipmentComparisonValues[0] = temp_t0->strength;
    vs_menu_equipmentComparisonValues[1] = temp_t0->intelligence;
    vs_menu_equipmentComparisonValues[2] = temp_t0->agility;
    vs_menu_equipmentComparisonValues[4] = temp_t0->totalStrength;
    vs_menu_equipmentComparisonValues[5] = temp_t0->totalIntelligence;
    vs_mainMenu_equipmentSubtype = 0;
    vs_menu_equipmentComparisonValues[6] = temp_t0->totalAgility;

    if (actorId < 16) {
        int i;

        for (i = 0; i < 3; ++i) {
            vs_menu_equipmentComparisonValues[i] -= vs_menu_equipmentComparisonValues[4 + i];
        }

        vs_mainMenu_setStrIntAgi(temp_t0->totalStrength, temp_t0->totalIntelligence,
            temp_t0->totalAgility, temp_t0->isAnalyzed | (actorId == 0));
        vs_battle_rMemzero(&vs_menu_equipmentComparisonBaseline, 8);
    }
}

/**
 * Prints the stats on the lower right of the screen.
 *
 * @param animate 1 = slide in, 2 = slide out
 */
#ifdef ROOD_PC
static void vs_mainMenu_renderEquipStatsBody(int animate)
#else
void vs_mainMenu_renderEquipStats(int animate)
#endif
{
    static char const* rangeRiskStr[] = { "#RANGE", "#RISK" };
    static char const* statStr[] = { "#STRENGTH", "#INTELLIGENCE", "#AGILITY", NULL,
        "#ATTACK/STR", "#ATTACK/INT", "#AGILITY", NULL, "#DEFENSE/STR", "#DEFENSE/INT",
        "#AGILITY" };
    static char statsAnimation = 0;
    static u_char vs_menu_frameworkPrimaryStatPanelSlideStep = 0;

    int valuesKnown;
    int stat;
    int var_a3;
    int statName;
    int i;
    u_long* temp_s4;
    int position;
    vs_battle_actor2* actor;

    position = vs_getXY(248, 126);
    actor = vs_battle_actorStats(vs_battle_actors[vs_menu_equipmentComparisonValues[3]]);
    temp_s4 = vs_scratch_menu()->orderingTable - 0x18;

    if (animate != 0) {
        if (statsAnimation != animate) {
            statsAnimation = animate;
            vs_menu_frameworkPrimaryStatPanelSlideStep = 15 - (animate * 4);
        }
        return;
    }

    valuesKnown = vs_mainMenu_strIntAgi[3];

    if (statsAnimation == 1) {
        if (vs_menu_frameworkPrimaryStatPanelSlideStep != 0) {
            position += vs_battle_rowAnimationSteps[vs_menu_frameworkPrimaryStatPanelSlideStep];
            --vs_menu_frameworkPrimaryStatPanelSlideStep;
#ifdef ROOD_PC
            pcSlideMoving = 1;
#endif
        }
    } else if (vs_menu_frameworkPrimaryStatPanelSlideStep == 0) {
        return;
    } else {
        position += ((8 - vs_menu_frameworkPrimaryStatPanelSlideStep) << 5);
        --vs_menu_frameworkPrimaryStatPanelSlideStep;
#ifdef ROOD_PC
        pcSlideMoving = 1;
#endif
    }
#ifdef ROOD_PC
    /* PC_CLASSIC (classic_hook.h): the panel, from its place (slid) and the values it
     * prints, copied as it reads them. */
    {
        pc_classic_equip_stats pcStats = { position, valuesKnown, _rangeRiskData[3],
            actor->currentRange - actor->weapon.range.range, vs_mainMenu_equipmentSubtype,
            { _rangeRiskData[0], _rangeRiskData[1] } };
        for (i = 0; i < 3; ++i) {
            pcStats.stat[i] = vs_mainMenu_strIntAgi[i];
            pcStats.threshold[i] = vs_mainMenu_strIntAgi[i + 4];
            pcStats.base[i] = vs_menu_equipmentComparisonValues[i];
            pcStats.total[i] = vs_menu_equipmentComparisonValues[i + 4];
            pcStats.accessory[i] = vs_menu_frameworkComparisonAccessoryStats[i];
        }
        PC_CLASSIC_LAYER(PC_CLASSIC_SITE_EQUIP_STATS, &pcStats, 0, 0, PC_LAYER_MENU_RIGHT, {
#endif

    if (_rangeRiskData[3] != 0) {
        vs_battle_renderTextRaw("ORG/EQP", position + 4, temp_s4);

        for (i = 0; i < 2; ++i) {
            position += vs_getXY(0, 10);
            vs_battle_renderTextRaw(rangeRiskStr[i], position, temp_s4);
            if (valuesKnown != 0) {
                stat = _rangeRiskData[i];
                vs_mainMenu_renderIntColorDefault(stat, position + 28, temp_s4);
                if (i == 0) {
                    stat += actor->currentRange - actor->weapon.range.range;
                }
                vs_mainMenu_renderIntColorDefault(stat, position + 60, temp_s4);
            } else {
                vs_battle_renderTextRaw("#??", position + 28, temp_s4);
                vs_battle_renderTextRaw("#??", position + 60, temp_s4);
            }
        }
    } else {
        position += vs_getXY(0, 20);
        vs_battle_renderTextRaw("ORG/EQP", position + 4, temp_s4);
    }

    for (i = 0; i < 3; ++i) {
        position += vs_getXY(0, 10);
        statName = ((vs_mainMenu_equipmentSubtype & 7) != 0) * 4;
        vs_battle_renderTextRaw(
            statStr[vs_mainMenu_equipmentSubtype & 0x18 ? 8 + statName + i
                                                        : statName + i],
            position, temp_s4);

        if (valuesKnown != 0) {
            int new_var2;
            stat = vs_mainMenu_strIntAgi[i];
            vs_mainMenu_renderIntWithThreshold(
                stat, position + 28, vs_mainMenu_strIntAgi[i + 4], temp_s4);
            new_var2 = stat + vs_menu_equipmentComparisonValues[i + 4];
            stat += vs_menu_equipmentComparisonValues[i];
            var_a3 = valuesKnown & 1;
            if (var_a3 != 0) {
                var_a3 = vs_menu_frameworkComparisonAccessoryStats[i];
            }
            vs_mainMenu_renderIntWithThreshold(
                stat + var_a3, position + 60, new_var2 + var_a3, temp_s4);
        } else {
            vs_battle_renderTextRaw("#??", position + 28, temp_s4);
            vs_battle_renderTextRaw("#??", position + 60, temp_s4);
        }
    }
#ifdef ROOD_PC
        });
    }
#endif
}
#ifdef ROOD_PC
/* the panel's draw items are a slide while it is moving, clipped to the whole 16:9 view, not the
 * 4:3 screen it slides in from (the body notes it in pcSlideMoving where it steps the slide). */
void vs_mainMenu_renderEquipStats(int animate)
{
    int first = pc_frame_count();
    pcSlideMoving = 0;
    vs_mainMenu_renderEquipStatsBody(animate);
    if (pcSlideMoving)
        pc_frame_view_layer(first, PC_LAYER_SLIDING_MENU);
}
#endif

static u_short dpPpBarAnimState = 0;
static u_short _currentDp = 0;
static u_short _maxDp = 0;
static u_short _currentPp = 0;
static u_short _maxPp = 0;

void vs_mainMenu_setDpPp(int currentDp, int maxDp, int currentPp, int maxPp)
{
    _currentPp = currentPp;
    _maxPp = maxPp;
    _currentDp = (currentDp + 99) / 100;
    _maxDp = (maxDp + 99) / 100;
}

void vs_mainMenu_renderDpPpBars(int flags)
{
    static char state = 1;
    static char target = 0;

    void* before = vs_scratch_menu()->orderingTable - 0xC;

    if (flags != 0) {

        state = flags >> 2;

        if (!(state & 1)) {
            target = flags & 3;
        }
    } else {
        int temp = dpPpBarAnimState;

        switch (state) {
        case 0:
            if (temp < 5) {
                ++dpPpBarAnimState;
            }
            break;

        case 1:
            if (temp != 0) {
                --dpPpBarAnimState;
            }
            break;

        case 2:
            dpPpBarAnimState = 5;
            break;
        }

        if (dpPpBarAnimState != 0) {

            int temp_s1 = ((dpPpBarAnimState * 8) - 8) << 0x10;
#ifdef ROOD_PC
            /* PC_CLASSIC (classic_hook.h): the bars, from the step, the target and the
             * values (DP in hundreds, as set). */
            pc_classic_dp_pp_bars pcBars = { dpPpBarAnimState, target, _currentDp, _maxDp,
                _currentPp, _maxPp };
            PC_CLASSIC_LAYER(PC_CLASSIC_SITE_DP_PP_BARS, &pcBars, 0, 0, PC_LAYER_MENU_LEFT, {
#endif

            if (target & 1) {
                vs_battle_renderTextRaw("DP", (temp_s1 + vs_getXY(0, -1)) | 10, before);

                temp = vs_battle_renderValue(0, temp_s1 | 66, _maxDp, before);
                vs_battle_renderValue(2, temp, 0, before);
                vs_battle_renderValue(1, temp + vs_getXY(-7, -2), _currentDp, before);
            }

            if (target & 2) {
                vs_battle_renderTextRaw("PP", (temp_s1 + vs_getXY(0, -1)) | 80, before);

                temp = vs_battle_renderValue(0, temp_s1 | 136, _maxPp, before);
                vs_battle_renderValue(2, temp, 0, before);
                vs_battle_renderValue(1, temp + vs_getXY(-7, -2), _currentPp, before);
            }

            temp_s1 += 8 << 16;

            if (target & 1) {

                temp = _maxDp;

                if (temp == 0) {
                    temp = 1;
                }

                vs_battle_renderStatBar(
                    0, (((_currentDp << 6) + temp) - 1) / temp, before, temp_s1 | 10);
            }
            if (target & 2) {

                temp = _maxPp;

                if (temp == 0) {
                    temp = 1;
                }

                vs_battle_renderStatBar(
                    1, (((_currentPp << 6) + temp) - 1) / temp, before, temp_s1 | 80);
            }
#ifdef ROOD_PC
            });
#endif
        }
    }
}
