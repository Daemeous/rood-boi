#include "58EC.h"
#include "C48.h"
#include "2D10.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/573B8.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "gpu.h"
#include "pc/src/game/interfaceImages.h"
#include "pc/src/game/menuItem.h"
#include "pc/src/game/spriteItem.h"
#include "pc/src/draw_items.h"
#include "pc/src/widescreen.h"
#include "vs_string.h"
#include "pc/src/pad_input.h"
#ifdef ROOD_PC
#include "pc/src/classic/classic_hook.h"
#include "pc/src/menu_edges.h"
#include "pc/src/list_paging.h"
#endif

typedef struct {
    u_short name[14];
    int menuRowFlags;
    u_short description[48];
} _itemsText_t;

typedef struct textHeader_t {
    char text[14];
    char disabled;
    char x;
} textHeader_t;

char vs_mainMenu_actionMenuState = 0;
static u_short* _sortItemsTextBuf = NULL;
static int _selectedItemAction = 0;
static char _actionsSubMenuId = 0;
static char _itemActionCount = 0;
static char _itemActionListOffset = 0;

char _rangeRiskData[8];
short vs_menu_equipmentComparisonValues[4];
char vs_menu_equipmentComparisonBaseline[8];
short vs_menu_frameworkComparisonAccessoryStats[4];

char _menuActionsPageOffset;
char vs_mainMenu_currentStatusViewItem;
char bss_7[2] __attribute__((unused));
u_short* vs_mainMenu_menu12Text;
short vs_mainMenu_strIntAgi[8];
u_char vs_mainMenu_selectedStatusViewElement;
char vs_mainMenu_itemStatPage;
char bss_3[6] __attribute__((unused));
short vs_mainMenu_equipmentStats[64];
char vs_mainMenu_enabledStatPages;
char vs_mainMenu_equipmentSubtype;
char bss_4[18] __attribute__((unused)); // Garbage, patched in MAINMENU_PRG.py
textHeader_t _textHeaders[2];
char vs_mainMenu_containerEmptyBackup;

void vs_mainMenu_addMenuActions(
    int rowCount, int subMenuId, char* menuText[], int rowTypes[])
{
    int scrollableRows;

    int i = 0;
    int scrollOffset = 0;
    _menuActionsPageOffset = rowCount >> 8;
    rowCount &= 0xFF;

    if (!_menuActionsPageOffset) {
        if (rowCount < 7) {
            _menuActionsPageOffset = 10 - rowCount;
        } else {
            _menuActionsPageOffset = 3;
        }
    }

    _actionsSubMenuId = subMenuId;

    if (subMenuId == actionMenuDiscard) {
        i = 1;
    } else if ((vs_main_settings.cursorMemory != 0) && (subMenuId != 3)) {
        i = vs_menu_frameworkMenuMemory.cursorMemories[subMenuId * 2];
        scrollOffset = vs_menu_frameworkMenuMemory.cursorMemories[subMenuId * 2 + 1];
    }

    scrollableRows = rowCount - 7;

    if (scrollableRows < 0) {

        i += scrollOffset;
        scrollOffset = 0;

        if (i >= rowCount) {
            i = 0;
        }

    } else if (scrollableRows < scrollOffset) {

        if ((i + scrollOffset) >= rowCount) {
            i = 0;
            scrollOffset = 0;
        } else {
            i += scrollOffset - scrollableRows;
            scrollOffset = scrollableRows;
        }
    }

    if ((scrollOffset > 0) && (i == 0)) {
        i = 1;
        --scrollOffset;
    }

    if ((scrollOffset < scrollableRows) && (i == 6)) {
        i = 5;
        ++scrollOffset;
    }

    _selectedItemAction = i;
    _itemActionListOffset = scrollOffset;
    _itemActionCount = rowCount;
    vs_mainMenu_actionMenuState = 0;

    _sortItemsTextBuf = VS_HEAP_BYTES_R(text_rows, rowCount * 128);

    for (i = 0; i < rowCount; ++i) {
        char* text;

        ((_itemsText_t*)_sortItemsTextBuf)[i].menuRowFlags = rowTypes[i];

        if (menuText[i * 2] != NULL) {
            vs_battle_copyAligned(&_sortItemsTextBuf[i * 64], menuText[i * 2], 26);

            _sortItemsTextBuf[(i * 64) + 13] =
                vs_char_terminator << 8 | vs_char_terminator;
        } else {
            _sortItemsTextBuf[i * 64] = vs_char_terminator << 8 | vs_char_terminator;
        }

        text = menuText[i * 2 + 1];

        if (text != NULL) {
            ((_itemsText_t*)_sortItemsTextBuf)[i].description[0] = vs_char_chunkSize;

            vs_battle_copyAligned(&_sortItemsTextBuf[(i * 64) + 17], text, 92);

            ((_itemsText_t*)_sortItemsTextBuf)[i].description[47] =
                vs_char_terminator << 8 | vs_char_terminator;
        } else {
            ((_itemsText_t*)_sortItemsTextBuf)[i].description[0] =
                vs_char_terminator << 8 | vs_char_terminator;
        }
    }
}

int vs_mainMenu_getSelectedAction(void)
{
    return _selectedItemAction + _itemActionListOffset;
}

int vs_mainMenu_actionInputProcessed(void)
{
    return _sortItemsTextBuf == NULL ? _selectedItemAction : -1;
}

/**
 * Draws the action menu row at the specified position.
 *
 * @return The selected row.
 */
static vs_battle_menuItem_t* _renderActionRow(int row, int x)
{
    vs_battle_menuItem_t* menuItem = vs_battle_setMenuItem(row + 32, x,
        ((row + _menuActionsPageOffset) * 16) + 18, 126, 0,
        (char*)((_itemsText_t*)_sortItemsTextBuf)[_itemActionListOffset + row].name);

    int flags =
        ((_itemsText_t*)_sortItemsTextBuf)[_itemActionListOffset + row].menuRowFlags;

    menuItem->unselectable = flags & 1;

    if ((row == 0) && (_itemActionListOffset != 0)) {
        menuItem->isScrollable = menuItem_scrollUp;
    }

    return menuItem;
}

void vs_mainMenu_renderItemActionMenu(void)
{
    static char cursorAnimStep = 0;

    int selectedAction;
    int i;
    int previousOffset;
    vs_battle_menuItem_t* menuItem;

    if (vs_mainMenu_actionMenuState < 10) {
        menuItem = _renderActionRow(vs_mainMenu_actionMenuState, -194);
        menuItem->state = 5;
        menuItem->targetPosition0 = 0;

        ++vs_mainMenu_actionMenuState;

        if (vs_mainMenu_actionMenuState == _itemActionCount) {
            vs_mainMenu_actionMenuState = 16;
        }

        if (vs_mainMenu_actionMenuState == 7) {

            if ((vs_mainMenu_actionMenuState + _itemActionListOffset)
                < _itemActionCount) {
                menuItem->isScrollable = 2;
            }

            vs_mainMenu_actionMenuState = 16;
        }

    } else {

        menuItem = vs_battle_getMenuItem(_selectedItemAction + 32);

        vs_mainmenu_setInformationMessage(
            (char*)(_sortItemsTextBuf
                    + (((_selectedItemAction + _itemActionListOffset) * 64) + 16)));

        switch (vs_mainMenu_actionMenuState) {
        case 16:
            if (vs_mainmenu_ready() != 0) {
                vs_mainMenu_actionMenuState = 17;
            }
            break;

        case 17:
            selectedAction = _selectedItemAction + _itemActionListOffset;
            previousOffset = _itemActionListOffset;

            if (vs_main_buttonsPressed.all & PAD_TRIANGLE) {

                vs_main_freeHeapR(_sortItemsTextBuf);

                _sortItemsTextBuf = NULL;
                vs_menu_frameworkMenuMemory.cursorMemories[_actionsSubMenuId * 2] = _selectedItemAction;
                vs_menu_frameworkMenuMemory.cursorMemories[_actionsSubMenuId * 2 + 1] =
                    _itemActionListOffset;
                _selectedItemAction = -3;
                break;
            }

            if (vs_main_buttonsPressed.all & PAD_CIRCLE) {
                if (menuItem->unselectable == 0) {
                    menuItem->selected = 1;
                    vs_main_freeHeapR(_sortItemsTextBuf);
                    _sortItemsTextBuf = NULL;
                    vs_menu_frameworkMenuMemory.cursorMemories[_actionsSubMenuId * 2] =
                        _selectedItemAction;
                    vs_menu_frameworkMenuMemory.cursorMemories[_actionsSubMenuId * 2 + 1] =
                        _itemActionListOffset;
                    _selectedItemAction = selectedAction;
                    break;
                }
                vs_battle_playInvalidSfx();
            }

            menuItem->selected = 0;

            if (vs_main_buttonsPressed.all & PAD_CROSS) {
                vs_main_freeHeapR(_sortItemsTextBuf);
                _sortItemsTextBuf = NULL;
                vs_menu_frameworkMenuMemory.cursorMemories[_actionsSubMenuId * 2] = _selectedItemAction;
                vs_menu_frameworkMenuMemory.cursorMemories[_actionsSubMenuId * 2 + 1] =
                    _itemActionListOffset;
                _selectedItemAction = -2;
                break;
            }

            if (vs_main_buttonRepeat & PAD_UP) {
                if (_itemActionCount < 8) {
                    if (_selectedItemAction == 0) {
                        _selectedItemAction = _itemActionCount - 1;
                    } else {
                        --_selectedItemAction;
                    }
                } else if (_itemActionListOffset == 0) {
                    if (_selectedItemAction == 0) {
                        if (vs_main_buttonsPressed.all & PAD_UP) {
                            _selectedItemAction = 6;
                            _itemActionListOffset = _itemActionCount - 7;
                        }
                    } else {
                        --_selectedItemAction;
                    }
                } else if (_selectedItemAction == 1) {
                    --_itemActionListOffset;
                } else {
                    --_selectedItemAction;
                }
            }

            if (vs_main_buttonRepeat & PAD_DOWN) {
                if (_itemActionCount < 8) {
                    if (_selectedItemAction == (_itemActionCount - 1)) {
                        _selectedItemAction = 0;
                    } else {
                        ++_selectedItemAction;
                    }
                } else if (_itemActionListOffset == (_itemActionCount - 7)) {
                    if (_selectedItemAction == 6) {
                        if (vs_main_buttonsPressed.all & PAD_DOWN) {
                            _selectedItemAction = 0;
                            _itemActionListOffset = 0;
                        }
                    } else {
                        ++_selectedItemAction;
                    }
                } else if (_selectedItemAction == 5) {
                    _itemActionListOffset = _itemActionListOffset + 1;
                } else {
                    _selectedItemAction += 1;
                }
            }

            if (selectedAction != (_selectedItemAction + _itemActionListOffset)) {
                vs_battle_playMenuChangeSfx();

                if (_itemActionListOffset != previousOffset) {
                    int actionCount;

                    char gradientStates[_itemActionCount];

                    for (i = 0; i < _itemActionCount; ++i) {
                        gradientStates[i] = 0;
                    }

                    actionCount = _itemActionCount;

                    if (actionCount > 7u) {
                        actionCount = 7;
                    }

                    for (i = 0; i < actionCount; ++i) {
                        gradientStates[i + previousOffset] =
                            vs_battle_getMenuItem(i + 32)->gradientState;
                    }

                    for (i = 0;;) {
                        menuItem = _renderActionRow(i, 0);
                        menuItem->gradientState =
                            gradientStates[i + _itemActionListOffset];
                        ++i;

                        if (i == _itemActionCount) {
                            break;
                        }

                        if (i == 7) {
                            if ((_itemActionListOffset + 7) < _itemActionCount) {
                                menuItem->isScrollable = 2;
                            }
                            break;
                        }
                    }
                }
            }

            menuItem = vs_battle_getMenuItem(_selectedItemAction + 32);
            menuItem->selected = 1;
            cursorAnimStep =
                vs_mainMenu_renderCursor(cursorAnimStep, vs_getXY(0, menuItem->y - 8));

            break;
        }
    }
}

void vs_mainMenu_printInformation(int sourceRow, int actionMenuState)
{
    if (actionMenuState < 16) {
        return;
    }

    if (vs_battle_rowTypeBuf[sourceRow] & 1) {

        if ((vs_main_settings.information == 0)
            && (vs_main_buttonsState & (PAD_UP | PAD_DOWN))) {
            return;
        }

        vs_battle_initInformationTextBox(informationTextBoxHeaderCaution);

        vs_battle_textBoxes[7].state = 11;

    } else if (vs_main_settings.information != 0) {

        vs_battle_initInformationTextBox(informationTextBoxHeaderInformation);

        vs_battle_textBoxes[7].state = 11;

    } else {
        vs_battle_textBoxes[7].state = 0;
    }
}

char vs_mainMenu_displayActionCost = 0;
char vs_mainMenu_cursorColor = 0;
char vs_mainMenu_hideMenu = 0;
int vs_mainMenu_backgroundFadeStep = 0;
char _backgroundFadeState = 0;
static short _backgroundOtOffset = -4;
static short _backgroundBrightness = 128;
static char _menuActionCurrent = 0;
static char _menuActionNext = 0;
#ifdef ROOD_PC
static int _pcMenuCommandY; /* _renderMenuCommand's actionYPos (pc_mainmenu_still) */
#endif

void vs_mainMenu_setMenuCommand(enum vs_mainMenu_menuCommands action)
{
    _menuActionNext = action;
}

/**
 * Renders the menu command, sliding in and out as necessary.
 */
static void _renderMenuCommand(void)
{
    static int actionYPos = 0;
    static u_short menuActionUvs[] = { vs_getUV(0, 0), vs_getUV(0, 64), vs_getUV(64, 64),
        vs_getUV(100, 64), vs_getUV(132, 64), vs_getUV(188, 64), vs_getUV(0, 74) };
    static int menuActionRenderPostitions[] = { vs_getXY(0, 0), vs_getXY(62, 10),
        vs_getXY(36, 10), vs_getXY(30, 10), vs_getXY(56, 10), vs_getXY(30, 10),
        vs_getXY(32, 10), vs_getXY(0, 0) };

    u_long* prim;
    int action = _menuActionCurrent;
    int y = actionYPos;

    if (action != _menuActionNext) {
        if (y == 0) {
            _menuActionCurrent = _menuActionNext;
            return;
        }
        y -= 2;
    } else if (y < 12) {
        y += 2;
    }

    actionYPos = y;

#ifdef ROOD_PC
    _pcMenuCommandY = y;
    /* PC_CLASSIC (classic_hook.h): the title's sprite, from the action and its slide just
     * stepped. */
    {
        pc_classic_menu_command pcCommand = { action, y };
        PC_CLASSIC(PC_CLASSIC_SITE_MENU_COMMAND, &pcCommand, 0, 0, {
#endif
    if (action != 0) {
        PC_MENU_VIEW_LAYER(PC_LAYER_MENU_RIGHT, /* (the title ends 8 pixels from the screen's right edge) */
            vs_battle_spriteItem(NULL, (1 << 8) | 128,
                (312 - (menuActionRenderPostitions[action] & 0xFF)) | ((actionYPos - 4) << 16),
                menuActionRenderPostitions[action],
                vs_getTpage(768, 0, clut4Bit, semiTransparencyFull, ditheringOff),
                menuActionUvs[action] | vs_getUV0Clut(0, 0, 848, 223)));
    }
#ifdef ROOD_PC
        });
    }
#endif
}

void vs_mainMenu_toggleBackgroundFade(int fadeState)
{
    if (fadeState != 0) {
        _backgroundOtOffset = -4;
        _backgroundBrightness = 128;
    }

    _backgroundFadeState = fadeState;
}

void vs_mainMenu_deactivateMenuItem(int row)
{
    vs_battle_menuItem_t* menuItem = &vs_battle_menuItems[row];
    menuItem->state = menuItemStateInactive;
}

void vs_mainMenu_dismissInformationBox(void) { vs_battle_dismissTextBox(7); }

void vs_mainMenu_initInformationBox(void)
{
    if (vs_main_settings.information != 0) {
        vs_battle_initInformationTextBox(informationTextBoxHeaderInformation);
    } else {
        vs_mainMenu_dismissInformationBox();
    }
}

void vs_mainmenu_setInformationMessage(char* message)
{
#pragma vsstring(start)
    static char infoMessage[] =
        "|!0|000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000\0\0";
#pragma vsstring(end)

    vs_battle_memcpy(&infoMessage[2], message, 96);
    vs_battle_textBoxes[7].flags.frame.speakerTexture = 32;
    vs_battle_setTextBox(7, infoMessage);
}

void vs_mainmenu_renderButton(
    enum vs_mainMenu_buttonIDs buttonId, int x, int y, u_long* before)
{
    if (before == NULL) {
        before = vs_scratch_menu()->overlayOrderingTable;
    }

    vs_battle_spriteItem(before, 128, vs_getXY_2(x, y), vs_getWH(16, 16), VS_SPRITE_PAGE,
        vs_getUV0Clut((buttonId & 3) * 16, ((buttonId & 4) * 4) + 128, 944, 223));
}

int vs_mainMenu_renderCursor(u_int animStep, int xy)
{
    int clut;
    int cursorAnimStep = animStep >> (vs_mainMenu_cursorColor * 8);
#ifdef ROOD_PC
    /* PC_CLASSIC (classic_hook.h): the hand, from its step, place and colour. */
    pc_classic_menu_cursor pcCursor = { cursorAnimStep, xy, vs_mainMenu_cursorColor };
    void* pcCursorFirst = vs_scratch_menu()->primitiveCursor;
    int pcCursorItems = pc_frame_count();
#endif

    if (vs_mainMenu_cursorColor == 0) {
        clut = vs_getUV0Clut(32, 48, 896, 223);
    } else {
        clut = vs_getUV0Clut(32, 48, 928, 223);
    }

    PC_MENU_VIEW_LAYER(pc_menu_cursor_edge((short)xy, xy >> 16),
        vs_battle_spriteItem(NULL, vs_battle_cursorBrightnessAnimation[cursorAnimStep], xy,
            vs_getWH(16, 16), VS_SPRITE_PAGE, clut));
    vs_mainMenu_cursorColor = 0;
#ifdef ROOD_PC
    if (pc_classic_site) {
        pc_frame_site(pcCursorItems, pc_frame_count());
        pc_classic_site(PC_CLASSIC_SITE_MENU_CURSOR, &pcCursor, (short)xy, xy >> 16,
            pcCursorFirst, vs_scratch_menu()->primitiveCursor);
    }
#endif

    return (cursorAnimStep + 1) & 0xF;
}

int vs_mainMenu_renderIntColor(int value, int xy, int color, u_long* before)
{
    int buf;
    int bcd = value;

    if (value < 0) {
        bcd = -value;
    }

    do {
        bcd = vs_battle_toBCD(bcd);
        buf = ((bcd & 0xF) << 8) | ('0' << 8) | '#';

        vs_battle_renderTextRawColor((char*)&buf, xy, color, before);

        bcd >>= 4;
        xy -= 8;
    } while (bcd != 0);

    if (value < 0) {
        buf = ('-' << 8) | '#';
        vs_battle_renderTextRawColor((char*)&buf, xy + 1, color, before);
    }

    return xy;
}

int vs_mainMenu_renderIntWithThreshold(int value, int xy, int threshold, u_long* before)
{
    int color = vs_getRGB888(128, 128, 128);

    if (threshold < value) {
        color = vs_getRGB888(32, 64, 128);
    }

    if (value < threshold) {
        color = vs_getRGB888(128, 64, 32);
    }

    return vs_mainMenu_renderIntColor(value, xy, color, before);
}

void vs_mainMenu_renderIntColorDefault(int value, int xy, u_long* before)
{
    vs_mainMenu_renderIntColor(value, xy, vs_getRGB888(128, 128, 128), before);
}

/**
 * Fades the top or bottom 16 pixels of the icon, used for elements at the
 * very top or bottom of the menu.
 */
static void _renderFeatheredIcon(int direction, int xy, int uvClut, u_long* before)
{
    int i = 0;

    if (direction < 0) {
        xy += vs_getXY(0, 15);
        uvClut += vs_getUV0Clut(0, 15, 0, 0);
    }

    do {
        ++i;

        vs_battle_spriteItem(before, (i * 8) | (1 << 8), xy, vs_getWH(16, 1), VS_SPRITE_PAGE, uvClut);

        xy += vs_getXY(0, direction);
        uvClut += vs_getUV0Clut(0, direction, 0, 0);
    } while (i < 16);
}

/**
 * Draws the material indicator character.
 */
#ifdef ROOD_PC
/* draw_items.h: the letter's item tagged as its character (Wood .. Damascus), the info style's (ui_text.h PC_UI_TEXT_INFO 2). */
extern unsigned pc_frame_text_new(void) __attribute__((weak));
extern void pc_frame_text_tag(int item, unsigned codepoint, int style, unsigned string, int advance) __attribute__((weak));
#endif
static void _renderItemMaterial(int materialId, int xy)
{
    int uv = (((materialId / 3) * 8) + 216) | ((((materialId % 3) * 8) + 200) << 8);

#ifdef ROOD_PC
    int item =
#endif
    vs_battle_spriteItem(NULL, 128, xy, vs_getWH(7, 7), VS_SPRITE_PAGE,
        uv | (vs_fontClut(1, materialId == 2 ? 32 : 16, 0) << 16));
#ifdef ROOD_PC
    if (pc_frame_text_tag && materialId >= 0 && materialId < 7)
        pc_frame_text_tag(item, (unsigned char)"WLBIHSD"[materialId], 2, pc_frame_text_new(), 7);
#endif
}

/**
 * Draws the "Set" or "Eqp" icon.
 */
static void _renderOutsetIcon(int icon, int xy)
{
    vs_battle_spriteItem(NULL, 128, xy, vs_getWH(16, 16), VS_SPRITE_PAGE,
        vs_getUV0Clut(96 - (icon * 16), 128, 976, 223));
}

void vs_mainMenu_renderMenuRowIcon(int icon, int x, int y)
{
    static u_short iconUvs[] = { vs_getUV(80, 96), vs_getUV(144, 96), vs_getUV(160, 96),
        vs_getUV(112, 96), vs_getUV(128, 96), vs_getUV(176, 96), vs_getUV(208, 96),
        vs_getUV(96, 96), vs_getUV(48, 112), vs_getUV(128, 112), vs_getUV(0, 112),
        vs_getUV(16, 112), vs_getUV(32, 112), vs_getUV(224, 96), vs_getUV(64, 112),
        vs_getUV(80, 112), vs_getUV(96, 112), vs_getUV(112, 112), vs_getUV(128, 112),
        vs_getUV(144, 112), vs_getUV(160, 112), vs_getUV(32, 96), vs_getUV(176, 112),
        vs_getUV(120, 128), vs_getUV(136, 128), vs_getUV(152, 128), vs_getUV(168, 128),
        vs_getUV(184, 128), vs_getUV(200, 128), vs_getUV(216, 128), vs_getUV(232, 128),
        vs_getUV(96, 128), vs_getUV(80, 128) };

    int fade = icon >> 16;
    int brightness = (icon >> 8) & 1;
    icon = (icon - 1) & 0xFF;

    if (fade == 0) {
        if (icon >= 23) {
            vs_battle_spriteItem(vs_scratch_menu()->overlayOrderingTable + 4, 64 << brightness, vs_getXY_2(x, y) - 12,
                vs_getWH(16, 16), VS_SPRITE_PAGE, vs_getUV0Clut(iconUvs[icon], 0, 976, 223));
        } else {
            vs_battle_spriteItem(vs_scratch_menu()->overlayOrderingTable + 4, 64 << brightness, vs_getXY_2(x, y),
                vs_getWH(16, 16), VS_SPRITE_PAGE, vs_getUV0Clut(iconUvs[icon], 0, 992, 223));
        }

    } else {
        if (fade == 2) {
            fade = -1;
        }

        _renderFeatheredIcon(fade, vs_getXY_2(x, y),
            vs_getUV0Clut(iconUvs[icon], 0, 992, 223), vs_scratch_menu()->overlayOrderingTable + 4);
    }
}

void vs_mainmenu_setActionCost(int index, char const* text, int xOffset, int disabled)
{
    vs_mainMenu_displayActionCost = 1;

    vs_battle_rMemcpy(&_textHeaders[index], text, 14);

    _textHeaders[index].disabled = disabled;
    _textHeaders[index].x = xOffset;
}

/**
 * Slides and renders the ability cost element.
 */
static void _renderAbilityCost(void)
{
    static u_char animState = 8;

    u_long* scratch = vs_scratch_menu()->orderingTable - 4;

    if (vs_mainMenu_displayActionCost != 0) {
        if (animState != 0) {
            --animState;
        }
    } else {
        if (animState < 5) {
            animState = 5;
        } else if (animState < 8) {
            ++animState;
        }
    }

    if (animState < 8) {
        int i;
        int x0;
        int x1 = -vs_battle_rowAnimationSteps[animState];
#ifdef ROOD_PC
        int pcSlideFirst = pc_frame_count(); /* the cost element slides in from the left while x1 is not 0 */
#endif

        PC_MENU_VIEW_LAYER(PC_LAYER_MENU_LEFT, { /* (the cost strip, RISK, holds the left edge: its text stays at the bar's end) */
            for (i = 0; i < 2; ++i) {
                vs_battle_renderTextRawColor(_textHeaders[i].text,
                    ((x1 + _textHeaders[i].x) & 0xFFFF) | (160 << 16),
                    vs_getRGB888(128, 128, 128) >> _textHeaders[i].disabled, NULL);
            }

            x0 = x1 & 0xFFFF;

            vs_menu_g4_after(vs_menu_depth(scratch), vs_getTpage(0, 0, clut4Bit, semiTransparencyHalf, ditheringOn),
                vs_getTpage(0, 0, clut4Bit, semiTransparencyHalf, ditheringOff), vs_getRGB0(primPolyG4, 8, 8, 32),
                x0 | (160 << 16), vs_getRGB888(64, 48, 102), (x1 + 80) | (160 << 16), vs_getRGB888(8, 8, 32),
                x0 | (171 << 16), vs_getRGB888(64, 48, 102), (x1 + 80) | (171 << 16));

            vs_battle_tileFlatItem(scratch, 0, 0, x0 | (162 << 16), vs_getWH(82, 11));
        });
#ifdef ROOD_PC
        if (x1 != 0)
            pc_frame_view_layer(pcSlideFirst, PC_LAYER_SLIDING_MENU);
#endif
    }
}

void vs_mainmenu_renderButtonBackground(int x, int y, int w, int h)
{
    int i;

    for (i = 0; i < h; ++i) {
        vs_menu_line_g(-3, vs_getTpage(0, 0, 0, 0, ditheringOn),
            vs_getTpage(0, 0, clut4Bit, semiTransparencyHalf, ditheringOff), 0, vs_getRGB0(primLineG2, 64, 56, 32),
            ((x & 0xFFFF) | ((y + i) << 0x10)), vs_getRGB888(16, 16, 8), vs_getXY_2((x + w) - i, y + i));
    }
}

void vs_mainMenu_setBackgroundRenderPriority(int otOffset, int brightness)
{
    if (otOffset > 0) {
        vs_battle_lowerScreenUiState |= 2;
    } else {
        vs_battle_lowerScreenUiState &= 1;
    }

    _backgroundOtOffset = otOffset;
    _backgroundBrightness = brightness;
}

void vs_mainMenu_unpackMenubg(u_int* buf)
{
    static RECT rects[] = { { 640, 256, 32, 240 }, { 768, 256, 32, 240 } };

    int var_a2;
    int i;
    u_int var_v1;
    /* MENUBG.BIN, read with the main menu's load (main.c vs_main_loadMenuBackground; the original found it after the main menu's
     * code in the same read). */
    void* data = vs_main_menuBackground;
    u_int* temp_t1 = data + 0x200;

    for (i = 0, var_a2 = 0; i < 0x1780;) {

        u_int temp_a0 = temp_t1[i++];

        for (var_v1 = temp_a0 & 0xFFFF; var_v1 != 0; --var_v1) {
            buf[var_a2++] = 0;
        }

        for (var_v1 = temp_a0 >> 16; var_v1 != 0; --var_v1) {
            buf[var_a2++] = temp_t1[i++];
        }
    }

    vs_render_reserveTexturePages(0x1A, 3, 6);
    pc_surface_clear(&rects[0], 0, 0, 0);
    pc_surface_clear(&rects[1], 0, 0, 0);

    if (((vs_battle_menuState.currentMenu & 0x3F) == 7) && (vs_menu_frameworkActionRestrictions & 0x200)
        && (vs_main_stateFlags.gameOver == 1)) {
        vs_battle_renderImage(vs_getXY(640, 511), data, vs_getWH(256, 1), PC_IMAGE_PALETTE, "menu.game_over_palette");
    } else {
        vs_main_loadClut((u_short*)data, 3, 0, 256);
    }

    vs_battle_renderImage(vs_getXY(672, 256), buf, vs_getWH(96, 240), PC_IMAGE_TEXTURE, "menu.background");
    vs_mainMenu_setBackgroundRenderPriority(-4, 128);
}

char vs_mainMenu_itemsListRow = 0;
#ifdef ROOD_PC
/* A list that lets Square pick the highlighted row the way Circle does, and says it was Square (the quick misc list's
 * Sort: C48.c sets the first, reads and clears the second). Zero for every other list. */
char vs_mainMenu_itemsListSquare = 0;
char vs_mainMenu_itemsListSquared = 0;
static char _squareList; /* the list on screen takes Square: vs_mainMenu_itemsListSquare as vs_mainmenu_setMenuRows found it */
/* A list whose menu reads L1 / R1 itself sets this before vs_mainmenu_setMenuRows (58EC.h PC_LIST_SHOULDERS_*): OWN
 * (Status' character) never pages; CATEGORY (the Items and Storage categories) pages while list paging is on, its
 * menu switching the category with L2 / R2 then (list_paging.h). Zero for every other list: it pages. */
char vs_mainMenu_itemsListShoulders = 0;
static char _shoulderList; /* vs_mainMenu_itemsListShoulders as vs_mainmenu_setMenuRows found it */
#endif
static u_short* _itemsText = NULL;
static int _selectedRow = 0;
static u_char _subMenuId = 0;
static char _subMenuRowInfo = 0;
static short _subMenuPage = 0; /* (a char in the original: a list of 999 rows has a page past 255) */
static char _menuRowYOffset = 0;
static u_short _subMenuRowCount = 0;

#ifdef ROOD_PC
/* A list's text (128 bytes a row) is host memory: the game's heap is a megabyte shared with everything, and the Container's
 * lists run to 999 rows. */
enum { PC_LIST_ROWS = 999 };

void* pc_snapshot_main_menu_list_text(void)
{
    return &_itemsText;
}

void* pc_snapshot_main_menu_sort_text(void)
{
    return &_sortItemsTextBuf;
}
static u_short _pcItemsText[PC_LIST_ROWS * 64];
static u_short* _allocItemsText(int rowCount)
{
    return rowCount <= PC_LIST_ROWS ? _pcItemsText : VS_HEAP_BYTES_R(text_rows, rowCount * 128);
}
static void _freeItemsText(void)
{
    if (_itemsText != _pcItemsText) {
        vs_main_freeHeapR(_itemsText);
    }
}
/* The cursor memory (vs_menu_frameworkMenuMemory.cursorMemories) holds a list's row and page in bytes; a page past 255 is
 * also kept here, by sub-menu, and trusted while the byte is its low half. */
static short _pcPageMemory[96];
static void _storeCursorMemory(void)
{
    vs_menu_frameworkMenuMemory.cursorMemories[_subMenuId * 2] = _selectedRow;
    vs_menu_frameworkMenuMemory.cursorMemories[_subMenuId * 2 + 1] = _subMenuPage;
    if (_subMenuId < 96) {
        _pcPageMemory[_subMenuId] = _subMenuPage;
    }
}
int pc_mainMenu_rememberedPage(int subMenuId, int bytePage)
{
    return subMenuId < 96 && _pcPageMemory[subMenuId] > 255 && (u_char)_pcPageMemory[subMenuId] == (u_char)bytePage
        ? _pcPageMemory[subMenuId]
        : bytePage;
}
void pc_mainMenu_setCursorMemory(int subMenu, int row, int page)
{
    vs_menu_frameworkMenuMemory.cursorMemories[subMenu * 2] = row;
    vs_menu_frameworkMenuMemory.cursorMemories[subMenu * 2 + 1] = page;
    if (subMenu < 96) {
        _pcPageMemory[subMenu] = page;
    }
}
#else
static u_short* _allocItemsText(int rowCount) { return VS_HEAP_BYTES_R(text_rows, rowCount * 128); }
static void _freeItemsText(void) { vs_main_freeHeapR(_itemsText); }
#endif

void vs_mainmenu_setMenuRows(int rowCount, int rowInfo, char* strings[], int rowTypes[])
{
    int temp_v1_2;
    int var_v0;
    u_int var_a0;

    int i = 0;
    int page = 0;
    int subMenuId = rowInfo & 0xFF;
#ifdef ROOD_PC
    _squareList = vs_mainMenu_itemsListSquare;
    vs_mainMenu_itemsListSquare = 0;
    _shoulderList = vs_mainMenu_itemsListShoulders;
    vs_mainMenu_itemsListShoulders = 0;
#endif
    _menuRowYOffset = (rowInfo >> 0xC);
    _subMenuId = subMenuId;
    rowInfo = (rowInfo >> 8) & 0xF;

    if (vs_main_settings.cursorMemory != 0) {
        i = vs_menu_frameworkMenuMemory.cursorMemories[subMenuId * 2];
        page = vs_menu_frameworkMenuMemory.cursorMemories[subMenuId * 2 + 1];
#ifdef ROOD_PC
        page = pc_mainMenu_rememberedPage(subMenuId, page);
#endif
    }

    temp_v1_2 = 10;
    temp_v1_2 = rowCount - temp_v1_2 + rowInfo;

    if (temp_v1_2 < 0) {
        i += page;
        page = 0;
        if (i >= rowCount) {
            i = 0;
        }
    } else {
        if (temp_v1_2 < page) {
            if ((i + page) >= rowCount) {
                i = 0;
                page = 0;
            } else {
                i += page - temp_v1_2;
                page = temp_v1_2;
            }
        }

        var_v0 = page < temp_v1_2;

        if ((page > 0) && (i == 0)) {
            i = 1;
            page -= 1;
            var_v0 = page < temp_v1_2;
        }

        if (var_v0 != 0) {
            var_a0 = rowCount << 7;
            if (i == (9 - rowInfo)) {
                i -= 1;
                page += 1;
                ;
            }
        }
    }

    _selectedRow = i;

    _subMenuPage = page;
    _subMenuRowCount = rowCount;
    _subMenuRowInfo = rowInfo;
    vs_mainMenu_itemsListRow = 0;

    _itemsText = _allocItemsText(rowCount);

    for (i = 0; i < rowCount; ++i) {
        char* text;

        ((_itemsText_t*)_itemsText)[i].menuRowFlags = rowTypes[i];

        if (strings[i * 2] != NULL) {
            vs_battle_copyAligned(&_itemsText[i * 64], strings[i * 2], 26);

            _itemsText[(i * 64) + 13] = vs_char_terminator << 8 | vs_char_terminator;
        } else {
            _itemsText[i * 64] = vs_char_terminator << 8 | vs_char_terminator;
        }

        text = strings[i * 2 + 1];

        if (text != NULL) {
            ((_itemsText_t*)_itemsText)[i].description[0] = vs_char_chunkSize;

            vs_battle_copyAligned(&_itemsText[(i * 64) + 17], text, 92);

            ((_itemsText_t*)_itemsText)[i].description[47] =
                vs_char_terminator << 8 | vs_char_terminator;
        } else {
            ((_itemsText_t*)_itemsText)[i].description[0] =
                vs_char_terminator << 8 | vs_char_terminator;
        }
    }
}

int vs_mainMenu_storeCursor(void)
{
    _freeItemsText();

    _itemsText = NULL;
    _storeCursorMemory();

    return (_selectedRow + _subMenuPage) | ((_selectedRow + (_subMenuRowInfo * 10)) << 8);
}

#ifdef ROOD_PC
/* vs_mainMenu_storeCursor for a list of more than 255 rows (the Container's): the row (the page and the cursor's) is returned
 * whole and the cursor's screen row separately, not packed into the same 16 bits. */
int pc_mainMenu_storeCursor(int* screenRow)
{
    int row = _selectedRow + _subMenuPage;

    vs_mainMenu_storeCursor();
    *screenRow = _selectedRow + (_subMenuRowInfo * 10);
    return row;
}
#endif

int vs_mainMenu_getConfirmedRow(void) { return _selectedRow + _subMenuPage; }

#ifdef ROOD_PC
void pc_classic_mainmenu_read(pc_classic_mainmenu* out)
{
    out->row = _selectedRow;
    out->page = _subMenuPage;
    out->sub_menu = _subMenuId;
    out->row_info = _subMenuRowInfo;
    out->row_count = _subMenuRowCount;
    out->list_open = _itemsText != NULL;
    out->row_offset = _menuRowYOffset;
    out->command = _menuActionCurrent;
    out->command_next = _menuActionNext;
}
#endif

int vs_mainmenu_getSelectedRow(void) { return _itemsText != NULL ? -1 : _selectedRow; }

#if defined(VS_CALLO) && defined(ROOD_PC)
/* The Callo mod recolours MAGIC rows (mod/menu.c). On the PS1 it reads these statics at their
 * addresses; natively they are this file's own variables. */
u_short* vs_mod_mainmenuItemsText(void) { return _itemsText; }
int vs_mod_mainmenuRowInfo(void) { return _subMenuRowInfo; }
int vs_mod_mainmenuPage(void) { return _subMenuPage; }
#endif

/**
 * Sets the individual properties of a row based on its rowflags.
 */
static vs_battle_menuItem_t* _initItemRow(int row, int x)
{
    int temp_v1;
    vs_battle_menuItem_t* menuItem = vs_battle_setMenuItem(row + (_subMenuRowInfo * 10),
        x, ((row + _subMenuRowInfo) * 16) + 18, _menuRowYOffset + 126, 0,
        (char*)((_itemsText_t*)_itemsText)[_subMenuPage + row].name);

    int flags = ((_itemsText_t*)_itemsText)[_subMenuPage + row].menuRowFlags;

    menuItem->unselectable = flags & 1;
    menuItem->backgroundWidth += (flags & 2) * 12;

    temp_v1 = (flags >> 3) & 1;

    menuItem->invertGradient = temp_v1;
    menuItem->fontColor = temp_v1 | ((flags >> 2) & 1);
    menuItem->rowIcon = (flags >> 26);

    if ((row == 0) && (_subMenuPage != 0)) {
        menuItem->isScrollable = menuItem_scrollUp;
    }

    row = (flags >> 9) & 0x7F;

    if (row <= 100) {
        menuItem->count = row;
    } else if (row <= 102) {
        menuItem->outsetIcon = row - 100;
    } else {
        menuItem->subText = vs_battle_limbNames[row - 103];
    }

    menuItem->material = (flags >> 16) & 7;
    menuItem->max = (flags >> 19) & 0x7F;
    return menuItem;
}

/* The list's cursor a row up (Up): `wrap` (a fresh press, not a repeat) takes it from the first row to the last. */
static void _listRowUp(int wrap)
{
    if (_subMenuRowCount <= (10 - _subMenuRowInfo)) {

        if (_selectedRow == 0) {
            _selectedRow = _subMenuRowCount - 1;
        } else {
            --_selectedRow;
        }

    } else if (_subMenuPage == 0) {

        if (_selectedRow == 0) {
            if (wrap) {
                _selectedRow = 9 - _subMenuRowInfo;
                _subMenuPage = _subMenuRowInfo + (_subMenuRowCount - 10);
            }
        } else {
            --_selectedRow;
        }

    } else if (_selectedRow == 1) {
        --_subMenuPage;
    } else {
        --_selectedRow;
    }
}

/* The list's cursor a row down (Down): `wrap` takes it from the last row to the first. */
static void _listRowDown(int wrap)
{
    if (_subMenuRowCount <= (10 - _subMenuRowInfo)) {

        if (_selectedRow == (_subMenuRowCount - 1)) {
            _selectedRow = 0;
        } else {
            ++_selectedRow;
        }

    } else if (_subMenuPage == (_subMenuRowCount + (_subMenuRowInfo - 10))) {

        if (_selectedRow == (9 - _subMenuRowInfo)) {

            if (wrap) {
                _selectedRow = 0;
                _subMenuPage = 0;
            }

        } else {
            ++_selectedRow;
        }

    } else if (_selectedRow == (8 - _subMenuRowInfo)) {
        ++_subMenuPage;
    } else {
        ++_selectedRow;
    }
}

#ifdef ROOD_PC
int pc_mainMenu_pageTarget(int row, int count)
{
    int dir = 0;
    int to;

    if ((vs_main_buttonsState & (PAD_L1 | PAD_R1)) == (PAD_L1 | PAD_R1)) {
        return row;
    }
    if (vs_main_buttonRepeat & PAD_R1) {
        ++dir;
    }
    if (vs_main_buttonRepeat & PAD_L1) {
        --dir;
    }
    to = pc_list_page_target(row, count, dir);
    if ((to == row) && (dir != 0) && (pc_list_page_step > 0) && (vs_main_buttonsPressed.all & (PAD_L1 | PAD_R1))) {
        vs_battle_playInvalidSfx(); /* at the list's end: as the game's own L1 / R1 paging that changes nothing */
    }
    return to;
}
#endif

void vs_mainMenu_renderItemsList(void)
{
    static char cursorAnimStep = 0;

    int absRow;
    int temp_v1;
    int i;
    int var_s1;
    int page;
    vs_battle_menuItem_t* menuItem;

    if (_subMenuRowCount == 0) {

        if (_itemsText != NULL) {
            _freeItemsText();
            _itemsText = NULL;
        }

        _selectedRow = -2;
        return;
    }

    if (vs_mainMenu_itemsListRow < 10) {

        menuItem = _initItemRow(vs_mainMenu_itemsListRow, 320);

        menuItem->state = menuItemStateSlideX;
        ++vs_mainMenu_itemsListRow;
        menuItem->targetPosition0 = 194 - _menuRowYOffset;

        if (vs_mainMenu_itemsListRow == _subMenuRowCount) {
            vs_mainMenu_itemsListRow = 16;
        }

        if (vs_mainMenu_itemsListRow == (10 - _subMenuRowInfo)) {

            if ((vs_mainMenu_itemsListRow + _subMenuPage) < _subMenuRowCount) {
                menuItem->isScrollable = menuItem_scrollDown;
            }

            vs_mainMenu_itemsListRow = 16;
        }
    } else {

        menuItem = vs_battle_getMenuItem(_selectedRow + (_subMenuRowInfo * 10));
        vs_mainmenu_setInformationMessage(
            (char*)(_itemsText + (((_selectedRow + _subMenuPage) * 64) + 16)));

        switch (vs_mainMenu_itemsListRow) {
        case 16:
            if (vs_mainmenu_ready()) {
                vs_mainMenu_itemsListRow = 17;
            }
            return;

        case 17:
            absRow = _selectedRow + _subMenuPage;
            page = _subMenuPage;

            if (vs_main_buttonsPressed.all & PAD_TRIANGLE) {

                vs_battle_playMenuLeaveSfx();
                _freeItemsText();

                _itemsText = NULL;
                _storeCursorMemory();
                _selectedRow = -3;

                return;
            }

#ifdef ROOD_PC
            if (_squareList && (vs_main_buttonsPressed.all & PAD_SQUARE)) {

                menuItem->selected = 1;

                vs_battle_playMenuSelectSfx();
                _freeItemsText();

                _itemsText = NULL;
                _storeCursorMemory();
                _selectedRow = absRow;
                vs_mainMenu_itemsListSquared = 1;

                return;
            }
#endif

            if (vs_main_buttonsPressed.all & PAD_CIRCLE) {
                if (menuItem->unselectable == 0) {

                    menuItem->selected = 1;

                    vs_battle_playMenuSelectSfx();
                    _freeItemsText();

                    _itemsText = NULL;
                    _storeCursorMemory();
                    _selectedRow = absRow;

                    return;
                }

                vs_battle_playInvalidSfx();
            }

            menuItem->selected = 0;

            if (vs_main_buttonsPressed.all & PAD_CROSS) {

                vs_battle_playMenuLeaveSfx();
                _freeItemsText();

                _itemsText = NULL;
                _storeCursorMemory();
                _selectedRow = -2;

                return;
            }

            if (vs_main_buttonRepeat & PAD_UP) {
                _listRowUp(vs_main_buttonsPressed.all & PAD_UP);
            }

            if (vs_main_buttonRepeat & PAD_DOWN) {
                _listRowDown(vs_main_buttonsPressed.all & PAD_DOWN);
            }
#ifdef ROOD_PC
            if (!_shoulderList || ((_shoulderList == PC_LIST_SHOULDERS_CATEGORY) && (pc_list_page_step > 0))) {
                int to = pc_mainMenu_pageTarget(_selectedRow + _subMenuPage, _subMenuRowCount);

                while ((_selectedRow + _subMenuPage) < to) {
                    _listRowDown(0);
                }
                while ((_selectedRow + _subMenuPage) > to) {
                    _listRowUp(0);
                }
            }
#endif

            if (absRow != (_selectedRow + _subMenuPage)) {

                vs_battle_playMenuChangeSfx();

                if (_subMenuPage != page) {

                    char gradientStates[_subMenuRowCount];

                    for (i = 0; i < _subMenuRowCount; ++i) {
                        gradientStates[i] = 0;
                    }

                    var_s1 = _subMenuRowCount;
                    temp_v1 = 10 - _subMenuRowInfo;

                    if (temp_v1 < var_s1) {
                        var_s1 = temp_v1;
                    }

                    for (i = 0; i < var_s1; ++i) {
                        gradientStates[i + page] =
                            vs_battle_getMenuItem(i + (_subMenuRowInfo * 10))
                                ->gradientState;
                    }

                    for (i = 0;;) {
                        menuItem = _initItemRow(i, 194 - _menuRowYOffset);
                        menuItem->gradientState = gradientStates[i + _subMenuPage];
                        i += 1;

                        if (i == _subMenuRowCount) {
                            break;
                        }

                        if (i == (10 - _subMenuRowInfo)) {
                            if ((i + _subMenuPage) < _subMenuRowCount) {
                                menuItem->isScrollable = menuItem_scrollDown;
                            }
                            break;
                        }
                    }
                }
            }

            vs_battle_getMenuItem(_selectedRow + (_subMenuRowInfo * 10))->selected = 1;

            cursorAnimStep = vs_mainMenu_renderCursor(cursorAnimStep,
                (180 - _menuRowYOffset)
                    | ((((_selectedRow + _subMenuRowInfo) * 16) + 10) << 0x10));

            break;
        }
    }
}

/* The menu's picture (the emblem: two sprites, 256 + 64 wide, the screen's whole height) sits where the game puts it in the 4:3
 * screen, compressed with the rest of the 2D in 16:9: placed by this anchor, nothing guessed from its size. */
static void _anchorPicture(int first)
{
#ifdef ROOD_PC
    pc_frame_view_layer(first, PC_LAYER_CENTERED_IMAGE);
#else
    (void)first;
#endif
}
/* The background picture's ordering-table slot. */
static u_long* _backgroundSlot(void) { return vs_scratch_menu()->orderingTable + _backgroundOtOffset * 4; }

#ifdef ROOD_PC
/* The picture is opaque over the whole 4:3 screen (fade 16) and the original draws nothing outside it. In 16:9 the 2D the game keeps
 * drawn behind it (the HUD on a screen that does not slide it out, as the Data page's: its panels hug the view's edges) would show
 * in the view's sides, sliced where the picture begins. A black tile in the picture's slot, spread over the whole view, covers
 * them (submitted after the picture, drawn before it: the items of a slot draw in the opposite order). Outside the classic site,
 * so the Lua background (rood.classic, which places its picture in the 4:3 screen) and the game's own draw alike get it. */
extern void pc_battle_view_matte(unsigned* ot);
static void _coverViewBehindPicture(int fadeStep, int dim)
{
    int first;
    u_long* before = _backgroundSlot();

    if (fadeStep != 16) {
        /* The black dip owns the view once its backing is fully opaque.
         * The producer submits it for both the classic claim and fallback. */
        if (dim == 256)
            pc_battle_view_matte(before);
        return;
    }
    first = pc_frame_count();
    vs_battle_tileFlatItem(before, 0, 0, 0, vs_getWH(320, 240));
    pc_frame_view_layer(first, PC_LAYER_VIEW_PIXELS);
}
#endif

/* menu_fade plain (project_settings.cpp pc_menu_fade_levels): a step of the fade (1..15 of 16) as the field dimmed to black by a
 * black tile at an opacity, then the menu's picture at an opacity over it, from black (the same eight game frames; no
 * subtraction, no previous screen blended in). The classic Lua's menu_background draws the same from the same levels. */
extern int pc_menu_fade_levels(int step, int* dim, int* open) __attribute__((weak));
/* hud_bridge.c: the background as a published level, drawn by the renderer at each image's step (ui_damage.h pc_ui_menu_background) */
extern void pc_ui_menu_background_publish(int first, int end, int step, int before, int brightness, int plain);
static int _plainFadeLevels(int fadeStep, int* dim, int* open)
{
    return fadeStep < 16 && pc_menu_fade_levels != NULL && pc_menu_fade_levels(fadeStep, dim, open);
}
#ifdef ROOD_PC
/* The fade's step covers the field: the plain fade's black (the field dimmed out; with the default dip nothing of the picture is
 * open yet), or the picture opaque (16). */
static int _pcFadeCovers(int fadeStep)
{
    int dim, open;
    if (_plainFadeLevels(fadeStep, &dim, &open))
        return dim == 256;
    return fadeStep == 16;
}
/* save_picture.cpp: a save's picture, taken while the menu's view stands still. While it is wanted or under way
 * (pc_mainmenu_picture_hold) the fade stops at its first step that covers the field, and pc_mainmenu_still says when that step is
 * drawn with nothing else of the menu moving: the window then shows that one image during the capture's game frames, and nothing that
 * was moving stops (the original took no picture: the wait at the covered step is ours).
 * The hold is the game's state, so a rewind or a save state puts it back with the menu: -1 from DATA chosen at a save point (C48.c)
 * until the Data screen has the picture or takes none (MENU7 260.c), then the game frames its capture still draws offscreen
 * (pc_save_picture_tail_frames), counted down here; 0 none. */
int pc_mainmenu_picture_hold;
int pc_mainmenu_still(void)
{
    int i;
    if (_backgroundFadeState == 0 || !_pcFadeCovers(vs_mainMenu_backgroundFadeStep))
        return 0;
    if (_menuActionCurrent != _menuActionNext || (_menuActionCurrent != 0 && _pcMenuCommandY < 12))
        return 0;
    if (vs_battle_menuItems != NULL)
        for (i = 0; i < 40; ++i)
            if (vs_battle_menuItems[i].state > menuItemStateIdle)
                return 0;
    return 1;
}
#endif
static void _renderPlainBackground(int dim, int open, u_long* before)
{
    int first, count;

    if (open > 0) {
        count = pc_frame_count();
        vs_battle_spriteItem(before, _backgroundBrightness & 255, 256, vs_getWH(64, 240),
            vs_getTpage(768, 256, clut8Bit, semiTransparencyFull, ditheringOff), vs_getUV0Clut(0, 0, 768, 227));
        vs_battle_spriteItem(before, _backgroundBrightness & 255, 0, vs_getWH(256, 240),
            vs_getTpage(640, 256, clut8Bit, semiTransparencyFull, ditheringOff), vs_getUV0Clut(0, 0, 768, 227));
        _anchorPicture(count);
        if (open < 256) {
            pc_frame_opacity(count, pc_frame_count(), open << 8);
        }
    }
    /* (submitted last: the items of a slot draw in the opposite order, so the tile dims what is behind the picture) */
    if (dim > 0) {
        first = pc_frame_count();
        vs_battle_tileFlatItem(before, 0, 0, 0, vs_getWH(320, 240));
        if (dim < 256) {
            pc_frame_opacity(first, pc_frame_count(), dim << 8);
        }
    }
}

/**
 * Renders the background with optional transparency.
 *
 * @param brightness Passed as the fade step from 0-16, if < 16 the background
 * will blend with the previous screen.
 */
static void _renderBackground(int brightness)
{
    int opaque;
    int first = 0;
    u_long* prim;

    int shown = vs_main_frameBuf == 0 ? PC_FRAME_1 : PC_FRAME_0; /* the other buffer: the frame shown */
    u_long* before = _backgroundSlot();

    {
        int dim, open;
        if (_plainFadeLevels(brightness, &dim, &open)) {
            _renderPlainBackground(dim, open, before);
            return;
        }
    }

    brightness *= 8;
    opaque = brightness == 128;

    if (opaque) {
        brightness = _backgroundBrightness;
    } else {
        brightness |= 256;
    }

#ifdef ROOD_PC
    first = pc_frame_count();
#endif
    vs_battle_spriteItem(before, brightness, 256, vs_getWH(64, 240),
        vs_getTpage(768, 256, clut8Bit, semiTransparencyFull, ditheringOff), vs_getUV0Clut(0, 0, 768, 227));

    vs_battle_spriteItem(before, brightness, 0, vs_getWH(256, 240),
        vs_getTpage(640, 256, clut8Bit, semiTransparencyFull, ditheringOff), vs_getUV0Clut(0, 0, 768, 227));
    _anchorPicture(first);

    if (!opaque) {
        brightness = (256 | 128) - brightness;

        /* (no texel word: the packet's was whatever the buffer held; these sprites copy the frame buffer, whose CLUT is unused) */
        vs_battle_spriteItem(before, brightness, 0, vs_getWH(256, 240),
            VS_MODE_E1 | pc_frames_page(shown, 0, 0, semiTransparencyFull), 0);
        vs_battle_spriteItem(before, brightness, 256, vs_getWH(64, 240),
            VS_MODE_E1 | pc_frames_page(shown, 256, 0, semiTransparencyFull), 0);
    }
}

#ifdef ROOD_PC
/* ui_text_layout line (pc/src/ui_text.c): each character this printer sets. */
extern void pc_text_glyph(void* const* commands, int count, int glyph, int x, int y,
    int next_x, int advance) __attribute__((weak));
extern void pc_text_align_hint(int hint) __attribute__((weak));
extern int pc_text_list(int list) __attribute__((weak));
/* Each character a row label sets (the list's end rows, MENU9's rows): a row's label always starts 6 pixels from the row's left, so it
 * says left (ui_text.h PC_TEXT_ALIGN_LEFT) rather than have line layout guess it from the label's gaps to the rectangles about it. */
static void pc_text_char(const vs_battle_menuItem_t* row, void* const* commands, int count,
    int glyph, int x, int y, int advance)
{
    /* The list the row is of (ui_text.h pc_text_list), by its place in the game's rows; a copy of a row (pc_mainmenu_render_row) is of the
     * list its caller named. */
    int live = row >= vs_battle_menuItems && row < vs_battle_menuItems + 40, list = 0;

    if (live && pc_text_list)
        list = pc_text_list(1 /* PC_TEXT_LIST_ROWS */ + (row - vs_battle_menuItems) / 10);
    if (pc_text_align_hint)
        pc_text_align_hint(1 /* PC_TEXT_ALIGN_LEFT */);
    if (pc_text_glyph)
        pc_text_glyph(
            commands, count, glyph, x << 16, y << 16, (x + advance) << 16, advance);
    if (live && pc_text_list)
        pc_text_list(list);
}
#endif

#pragma vsstring(start)
int vs_mainMenu_renderRowLabel(
    u_int character, int x, vs_battle_menuItem_t* menuItem, u_long* before)
{
    int i;
    int uvClut;
    u_long* prim;
    int new_var;

    int s7 = character >> 0x1F;
#ifdef ROOD_PC
    void* strips[12];
#endif
    character &= 0xFFFF;
    new_var = vs_char_nonPrinting;

    if ((character < new_var) && (character == ' ')) {
#ifdef ROOD_PC
        pc_text_char(menuItem, NULL, 0, -1, x, menuItem->y, 6);
#endif
        do {
            do {
                return x + 6;
            } while (0);
        } while (0);
    }

    i = menuItem->fontColor * 16;

    if (menuItem->fontColor == 0) {
        i = menuItem->unselectable * 48;
    }

    uvClut = (((character & 0x1FF) % 21) * 0xC) | (((character & 0x1FF) / 21) * 0xC00)
           | (vs_fontRowClut(i, 1) << 16);

    for (i = 0; i < 12; ++i) {

        strips[i] = (void*)vs_battle_spriteCommand(vs_battle_spriteItem(before,
            s7 == 0 ? (i * 8) + 264 : 352 - (i * 8), vs_getXY_2(x, menuItem->y + i), vs_getWH(12, 1),
            vs_getTpage(832, 0, clut4Bit, semiTransparencyFull, 0), uvClut));
        uvClut += 256;
    }

#ifdef ROOD_PC
    pc_text_char(menuItem, strips, 12, character & 0x1FF, x, menuItem->y,
        vs_battle_characterWidths[character]);
#endif
    return x + vs_battle_characterWidths[character];
}
#pragma vsstring(end)

char vs_mainMenu_freezeTabArrows = 0;

void vs_mainMenu_renderTabNavigation(int mode)
{
    static char arrowAnimState = 11;
    static char const* controls[] = { "1", "L", "1", "R" };
    static int controlPositions[] = { vs_getXY(216, 8), vs_getXY(210, 8),
        vs_getXY(288, 8), vs_getXY(282, 8) };
    int i;
    int color;
    int clut;
    u_int xy;

    clut = vs_getUV0Clut(0, 0, 912, 223);
    color = vs_getRGB888(64, 64, 64);

    if ((vs_mainMenu_freezeTabArrows != 0) || (arrowAnimState != 11)) {

        clut = vs_getUV0Clut(0, 0, 896, 223);
        ++arrowAnimState;
        color = vs_getRGB888(128, 128, 128);

        if (arrowAnimState >= 12) {
            arrowAnimState = 0;
        }
    }

    xy = arrowAnimState >> 2;
#ifdef ROOD_PC
    /* PC_CLASSIC (classic_hook.h): the arrows (and L1 / R1), from the mode and the step
     * just taken. */
    {
        pc_classic_menu_tabs pcTabs = { mode, arrowAnimState,
            color != vs_getRGB888(64, 64, 64) };
        PC_CLASSIC(PC_CLASSIC_SITE_MENU_TABS, &pcTabs, 0, 0, PC_MENU_VIEW_LAYER(mode != 0 ? PC_LAYER_MENU_RIGHT : PC_LAYER_MENU_LEFT, {
#endif

    if (mode != 0) {
        for (i = 0; i < 4; ++i) {
            vs_battle_renderTextRawColor(controls[i], controlPositions[i], color, NULL);
        }
        i = vs_getXY(200, 5);
    } else {
        i = vs_getXY(16, 16);
    }

    vs_battle_spriteItem(NULL, 128, i - xy, vs_getWH(16, 16), VS_SPRITE_PAGE, clut | vs_getUV(0, 48));

    i = vs_getXY(162, 17);

    if (mode != 0) {
        i = vs_getXY(292, 6);
    }

    vs_battle_spriteItem(NULL, 128, i + xy, vs_getWH(16, 16), VS_SPRITE_PAGE, clut | vs_getUV(16, 48));
#ifdef ROOD_PC
        }));
    }
#endif
}

/**
 * Invoked on rows that have more rows above or below them.
 */
#ifdef ROOD_PC
extern float pc_menu_end_fade, pc_menu_end_fade_length; /* gpu_hw.c */
extern void pc_menu_row_items_from(int first, int own) __attribute__((weak)); /* hud_bridge.c */
/* The opacity (0..255) at an end row's outer edge (menu_end_fade, menu_end_fade_length): whole at the list's side. */
static int _endFadeOuter(void)
{
    float length = pc_menu_end_fade_length < 1.0f ? 1.0f : pc_menu_end_fade_length;
    int outer = (int)(255.0f * (1.0f - pc_menu_end_fade * 12.0f / length));
    return outer < 0 ? 0 : outer;
}
/* What is drawn on a list's row besides its own draw (our Option pages' value column: classic_options.c), items `first` to `end`,
 * fades with the row as _renderScrollableRow fades the row (menu_edges.h): down its 12 lines, the top row up, the bottom row down. */
void pc_menu_row_end_fade(const void* item, int first, int end)
{
    const vs_battle_menuItem_t* row = item;
    if (row->isScrollable == 0 || row->w == 0 || !(pc_menu_end_fade > 0.0f) || end <= first)
        return;
    const int outer = _endFadeOuter(), top = row->isScrollable - 1 == 0;
    pc_frame_fade(first, end, row->y, top ? outer : 255, row->y + 12, top ? 255 : outer);
}
#endif
static void _renderScrollableRow(vs_battle_menuItem_t* menuItem)
{
    static char previousFrameBuf = 0;
    static char animState = 0;

    int wh;
    int shown;
    int gradientState;
    int backgroundWidth;
    int scroll;
    int temp_v1_2;
    int i;
    u_long* prim;
    int var_s3;
    u_int xy;
    int temp_a0;
    u_long* before;

    char* ptr = &menuItem->text[0];
    shown = vs_main_frameBuf == 0 ? PC_FRAME_1 : PC_FRAME_0; /* the other buffer: the frame shown */
#ifdef ROOD_PC
    const int pc_draw_first = pc_frame_count(); /* (this draw's first item: the list's scroll arrow, when it has one) */
#endif

    xy = *(int*)&menuItem->x;
    before = vs_scratch_menu()->overlayOrderingTable + 8;
    wh = menuItem->w;
    gradientState = menuItem->gradientState;
    scroll = menuItem->isScrollable - 1;
    backgroundWidth = menuItem->backgroundWidth;

    if (vs_main_frameBuf != previousFrameBuf) {

        ++animState;
        previousFrameBuf = vs_main_frameBuf;

        if (animState >= 12) {
            animState = 0;
        }
    }

    var_s3 = animState >> 2;
    var_s3 = scroll == 0 ? var_s3 - 5 : 1 - var_s3;

#ifdef ROOD_PC
    /* The arrow shows while none of the other rows slides (state 2 on). A plugin's row (d.menu_item) may draw with the battle menu's
     * rows not allocated, as right after the field menu closes: none slides then. */
#define _rowSliding(i) (vs_battle_menuItems != NULL && vs_battle_getMenuItem(i)->state >= 2)
#else
#define _rowSliding(i) (vs_battle_getMenuItem(i)->state >= 2)
#endif
    if (menuItem->x == 0) {

        for (i = 32; i < 40; ++i) {
            if (_rowSliding(i)) {
                break;
            }
        }

        if (i == 40) {
            prim = before - 2;
            vs_battle_spriteItem(prim, 128, vs_getXY_2(126, menuItem->y + var_s3), vs_getWH(16, 16), VS_SPRITE_PAGE,
                vs_getUV0Clut(scroll * 16, 48, 912, 223));
        }

    } else {

        for (i = 0; i < 32; ++i) {
            if (_rowSliding(i)) {
                break;
            }
        }
#undef _rowSliding

        if (i == 32) {
            vs_battle_spriteItem(before - 2, 128, vs_getXY_2(menuItem->x - 14, menuItem->y + var_s3),
                vs_getWH(16, 16), VS_SPRITE_PAGE, vs_getUV0Clut(scroll * 16, 48, 912, 223));
        }
    }

#ifdef ROOD_PC
    /* The arrow above is the list's, linked two slots before the row's (drawn after the heading): a record of the row leaves it to the walk (menu_row_draw.h). */
    if (pc_menu_row_items_from)
        pc_menu_row_items_from(pc_draw_first, pc_frame_count());
    /* The row as a plain one, faded: its opacity runs down it, from whole at the list's side to pc_menu_end_fade_length lines of
     * fade at its outer edge (setting menu_end_fade; 0 draws the game's twelve stepped lines below, which at a higher resolution are
     * hard bands of the background showing through). The arrow above is the game's. */
    if (pc_menu_end_fade > 0.0f && wh != 0) {
        int first = pc_frame_count();
        int outer = _endFadeOuter();
        vs_battle_renderMenuItem(menuItem);
        /* the top row (scroll 0) fades up, the bottom row down: whole at the edge next to the list, `outer` at the far one */
        if (scroll == 0)
            pc_frame_fade_extent(first, pc_frame_count(), outer, 255);
        else
            pc_frame_fade_extent(first, pc_frame_count(), 255, outer);
        return;
    }
#endif

    i = menuItem->x + 6;

    if (menuItem->rowIcon != 0) {
        i = menuItem->x + 22;
    }

    while ((var_s3 = *ptr++) != 0xFF) {
        if (var_s3 == vs_char_spacing) {
            i += *ptr++;
        } else {
            i = vs_mainMenu_renderRowLabel(
                var_s3 | (scroll << 0x1F), i, menuItem, before);
        }
    }

    if (wh != 0) {
        for (i = 0; i < 12; ++i) {

            if (scroll == 0) {
                var_s3 = i * 8 + 32;
            } else {
                var_s3 = 120 - i * 8;
            }

            vs_menu_line_g(vs_menu_depth(before), vs_getTpage(0, 0, clut4Bit, semiTransparencyFull, ditheringOn),
                vs_getTpage(0, 0, clut4Bit, semiTransparencyFull, ditheringOff), 1,
                vs_battle_uiGradientStop(8 - gradientState, backgroundWidth, var_s3), xy,
                vs_battle_uiGradientStop(gradientState, backgroundWidth, var_s3),
                ((xy + wh - 1) & 0xFFFF) | ((xy >> 0x10) << 0x10));

            xy += vs_getXY(0, 1);
        }

        if (scroll == 0) {
            vs_battle_tileFlatItem(before, 0, 0, vs_getXY_2(xy + 2, xy >> 16), wh | vs_getWH(0, 2));
        }

        if (gradientState != 0) {
            menuItem->gradientState = gradientState - 1;
        }

        xy = xy + 0xFFF40000;

        wh |= vs_getWH(0, 1);
        var_s3 = ((menuItem->x < 0x80) ^ 1) << 7;

        for (i = 0; i < 12; ++i) {
            temp_v1_2 = (xy - var_s3);
            temp_a0 = xy >> 0x10;
            vs_battle_spriteItem(before, scroll == 0 ? 120 - i * 8 : i * 8 + 32, xy, wh,
                VS_MODE_E1 | pc_frames_page(shown, var_s3, 0, semiTransparencyFull),
                (temp_v1_2 & 0xFF) | (temp_a0 << 8));
            xy += vs_getXY(0, 1);
        }
    }
}

#ifdef ROOD_PC
static void _renderMenuItem(vs_battle_menuItem_t* menuItem);
/* The classic look's copy of a row (pc/src/hud/hud_bridge.c: d.menu_row): the row's emit
 * (below) on a copy of its record; nothing of the live rows is written. */
void pc_mainmenu_render_row(vs_battle_menuItem_t* copy) { _renderMenuItem(copy); }

/* menu_edges (pc/src/menu_edges.h): the edge a row holds, from its resting extent; where each row rested is kept so a row sliding out is
 * drawn where it was. The classic look reads the same (lua_api_hud.cpp: a row's `edge`). */
static unsigned char _rowEdgeRested[40] __attribute__((section(".data.rood_host"))); /* (host-only memory of the layout: not game state, not snapshotted or state-compared) */
pc_view_layer pc_menu_row_edge(int id, const void* item)
{
    const vs_battle_menuItem_t* row = item;
    pc_view_layer edge;
    if (id < 0 || id >= 40) /* (a row of another array: no memory of where it rested) */
        return pc_menu_row_edge_of(row->state, row->x, row->w, row->targetPosition0, PC_LAYER_DEFAULT);
    edge = pc_menu_row_edge_of(row->state, row->x, row->w, row->targetPosition0, _rowEdgeRested[id]);
    if (row->state != menuItemStateDismiss)
        _rowEdgeRested[id] = (unsigned char)edge;
    return edge;
}

/* The hand holds the edge of the row it points at (the nearest row to it), else the extent rule on its own 16 pixels; a screen whose hand
 * points at something that is no row (the rename grid's characters) names the edge for the hand it draws (pc_menu_cursor_hold). */
static pc_view_layer _cursorHeld __attribute__((section(".data.rood_host"))); /* (host-only, set and cleared around one draw) */
void pc_menu_cursor_hold(pc_view_layer layer)
{
    _cursorHeld = layer;
}
pc_view_layer pc_menu_cursor_edge(int x, int y)
{
    const vs_battle_menuItem_t* row = vs_battle_menuItems;
    int best = -1, bestDistance = 1 << 30, i;
    if (_cursorHeld)
        return _cursorHeld;
    for (i = 0; i < 40; ++i, ++row) {
        int dx = x - row->x, dy = y - (row->y - 2), distance;
        if (row->state == 0 || row->x >= 320 || dx < -40 || dx > 30 || dy < -10 || dy > 10)
            continue;
        distance = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy) * 4;
        if (distance < bestDistance)
            best = i, bestDistance = distance;
    }
    if (best >= 0 && _rowEdgeRested[best])
        return _rowEdgeRested[best];
    return pc_menu_edge_of(x, x + 16);
}
#endif

static void _renderMenuItems(void)
{
    int i;
    vs_battle_menuItem_t* menuItem = vs_battle_menuItems;

    for (i = 0; i < 40; ++i, ++menuItem) {
        int var_v1;
        u_long* before;
        int target;
        int origin;
        int temp_a1;

        int j = menuItem->state;

        if (j == 0) {
            continue;
        }

        switch (j) {
        case 1:
            break;

        case 2:
            origin = menuItem->x;
            target = menuItem->targetPosition0;

            if (origin < target) {

                origin += 32;

                if (target < origin) {
                    origin = target;
                }
            } else {
                if (target < origin) {

                    for (j = 1; j < 16; ++j) {
                        if ((target + vs_battle_rowAnimationSteps[j]) >= origin) {
                            break;
                        }
                    }

                    origin = target + vs_battle_rowAnimationSteps[j - 1];

                    if ((target >= 155) && (menuItem->w < (320 - origin))) {

                        menuItem->w = 64 - origin;

                        if ((320 - origin) > 165) {
                            menuItem->w = 165;
                        }
                    }
                }
            }

            menuItem->x = origin;

            if (origin == target) {
                menuItem->state = 1;
            }

            break;

        case 3:
            origin = menuItem->y;
            target = menuItem->targetPosition0;

            if (origin < target) {

                for (j = 1; j < 16; ++j) {
                    if (origin >= (target - vs_battle_rowAnimationSteps[j])) {
                        break;
                    }
                }

                origin = target - vs_battle_rowAnimationSteps[j - 1];

            } else if (target < origin) {

                for (j = 1; j < 16; ++j) {
                    if ((target + vs_battle_rowAnimationSteps[j]) >= origin) {
                        break;
                    }
                }

                origin = target + vs_battle_rowAnimationSteps[j - 1];
            }

            menuItem->y = origin;

            if (origin == target) {
                menuItem->state = 1;
            }

            break;

        case 4:
            origin = menuItem->x;
            target = menuItem->targetPosition0;

            if (origin != target) {

                for (j = 1; j < 16; ++j) {
                    if ((target + vs_battle_rowAnimationSteps[j]) >= origin) {
                        break;
                    }
                }

                menuItem->x = vs_battle_rowAnimationSteps[j - 1] + target;

                if (menuItem->w < (320 - menuItem->x)) {
                    menuItem->w = (64 - menuItem->x);
                }

            } else {

                origin = menuItem->y;
                target = menuItem->targetPosition1;

                if (origin != target) {
                    for (j = 1; j < 16; ++j) {
                        if ((target + vs_battle_rowAnimationSteps[j]) >= origin) {
                            break;
                        }
                    }
                    menuItem->y = vs_battle_rowAnimationSteps[j - 1] + target;
                }

                if (menuItem->y == target) {
                    menuItem->state = 1;
                }
            }
            break;

        case 5:
            origin = menuItem->x;
            target = menuItem->targetPosition0;

            if (target < origin) {

                origin -= 32;

                if (origin < target) {
                    origin = target;
                }

                if (-menuItem->w >= origin) {
                    menuItem->state = 0;
                }

            } else {
                if (origin < target) {

                    for (j = 1; j < 16; ++j) {
                        if (origin >= (target - vs_battle_rowAnimationSteps[j])) {
                            break;
                        }
                    }

                    origin = target - vs_battle_rowAnimationSteps[j - 1];
                }
            }

            menuItem->x = origin;

            if (origin == target) {
                if (origin < 0) {
                    menuItem->state = 0;
                } else {
                    menuItem->state = 1;
                }
            }
            break;
        }

        if (vs_mainMenu_hideMenu) {
            continue;
        }

#ifdef ROOD_PC
        /* PC_CLASSIC (classic_hook.h): the row's emit (its slides stepped above), from a
         * copy of its record taken before the emit steps its gradient. */
        {
            pc_classic_menu_row pcRow;
            _Static_assert(sizeof(vs_battle_menuItem_t) == PC_CLASSIC_MENU_ITEM_BYTES, "menu item record");
            pcRow.row = menuItem;
            pcRow.id = i;
            pcRow.scroll = pcRow.first = pcRow.slots = 0;
            if (i >= 32 && _sortItemsTextBuf != NULL && _itemActionCount > 7) {
                pcRow.scroll = _itemActionListOffset, pcRow.first = 32, pcRow.slots = 7;
            } else if (i >= _subMenuRowInfo * 10 && i < _subMenuRowInfo * 10 + 10 && _itemsText != NULL
                && _subMenuRowCount > 10 - _subMenuRowInfo) {
                pcRow.scroll = _subMenuPage, pcRow.first = _subMenuRowInfo * 10, pcRow.slots = 10 - _subMenuRowInfo;
            }
            vs_battle_memcpy(pcRow.item, menuItem, sizeof pcRow.item);
            PC_CLASSIC(PC_CLASSIC_SITE_MENU_ROW, &pcRow, menuItem->x, menuItem->y,
                PC_MENU_VIEW_LAYER(pc_menu_row_edge(i, menuItem), _renderMenuItem(menuItem)));
        }
    }
}

static void _renderMenuItem(vs_battle_menuItem_t* menuItem)
{
    int var_v1;
    u_long* before;
    int origin;
    int j;
    {
#endif
        j = menuItem->max;
        before = vs_scratch_menu()->overlayOrderingTable + 8;

        if (j != 0) {
            int xy;

            if (menuItem->w == 126) {
                var_v1 = menuItem->x + 116;
                origin = var_v1 | ((menuItem->y + 1) << 0x10);
            } else {
                var_v1 = (((menuItem->x * 19) >> 4) + 96) & 0xFFFF;
                origin = var_v1 | ((menuItem->y + 1) << 0x10);
            }

            vs_mainMenu_renderIntColorDefault(j, origin, before);

            xy = origin - 30;

            vs_battle_renderTextRaw("/", xy, before);
            vs_mainMenu_renderIntColorDefault(menuItem->count, xy, before);

            if ((menuItem->y == 18) && (menuItem->x < 96)) {
                vs_mainMenu_renderIntColorDefault(
                    menuItem->itemPage, origin + 32, before);
                vs_battle_renderTextRaw("-", origin, before);
            }

        } else {

            j = menuItem->count;

            if (j != 0) {
                vs_battle_renderValue(0,
                    ((menuItem->x + menuItem->w) - 16) | ((menuItem->y + 3) << 0x10), j,
                    before);
            }
        }

        if (menuItem->x < 320) {

            if (menuItem->isScrollable != 0) {
                _renderScrollableRow(menuItem);
            } else {
                vs_battle_renderMenuItem(menuItem);
            }

            j = menuItem->outsetIcon;

            if (j != 0) {
                _renderOutsetIcon(
                    j - 1, (menuItem->x - 24) | ((menuItem->y - 3) << 0x10));
            }
        }

        j = menuItem->buttonId;

        if (j != 0) {
            vs_mainmenu_renderButton(j - 1, menuItem->x + 5, menuItem->y - 2, NULL);
        }

        j = menuItem->rowIcon;

        if (j != 0) {
            vs_mainMenu_renderMenuRowIcon(
                (menuItem->isScrollable << 0x10) | (menuItem->selected << 8) | j,
                menuItem->x, menuItem->y - 2);
        }

        j = menuItem->material;

        if (j != 0) {
            _renderItemMaterial(j - 1, (menuItem->x + 13) | ((menuItem->y - 3) << 0x10));
        }
    }
}

void vs_mainMenu_renderScreen(void)
{
    int fadeStep = vs_mainMenu_backgroundFadeStep;
#ifdef ROOD_PC
    int previousFadeStep = fadeStep;
#endif

    if (_itemsText != NULL) {
        vs_mainMenu_renderItemsList();
    }

    if (_backgroundFadeState != 0) {

        fadeStep += 2;

        if (fadeStep >= 17) {
            fadeStep = 16;
        }
    } else {
        fadeStep -= 2;

        if (fadeStep < 0) {
            fadeStep = 0;
        }
    }

#ifdef ROOD_PC
    if (pc_mainmenu_picture_hold > 0)
        --pc_mainmenu_picture_hold;
    if (_backgroundFadeState != 0 && pc_mainmenu_picture_hold != 0 && _pcFadeCovers(previousFadeStep))
        fadeStep = previousFadeStep; /* (held where it covers the field until the save's picture is taken: pc_mainmenu_still) */
#endif
    vs_mainMenu_backgroundFadeStep = fadeStep;

#ifdef ROOD_PC
    if (fadeStep != 0 || previousFadeStep != 0) {
        pc_classic_menu_background pcBackground = { fadeStep, _backgroundBrightness,
            _backgroundOtOffset, vs_main_frameBuf, -1, -1 };
        int first = pc_frame_count(), dim, open;
        _plainFadeLevels(fadeStep, &pcBackground.dim, &pcBackground.open);
        PC_CLASSIC(PC_CLASSIC_SITE_MENU_BACKGROUND, &pcBackground, 0, 0, {
            if (fadeStep != 0)
                _renderBackground(fadeStep);
        });
        if (fadeStep == 0) {
            /* The fade's last step draws nothing; its place among the draws is the background's slot, where the renderer draws the step
             * going out (a tile of no size: nothing drawn) */
            vs_battle_tileFlatItem(_backgroundSlot(), 0, 0, 0, 0);
        }
        pc_ui_menu_background_publish(first, pc_frame_count(), fadeStep, previousFadeStep, _backgroundBrightness,
            pc_menu_fade_levels != NULL && pc_menu_fade_levels(0, &dim, &open));
        _coverViewBehindPicture(fadeStep, pcBackground.dim);
    }
#else
    if (fadeStep != 0)
        _renderBackground(fadeStep);
#endif

    if (vs_battle_shortcutInvoked == 0) {
        _renderMenuCommand();
    }

    if (vs_battle_menuItems != 0) {
        _renderMenuItems();
    }

    _renderAbilityCost();
    vs_mainMenu_drawClassAffinityType(0);
    vs_mainMenu_renderEquipStats(0);
    vs_mainMenu_renderDpPpBars(0);
}
