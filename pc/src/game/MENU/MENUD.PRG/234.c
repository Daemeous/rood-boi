#include "pc/src/snapshot.h"
#include "pc/src/item_catalog.h"
#include "pc/src/fixed_angle.h"
#ifdef ROOD_PC
#include "pc/src/widescreen.h"
#endif
#include "common.h"
#include "../../SLUS_010.40/main.h"
#include "../MAINMENU.PRG/C48.h"
#include "../MAINMENU.PRG/2D10.h"
#include "../MAINMENU.PRG/58EC.h"
#include "../../BATTLE/BATTLE.PRG/146C.h"
#include "../../BATTLE/BATTLE.PRG/573B8.h"
#include "build/assets/MENU/ITEMHELP.BIN.h"
#include "build/assets/MENU/MENUD.PRG/menuText.h"
#include "vs_string.h"
#include "gpu.h"
#include "pc/src/game/spriteItem.h"
#include "pc/src/pad_input.h"
#include <memory.h>
#include "pc/src/pad_input.h"
#include <limits.h>
#ifdef ROOD_PC
#include "pc/src/classic/classic_hook.h"
#include "pc/src/ui/container_caps.h"
#include "pc/src/ui/container_ops.h"
#include "pc/src/disc_text.h"
#include "pc/src/list_paging.h"
/* The container's data operations are ui/container_ops.c's (the native Container screen's, ported from here; kept as one
 * implementation now that the container is 999 slots with wide references). */
#define _getContainerIndicesOffset pc_ctr_indices
#define _getContainerItemIndex pc_ctr_index_of
#define _setContainerItemIndex pc_ctr_index_add
#define _initContainerObject pc_ctr_init_object
#define _getContainerItemId pc_ctr_item_id
#define _countContainerItems pc_ctr_count
#define _getEmptyContainerSlot pc_ctr_empty_slot
#define _copyContainerItem pc_ctr_copy_item
#define _defragmentContainerItems pc_ctr_defragment
#define _getParentItemIndex pc_ctr_parent
#define _getSetShieldIndex pc_ctr_set_shield
/* the sort of the list by a stat (or By name): ui/container_bridge.c */
extern void pc_ctr_classic_sort(int category, int entry);
/* the list's buffers: texts (0x60 a row), row types, string pointers (2 a row), for every row of a 999-slot category;
 * host memory (the game's heap is a megabyte shared with everything) */
enum { PC_LIST_TEXT = VS_MENU_CONTAINER_SLOTS * 0x60, PC_LIST_TYPES = VS_MENU_CONTAINER_SLOTS * 4,
    PC_LIST_POINTERS = VS_MENU_CONTAINER_SLOTS * 2 * sizeof(char*) };
static char _pcListBuffer[PC_LIST_TEXT + PC_LIST_TYPES + PC_LIST_POINTERS];
/* By name (pc/src/ui/name_sort.h, container_bridge.c): the sort list's extra row, and its sort */
extern void pc_sort_name_text(char** label, char** help);
extern void pc_sort_stat_text(int stat, char** label);
#endif

enum copyContainerFlags { copyContainerFlagsCopy = 0x10 };
int vs_menu_containerBuildItemRows(int, char**, int*, char*);

void vs_menuD_initUiWeapon(vs_battle_uiWeapon* target, vs_main_inventoryWeapon* source,
    vs_menu_containerData* container)
{
    int i;
    vs_battle_weaponIntermediate* temp = VS_HEAP_NEW_R(vs_battle_weaponIntermediate);
    vs_main_bzero(temp, sizeof *temp);

    if (source != NULL) {
        /* the weapon is a record of the container: its references are the container's wide ones */
        int slot = (int)(source - container->weapons);

        temp->index = source->index;
        if (slot >= 0 && slot < VS_MENU_CONTAINER_SLOTS) { /* (a record of another container has no parts here) */
            if (container->weaponBlade[slot] != 0) {
                vs_battle_copyInventoryBladeStats(
                    &temp->blade, &container->blades[container->weaponBlade[slot] - 1]);
                temp->material = container->blades[container->weaponBlade[slot] - 1].material;
            }

            if (container->weaponGrip[slot] != 0) {
                vs_battle_copyInventoryGripStats(
                    &temp->grip, &container->grips[container->weaponGrip[slot] - 1]);
            }

            for (i = 0; i < 3; ++i) {
                if (container->weaponGems[slot][i] != 0) {
                    vs_battle_copyInventoryGemStats(
                        &temp->gems[i], &container->gems[container->weaponGems[slot][i] - 1]);
                }
            }
        }
    }

    for (i = 0; i < 24; ++i) {
        temp->name[i] = source->name[i];
    }

    vs_battle_applyWeaponStats(target, temp);
    vs_main_freeHeapR(temp);
}

void vs_menuD_initUiShield(vs_battle_uiShield* target, vs_main_inventoryShield* source,
    vs_menu_containerData* container)
{
    int i;
    vs_battle_shieldIntermediate* temp = VS_HEAP_NEW_R(vs_battle_shieldIntermediate);
    vs_main_bzero(temp, sizeof *temp);

    if (source != NULL) {
        int slot = (int)(source - container->shields);

        temp->index = source->index;
        vs_battle_copyInventoryArmorStats(&temp->base, &source->base);
        temp->material = source->base.material;

        for (i = 0; slot >= 0 && slot < VS_MENU_CONTAINER_SLOTS && i < 3; ++i) {
            if (container->shieldGems[slot][i] != 0) { /* (the original masked the byte with 0x7F) */
                vs_battle_copyInventoryGemStats(
                    &temp->gems[i], &container->gems[container->shieldGems[slot][i] - 1]);
            }
        }
    }
    vs_battle_applyShieldStats(target, temp);
    vs_main_freeHeapR(temp);
}

static u_short _menuText[] = {
#include "build/assets/MENU/MENUD.PRG/menuText.vsString"
};
PC_DISC_TEXT(_menuText, "MENU/MENUD.PRG/menuText");

static u_char vs_menu_containerBrowsingGadgetBag;
static char vs_menu_containerCategoryTitleVisible;
static char vs_menu_containerCategoryIconsVisible;
static char vs_menu_containerControlsPanelMode;
static char vs_menu_containerCategoryTitleSlideStep;
static char vs_menu_containerCategoryIconsSlideStep;
static char vs_menu_containerControlsPanelSlideStep;
static char vs_menu_containerDetailsViewPhase;
static u_short vs_menu_containerTransferredMiscCount;
static int vs_menu_containerDetailsClosedWithTriangle;
static vs_menu_container* vs_menu_containerOtherStorage;
vs_menu_container* vs_menuD_containerData;
/* (parts of the resident storage: statics) */
PC_SNAPSHOT_POINTERS(vs_menu_containerOtherStorage, 1);
PC_SNAPSHOT_POINTERS(vs_menuD_containerData, 1);

/* The data operations are ui/container_ops.c's (the native Container screen's; ported from here and kept as one
 * implementation now that the container is 999 slots with wide references): this is its context, read fresh. */
static pc_ctr _pcCtx(void)
{
    pc_ctr c;
    char* p = (char*)&c;
    unsigned i;

    for (i = 0; i < sizeof c; ++i) {
        p[i] = 0;
    }
    c.st = vs_menu_inventoryStorage;
    c.src = vs_menuD_containerData;
    c.dst = vs_menu_containerOtherStorage;
    c.mode = vs_menu_containerBrowsingGadgetBag;
    c.bag_caps = vs_mainMenu_inventoryItemCapacities;
    c.bag_indices = (u_char* const*)vs_mainMenu_inventoryIndices;
    c.bag = &vs_main_inventory;
    return c;
}

static void vs_items_previewTransferredMisc(void)
{
    pc_ctr c = _pcCtx();

    pc_ctr_misc_sim(&c);
}

static void vs_items_refreshMiscTransferCount(void)
{
    pc_ctr c = _pcCtx();

    vs_menu_containerTransferredMiscCount = pc_ctr_misc_count(&c);
}

static void _copyInventoryToContainer(void)
{
    pc_ctr c = _pcCtx();

    pc_ctr_bag_to_container(&c);
}

static void _copyContainerToInventory(void)
{
    pc_ctr c = _pcCtx();

    pc_ctr_container_to_bag(&c);
}

static void vs_menu_containerSetPanelVisibility(char arg0)
{
    vs_menu_containerCategoryTitleVisible = arg0;
    vs_menu_containerCategoryIconsVisible = arg0;
    vs_menu_containerControlsPanelMode = arg0;
}

static int _pollItemNavigation(int itemCategory, int currentSelection)
{
    int previousSelection;
    int count;
    int temp_a0;

    if ((vs_main_buttonsState & (PAD_L1 | PAD_R1)) != (PAD_L1 | PAD_R1)) {

        previousSelection = currentSelection;
        count = _countContainerItems(itemCategory, &vs_menuD_containerData->data);
        temp_a0 = count;

        if (vs_main_buttonRepeat & PAD_L1) {
            int temp = currentSelection - 1;
            currentSelection = temp + count;
        }

        do {
            if (vs_main_buttonRepeat & PAD_R1) {
                ++currentSelection;
            }
            if (currentSelection >= temp_a0) {
                currentSelection -= temp_a0;
            }
        } while (0);

        if ((vs_main_buttonsPressed.all & (PAD_L1 | PAD_R1))
            && (currentSelection == previousSelection)) {
            vs_battle_playInvalidSfx();
        }
    }
    return currentSelection;
}

void vs_menu_containerDrawCategoryIcons(int arg0, int arg1)
{
    int i;
    u_long* var_v1;
    vs_battle_menuItem_t* temp_v0;

    int temp_s4 = (vs_menu_frameworkMenuMemory.optionsRow[0x1B] - 1) & 7;

    if (arg0 == 4) {
        vs_mainMenu_renderTabNavigation(0);
    }

    arg0 = (arg0 * 8) - 16;
#ifdef ROOD_PC
    /* PC_CLASSIC (classic_hook.h): the eight category icons (items0.h's loop, copied
     * here: the dim ones in unk4 - 12), from the step, the highlight and the selected
     * category (on_row: the one the loop hands to row 31 instead, by its test). */
    {
        pc_classic_items_category pcCategory = { arg0, arg1, temp_s4,
            arg1 == 1
                    && (((temp_s4 + 1) & 7) * 0x10) + 0x20
                           >= vs_battle_getMenuItem(0x1F)->x - 0xC
                ? temp_s4
                : -1,
            -12 };
        PC_CLASSIC_LAYER(PC_CLASSIC_SITE_ITEMS_CATEGORY, &pcCategory, 0, 0, PC_LAYER_MENU_LEFT, {
#endif

    for (i = 0; i < 8; ++i) {

        int temp_s0 = (((i + 1) & 7) * 0x10) + 0x20;

        if ((i == temp_s4) && (arg1 == 1)) {
            temp_v0 = vs_battle_getMenuItem(0x1F);
            if (temp_s0 >= (temp_v0->x - 0xC)) {
                temp_v0->rowIcon = i + 0x18;
                continue;
            } else {
                vs_battle_spriteItem(NULL, 128, temp_s0 | 0x100000, 0x100010, VS_SPRITE_PAGE,
                    (0x78 + i * 0x10) | 0x8000 | 0x37FD0000);
            }
        } else {
            vs_battle_spriteItem(vs_scratch_menu()->orderingTable - 0xC, 0x80, temp_s0 | (arg0 << 0x10), 0x100010, VS_SPRITE_PAGE,
                (0x78 + i * 0x10) | 0x8000 | (i == temp_s4 ? 0x37FD0000 : 0x37FE0000));
        }
    }
#ifdef ROOD_PC
        });
    }
#endif
}

void vs_menu_containerBeginDetailsTransition(int arg0)
{
    vs_battle_menuItem_t* menuItem;

    vs_mainMenu_clearMenuExcept(vs_mainMenu_menuItemIds_none);

    menuItem = vs_battle_getMenuItem(0x1F);
    menuItem->state = 3;
    menuItem->targetPosition0 = 0x12;

    menuItem = vs_battle_getMenuItem(arg0);
    menuItem->state = 2;
    menuItem->targetPosition0 = 0x9B;
    menuItem->selected = 1;
    menuItem->subText = NULL;
    menuItem->unselectable = 0;
}

void vs_menu_frameworkContinueItemDetailsTransition(int arg0)
{
    vs_battle_menuItem_t* menuItem;

    menuItem = vs_battle_getMenuItem(0x1F);
    menuItem->state = 2;
    menuItem->targetPosition0 = 0x10;
    menuItem->w = 0xA4;

    menuItem = vs_battle_getMenuItem(arg0);
    menuItem->state = 3;
    menuItem->targetPosition0 = 0x12;
}

static void vs_menu_containerInitializeDetailsLayout(int arg0, int arg1)
{
    vs_menu_containerCategoryIconsVisible = 0;
    vs_menu_containerControlsPanelMode = 0;
    vs_menu_frameworkContinueItemDetailsTransition(arg0);
    vs_mainMenu_drawClassAffinityType(arg1);
    vs_mainMenu_renderEquipStats(1);
}

void vs_menu_containerShowSelectedItemRow(int arg0, char** arg1, u_int arg2, int arg3)
{
    vs_battle_menuItem_t* menuItem;

    vs_battle_playMenuChangeSfx();
    menuItem = vs_battle_setMenuItem(arg0, 0x9B, 0x12, 0xA5, 0, arg1[0]);
    menuItem->selected = 1;
    menuItem->rowIcon = (arg2 >> 0x1A);
    menuItem->material = (arg2 >> 0x10) & 7;
    vs_mainmenu_setInformationMessage(arg1[1]);
    vs_battle_getMenuItem(0x1F)->itemPage = arg3 + 1;
}

int vs_menu_containerSelectDetailsItem(int arg0, int arg1)
{
    pc_mainMenu_setCursorMemory(arg0 + 0x51, 0, arg1); /* the row, the page: past 255 a byte does not hold it */
    return _getContainerIndicesOffset(arg0, vs_menuD_containerData)[arg1];
}

void vs_menu_containerExitDetailsView(int arg0)
{
    vs_battle_playMenuLeaveSfx();
    vs_mainMenu_clearMenuExcept(vs_mainMenu_menuItemIds_none);
    vs_mainMenu_menuItemFlyoutLeft(-1);
    vs_mainMenu_drawClassAffinityType(-1);
    vs_mainMenu_renderEquipStats(2);
    vs_menu_containerDetailsViewPhase = 2;
    vs_menu_containerDetailsClosedWithTriangle = vs_main_buttonsPressed.all & PAD_TRIANGLE;
    if (arg0 != 0) {
        vs_mainMenu_renderDpPpBars(4);
    }
}

static void _setWeaponUi(vs_menu_containerData* container, char** rowStrings,
    int* rowTypes, char* buf, int index)
{
    vs_battle_uiWeapon weapon;

    vs_menuD_initUiWeapon(&weapon, &container->weapons[index], container);
    vs_mainMenu_setWeaponRow(&weapon, rowStrings, rowTypes, buf);
    rowStrings[0] = container->weapons[index].name;
}

static void _setShieldUi(vs_menu_containerData* container, char** rowStrings,
    int* rowTypes, char* buf, int index)
{
    vs_battle_uiShield shield;

    vs_menuD_initUiShield(&shield, &container->shields[index], container);
    vs_mainMenu_setShieldRow(&shield, rowStrings, rowTypes, buf);
}

int _weaponNavigation(int weaponIndex)
{
    static char vs_menu_containerWeaponDetailsStep;
    static char vs_menu_containerWeaponDetailsSlideStep;
    static char vs_menu_containerWeaponDetailsItemSource;
    static u_short _selectedWeapon;
    static char vs_menu_containerUnusedWeaponDetailsFlag;

    enum state { init, animate, handleInput, exit };

    char* text[2];
    int rowId;
    int selectedWeapon;
    int i;

    if (weaponIndex != 0) {
        vs_menu_containerWeaponDetailsItemSource = weaponIndex >> 16;
        _selectedWeapon = (u_short)(weaponIndex & 0xFFFF) - 1;
        vs_menu_containerBeginDetailsTransition(vs_menu_containerWeaponDetailsItemSource);
        vs_menu_containerUnusedWeaponDetailsFlag = 0;
        vs_menu_containerWeaponDetailsSlideStep = 0;
        vs_menu_containerWeaponDetailsStep = 0;
        return 0;
    }

    switch (vs_menu_containerWeaponDetailsStep) {
    case init:
        if (vs_mainmenu_ready() != 0) {
            vs_menu_containerInitializeDetailsLayout(vs_menu_containerWeaponDetailsItemSource, 7);
            vs_mainMenu_setStatsFromWeapon(
                vs_menuD_containerData->indices.weapons[_selectedWeapon]);
            vs_mainMenu_renderDpPpBars(3);
            vs_menu_containerWeaponDetailsStep = animate;
        }
        break;
    case animate:
        if (vs_menu_containerWeaponDetailsSlideStep < 10) {
            ++vs_menu_containerWeaponDetailsSlideStep;
            if (vs_menu_containerWeaponDetailsSlideStep < 6) {
                vs_mainMenu_initWeaponDetailsRow(vs_menu_containerWeaponDetailsSlideStep,
                    vs_menuD_containerData->indices.weapons[_selectedWeapon], 1);
            }
            break;
        }
        vs_menu_containerWeaponDetailsStep = handleInput;
        break;
    case handleInput:
        if (vs_main_buttonsPressed.all & (PAD_TRIANGLE | PAD_CROSS)) {
            vs_menu_containerExitDetailsView(1);
            vs_menu_containerWeaponDetailsStep = exit;
        } else {
            selectedWeapon = _pollItemNavigation(0, _selectedWeapon);
            if (selectedWeapon != _selectedWeapon) {
                _selectedWeapon = selectedWeapon;
                i = vs_menu_containerSelectDetailsItem(0, selectedWeapon);
                _setWeaponUi(&vs_menuD_containerData->data, text, &rowId,
                    vs_battle_stringBuf, i - 1);
                vs_mainMenu_setStatsFromWeapon(i);

                vs_menu_containerShowSelectedItemRow(vs_menu_containerWeaponDetailsItemSource, text, rowId, selectedWeapon);
                for (i = 1; i < 6; ++i) {
                    vs_mainMenu_initWeaponDetailsRow(
                        i, vs_menuD_containerData->indices.weapons[selectedWeapon], 0);
                }
            }
        }
        break;
    case exit:
        return vs_mainmenu_ready();
    }
    return 0;
}

int _bladeNavigation(int bladeIndex)
{
    static char vs_menu_containerBladeDetailsStep;
    static char vs_menu_containerBladeDetailsDelay;
    static char vs_menu_containerBladeDetailsItemSource;
    static u_short vs_menu_containerBladeDetailsItemIndex;

    enum state { init, animate, handleInput, exit };

    char* text[2];
    int sp18;
    int selectedBlade;
    int temp_v0_3;

    if (bladeIndex != 0) {
        vs_menu_containerBladeDetailsItemSource = bladeIndex >> 16;
        vs_menu_containerBladeDetailsItemIndex = (u_short)(bladeIndex & 0xFFFF) - 1;
        vs_menu_containerBeginDetailsTransition(vs_menu_containerBladeDetailsItemSource);
        vs_menu_containerBladeDetailsDelay = 10;
        vs_menu_containerBladeDetailsStep = 0;
        return 0;
    }

    switch (vs_menu_containerBladeDetailsStep) {
    case init:
        if (vs_mainmenu_ready() != 0) {
            vs_menu_containerInitializeDetailsLayout(vs_menu_containerBladeDetailsItemSource, 3);
            vs_mainMenu_setStatsFromBlade(
                vs_menuD_containerData->indices.blades[vs_menu_containerBladeDetailsItemIndex]);
            vs_mainMenu_renderDpPpBars(3);
            vs_menu_containerBladeDetailsStep = animate;
        }
        break;
    case animate:
        if (vs_menu_containerBladeDetailsDelay != 0) {
            --vs_menu_containerBladeDetailsDelay;
        } else {
            vs_menu_containerBladeDetailsStep = handleInput;
        }
        break;
    case handleInput:
        if (vs_main_buttonsPressed.all & (PAD_TRIANGLE | PAD_CROSS)) {
            vs_menu_containerExitDetailsView(1);
            vs_menu_containerBladeDetailsStep = exit;
        } else {
            selectedBlade = _pollItemNavigation(1, vs_menu_containerBladeDetailsItemIndex);
            if (selectedBlade != vs_menu_containerBladeDetailsItemIndex) {
                vs_menu_containerBladeDetailsItemIndex = selectedBlade;
                temp_v0_3 = vs_menu_containerSelectDetailsItem(1, selectedBlade);
                vs_mainMenu_setBladeRow(
                    &vs_menuD_containerData->data.blades[temp_v0_3 - 1], text, &sp18,
                    vs_battle_stringBuf);
                vs_mainMenu_setStatsFromBlade(temp_v0_3);
                vs_menu_containerShowSelectedItemRow(vs_menu_containerBladeDetailsItemSource, text, sp18, selectedBlade);
            }
        }
        break;
    case exit:
        return vs_mainmenu_ready();
    }
    return 0;
}

int _gripNavigation(int arg0)
{
#ifdef ROOD_PC
    /* Written below (BUG: write to .rodata); host literals are read-only. */
    static char D_80109954Text[] = "X     0";
    static char* vs_menu_containerGemSlotCountText = D_80109954Text;
#else
    static char* vs_menu_containerGemSlotCountText = "X     0";
#endif

    static char vs_menu_containerGripDetailsStep;
    static char vs_menu_containerGripDetailsSlideStep;
    static char vs_menu_containerGripDetailsItemSource;
    static u_short vs_menu_containerGripDetailsItemIndex;
    static char vs_menu_containerUnusedGripDetailsFlag;

    char* sp10[2];
    int sp18;
    int temp_v0_2;
    int temp_v0_3;

    if (arg0 != 0) {
        vs_menu_containerGripDetailsItemSource = arg0 >> 16;
        vs_menu_containerGripDetailsItemIndex = (u_short)(arg0 & 0xFFFF) - 1;
        vs_menu_containerBeginDetailsTransition(vs_menu_containerGripDetailsItemSource);
        vs_menu_containerUnusedGripDetailsFlag = 0;
        vs_menu_containerGripDetailsSlideStep = 0;
        vs_menu_containerGripDetailsStep = 0;
        return 0;
    }
    switch (vs_menu_containerGripDetailsStep) {
    case 0:
        if (vs_mainmenu_ready() != 0) {
            vs_menu_containerInitializeDetailsLayout(vs_menu_containerGripDetailsItemSource, 4);
            vs_mainMenu_setStatsFromGrip(
                vs_menuD_containerData->indices.grips[vs_menu_containerGripDetailsItemIndex]);
            vs_menu_containerGripDetailsStep = 1U;
        }
        break;
    case 1:
        if (vs_menu_containerGripDetailsSlideStep < 0xAU) {
            vs_menu_containerGripDetailsSlideStep = (vs_menu_containerGripDetailsSlideStep + 1);
        } else {
            vs_menu_containerGripDetailsStep = 2U;
        }
        break;
    case 2:
        if (vs_main_buttonsPressed.all & (PAD_TRIANGLE | PAD_CROSS)) {
            vs_menu_containerExitDetailsView(0);
            vs_menu_containerGripDetailsStep = 3U;
        } else {
            temp_v0_2 = _pollItemNavigation(2, vs_menu_containerGripDetailsItemIndex);
            if (temp_v0_2 != vs_menu_containerGripDetailsItemIndex) {
                vs_menu_containerGripDetailsItemIndex = temp_v0_2;
                temp_v0_3 = vs_menu_containerSelectDetailsItem(2, temp_v0_2);
                vs_mainMenu_setGripRow(&vs_menuD_containerData->data.grips[temp_v0_3 - 1],
                    sp10, &sp18, vs_battle_stringBuf);
                vs_mainMenu_setStatsFromGrip(temp_v0_3);
                vs_menu_containerShowSelectedItemRow(vs_menu_containerGripDetailsItemSource, sp10, sp18, temp_v0_2);
            }
        }
        // BUG: write to .rodata
        vs_menu_containerGemSlotCountText[6] = (vs_menuD_containerData->data
                             .grips[vs_menuD_containerData->indices.grips[vs_menu_containerGripDetailsItemIndex] - 1]
                             .gemSlots
                         + 0x30);

#ifdef ROOD_PC
        /* PC_CLASSIC (classic_hook.h): the gem icon and the slot count (items1.h's,
         * copied here), from the count. */
        {
            pc_classic_gem_slots pcGems = { vs_menu_containerGemSlotCountText[6] - '0' };
            PC_CLASSIC_LAYER(PC_CLASSIC_SITE_GEM_SLOTS, &pcGems, 0, 0, PC_LAYER_MENU_RIGHT, {
#endif
        vs_mainMenu_renderMenuRowIcon(mainMenuIconGem | (1 << 8), 256, 32);
        vs_battle_renderTextRaw(vs_menu_containerGemSlotCountText, vs_getXY(280, 36), NULL);
#ifdef ROOD_PC
            });
        }
#endif
        break;

    case 3:
        return vs_mainmenu_ready();
    }

    return 0;
}

int _shieldNavigation(int arg0)
{
    static char vs_menu_containerShieldDetailsStep;
    static char vs_menu_containerShieldDetailsSlideStep;
    static char vs_menu_containerShieldDetailsItemSource;
    static u_short vs_menu_containerShieldDetailsItemIndex;
    static char vs_menu_containerUnusedShieldDetailsFlag;

    char* sp18[2];
    int sp20;
    int temp_v0_2;
    int i;

    if (arg0 != 0) {
        vs_menu_containerShieldDetailsItemSource = arg0 >> 16;
        vs_menu_containerShieldDetailsItemIndex = (u_short)(arg0 & 0xFFFF) - 1;
        vs_menu_containerBeginDetailsTransition(vs_menu_containerShieldDetailsItemSource);
        vs_menu_containerUnusedShieldDetailsFlag = 0;
        vs_menu_containerShieldDetailsSlideStep = 0;
        vs_menu_containerShieldDetailsStep = 0;
        return 0;
    }

    switch (vs_menu_containerShieldDetailsStep) {
    case 0:
        if (vs_mainmenu_ready() != 0) {
            vs_menu_containerInitializeDetailsLayout(vs_menu_containerShieldDetailsItemSource, 7);
            vs_mainMenu_setStatsFromShield(
                vs_menuD_containerData->indices.shields[vs_menu_containerShieldDetailsItemIndex]);
            vs_mainMenu_renderDpPpBars(3);
            vs_menu_containerShieldDetailsStep = 1;
        }
        break;
    case 1:
        if (vs_menu_containerShieldDetailsSlideStep < 10) {
            ++vs_menu_containerShieldDetailsSlideStep;
            if (vs_menu_containerShieldDetailsSlideStep < 4) {
                vs_mainMenu_initShieldDetailsRow(
                    vs_menu_containerShieldDetailsSlideStep, vs_menuD_containerData->indices.shields[vs_menu_containerShieldDetailsItemIndex], 1);
            }
            break;
        }
        if (vs_mainmenu_ready() != 0) {
            vs_menu_containerShieldDetailsStep = 2;
        }
        break;
    case 2:
        if (vs_main_buttonsPressed.all & (PAD_TRIANGLE | PAD_CROSS)) {
            vs_menu_containerExitDetailsView(1);
            vs_menu_containerShieldDetailsStep = 3;
        } else {
            temp_v0_2 = _pollItemNavigation(3, vs_menu_containerShieldDetailsItemIndex);
            if (temp_v0_2 != vs_menu_containerShieldDetailsItemIndex) {
                vs_menu_containerShieldDetailsItemIndex = temp_v0_2;
                i = vs_menu_containerSelectDetailsItem(3, temp_v0_2);
                _setShieldUi(&vs_menuD_containerData->data, sp18, &sp20,
                    vs_battle_stringBuf, i - 1);
                vs_mainMenu_setStatsFromShield(i);
                vs_menu_containerShowSelectedItemRow(vs_menu_containerShieldDetailsItemSource, sp18, sp20, temp_v0_2);
                for (i = 1; i < 4; ++i) {
                    vs_mainMenu_initShieldDetailsRow(
                        i, vs_menuD_containerData->indices.shields[temp_v0_2], 0);
                }
                return 0;
            }
        }
        break;
    case 3:
        return vs_mainmenu_ready();
    }
    return 0;
}

int _armorNavigation(int arg0)
{
    static char vs_menu_containerArmorDetailsStep;
    static char vs_menu_containerArmorDetailsDelay;
    static char vs_menu_containerArmorDetailsItemSource;
    static u_short vs_menu_containerArmorDetailsItemIndex;

    char* sp10[2];
    int sp18;
    int temp_v0_2;
    int temp_v0_3;

    if (arg0 != 0) {
        vs_menu_containerArmorDetailsItemSource = arg0 >> 16;
        vs_menu_containerArmorDetailsItemIndex = (u_short)(arg0 & 0xFFFF) - 1;
        vs_menu_containerBeginDetailsTransition(vs_menu_containerArmorDetailsItemSource);
        vs_menu_containerArmorDetailsDelay = 10;
        vs_menu_containerArmorDetailsStep = 0;
        return 0;
    }

    switch (vs_menu_containerArmorDetailsStep) {
    case 0:
        if (vs_mainmenu_ready() != 0) {
            vs_menu_containerInitializeDetailsLayout(vs_menu_containerArmorDetailsItemSource, 7);
            vs_mainMenu_setStatsFromArmor(
                vs_menuD_containerData->indices.armor[vs_menu_containerArmorDetailsItemIndex]);
            if (vs_main_inventory
                    .armor[vs_menuD_containerData->indices.armor[vs_menu_containerArmorDetailsItemIndex] - 1]
                    .category
                != 7) {
                vs_mainMenu_renderDpPpBars(1);
            }
            vs_menu_containerArmorDetailsStep = 1;
        }
        break;
    case 1:
        if (vs_menu_containerArmorDetailsDelay != 0) {
            vs_menu_containerArmorDetailsDelay = (vs_menu_containerArmorDetailsDelay - 1);
        } else {
            vs_menu_containerArmorDetailsStep = 2;
        }
        break;
    case 2:
        if (vs_main_buttonsPressed.all & (PAD_TRIANGLE | PAD_CROSS)) {
            vs_menu_containerExitDetailsView(1);
            vs_menu_containerArmorDetailsStep = 3;
        } else {
            temp_v0_2 = _pollItemNavigation(4, vs_menu_containerArmorDetailsItemIndex);
            if (temp_v0_2 != vs_menu_containerArmorDetailsItemIndex) {
                vs_menu_containerArmorDetailsItemIndex = temp_v0_2;
                temp_v0_3 = vs_menu_containerSelectDetailsItem(4, temp_v0_2);
                vs_mainMenu_setArmorRowFromInventory(
                    &vs_menuD_containerData->data.armor[temp_v0_3 - 1], sp10, &sp18,
                    vs_battle_stringBuf);
                vs_mainMenu_setStatsFromArmor(temp_v0_3);
                vs_menu_containerShowSelectedItemRow(vs_menu_containerArmorDetailsItemSource, sp10, sp18, temp_v0_2);
            }
        }
        break;
    case 3:
        return vs_mainmenu_ready();
    }
    return 0;
}

int _gemNavigation(int arg0)
{
    static u_char vs_menu_containerGemDetailsStep;
    static u_char vs_menu_containerGemDetailsDelay;
    static u_char vs_menu_containerGemDetailsItemSource;
    static u_short vs_menu_containerGemDetailsItemIndex;

    char* sp10[2];
    int sp18;
    int temp_v0_2;
    int temp_v0_3;

    if (arg0 != 0) {
        vs_menu_containerGemDetailsItemSource = arg0 >> 16;
        vs_menu_containerGemDetailsItemIndex = (u_short)(arg0 & 0xFFFF) - 1;
        vs_menu_containerBeginDetailsTransition(vs_menu_containerGemDetailsItemSource);
        vs_menu_containerGemDetailsDelay = 10;
        vs_menu_containerGemDetailsStep = 0;
        return 0;
    }

    switch (vs_menu_containerGemDetailsStep) {
    case 0:
        if (vs_mainmenu_ready() != 0) {
            vs_menu_containerInitializeDetailsLayout(vs_menu_containerGemDetailsItemSource, 3);
            vs_mainMenu_setStatsFromGem(vs_menuD_containerData->indices.gems[vs_menu_containerGemDetailsItemIndex]);
            vs_menu_containerGemDetailsStep = 1;
        }
        break;
    case 1:
        if (vs_menu_containerGemDetailsDelay != 0) {
            vs_menu_containerGemDetailsDelay -= 1;
        } else {
            vs_menu_containerGemDetailsStep = 2;
        }
        break;
    case 2:
        if (vs_main_buttonsPressed.all & (PAD_TRIANGLE | PAD_CROSS)) {
            vs_menu_containerExitDetailsView(0);
            vs_menu_containerGemDetailsStep = 3;
            vs_menu_containerDetailsClosedWithTriangle = vs_main_buttonsPressed.all & PAD_TRIANGLE;
        } else {
            temp_v0_2 = _pollItemNavigation(5, vs_menu_containerGemDetailsItemIndex);
            if (temp_v0_2 != vs_menu_containerGemDetailsItemIndex) {
                vs_menu_containerGemDetailsItemIndex = temp_v0_2;
                temp_v0_3 = vs_menu_containerSelectDetailsItem(5, temp_v0_2);
                vs_mainMenu_setGemRow(&vs_menuD_containerData->data.gems[temp_v0_3 - 1],
                    sp10, &sp18, vs_battle_stringBuf);
                vs_mainMenu_setStatsFromGem(temp_v0_3);
                vs_menu_containerShowSelectedItemRow(vs_menu_containerGemDetailsItemSource, sp10, sp18, temp_v0_2);
            }
        }
        break;
    case 3:
        return vs_mainmenu_ready();
    }
    return 0;
}

int vs_menu_containerUpdateItemDetails(int arg0)
{
    static int (*vs_menu_containerItemDetailHandlers[])(int) = { _weaponNavigation, _bladeNavigation,
        _gripNavigation, _shieldNavigation, _armorNavigation, _gemNavigation };

    static u_char vs_menu_containerDetailsCategory;

    int temp_v0;
    int var_s0 = 0;

    if (arg0 != 0) {
        var_s0 = arg0 >> 4;
        vs_menu_containerDetailsCategory = arg0 & 0xF;
        vs_menu_containerDetailsViewPhase = 1;
        vs_menu_containerDetailsClosedWithTriangle = 0;
        vs_mainMenu_resetStatusViewCursor();
        vs_battle_getMenuItem(0x1F)->itemPage = var_s0 & 0xFFFF;
        vs_mainMenu_setMenuCommand(menuActionNone);
    }

    temp_v0 = vs_menu_containerItemDetailHandlers[vs_menu_containerDetailsCategory](var_s0);

    if (temp_v0 != 0) {
        if (vs_menu_containerDetailsClosedWithTriangle != 0) {
            return -2;
        }
        vs_menu_containerCategoryIconsVisible = 1;
        vs_menu_containerDetailsViewPhase = 0;
        vs_menu_containerControlsPanelMode = 1;
        vs_mainMenu_setMenuCommand(menuActionMenu);
    } else if (vs_mainmenu_ready() != 0) {
        vs_mainMenu_cursorColor = vs_mainMenu_selectedStatusViewElement != 9;
        vs_mainMenu_renderTabNavigation(1);
        vs_mainMenu_renderStatusView();
    }
    return temp_v0;
}

int _getWeaponStat(int type, vs_battle_uiWeapon* weapon)
{
    switch (type) {
    case 0:
        return -weapon->blade.category;
    case 1:
        return -weapon->blade.material;
    case 2:
        return weapon->range.range;
    case 3:
        return -weapon->damageType;
    case 4:
        return weapon->currentDp;
    case 5:
        return weapon->maxDp;
    case 6:
        return weapon->currentPp;
    case 7:
        return weapon->maxPp;
    case 8:
        return weapon->currentStr;
    case 9:
        return weapon->currentInt;
    case 10:
        return weapon->currentAgility;
    default:
        if (type >= 17) {
            return weapon->classAffinityCurrent.affinity[0][type - 17];
        }
        return weapon->classAffinityCurrent.class[0][type - 11];
    }
}

static int _getShieldStatValue(int arg0, vs_battle_uiShield* shield)
{
    switch (arg0) {
    case 1:
        return -shield->base.material;
    case 4:
        return shield->currentDp;
    case 5:
        return shield->maxDp;
    case 6:
        return shield->currentPp;
    case 7:
        return shield->maxPp;
    case 8:
        return shield->currentStr;
    case 9:
        return shield->currentInt;
    case 10:
        return shield->currentAgility;
    default:
        if (arg0 < 33) {
            return shield->classAffinityCurrent.class[0][arg0 - 27];
        }
        if (arg0 >= 40) {
            return shield->types[arg0 - 39];
        }
        return shield->classAffinityCurrent.affinity[0][arg0 - 33];
    }
}

static int _getItemStat(int arg0, vs_main_inventoryMisc* item)
{
    if (arg0 == 0) {
        return -item->id;
    }
    return item->count;
}

static int _getEquipmentStat(int stat, vs_battle_uiEquipment* item)
{
    switch (stat) {
    case 0:
        return -item->category;
    case 1:
        return -item->material;
    case 2:
        return item->range.range;
    case 3:
        return -item->damageType;
    case 4:
        return item->currentDp;
    case 5:
        return item->maxDp;
    case 6:
        return item->currentPp;
    case 7:
        return item->maxPp;
    case 8:
        return item->strength;
    case 9:
        return item->intelligence;
    case 10:
        return item->agility;
    default:
        if (stat >= 27) {
            stat -= 16;
        }
        if (stat < 17) {
            return item->classes[stat - 11];
        }
        if (stat >= 24) {
            return item->types[stat - 23];
        }
        return item->affinities[stat - 17];
    }
}

static void _sortEquipment(vs_battle_uiEquipment* item, int type, int index)
{
    switch (type) {
    case itemCategoryBlade:
        vs_battle_copyInventoryBladeStats(
            item, &vs_menuD_containerData->data.blades[index]);
        return;
    case itemCategoryGrip:
        vs_battle_copyInventoryGripStats(
            item, &vs_menuD_containerData->data.grips[index]);
        return;
    case itemCategoryArmor:
        vs_battle_copyInventoryArmorStats(
            item, &vs_menuD_containerData->data.armor[index]);
        return;
    case itemCategoryGem:
        vs_battle_copyInventoryGemStats(item, &vs_menuD_containerData->data.gems[index]);
        return;
    }
}

static int _displaySortMenu(int arg0)
{
    static char vs_menu_containerWeaponSortStats[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
        17, 18, 19, 20, 21, 22, 23 };
    static char vs_menu_containerGripSortStats[] = { 0, 8, 9, 10, 24, 25, 26 };
    static char vs_menu_containerShieldSortStats[] = { 1, 4, 5, 6, 7, 8, 9, 10, 40, 41, 42, 27, 28, 29, 30, 31,
        32, 33, 34, 35, 36, 37, 38, 39 };
    static char vs_menu_containerArmorSortStats[] = { 0, 1, 4, 5, 8, 9, 10, 40, 41, 42, 27, 28, 29, 30, 31, 32,
        33, 34, 35, 36, 37, 38, 39 };
    static char vs_menu_containerGemSortStats[] = { 8, 9, 10, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38,
        39 };
    static char vs_menu_containerMiscSortStats[] = { 0, 56 };
    static char vs_menu_containerSortStatCounts[] = { sizeof vs_menu_containerWeaponSortStats, sizeof vs_menu_containerWeaponSortStats, sizeof vs_menu_containerGripSortStats,
        sizeof vs_menu_containerShieldSortStats, sizeof vs_menu_containerArmorSortStats, sizeof vs_menu_containerGemSortStats, sizeof vs_menu_containerMiscSortStats };
    static char* vs_menu_containerSortStatLists[] = { vs_menu_containerWeaponSortStats, vs_menu_containerWeaponSortStats, vs_menu_containerGripSortStats, vs_menu_containerShieldSortStats,
        vs_menu_containerArmorSortStats, vs_menu_containerGemSortStats, vs_menu_containerMiscSortStats };

    static char vs_menu_containerSortMenuStep;
    static u_char vs_menu_containerSortCategory;

    enum state { init, display };

#ifdef ROOD_PC
    /* One row more than the original's lists: By name (name_sort.h), PC-authored. */
    char* sp10[2 * 32];
    int spD0[32];
#else
    char* sp10[48];
    int spD0[24];
#endif
    int i;
    char* new_var;

    if (arg0 != 0) {
        vs_menu_containerSortCategory = arg0 - 1;
        vs_menu_containerSortMenuStep = 0;
        return 0;
    }

    switch (vs_menu_containerSortMenuStep) {
    case init:
        if (vs_mainmenu_ready() != 0) {
            new_var = vs_menu_containerSortStatLists[vs_menu_containerSortCategory];

            for (i = 0; i < vs_menu_containerSortStatCounts[vs_menu_containerSortCategory]; ++i) {
                sp10[i * 2] = pc_item_help_text(new_var[i] * 2 + VS_ITEMHELP_BIN_INDEX_sortMenu);
                sp10[i * 2 + 1] = pc_item_help_text(new_var[i] * 2 + VS_ITEMHELP_BIN_INDEX_sortMenuDesc);
                spD0[i] = 0;
#ifdef ROOD_PC
                pc_sort_stat_text(new_var[i], &sp10[i * 2]);
#endif
            }
#ifdef ROOD_PC
            pc_sort_name_text(&sp10[i * 2], &sp10[i * 2 + 1]);
            spD0[i++] = 0;
#endif
            vs_mainMenu_addMenuActions(i, vs_menu_containerSortCategory + 96, sp10, spD0);
            vs_menu_containerSortMenuStep = display;
        }
        break;
    case display:
        vs_mainMenu_renderItemActionMenu();
        i = vs_mainMenu_actionInputProcessed();
        if ((i + 1) != 0) {
            if (i >= 0) {
                vs_battle_playMenuSelectSfx();
                pc_ctr_classic_sort(vs_menu_containerSortCategory, i); /* the stats, then By name: ui/container_ops.c */
            } else {
                vs_battle_playMenuLeaveSfx();
            }
            return i + 1;
        }
        break;
    }
    return 0;
}

int _discardMenu(int arg0)
{
    enum state {
        init,
        discardOneInit,
        discardMultipleInit,
        discardOne,
        clearTemplate,
        determineDiscardAmount,
        discardMultipleConfirm,
        discardMultiple
    };

#pragma vsstring(start)
    static char countTemplate[] = "|>48|000/000\0";
#pragma vsstring(end)

    static char discardSteps[] = { 1, 10, 100 };
    static char vs_menu_containerDiscardMenuCursorAnimation = 0;

    static char state;
    static char itemCategory;
    static u_short selectedItem;
    static char discardType;
    static u_char discardStep;
    static char discardCount;
    static char maxAmount;
    static char _[3] __attribute__((unused));

    char* discardOneText[4];
    int discardOneRowTypes[2];
    char* discardMultipleText[4];
    int discardMultipleRowTypes[2];
    int i;
    int temp_v0_7;
    int var_v0;
    int a2;
    vs_battle_menuItem_t* menuItem;
    int a0;

    if (arg0 != 0) {
        discardType = arg0 >> 0x10;
        itemCategory = (arg0 >> 0xC) & 0xF;
        selectedItem = (arg0 & 0xFFF) - 1;
        vs_battle_initInformationTextBox(1);
        vs_mainmenu_setInformationMessage(
            pc_item_help_text(discardType + VS_ITEMHELP_BIN_INDEX_discardConfirm));
        state = init;
        return 0;
    }
    switch (state) {
    case init:
        var_v0 = 0;
        if (vs_battle_textBoxes[7].flags.frame.done) {
            if (vs_mainmenu_ready() != 0) {
                state = ((discardType & 1) + 1);
            }
        }
        break;
    case discardOneInit:
        for (i = 0; i < 2; ++i) {
            discardOneText[i * 2] = pc_item_help_text(i + VS_ITEMHELP_BIN_INDEX_confirmYes);
            discardOneText[i * 2 + 1] = pc_item_help_text(discardType + VS_ITEMHELP_BIN_INDEX_discardConfirm);
            discardOneRowTypes[i] = 0;
        }

        vs_mainMenu_addMenuActions(
            2, actionMenuDiscard, discardOneText, discardOneRowTypes);
        state = discardOne;
        break;
    case discardMultipleInit:
        maxAmount = vs_menuD_containerData->data.misc[selectedItem].count;
        i = vs_battle_toBCD(maxAmount);
        countTemplate[8] = i & 0xF;
        i = vs_battle_toBCD(i >> 4);

        countTemplate[7] = i & 0xF;
        countTemplate[6] = i >> 4;

        for (i = 2; i < 5; ++i) {
            countTemplate[i] = 0;
        }

        menuItem = vs_battle_setMenuItem(0x22, -0x7E, 0x82, 0x7E, 0, countTemplate);
        menuItem->state = 5;
        menuItem->targetPosition0 = 0;
        discardStep = 0;
        discardCount = 0;
        state = clearTemplate;
        break;
    case discardOne:
        vs_mainMenu_renderItemActionMenu();
        i = vs_mainMenu_actionInputProcessed() + 1;
        if (i != 0) {
            if (i == 1) {
                vs_main_playSfxDefault(0x7E, 0x1C);
                _initContainerObject(
                    itemCategory, selectedItem, &vs_menuD_containerData->data);
            } else {
                vs_battle_playMenuLeaveSfx();
            }
            return i;
        }
        break;
    case clearTemplate:
        if (vs_mainmenu_ready() == 0) {
            break;
        }

        for (i = 2; i < 5; ++i) {
#pragma vsstring(start)
            countTemplate[i] = ' ';
#pragma vsstring(end)
        }

        vs_battle_setMenuItem(0x22, 0, 0x82, 0x7E, 0, countTemplate);
        state = determineDiscardAmount;
        // Fallthrough
    case determineDiscardAmount:
        if (vs_main_buttonsPressed.all & (PAD_TRIANGLE | PAD_CIRCLE | PAD_CROSS)) {
            i = vs_battle_toBCD(discardCount);
            countTemplate[4] = i & 0xF;
            i = vs_battle_toBCD(i >> 4);
            countTemplate[3] = i & 0xF;
            countTemplate[2] = i >> 4;
            vs_battle_setMenuItem(0x22, 0, 0x82, 0x7E, 0, countTemplate);
            if (vs_main_buttonsPressed.all & (PAD_TRIANGLE | PAD_CROSS)) {
                vs_battle_playMenuLeaveSfx();
                if ((vs_main_buttonsPressed.all & PAD_TRIANGLE)) {
                    return -2;
                }
                return -1;
            }
            if (discardCount == 0) {
                vs_battle_playMenuLeaveSfx();
                return -1;
            }
            vs_battle_playMenuSelectSfx();
            state = discardMultipleConfirm;
            break;
        }

        i = 0;
        a0 = a2 = discardCount;
        if (vs_main_buttonRepeat & PAD_UP) {
            i = 1;
        }
        if (vs_main_buttonRepeat & PAD_DOWN) {
            --i;
        }
        if (i == 1) {
            a0 = discardCount + discardSteps[discardStep];
        } else if (i == -1) {
            a0 = discardCount - discardSteps[discardStep];
        }
        if (a0 >= 0) {
            if (maxAmount >= a0) {
                discardCount = a0;
            }
        }
        i = 0;
        a0 = discardStep;
        if (vs_main_buttonRepeat & PAD_RIGHT) {
            i = -1;
        }
        if (vs_main_buttonRepeat & PAD_LEFT) {
            ++i;
        }
        if (i == 1) {
            if ((a0 & 0xFF) == 2) {
                if (discardCount != maxAmount) {
                    discardCount = maxAmount;
                }
            } else {
                discardStep = a0 + 1;
            }
        } else if (i == -1) {
            if (!(a0 & 0xFF)) {
                if (discardCount != 0) {
                    discardCount = 0;
                }
            } else {
                discardStep = a0 - 1;
            }
        }
        if ((a0 != discardStep) || (a2 != discardCount)) {
            vs_battle_playMenuChangeSfx();
        }
        vs_battle_setFontStyle(5);
#ifdef ROOD_PC
        /* PC_CLASSIC (classic_hook.h): the amount's digits (items1.h's, copied here),
         * from the count. */
        {
            pc_classic_discard_count pcDiscard = { discardCount, 0x42, 0x82 };
            PC_CLASSIC(PC_CLASSIC_SITE_DISCARD_COUNT, &pcDiscard, 0, 0, {
#endif
        temp_v0_7 = vs_battle_toBCD(discardCount);
        vs_battle_printVariableWidthFontChar(
            temp_v0_7 & 0xF, 0x42, 0x82, vs_scratch_menu()->overlayOrderingTable - 0xC);
        temp_v0_7 = vs_battle_toBCD(temp_v0_7 >> 4);
        vs_battle_printVariableWidthFontChar(
            temp_v0_7 & 0xF, 0x3C, 0x82, vs_scratch_menu()->overlayOrderingTable - 0xC);
        vs_battle_printVariableWidthFontChar(
            temp_v0_7 >> 4, 0x36, 0x82, vs_scratch_menu()->overlayOrderingTable - 0xC);
#ifdef ROOD_PC
            });
        }
#endif
        vs_menu_containerDiscardMenuCursorAnimation =
            vs_mainMenu_renderCursor(vs_menu_containerDiscardMenuCursorAnimation, (0x36 - (discardStep * 6)) | 0x720000);
        break;
    case discardMultipleConfirm:
        if (vs_mainmenu_ready() != 0) {
            for (i = 0; i < 2; ++i) {
                discardMultipleText[i * 2] = pc_item_help_text(i + VS_ITEMHELP_BIN_INDEX_confirmYes);
                discardMultipleText[i * 2 + 1] =
                    pc_item_help_text(VS_ITEMHELP_BIN_INDEX_discardConfirm);
                discardMultipleRowTypes[i] = 0;
            }

            vs_mainMenu_addMenuActions(
                2, actionMenuDiscard, discardMultipleText, discardMultipleRowTypes);
            state = discardMultiple;
        }
        break;
    case discardMultiple:
        vs_mainMenu_renderItemActionMenu();
        i = vs_mainMenu_actionInputProcessed() + 1;
        if (i != 0) {
            if (i == 1) {
                vs_main_playSfxDefault(0x7E, 0x1C);
                if (vs_menuD_containerData->data.misc[selectedItem].count
                    == discardCount) {
                    _initContainerObject(
                        itemCategory, selectedItem, &vs_menuD_containerData->data);
                } else {
                    vs_menuD_containerData->data.misc[selectedItem].count -= discardCount;
                }
            } else {
                vs_battle_playMenuLeaveSfx();
            }
            return i;
        }
        break;
    }
    return 0;
}

static char const* vs_menu_containerStorageNames[] = { "GADGET BAG", "CONTAINER" };
static char const* vs_menu_containerCategoryLabels[] = { "$WEAPON", "$BLADE", "$GRIP", "$SHIELD", "$ARMOR",
    "$GEM", "$MISC" };

void vs_menu_containerDrawCapacityCount(int arg0, int arg1, int arg2)
{
    int var_s2;
    int temp_s0;

    var_s2 = 0x808080;
    vs_mainMenu_renderIntColor(arg0, arg1, 0x808080, 0);
    temp_s0 = arg1 - 0x20;
    vs_battle_renderTextRawColor("/", temp_s0, 0x808080, NULL);
    if ((arg2 * 2) < arg0) {
        var_s2 = 0x804020;
    }
    vs_mainMenu_renderIntColor(arg2, temp_s0, var_s2, 0);
}

void vs_menu_containerDrawStorageCapacities(void)
{
    vs_menu_InventoryStorageView* storage = vs_menu_inventoryStorageView(vs_menu_inventoryStorage);
    int i;
    int var_s1_2;
#ifdef ROOD_PC
    /* PC_CLASSIC (classic_hook.h): the bag's and the container's counts, from the
     * capacities and the counts (copied as the calls read them). */
    pc_classic_storage_counts pcCounts = { 1 };
    for (i = 0; i < 7; ++i) {
        pcCounts.capacity[0][i] = vs_mainMenu_inventoryItemCapacities[i];
        pcCounts.count[0][i] =
            _countContainerItems(i, &storage->gadgetBag.data);
        pcCounts.capacity[1][i] = pc_ctr_cap(i);
        pcCounts.count[1][i] =
            _countContainerItems(i, &storage->container.data);
    }
    PC_CLASSIC(PC_CLASSIC_SITE_STORAGE_COUNTS, &pcCounts, 0, 0, {
#endif

    for (i = 0; i < 2; ++i) {
        vs_battle_renderTextRaw(vs_menu_containerStorageNames[i], (0x3A + i * 0x80) | 0x580000, NULL);
    }

    for (i = 0; i < 7; ++i, var_s1_2 += 0xC) {
        vs_menu_containerDrawCapacityCount(vs_mainMenu_inventoryItemCapacities[i],
            ((0x64 + 0xC * i) << 16) | 0x70,
            _countContainerItems(i, &storage->gadgetBag.data));
        vs_battle_renderTextRaw(vs_menu_containerCategoryLabels[i], ((0x64 + 0xC * i) << 16) | 0xA0, NULL);
        vs_menu_containerDrawCapacityCount(pc_ctr_cap(i), ((0x64 + 0xC * i) << 16) | 0xF8,
            _countContainerItems(i, &storage->container.data));
    }
#ifdef ROOD_PC
    });
#endif
}

int _getWeaponsubItemCount(int arg0)
{
    pc_ctr c = _pcCtx();

    return pc_ctr_weapon_parts(&c, arg0);
}

int _getShieldsubItemCount(int arg0)
{
    pc_ctr c = _pcCtx();

    return pc_ctr_shield_parts(&c, arg0);
}

int vs_menu_containerWouldExceedCapacity(int arg0, int arg1)
{
    pc_ctr c = _pcCtx();

    return pc_ctr_over(&c, arg0, arg1);
}

int vs_menu_containerTransferCapacityError(int arg0, int arg1)
{
    pc_ctr c = _pcCtx();

    return pc_ctr_fits(&c, arg0, arg1);
}

void vs_menu_containerUndoPendingTransfer(int arg0)
{
    pc_ctr c = _pcCtx();

    pc_ctr_unstage(&c, arg0);
}

void vs_menu_containerStageItemTransfer(int arg0, int arg1)
{
    pc_ctr c = _pcCtx();

    pc_ctr_stage(&c, arg0, arg1);
}

static int vs_menu_containerFindPendingTransfer(int arg0, int arg1)
{
    pc_ctr c = _pcCtx();

    return pc_ctr_transfer_find(&c, arg0, arg1);
}

static void vs_menu_containerAppendPendingTransfer(int arg0, int arg1)
{
    pc_ctr c = _pcCtx();

    pc_ctr_transfer_add(&c, arg0, arg1);
}

void vs_menu_containerRebuildPendingTransfers(void)
{
    pc_ctr c = _pcCtx();

    pc_ctr_transfer_clean(&c);
}

int vs_menu_containerBuildItemRows(int itemCategory, char** text, int* rowTypes, char* textBuf)
{
    vs_menu_InventoryStorageView* storage = vs_menu_inventoryStorageView(vs_menu_inventoryStorage);
    int itemCount;
    u_short* indices;
    int itemIndex;
    int parentIndex;
    int i;
    int rowType;
    vs_menu_containerData* container = &storage->stagedTransfer;
    char* c;
    itemCount = 0;
    c = textBuf;

    if (itemCategory == 7) {

        for (i = 0; i < 64; ++i, c += 0x60) {
            itemIndex = storage->itemsToTransfer[i];
            itemCategory = PC_CTR_ENTRY_CATEGORY(itemIndex);

            if ((itemIndex & 0xFFF) == 0) {
                break;
            }

            itemIndex = PC_CTR_ENTRY_SLOT(itemIndex);
            rowType = 0;

            switch (itemCategory) {
            case 0:
                _setWeaponUi(container, &text[i * 2], &rowTypes[i], c, itemIndex);
                break;
            case 1:
                vs_mainMenu_setBladeRow(
                    &container->blades[itemIndex], &text[i * 2], &rowTypes[i], c);
                break;
            case 2:
                vs_mainMenu_setGripRow(
                    &container->grips[itemIndex], &text[i * 2], &rowTypes[i], c);
                break;
            case 3:
                _setShieldUi(container, &text[i * 2], &rowTypes[i], c, itemIndex);
                break;
            case 4:
                vs_mainMenu_setArmorRowFromInventory(
                    &container->armor[itemIndex], &text[i * 2], &rowTypes[i], c);
                break;
            case 5:
                vs_mainMenu_setGemRow(
                    &container->gems[itemIndex], &text[i * 2], &rowTypes[i], c);
                if (_getSetShieldIndex(5, itemIndex, container) != 0) {
                    rowType = 0xCC01;
                }
                break;
            case 6:
                vs_mainMenu_setMiscRow(
                    &container->misc[itemIndex], &text[i * 2], &rowTypes[i], c);
                break;
            }
            if (_getParentItemIndex(itemCategory, itemIndex, container) != 0) {
                rowType = 0xCC01;
            }
            ++itemCount;
            rowTypes[i] |= rowType;
        }
    } else {
        char** t;
        int* r;
        indices = _getContainerIndicesOffset(itemCategory, vs_menuD_containerData);
        if (itemCategory == 6) {
            int j;
            for (i = 0, j = 0; i < pc_ctr_slots(itemCategoryMisc);) {
                t = &text[j * 2];
                r = &rowTypes[j];
                itemIndex = indices[i];

                if (itemIndex == 0) {
                    break;
                }

                --itemIndex;

                vs_mainMenu_setMiscRow(
                    &vs_menuD_containerData->data.misc[itemIndex], t, r, c);
                ++itemCount;
                ++j;
                ++i;
                c += 0x60;
            }
        } else {

            for (i = 0; i < pc_ctr_slots(itemCategory); ++i, c += 0x60) {
                itemIndex = indices[i];

                if (itemIndex == 0) {
                    break;
                }

                --itemIndex;
                rowType = 0;

                switch (itemCategory) {
                case 0:
                    _setWeaponUi(&vs_menuD_containerData->data, &text[i * 2],
                        &rowTypes[i], c, itemIndex);
                    if (vs_menuD_containerData->data.weapons[itemIndex].isEquipped != 0) {
                        rowType = 0xCA00;
                    }
                    break;
                case 1:
                    vs_mainMenu_setBladeRow(
                        &vs_menuD_containerData->data.blades[itemIndex], &text[i * 2],
                        &rowTypes[i], c);
                    break;
                case 2:
                    vs_mainMenu_setGripRow(&vs_menuD_containerData->data.grips[itemIndex],
                        &text[i * 2], &rowTypes[i], c);
                    break;
                case 3:
                    _setShieldUi(&vs_menuD_containerData->data, &text[i * 2],
                        &rowTypes[i], c, itemIndex);
                    if (vs_menuD_containerData->data.shields[itemIndex].isEquipped != 0) {
                        rowType = 0xCA00;
                    }
                    break;
                case 4:
                    vs_mainMenu_setArmorRowFromInventory(
                        &vs_menuD_containerData->data.armor[itemIndex], &text[i * 2],
                        &rowTypes[i], c);
                    if (vs_menuD_containerData->data.armor[itemIndex].limb != 0) {
                        rowType = 0xCA00;
                    }
                    break;
                case 5:
                    vs_mainMenu_setGemRow(&vs_menuD_containerData->data.gems[itemIndex],
                        &text[i * 2], &rowTypes[i], c);
                    break;
                }
                parentIndex = _getParentItemIndex(
                    itemCategory, itemIndex, &vs_menuD_containerData->data);
                if (parentIndex != 0) {
                    rowType = 0xCA00;
                    if (vs_menuD_containerData->data.weapons[parentIndex - 1].isEquipped
                        == 0) {
                        rowType = 0xCC00;
                    }
                }
                parentIndex = _getSetShieldIndex(
                    itemCategory, itemIndex, &vs_menuD_containerData->data);
                if (parentIndex != 0) {
                    rowType = 0xCA00;
                    if (vs_menuD_containerData->data.shields[parentIndex - 1].isEquipped
                        == 0) {
                        rowType = 0xCC00;
                    }
                }

                ++itemCount;
                rowTypes[i] |= rowType;
            }
        }
    }
    return itemCount;
}

void vs_menu_containerRestoreItemRows(int arg0)
{
    int temp_v0_2;
    int i;

    while (vs_mainMenu_itemsListRow < 16) {
        vs_mainMenu_renderItemsList();
    }

    for (i = 20; i < 40; ++i) {

        vs_battle_menuItem_t* temp_v0 = vs_battle_getMenuItem(i);

        if (temp_v0->state == 2) {
            temp_v0->state = 1;
            temp_v0->x = temp_v0->targetPosition0;
        }

        temp_v0_2 = i ^ (vs_menu_frameworkMenuMemory.cursorMemories[(arg0 + 81) * 2] + 20);
        temp_v0->selected = temp_v0_2 == 0;
    }
}

int vs_menu_containerUpdateTransferConfirmation(int arg0)
{
    static int vs_menu_containerTransferConfirmationSelectedAction;
    static char vs_menu_containerTransferConfirmationStep;
    static char _[3] __attribute__((unused));

    char* sp10[4];
    int sp20[2];
    int i;
    int temp_s0;

    if (arg0 != 0) {
        vs_battle_initInformationTextBox(1);
        vs_menu_containerControlsPanelMode = 5;
        vs_mainMenu_freezeTabArrows = 0;
        vs_menu_containerTransferConfirmationSelectedAction = 0;
        vs_menu_containerTransferConfirmationStep = 0;
        return 0;
    }

    temp_s0 = vs_menu_containerTransferConfirmationStep;

    switch (temp_s0) {
    case 0:
        for (i = 0; i < 2; ++i) {
            sp10[i * 2] = (char*)&_menuText[_menuText[8 + i]];
            sp10[i * 2 + 1] = (char*)&_menuText[_menuText[vs_menu_containerBrowsingGadgetBag + 10]];
            sp20[i] = 0;
        }

        vs_mainMenu_addMenuActions(2, 3, sp10, sp20);
        vs_menu_containerTransferConfirmationStep = 1;
        break;
    case 1:
        vs_mainMenu_renderItemActionMenu();
        vs_menu_containerTransferConfirmationSelectedAction = vs_mainMenu_actionInputProcessed() + 1;

        if (vs_menu_containerTransferConfirmationSelectedAction != 0) {
            vs_mainMenu_menuItemFlyoutLeft(0);
            vs_mainMenu_menuItemFlyoutLeft(1);
            if (vs_menu_containerTransferConfirmationSelectedAction == temp_s0) {
                vs_battle_playMenuSelectSfx();
                vs_mainMenu_clearMenuExcept(0);
                vs_menu_containerSetPanelVisibility(0);
            } else {
                vs_battle_playMenuLeaveSfx();
                if (vs_menu_containerTransferConfirmationSelectedAction == 2) {
                    vs_menu_containerTransferConfirmationSelectedAction = -1;
                }
            }
            vs_menu_containerTransferConfirmationStep = 2;
        }
        break;
    case 2:
        if (vs_mainmenu_ready() != 0) {
            return vs_menu_containerTransferConfirmationSelectedAction;
        }
    }
    return 0;
}

int vs_menu_containerUpdateItemList(int arg0)
{
    vs_menu_InventoryStorageView* storage = vs_menu_inventoryStorageView(vs_menu_inventoryStorage);
    static char vs_menu_containerItemActionIds[8];
    static char vs_menu_containerItemListStep;
    static char vs_menu_containerCategoryEmpty;
    static char vs_menu_containerItemListFirstEntry;
    static char _ __attribute__((unused));
    static int vs_menu_containerItemListSelectedRow;

    u_short* sp10[8];
    int temp_a0;
    int temp_s0;
    int temp_s2;
    int temp_s3;
    int temp_v0_17;
    int temp_v0_18;
    int temp_v0_8;
    int var_a1;
    int var_a2;
    int var_s4;
    int var_v0_3;
    int* temp_s1_3;
    int* temp_s1_4;
    int* temp_s6;
    char** temp_s0_2;
    char** temp_s3_7;
    char** temp_s5;
    u_short* temp_s1;
    void* temp_v0_19;
    void* temp_v0_7;
    vs_battle_menuItem_t* temp_v0_11;

loop_1:
    if (arg0 != 0) {
        vs_menu_containerItemListFirstEntry = 1;
        vs_menu_containerSetPanelVisibility(1);
        vs_menu_containerCategoryTitleSlideStep = 0;
        if (vs_main_settings.cursorMemory == 0) {
            memset(vs_menu_frameworkMenuMemory.containerCursors, 0, sizeof vs_menu_frameworkMenuMemory.containerCursors);
        }
        vs_battle_rMemzero(
            &storage->stagedTransfer, sizeof storage->stagedTransfer);
        vs_battle_rMemzero(storage->itemsToTransfer,
            sizeof storage->itemsToTransfer);
        vs_menu_containerBrowsingGadgetBag = arg0 - 1;
        if (vs_menu_containerBrowsingGadgetBag) {
            vs_menuD_containerData = &storage->gadgetBag;
            vs_menu_containerOtherStorage = &storage->container;
        } else {
            vs_menuD_containerData = &storage->container;
            vs_menu_containerOtherStorage = &storage->gadgetBag;
        }
        vs_menu_containerItemListStep = 1;
        return 0;
    }
    var_s4 = (vs_menu_frameworkMenuMemory.containerCursors[0] - 1) & 7;
    temp_s1 = _getContainerIndicesOffset(var_s4, vs_menuD_containerData);

    switch (vs_menu_containerItemListStep) { /* switch 1 */
    case 0:
        vs_mainMenu_initInformationBox();
        /* fallthrough */
    case 1:
        temp_s1 = (u_short*)_pcListBuffer;
        temp_s6 = (void*)temp_s1 + PC_LIST_TEXT;
        temp_s5 = (void*)temp_s1 + PC_LIST_TEXT + PC_LIST_TYPES;
        vs_mainMenu_freezeTabArrows = 1;

        for (temp_s3 = 0; temp_s3 < 7; ++temp_s3) {
            _defragmentContainerItems(temp_s3, vs_menuD_containerData);
        }

        vs_menu_containerRebuildPendingTransfers();
        temp_s2 = vs_menu_containerBuildItemRows(var_s4, temp_s5, temp_s6, (char*)temp_s1);
        vs_menu_containerCategoryEmpty = temp_s2 == 0;
        if (vs_menu_containerCategoryEmpty != 0) {
            vs_mainmenu_setInformationMessage(
                (char*)&_menuText[_menuText[vs_menu_containerBrowsingGadgetBag + 27 + (var_s4 == 7) * 2]]);
        } else {
            temp_s3 = vs_main_settings.cursorMemory;
            if (vs_menu_containerItemListFirstEntry == 0) {
                vs_main_settings.cursorMemory = 1;
            }
            vs_menu_containerItemListFirstEntry = 0;
#ifdef ROOD_PC
            vs_mainMenu_itemsListShoulders = PC_LIST_SHOULDERS_CATEGORY; /* L1 / R1 (L2 / R2 while paging) change the category (case 3) */
#endif
            vs_mainmenu_setMenuRows(temp_s2, (var_s4 + 0x51) | 0x19200, temp_s5, temp_s6);
            if (vs_menu_containerItemListStep == 0) {
                vs_menu_containerRestoreItemRows(var_s4);
            }
            vs_main_settings.cursorMemory = temp_s3;
        }
        vs_menu_containerItemListStep = 2;
        break;
    case 2:
        vs_menu_containerControlsPanelMode = 1;
        if (vs_menu_containerCategoryEmpty != 0) {
            if (vs_main_buttonsPressed.all & PAD_TRIANGLE) {
                vs_battle_playMenuLeaveSfx();
                return -2;
            }
            if (vs_main_buttonsPressed.all & PAD_CROSS) {
                vs_battle_playMenuLeaveSfx();
                if (storage->itemsToTransfer[0] == 0) {
                    return -1;
                }
                if (var_s4 == 7) {
                    vs_menu_containerUpdateTransferConfirmation(1);
                    vs_menu_containerItemListStep = 0xF;
                } else {
                    vs_menu_frameworkMenuMemory.containerCursors[0] = 0;
                    vs_mainMenu_clearMenuExcept(0);
                    vs_menu_containerItemListStep = 0xD;
                }
                break;
            }
            if (vs_main_buttonsPressed.all & (PAD_CIRCLE | PAD_SQUARE)) {
                vs_battle_playInvalidSfx();
            }
        } else {
            int s6 = 1;
            temp_s0 = var_s4 < 6;
            vs_menu_containerControlsPanelMode = temp_s0 + 1;
            vs_menu_containerItemListSelectedRow = vs_mainmenu_getSelectedRow() + 1;
            if (vs_menu_containerItemListSelectedRow == 0) {
                if (vs_main_buttonsPressed.all & PAD_SQUARE) {
                    if ((temp_s0 != 0) && (vs_mainmenu_ready() != 0)) {
                        vs_battle_playMenuSelectSfx();
                        {
                            int screenRow;
                            /* (the row and the cursor's screen row are 16 bits apart: a list is 999 rows) */
                            temp_s0 = pc_mainMenu_storeCursor(&screenRow);
                            vs_battle_getMenuItem(screenRow)->outsetIcon = 0;
                            vs_menu_containerUpdateItemDetails(var_s4 | (((temp_s0 + s6) | (screenRow << 16)) * 0x10));
                        }
                        vs_menu_containerCategoryTitleVisible = 0;
                        vs_menu_containerItemListStep = 7;
                        break;
                    }
                    vs_battle_playInvalidSfx();
                }
            } else if (vs_menu_containerItemListSelectedRow > 0) {
                if (var_s4 == 7) {
                    vs_menu_containerUndoPendingTransfer(vs_menu_containerItemListSelectedRow - 1);
                    vs_items_refreshMiscTransferCount();
                    vs_mainMenu_clearMenuExcept(0);
                    vs_menu_containerItemListStep = 4;
                } else {
                    temp_v0_7 = _pcListBuffer;
                    temp_s0_2 = (char**)((char*)temp_v0_7 + PC_LIST_TEXT + PC_LIST_TYPES);
                    temp_s1_3 = (int*)((char*)temp_v0_7 + PC_LIST_TEXT);
                    temp_s0 = vs_menu_containerBuildItemRows(var_s4, temp_s0_2, temp_s1_3, temp_v0_7);
                    temp_s1_3[vs_menu_containerItemListSelectedRow - 1] |= 8;
                    temp_s3 = vs_main_settings.cursorMemory;
                    vs_main_settings.cursorMemory = 1;
                    vs_mainmenu_setMenuRows(
                        temp_s0, (var_s4 + 0x51) | 0x19200, temp_s0_2, temp_s1_3);
                    vs_main_settings.cursorMemory = temp_s3;
                    vs_menu_containerRestoreItemRows(var_s4);
                    vs_menu_containerControlsPanelMode = 1;
                    vs_mainMenu_freezeTabArrows = 0;
                    vs_menu_containerItemListStep = 6;
                }
            } else if (vs_menu_containerItemListSelectedRow == -2) {
                return -2;
            } else {
                if (storage->itemsToTransfer[0] == 0) {
                    vs_mainMenu_clearMenuExcept(0);
                    return -1;
                }
                if (var_s4 != 7) {
                    vs_menu_frameworkMenuMemory.containerCursors[0] = 0;
                    vs_mainMenu_clearMenuExcept(0);
                    vs_menu_containerItemListStep = 0xD;
                } else {
                    vs_menu_containerUpdateTransferConfirmation(1);
                    vs_menu_containerItemListStep = 0xF;
                }
                break;
            }
        }
        // fallthrough
    case 3:
#ifdef ROOD_PC
    {
        /* Left / L1 and Right / R1; L2 / R2 for L1 / R1 while list paging is on (list_paging.h): L1 / R1 page the list */
        const int prevButtons = PAD_LEFT | PC_LIST_SWITCH_PREV, nextButtons = PAD_RIGHT | PC_LIST_SWITCH_NEXT;
#else
    {
        const int prevButtons = 0x8004, nextButtons = 0x2008;
#endif
        temp_s3 = vs_main_buttonsState & prevButtons;
        temp_s2 = vs_main_buttonsState & nextButtons;
        temp_v0_8 = (temp_s3 != 0);
        if (temp_s2 != 0) {
            temp_s0 = temp_v0_8 ^ 1;
        } else {
            temp_s0 = temp_v0_8 & 1;
        }
        if (temp_s0 != 0) {
            var_a2 = prevButtons;
            if (temp_s3 == prevButtons) {
                var_a2 = PAD_LEFT;
            }
            if (vs_main_buttonRepeat & var_a2) {
                var_s4 = (var_s4 - 1) & 7;
            }
            var_a2 = nextButtons;
            if (temp_s2 == nextButtons) {
                var_a2 = PAD_RIGHT;
            }
            var_v0_3 = vs_main_buttonRepeat & var_a2;
            if (var_v0_3 != 0) {
                var_s4 = (var_s4 + 1) & 7;
            }
            if (var_s4 != ((vs_menu_frameworkMenuMemory.containerCursors[0] - 1) & 7)) {
                vs_battle_playMenuChangeSfx();
                vs_menu_frameworkMenuMemory.containerCursors[0] = (var_s4 + 1) & 7;
                if (vs_menu_containerItemListStep == 2) {
                    if (vs_menu_containerCategoryEmpty == 0) {
                        vs_mainMenu_storeCursor();
                        vs_mainMenu_clearMenuExcept(0);
                    }
                    vs_menu_containerItemListStep = 3;
                }
            }
        }
        if (vs_menu_containerItemListStep == 3) {
            if (vs_mainmenu_ready() != 0) {
                if (vs_main_buttonsState & (prevButtons | nextButtons)) {
                    if (temp_s0 != 0) {
                        break;
                    }
                }
                vs_menu_containerItemListStep = 1;
                arg0 = 0;
                goto loop_1;
            }
        }
        break;
    }
    case 4:
        if (vs_mainmenu_ready() != 0) {
            vs_menu_containerItemListStep = 1;
        }
        break;
    case 5:
        if (vs_mainmenu_ready() != 0) {
            vs_menu_containerItemListStep = 0;
        }
        break;
    case 6:
        if (vs_main_buttonsPressed.all & PAD_SQUARE) {
            vs_battle_playInvalidSfx();
        }
        temp_s3 = vs_mainmenu_getSelectedRow() + 1;
        if (temp_s3 != 0) {
            temp_s2 = vs_menu_containerItemListSelectedRow;
            if (temp_s2 == temp_s3) {
                vs_menu_containerItemListStep = 8;
                break;
            }
            if (temp_s3 > 0) {
                temp_s0 = temp_s1[temp_s3 - 1];
                var_a2 = temp_s1[temp_s2 - 1];
                if ((var_s4 == 6)
                    && (vs_menuD_containerData->data.misc[temp_s0 - 1].id
                        == vs_menuD_containerData->data.misc[var_a2 - 1].id)) {
                    vs_menuD_containerData->data.misc[var_a2 - 1].count +=
                        vs_menuD_containerData->data.misc[temp_s0 - 1].count;
                    if (vs_menuD_containerData->data.misc[var_a2 - 1].count > 0x64) {
                        vs_menuD_containerData->data.misc[temp_s0 - 1].count =
                            vs_menuD_containerData->data.misc[var_a2 - 1].count - 0x64;
                        vs_menuD_containerData->data.misc[var_a2 - 1].count = 0x64;
                    } else {
                        _initContainerObject(
                            6, temp_s0 - 1, &vs_menuD_containerData->data);
                    }
                } else {
                    temp_s1[temp_s3 - 1] = var_a2;
                    temp_s1[temp_s2 - 1] = temp_s0;
                }
                vs_mainMenu_clearMenuExcept(0);
                vs_menu_containerItemListStep = 4;
                break;
            }
            if (temp_s3 != -1) {
                return -2;
            }
            vs_menu_containerItemListStep = 0;
        }
        break;
    case 7:
        temp_s3 = vs_menu_containerUpdateItemDetails(0);
        if (temp_s3 != 0) {
            if (temp_s3 == -2) {
                return -2;
            }
            vs_menu_containerCategoryTitleVisible = 1;
            temp_v0_11 = vs_battle_getMenuItem(0);
            if (temp_v0_11->x >= 0xB5) {
                if (temp_v0_11->x >= 0xCD) {
                    temp_v0_11->x = (u_short)temp_v0_11->x - 0x18;
                }
                temp_v0_11->state = 2;
                temp_v0_11->targetPosition0 = 0xB4;
            }
            vs_menu_containerItemListStep = 1;
        }
        break;
    case 8:
        vs_menu_containerControlsPanelMode = 0;
        temp_s3 = temp_s1[vs_menu_containerItemListSelectedRow - 1] - 1;
        vs_battle_rMemzero(vs_battle_rowTypeBuf, 0x10);
        temp_s0 = 0;
        temp_s2 = 0x33;
        switch (var_s4) {
        case 0:
            temp_s0 = vs_menuD_containerData->data.weapons[temp_s3].isEquipped;
            temp_s2 = 0x4A;
            break;
        case 3:
            temp_s0 = vs_menuD_containerData->data.shields[temp_s3].isEquipped;
            temp_s2 = 0x4A;
            break;
        case 4:
            temp_s0 = vs_menuD_containerData->data.armor[temp_s3].limb;
            temp_s2 = 0x4A;
            break;
        case 6:
            temp_s0 = (vs_menuD_containerData->data.misc[temp_s3].id < 0x1CA) ^ 1;
            break;
        }

        var_a2 = _getParentItemIndex(var_s4, temp_s3, &vs_menuD_containerData->data);
        var_a1 = 8;

        if (var_a2 != 0) {
            temp_s0 = 1;
            temp_s2 =
                _menuText[vs_menuD_containerData->data.weapons[var_a2 - 1].isEquipped == 0
                              ? 5
                              : 4];
        }

        var_a2 = _getSetShieldIndex(var_s4, temp_s3, &vs_menuD_containerData->data);
        var_a1 = 8;

        if (var_a2 != 0) {
            temp_s0 = 1;
            temp_s2 =
                _menuText[vs_menuD_containerData->data.shields[var_a2 - 1].isEquipped == 0
                              ? 5
                              : 4];
        }

        var_a2 = temp_s0;

        if (temp_s0 != 0) {
            sp10[1] = &_menuText[temp_s2];
        } else if (var_s4 == 6) {
            int temp_s0 = 0;

            for (temp_s2 = 0; temp_s2 < 7; ++temp_s2) {
                temp_s0 +=
                    _countContainerItems(temp_s2, &storage->stagedTransfer);
            }

            vs_items_previewTransferredMisc();
            var_a2 = _copyContainerItem(6, &storage->transferPreview, temp_s3,
                &vs_menuD_containerData->data);
            if ((vs_menu_containerBrowsingGadgetBag == 0) && (var_a2 > 0x40)) {
                var_a2 = 0;
            }
            temp_s2 = 0xAB;
            if (var_a2 != 0) {
                if (temp_s0 == 0x40) {
                    int i;
                    int temp_a0 = vs_menuD_containerData->data.misc[temp_s3].count;
                    for (i = 0; i < pc_ctr_slots(itemCategoryMisc); ++i) {
                        if (storage->stagedTransfer.misc[i].id
                            == vs_menuD_containerData->data.misc[temp_s3].id) {
                            temp_a0 +=
                                storage->stagedTransfer.misc[i].count - 0x64;
                        }
                    }
                    var_a2 = temp_a0 < 1;
                    temp_s2 = 0x82;
                }
            }
            var_a2 = var_a2 == 0;
            sp10[1] = &_menuText[temp_s2];
        } else {
            var_a2 = vs_menu_containerTransferCapacityError(var_s4, temp_s3);
            sp10[1] = &_menuText[_menuText[var_a2 + 5]];
        }

        sp10[0] = &_menuText[_menuText[vs_menu_containerBrowsingGadgetBag * 2 + 0x1F]];

        if (var_a2 != 0) {
            vs_battle_rowTypeBuf[0] = 1;
        } else {
            sp10[1] = &_menuText[_menuText[vs_menu_containerBrowsingGadgetBag * 2 + 0x20]];
        }
        vs_menu_containerItemActionIds[1] = 1;
        temp_s2 = 1;
        if (((u_int)(var_s4 - 1) < 2) || ((var_s4 == 5))) {
            sp10[2] = (u_short*)pc_item_help_text(VS_ITEMHELP_BIN_INDEX_searchItem);
            sp10[3] = (u_short*)pc_item_help_text(VS_ITEMHELP_BIN_INDEX_searchItemDesc);
            if ((_getParentItemIndex(var_s4, temp_s3, &vs_menuD_containerData->data) == 0)
                && (_getSetShieldIndex(var_s4, temp_s3, &vs_menuD_containerData->data)
                    == 0)) {
                sp10[3] = (u_short*)pc_item_help_text(VS_ITEMHELP_BIN_INDEX_invalidSearch);
                vs_battle_rowTypeBuf[1] = 1;
            }
            ++temp_s2;
            vs_menu_containerItemActionIds[temp_s2] = 2;
        }
        temp_s0 = 0;
        sp10[temp_s2 * 2] = (u_short*)pc_item_help_text(VS_ITEMHELP_BIN_INDEX_discardItem);
        sp10[temp_s2 * 2 + 1] = (u_short*)pc_item_help_text(VS_ITEMHELP_BIN_INDEX_discardItemDesc);
        switch (var_s4) {
        case 0:
            temp_s0 = vs_menuD_containerData->data.weapons[temp_s3].isEquipped != 0;
            break;
        case 3:
            temp_s0 = vs_menuD_containerData->data.shields[temp_s3].isEquipped != 0;
            break;
        case 4:
            temp_s0 = vs_menuD_containerData->data.armor[temp_s3].limb != 0;
            break;
        case 6:
            if (vs_menuD_containerData->data.misc[temp_s3].id >= 0x1CA) {
                temp_s0 = 3;
            }
            break;
        }
        var_a2 = _getParentItemIndex(var_s4, temp_s3, &vs_menuD_containerData->data);
        if (var_a2 != 0) {
            temp_s0 = 1;
            if (vs_menuD_containerData->data.weapons[var_a2 - 1].isEquipped == 0) {
                temp_s0 = 2;
            }
        }
        var_a2 = _getSetShieldIndex(var_s4, temp_s3, &vs_menuD_containerData->data);
        if (var_a2 != 0) {
            temp_s0 = 1;
            if (vs_menuD_containerData->data.shields[var_a2 - 1].isEquipped == 0) {
                temp_s0 = 2;
            }
        }
        if (temp_s0 != 0) {
            sp10[temp_s2 * 2 + 1] =
                (u_short*)pc_item_help_text(temp_s0 + VS_ITEMHELP_BIN_INDEX_cannotDiscardEquipped - 1);
            temp_s0 = 1;
        }
        vs_battle_rowTypeBuf[temp_s2++] = temp_s0;
        vs_menu_containerItemActionIds[temp_s2] = 3;
        if (var_s4 == 6) {
            sp10[temp_s2 * 2] = (u_short*)pc_item_help_text(VS_ITEMHELP_BIN_INDEX_discardAll);
            sp10[temp_s2 * 2 + 1] = (u_short*)pc_item_help_text(VS_ITEMHELP_BIN_INDEX_discardAllDesc);
            if (vs_menuD_containerData->data.misc[temp_s3].id >= 0x1CA) {
                sp10[temp_s2 * 2 + 1] = (u_short*)pc_item_help_text(VS_ITEMHELP_BIN_INDEX_cannotDiscard);
                vs_battle_rowTypeBuf[temp_s2] = 1;
            }
            ++temp_s2;
            vs_menu_containerItemActionIds[temp_s2] = 4;
        }

        sp10[temp_s2 * 2] = (u_short*)pc_item_help_text(VS_ITEMHELP_BIN_INDEX_sortItem);
        sp10[temp_s2 * 2 + 1] = (u_short*)pc_item_help_text(VS_ITEMHELP_BIN_INDEX_sortItemDesc);
        ++temp_s2;
        vs_menu_containerItemActionIds[temp_s2] = 5;
        vs_mainMenu_addMenuActions(
            temp_s2, var_s4 + 0x59, (char**)&sp10, (int*)vs_battle_rowTypeBuf);
        vs_menu_containerItemListStep = 9;
        break;
    case 9:
        vs_mainMenu_printInformation(
            vs_mainMenu_getSelectedAction(), vs_mainMenu_actionMenuState);
        vs_mainMenu_renderItemActionMenu();
        temp_s3 = vs_mainMenu_actionInputProcessed() + 1;
        if (temp_s3 != 0) {
            vs_mainMenu_flyoutLeftExcept(0x28);
            if (temp_s3 > 0) {
                vs_battle_playMenuSelectSfx();
                switch (vs_menu_containerItemActionIds[temp_s3]) {
                case 1:
                    vs_mainMenu_initInformationBox();
                    vs_menu_containerStageItemTransfer(var_s4, _getContainerIndicesOffset(var_s4,
                                              vs_menuD_containerData)[vs_menu_containerItemListSelectedRow - 1]
                                              - 1);
                    vs_mainMenu_clearMenuExcept(0);
                    vs_menu_containerItemListStep = 4;
                    break;
                case 2:
                    vs_mainMenu_initInformationBox();
                    vs_mainMenu_clearMenuExcept(0);
                    vs_menu_containerItemListStep = 10;
                    break;
                case 3:
                    temp_s2 = temp_s1[vs_menu_containerItemListSelectedRow - 1] | (var_s4 << 0xC);
                    if ((var_s4 == 6)
                        && (vs_menuD_containerData->data.misc[temp_s1[vs_menu_containerItemListSelectedRow - 1] - 1]
                                .count
                            >= 2)) {
                        temp_s2 |= 0x10000;
                    }
                    _discardMenu(temp_s2);
                    vs_menu_containerItemListStep = 0xB;
                    break;
                case 4:
                    _discardMenu(temp_s1[vs_menu_containerItemListSelectedRow - 1] | (var_s4 << 0xC) | 0x20000);
                    vs_menu_containerItemListStep = 0xB;
                    break;
                case 5:
                    vs_mainMenu_initInformationBox();
                    _displaySortMenu(var_s4 + 1);
                    vs_menu_containerItemListStep = 0xC;
                    break;
                }
                break;
            }
            vs_battle_playMenuLeaveSfx();
            if (temp_s3 == -2) {
                vs_mainMenu_dismissInformationBox();
                return -2;
            }
            vs_menu_containerItemListStep = 0;
        }
        break;
    case 10:
        if (vs_mainmenu_ready() != 0) {
            temp_s3 = _getParentItemIndex(
                var_s4, temp_s1[vs_menu_containerItemListSelectedRow - 1] - 1, &vs_menuD_containerData->data);
            if (temp_s3 != 0) {
                var_s4 = 0;
            } else {
                temp_s3 = _getSetShieldIndex(
                    var_s4, temp_s1[vs_menu_containerItemListSelectedRow - 1] - 1, &vs_menuD_containerData->data);
                var_s4 = 3;
            }
            temp_s2 = _countContainerItems(var_s4, &vs_menuD_containerData->data);
            temp_v0_17 = _getContainerItemIndex(var_s4, temp_s3 - 1,
                _getContainerIndicesOffset(var_s4, vs_menuD_containerData));
            temp_s3 = temp_v0_17 - 1;
            if ((temp_s2 < 9) || (temp_s3 < 8)) {
                temp_s2 = 0;
            } else {
                temp_a0 = (temp_s2 - 8);
                if (temp_a0 < temp_s3) {
                    temp_s2 = temp_a0;
                    temp_s3 -= temp_s2;
                } else {
                    temp_s2 = temp_v0_17 - 2;
                    temp_s3 = 1;
                }
            }
            vs_menu_frameworkMenuMemory.containerCursors[0] = (var_s4 + 1) & 7;
            pc_mainMenu_setCursorMemory(var_s4 + 0x51, temp_s3, temp_s2);
            vs_menu_containerItemListStep = 1;
        }
        break;
    case 11:
        temp_s3 = _discardMenu(0);
        if (temp_s3 != 0) {
            vs_mainMenu_initInformationBox();
            vs_mainMenu_flyoutLeftExcept(0x28);
            vs_mainMenu_clearMenuExcept(0);
            if (temp_s3 == -2) {
                return -2;
            }
            vs_menu_containerItemListStep = 4;
        }
        break;
    case 12:
        temp_s3 = _displaySortMenu(0);
        if (temp_s3 != 0) {
            vs_mainMenu_flyoutLeftExcept(0x28);
            vs_mainMenu_clearMenuExcept(0);
            if (temp_s3 == -2) {
                return -2;
            }
            vs_menu_containerItemListStep = 4;
        }
        break;
    case 13:
        if (vs_mainmenu_ready() != 0) {
            temp_v0_19 = _pcListBuffer;
            temp_s3_7 = (char**)((char*)temp_v0_19 + PC_LIST_TEXT + PC_LIST_TYPES);
            temp_s1_4 = (int*)((char*)temp_v0_19 + PC_LIST_TEXT);
            temp_s2 = vs_menu_containerBuildItemRows(7, temp_s3_7, temp_s1_4, temp_v0_19);
            vs_menu_containerCategoryEmpty = temp_s2 == 0;
            if (vs_menu_containerCategoryEmpty != 0) {
                vs_mainmenu_setInformationMessage(
                    (char*)&_menuText[_menuText[vs_menu_containerBrowsingGadgetBag + 0x1D]]);
            } else {
                vs_mainmenu_setMenuRows(
                    temp_s2, (var_s4 + 0x51) | 0x19200, temp_s3_7, temp_s1_4);
            }
            vs_menu_containerItemListStep = 0xE;
        }
        break;
    case 14:
        if (vs_mainmenu_ready() != 0) {
            vs_mainMenu_storeCursor();
            vs_menu_containerUpdateTransferConfirmation(1);
            vs_menu_containerItemListStep = 0xF;
        }
        break;
    case 15:
        temp_s3 = vs_menu_containerUpdateTransferConfirmation(0);
        if (temp_s3 != 0) {
            vs_mainMenu_initInformationBox();
            if (temp_s3 < 0) {
                if (temp_s3 == -2) {
                    return -2;
                } else {
                    vs_menu_containerItemListStep = 5;
                    break;
                }
            } else {
                // Pointless check and duplicated loops
                if (vs_menu_containerBrowsingGadgetBag != 0) {
                    while ((temp_s2 = storage->itemsToTransfer[0])) {
                        _copyContainerItem(PC_CTR_ENTRY_CATEGORY(temp_s2) | 0x10, &vs_menu_containerOtherStorage->data,
                            PC_CTR_ENTRY_SLOT(temp_s2), &storage->stagedTransfer);
                        _initContainerObject(PC_CTR_ENTRY_CATEGORY(temp_s2), PC_CTR_ENTRY_SLOT(temp_s2),
                            &storage->stagedTransfer);
                        vs_menu_containerRebuildPendingTransfers();
                    }
                } else {
                    while ((temp_s2 = storage->itemsToTransfer[0])) {
                        _copyContainerItem(PC_CTR_ENTRY_CATEGORY(temp_s2) | 0x10, &vs_menu_containerOtherStorage->data,
                            PC_CTR_ENTRY_SLOT(temp_s2), &storage->stagedTransfer);
                        _initContainerObject(PC_CTR_ENTRY_CATEGORY(temp_s2), PC_CTR_ENTRY_SLOT(temp_s2),
                            &storage->stagedTransfer);
                        vs_menu_containerRebuildPendingTransfers();
                    }
                }
                for (temp_s3 = 0; temp_s3 < 7; ++temp_s3) {
                    _defragmentContainerItems(temp_s3, vs_menu_containerOtherStorage);
                }
                vs_mainMenu_clearMenuExcept(0);
                vs_menu_containerItemListStep = 17;
            }
        }
        break;
    case 17:
        return vs_mainmenu_ready();
    }
    return 0;
}

int vs_menu_containerUpdateTransferDirection(int arg0)
{
    static char vs_menu_containerTransferDirectionOkBlink = 0;
    static char vs_menu_containerTransferDirectionCursorAnimation = 0;
    static char vs_menu_containerDirectionCursorResetPending = 1;
    static char _0 __attribute__((unused)) = 1;

    static char vs_menu_containerTransferDirectionStep;
    static char _1[3] __attribute__((unused));

    int i;
    int var_s1;
    vs_battle_menuItem_t* temp_v0_2;
    int v;
    char* a0;

    if (arg0 != 0) {
        if (vs_menu_containerDirectionCursorResetPending != 0) {
            vs_menu_containerDirectionCursorResetPending = 0;
            if (vs_main_settings.cursorMemory == 0) {
                vs_menu_frameworkMenuMemory.directionSelection = 0;
            }
        }
        vs_menu_containerTransferDirectionOkBlink = 0;
        vs_menu_containerTransferDirectionStep = 0;
        return 0;
    }

    switch (vs_menu_containerTransferDirectionStep) {
    case 0:
    case 1:
        temp_v0_2 =
            vs_battle_setMenuItem(vs_menu_containerTransferDirectionStep + 0xA, 0x140, (vs_menu_containerTransferDirectionStep * 0x10) + 0x22,
                0x7E, 0, (char*)&_menuText[_menuText[vs_menu_containerTransferDirectionStep * 2 + 12]]);
        temp_v0_2->state = 2;
        temp_v0_2->targetPosition0 = 0xC2;
        ++vs_menu_containerTransferDirectionStep;
        break;
    case 2:
        vs_menu_containerTransferDirectionStep += vs_mainmenu_ready();
        break;
    case 3:
        var_s1 = vs_menu_frameworkMenuMemory.directionSelection;

        for (i = 0; i < 2; ++i) {
            vs_battle_getMenuItem(i + 0xA)->selected = i == var_s1;
        }
        if (vs_main_buttonsPressed.all & PAD_TRIANGLE) {
            vs_battle_playMenuLeaveSfx();
            vs_mainMenu_clearMenuExcept(vs_mainMenu_menuItemIds_none);
            return -2;
        }
        if (vs_main_buttonsPressed.all & PAD_CROSS) {
            vs_battle_playMenuLeaveSfx();
            return -1;
        }
        if (vs_main_buttonsPressed.all & PAD_CIRCLE) {
            vs_battle_playMenuSelectSfx();
            return var_s1 + 1;
        }
        vs_menu_containerTransferDirectionOkBlink += 16;
#ifdef ROOD_PC
        /* PC_CLASSIC (classic_hook.h): the OK mark, from its place and level. */
        {
            pc_classic_ok_mark pcOk = { 0xC8, 0x42,
                (vs_core_mathSineQ12((vs_menu_containerTransferDirectionOkBlink) * 8) >> 5) + 0x40 };
            PC_CLASSIC(PC_CLASSIC_SITE_OK_MARK, &pcOk, 0, 0, {
#endif
        PC_MENU_VIEW_LAYER(PC_LAYER_MENU_RIGHT, /* (beside the rows of the right-hand column: it holds their edge) */
        vs_battle_renderTextRawColor("OK", 0x4200C8,
            ((vs_core_mathSineQ12((vs_menu_containerTransferDirectionOkBlink) * 8) >> 5) + 0x40) * 0x10101,
            vs_scratch_menu()->orderingTable - 0xC));
#ifdef ROOD_PC
            });
        }
#endif
        v = 0x1A;
        vs_menu_containerTransferDirectionCursorAnimation = vs_mainMenu_renderCursor(
            vs_menu_containerTransferDirectionCursorAnimation, (((var_s1 * 0x10) - (((var_s1 * 2) & 4) - v)) << 0x10) | 0xB4);
        if (vs_main_buttonRepeat & PAD_UP) {
            var_s1 += 2;
        }
        if (vs_main_buttonRepeat & PAD_DOWN) {
            ++var_s1;
        }
        if (var_s1 >= 3) {
            var_s1 -= 3;
        }
        if (var_s1 != ((u_short*)&vs_menu_frameworkMenuMemory)[0x4F]) {
            vs_battle_playMenuChangeSfx();
            ((u_short*)&vs_menu_frameworkMenuMemory)[0x4F] = var_s1;
        }
        if (var_s1 != 2) {
            a0 = (char*)&_menuText[_menuText[var_s1 * 2 + 13]];
        } else {
            a0 = (char*)&_menuText[VS_menuText_OFFSET_endTransfer];
        }
        vs_mainmenu_setInformationMessage(a0);
        break;
    }
    vs_menu_containerDrawStorageCapacities();
    return 0;
}

#define vs_getXY_4(x, y) (((x)) + ((y) << 16))

int vs_menuD_exec(u_char* arg0)
{
    vs_menu_InventoryStorageView* storage = vs_menu_inventoryStorageView(vs_menu_inventoryStorage);
    static u_int vs_menu_containerScreenResult;
    static char vs_menu_containerDirectionReopenDelay;
    static u_char vs_menu_containerCapacityListSlideStep;

    int temp_a2;
    int temp_s0;
    int temp_s0_2;
    int i;
    int var_s6;
    int var_a0;
    int var_v0;
    vs_battle_menuItem_t* menuItem;

    vs_mainMenu_weapons = vs_menuD_containerData->data.weapons;
    vs_mainMenu_blades = vs_menuD_containerData->data.blades;
    vs_mainMenu_grips = vs_menuD_containerData->data.grips;
    vs_mainMenu_shields = vs_menuD_containerData->data.shields;
    vs_mainMenu_armor = vs_menuD_containerData->data.armor;
    vs_mainMenu_gems = vs_menuD_containerData->data.gems;

    switch (*arg0) {
    case 0:
        vs_mainMenu_loadItemText(1);
        vs_mainMenu_initInformationBox();
        vs_menu_containerSetPanelVisibility(0);
        vs_battle_memcpy(&storage->container.data,
            &storage->storedContainer,
            sizeof storage->container.data);
        _copyInventoryToContainer();
        vs_menu_containerCapacityListSlideStep = 0;
        vs_menu_containerDirectionReopenDelay = 0;
        vs_menu_containerCategoryTitleSlideStep = 0;
        vs_menu_containerCategoryIconsSlideStep = 0;
        vs_menu_containerControlsPanelSlideStep = 0;
        *arg0 = 1;
        return 0;
    case 1:
        *arg0 += vs_mainMenu_loadItemText(0);
        break;
    case 2:
        if (vs_menu_containerDirectionReopenDelay != 0) {
            --vs_menu_containerDirectionReopenDelay;
        } else {
            vs_menu_containerUpdateTransferDirection(1);
            *arg0 = 3;
        }
        break;
    case 3:
        vs_menu_containerScreenResult = vs_menu_containerUpdateTransferDirection(0);
        if (vs_menu_containerScreenResult != 0) {
            if (vs_menu_containerScreenResult < 3) {
                vs_mainMenu_clearMenuExcept(0);
                vs_battle_setMenuItem(0, 0xB4, 0x12, 0x8C, 8,
                    (char*)&_menuText[_menuText[vs_menu_containerScreenResult + 0xF]])
                    ->selected = 1;
                *arg0 = 4;
            } else {
                *arg0 = 6;
            }
        }
        break;
    case 4:
        if (vs_mainmenu_ready() != 0) {
            vs_menu_containerUpdateItemList(vs_menu_containerScreenResult);
            *arg0 = 5;
        }
        break;
    case 5:
        vs_menu_containerScreenResult = vs_menu_containerUpdateItemList(0);
        if (vs_menu_containerScreenResult != 0) {
            vs_menu_containerSetPanelVisibility(0);
            if (vs_menu_containerScreenResult == -2) {
                *arg0 = 6;
            } else {
                vs_battle_setMenuItem(0, 0xB4, 0x12, 0x8C, 8,
                    (char*)&_menuText[VS_menuText_OFFSET_container])
                    ->selected = 1;
                vs_menu_containerDirectionReopenDelay = 5;
                *arg0 = 2;
            }
        }
        break;
    case 6:
        if (vs_mainMenu_ensureItemTextUnloaded() != 0) {
            _copyContainerToInventory();
            for (i = 0; i < 7; ++i) {
                _defragmentContainerItems(i, &storage->container);
            }
            for (i = 0; i < 7; ++i) {
                if (_countContainerItems(i, &storage->container.data)
                    != 0) {
                    break;
                }
            }
            vs_main_settings.containerEmpty = i == 7;
            vs_mainMenu_clearMenuExcept(0);
            vs_battle_menuState.currentMenu = vs_battle_menuState.returnState;
            vs_battle_menuState.returnState = vs_menu_containerScreenResult + 2;
            *arg0 = 0;
            return 0;
        }
        break;
    }

    if (vs_menu_containerCategoryTitleVisible != 0) {
        if (vs_menu_containerCategoryTitleSlideStep < 10) {
            ++vs_menu_containerCategoryTitleSlideStep;
        }
        i = vs_battle_rowAnimationSteps[0xA - vs_menu_containerCategoryTitleSlideStep];
    } else {
        if (vs_menu_containerCategoryTitleSlideStep != 0) {
            --vs_menu_containerCategoryTitleSlideStep;
        }
        i = (10 - vs_menu_containerCategoryTitleSlideStep) << 5;
    }
    if (vs_menu_containerCategoryTitleSlideStep != 0) {
        if (vs_menu_containerDetailsViewPhase == 0) {
            if (*arg0 != 6) {
                int itemCategory = ((vs_menu_frameworkMenuMemory.containerCursors[0] - 1) & 7);
                menuItem = vs_battle_setMenuItem(0x1F, i + 0xB4, 0x22, 0x8C, 8,
                    (char*)&_menuText[_menuText[itemCategory + 0x12
                                                + (itemCategory == 7
                                                    && vs_menu_containerBrowsingGadgetBag != 0)]]);
                menuItem->selected = 1;
                if (itemCategory == 7) {
                    for (i = 0; i < 64; ++i) {
                        if (storage->itemsToTransfer[i] == 0) {
                            break;
                        }
                    }
                    menuItem->max = 64;
                    menuItem->count = i;
                } else {
                    menuItem->max = vs_menu_containerBrowsingGadgetBag != 0
                                      ? vs_mainMenu_inventoryItemCapacities[itemCategory]
                                      : pc_ctr_cap(itemCategory);
                    menuItem->count =
                        _countContainerItems(itemCategory, &vs_menuD_containerData->data);
                }
            }
        }
    }

    if (vs_menu_containerCategoryIconsVisible != 0) {
        if (vs_menu_containerCategoryIconsSlideStep < 4) {
            ++vs_menu_containerCategoryIconsSlideStep;
        }
    } else if (vs_menu_containerCategoryIconsSlideStep != 0) {
        --vs_menu_containerCategoryIconsSlideStep;
    }

    vs_menu_containerDrawCategoryIcons(vs_menu_containerCategoryIconsSlideStep, vs_menu_containerDetailsViewPhase);

    if (vs_menu_containerControlsPanelMode != 0) {
        if (vs_menu_containerControlsPanelSlideStep == 0) {
            vs_items_refreshMiscTransferCount();
        }
        if (vs_menu_containerControlsPanelSlideStep < 0xAU) {
            ++vs_menu_containerControlsPanelSlideStep;
        }
        i = vs_battle_rowAnimationSteps[0xA - vs_menu_containerControlsPanelSlideStep];
    } else {
        if (vs_menu_containerControlsPanelSlideStep != 0) {
            --vs_menu_containerControlsPanelSlideStep;
        }
        i = (10 - vs_menu_containerControlsPanelSlideStep) << 5;
    }
    if (vs_menu_containerControlsPanelSlideStep != 0) {
        int s3;
#ifdef ROOD_PC
        int pcSlideFirst = pc_frame_count(); /* the button strip and the counts slide unless the panel is at rest (step 10) */
        int pcSlideMoving = vs_menu_containerControlsPanelSlideStep != 10;
#endif
        i = 0x10 - i;
#ifdef ROOD_PC
        /* PC_CLASSIC (classic_hook.h): the button strip, from its slide and state. */
        {
            pc_classic_storage_buttons pcButtons = { i, vs_menu_containerControlsPanelMode };
            PC_CLASSIC_LAYER(PC_CLASSIC_SITE_STORAGE_BUTTONS, &pcButtons, 0, 0, PC_LAYER_MENU_LEFT, {
#endif
        vs_mainmenu_renderButtonBackground(i, 0x26, 0x90, 0xA);
        vs_mainmenu_renderButtonBackground(i, 0x36, 0x48, 0xA);
        temp_s0 = i - 8;
        vs_mainmenu_renderButton(buttonIdSquare, temp_s0, 0x24, NULL);
        vs_mainmenu_renderButton(buttonIdTriangle, i + 0x40, 0x24, NULL);
        vs_mainmenu_renderButton(buttonIdCross, temp_s0, 0x34, NULL);
        s3 = (i + 0xC) & 0xFFFF;
        vs_battle_renderTextRawColor(
            "STATUS", s3 | 0x260000, 0x202020 << (vs_menu_containerControlsPanelMode & 3), NULL);
        vs_battle_renderTextRaw("CANCEL", (s3 + 0x48) | 0x260000, NULL);
        vs_battle_renderTextRawColor(
            "END", s3 | 0x360000, 0x808080 >> (vs_menu_containerControlsPanelMode >> 2), NULL);
#ifdef ROOD_PC
            });
        }
#endif

        if ((vs_menu_containerControlsPanelMode >> 2) != 0) {
            if (vs_menu_containerCapacityListSlideStep < 0xAU) {
                ++vs_menu_containerCapacityListSlideStep;
            }
            var_v0 = vs_menu_containerCapacityListSlideStep << 5;
        } else {
            if (vs_menu_containerCapacityListSlideStep != 0) {
                --vs_menu_containerCapacityListSlideStep;
            }
            var_v0 = vs_battle_rowAnimationSteps[vs_menu_containerCapacityListSlideStep];
        }

        i -= var_v0;
#ifdef ROOD_PC
        /* PC_CLASSIC (classic_hook.h): the bag's or the container's counts, from the
         * slide, which, the capacities and the counts (copied as the calls read them). */
        {
            pc_classic_storage_counts pcCounts = { 0, i, vs_menu_containerBrowsingGadgetBag };
            for (s3 = 0; s3 < 6; ++s3) {
                pcCounts.capacity[0][s3] = vs_menu_containerBrowsingGadgetBag != 0
                                             ? pc_ctr_cap(s3)
                                             : vs_mainMenu_inventoryItemCapacities[s3];
                pcCounts.count[0][s3] =
                    _countContainerItems(s3, &vs_menu_containerOtherStorage->data)
                    + _countContainerItems(s3, &storage->stagedTransfer);
            }
            pcCounts.capacity[0][6] = vs_menu_containerBrowsingGadgetBag != 0 ? 0x100 : 0x40;
            pcCounts.count[0][6] = vs_menu_containerTransferredMiscCount;
            PC_CLASSIC_LAYER(PC_CLASSIC_SITE_STORAGE_COUNTS, &pcCounts, 0, 0, PC_LAYER_MENU_LEFT, {
#endif
        vs_battle_renderTextRaw(vs_menu_containerStorageNames[vs_menu_containerBrowsingGadgetBag], vs_getXY_4(i, 0x4C), NULL);
        s3 = 0;
        var_s6 = vs_getXY_4(0x70, 0x58);

        for (;; ++s3) {
            vs_battle_renderTextRaw(
                vs_menu_containerCategoryLabels[s3] + 1, vs_getXY_4(8 + i, 0x58 + s3 * 12), NULL);
            if (s3 == 6) {
                break;
            }
            temp_s0_2 = _countContainerItems(s3, &vs_menu_containerOtherStorage->data);
            temp_a2 =
                temp_s0_2 + _countContainerItems(s3, &storage->stagedTransfer);
            if (vs_menu_containerBrowsingGadgetBag != 0) {
                var_a0 = pc_ctr_cap(s3);
            } else {
                var_a0 = vs_mainMenu_inventoryItemCapacities[s3];
            }
            vs_menu_containerDrawCapacityCount(var_a0, i + var_s6, temp_a2);
            var_s6 += vs_getXY_4(0, 12);
        }
        vs_menu_containerDrawCapacityCount(vs_menu_containerBrowsingGadgetBag != 0 ? 0x100 : 0x40, i + 0xA00070, vs_menu_containerTransferredMiscCount);
#ifdef ROOD_PC
            });
        }
        if (vs_menu_containerCapacityListSlideStep != 0 && vs_menu_containerCapacityListSlideStep != 10)
            pcSlideMoving = 1;
        if (pcSlideMoving)
            pc_frame_view_layer(pcSlideFirst, PC_LAYER_SLIDING_MENU);
#endif
    }
    return 0;
}
