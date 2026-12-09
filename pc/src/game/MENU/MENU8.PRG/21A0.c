#ifdef ROOD_PC
#include "pc/src/draw_items.h"
#include "pc/src/widescreen.h"
#endif
#include "21A0.h"
#include "pc/src/game/SLUS_010.40/main.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/573B8.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/game/MENU/MAINMENU.PRG/C48.h"
#include "pc/src/game/MENU/MAINMENU.PRG/2D10.h"
#include "pc/src/game/MENU/MAINMENU.PRG/58EC.h"
#include "build/assets/MENU/MENU8.PRG/rename.h"
#include "vs_string.h"
#include "gpu.h"
#include "pc/src/game/menuItem.h"
#include "pc/src/game/spriteItem.h"
#include <libetc.h>
#ifdef ROOD_PC
#include "pc/src/classic/classic_hook.h"
#include "pc/src/disc_text.h"
#endif

static u_char weaponId;
static char _1 __attribute__((unused));
static char _showRenameInterface;
static u_char _animStep;
static char _2[2] __attribute__((unused));
static char* _charTable;
static char _3[8] __attribute__((unused));
static char _stringBuf[20];

// Purpose unclear.
static char vs_menu_renameNavIconPulseRequest = 0;

/**
 * Manages character insertion and deletion.
 */
static int _insertDeleteHandler(int bufPos)
{
    int previousPos;
    int i;

    vs_menu_renameNavIconPulseRequest = 1;
    previousPos = bufPos;

    if (vs_main_buttonRepeat & PADRup) {

        vs_battle_playMenuChangeSfx();

        for (i = 19; bufPos < i; --i) {
            _stringBuf[i] = _stringBuf[i - 1];
        }

        _stringBuf[bufPos] = vs_char_space;

    } else if (vs_main_buttonRepeat & PADRleft) {

        vs_battle_playMenuChangeSfx();

        for (i = bufPos; i < 19; ++i) {
            _stringBuf[i] = _stringBuf[i + 1];
        }

        _stringBuf[19] = vs_char_space;

    } else if ((vs_main_buttonsState & (PADL1 | PADR1)) != (PADL1 | PADR1)) {

        if (vs_main_buttonRepeat & PADL1) {
            if (bufPos == 0) {
                if (vs_main_buttonsPressed.all & PADL1) {
                    bufPos = 19;
                }
            } else {
                --bufPos;
            }
        }

        if (vs_main_buttonRepeat & PADR1) {
            if (bufPos == 19) {
                if (vs_main_buttonsPressed.all & PADR1) {
                    bufPos = 0;
                }
            } else {
                ++bufPos;
            }
        }
    }

    if (bufPos != previousPos) {
        vs_battle_playMenuChangeSfx();
    }

    return bufPos;
}

/**
 * Copies the current name buffer, trimming spaces from the end.
 *
 * @return 1 if the final string is empty, 0 otherwise.
 */
static int _copyNormalizedString(char* stringBuf)
{
    int pos;
    int i;

    for (pos = 0, i = 0; i < 20; ++pos, ++i) {
        if (_stringBuf[i] == vs_char_terminator) {
            break;
        }
        stringBuf[pos] = _stringBuf[i];
    }

    stringBuf[pos--] = vs_char_terminator;

    while (stringBuf[pos] == vs_char_space) {
        stringBuf[pos--] = vs_char_terminator;
        if (pos < 0) {
            return 1;
        }
    }

    pos += 2;

    while (pos < 24) {
        stringBuf[pos++] = vs_char_zero;
    }

    return 0;
}

static char _nameNavIconAnim = 0;
static u_char _selectedControllerAction = 0;
static u_short _renderRenameMenuStrings[] = {
#include "build/assets/MENU/MENU8.PRG/rename.vsString"
};
PC_DISC_TEXT(_renderRenameMenuStrings, "MENU/MENU8.PRG/rename");

/**
 * Renders all UI elements.
 *
 * @param xOffset Used during animation, 0 normally.
 */
static void _renderRenameMenu(int xOffset)
{
    static int _backgroundHexCoords[] = { vs_getXY(216, 72), vs_getXY(142, 180),
        vs_getXY(112, 72), vs_getXY(112, 224), vs_getXY(216, 72), vs_getXY(216, 224),
        vs_getXY(142, 180), vs_getXY(112, 224), vs_getXY(216, 72), vs_getXY(290, 180),
        vs_getXY(216, 224), vs_getXY(320, 224), vs_getXY(216, 72), vs_getXY(320, 72),
        vs_getXY(290, 180), vs_getXY(320, 224) };

    static char namePlaceHolder[] = { vs_char_terminator, vs_char_terminator,
        vs_char_terminator, vs_char_terminator };
    static char _controllerActionAnimationCounters[8] = { 0 };
    // Seemingly no purpose, perhaps an unimplemented animation
    static char vs_menu_renameUnusedFrameCycle = 0;

    int x;
    int y;
    int j;
    int i;
    char* commandString;
    u_long* prim;
    int counter;

#ifdef ROOD_PC
    /* PC_CLASSIC (classic_hook.h): the grid, from its slide, the command bars' fades
     * (as the loop below reads them), the arrows' light and step (as the block below
     * steps them), the name and the game's words. The function runs as it is. */
    pc_classic_rename_grid pcGrid;
    void* pcGridFirst = vs_scratch_menu()->primitiveCursor;
    int pcGridItems = pc_frame_count();
    /* (zeroed: the words' tails too; the record is kept) */
    __builtin_memset(&pcGrid, 0, sizeof pcGrid);
    {
        int k;
        int anim = _nameNavIconAnim;
        commandString = (char*)(_renderRenameMenuStrings + VS_rename_OFFSET_charTable);
        pcGrid.x_offset = xOffset;
        for (k = 1; k < 5; ++k) {
            pcGrid.fade[k - 1] = k == _selectedControllerAction
                                   ? 8
                                   : _controllerActionAnimationCounters[k];
        }
        pcGrid.lit = (vs_menu_renameNavIconPulseRequest != 0) || (anim != 11);
        if (pcGrid.lit && ++anim > 11) {
            anim = 0;
        }
        pcGrid.step = anim >> 2;
        for (k = 0; k < 20; ++k) {
            pcGrid.name[k] = _stringBuf[k];
        }
        for (k = 0; k < 4; ++k) {
            char* word = (char*)&_renderRenameMenuStrings
                [_renderRenameMenuStrings[VS_rename_INDEX_insert - k]];
            for (j = 0; j < 15 && word[j] != vs_char_terminator; ++j) {
                pcGrid.commands[k][j] = word[j];
            }
            pcGrid.commands[k][j] = vs_char_terminator;
        }
        for (k = 0; k < 9 * 15; ++k) {
            pcGrid.table[k / 15][k % 15] = commandString[k];
        }
    }
#endif

    PC_MENU_VIEW_LAYER(PC_LAYER_MENU_LEFT, { /* (the commands hold the left edge: the buttons, the pad, the bars, their words) */
        vs_mainmenu_renderButton(buttonIdCross, (-xOffset + 16), 50, 0);
        vs_mainmenu_renderButton(buttonIdSquare, (-xOffset + 16), 66, 0);
        vs_mainmenu_renderButton(buttonIdTriangle, (-xOffset + 16), 82, 0);
        vs_battle_spriteItem(NULL, 128, ((-xOffset + 16) & 0xFFFF) | (34 << 16), vs_getWH(16, 16), VS_SPRITE_PAGE,
            vs_getUV0Clut(176, 112, 944, 223));
    });

    _controllerActionAnimationCounters[_selectedControllerAction] = 8;
    _selectedControllerAction = 0;

    PC_MENU_VIEW_LAYER(PC_LAYER_MENU_LEFT, {
    for (i = 1; i < 5; ++i) {

        counter = _controllerActionAnimationCounters[i];

        if (_controllerActionAnimationCounters[i] != 0) {
            --_controllerActionAnimationCounters[i];
        }

        x = vs_battle_uiGradientStop(8 - counter, 0, 128);
        y = vs_battle_uiGradientStop(counter, 0, 128);

        for (j = 0; j < 12; ++j) {
            int v1 = j - 96;

            vs_menu_line_g(-1, vs_getTpage(0, 0, 0, 0, 1), vs_getTpage(0, 0, 0, 0, 0), 0, x,
                ((-xOffset) & 0xFFFF) | (j + 20 + i * 16) << 16, y,
                ((-xOffset - v1) & 0xFFFF) | (j + 20 + i * 16) << 16);
        }
    }

    vs_battle_setFontStyle(4);

    for (i = 0; i < 4; ++i) {

        commandString = (char*)&_renderRenameMenuStrings
            [_renderRenameMenuStrings[VS_rename_INDEX_insert - i]];
        x = 40;

        while ((j = *commandString++) != vs_char_terminator) {
            vs_battle_printVariableWidthFontChar(
                j, x - xOffset, 84 - (i * 16), vs_scratch_menu()->orderingTable - 0x14);

            x += 6;
        }
    }
    });

#ifdef ROOD_PC
    int pcGridRight = pc_frame_count();
    pc_frame_ui_slide(pcGridItems, pcGridRight, PC_UI_MOTION_RENAME_COMMANDS, -xOffset, 0);
#endif
    vs_battle_setMenuItem(29, xOffset + 156, 48, 164, 0, namePlaceHolder)->selected = 1;

    PC_MENU_VIEW_LAYER(PC_LAYER_MENU_RIGHT, { /* (the name, the grid and its background hold the right edge, as the name's row does) */
    for (j = 0; j < 20; ++j) {
        counter = _stringBuf[j];

        if (counter != vs_char_space) {

            int new_var3 = (j * 6 + 0xA2);

            vs_battle_printVariableWidthFontChar(
                counter, xOffset + new_var3, 0x30, vs_scratch_menu()->overlayOrderingTable - 8);
        }
    }
    });

    if (xOffset == 0) {
        int color = vs_getRGB888(64, 64, 64);
        x = 0x37F9;

        if ((vs_menu_renameNavIconPulseRequest != 0) || (_nameNavIconAnim != 11)) {

            color = vs_getRGB888(128, 128, 128);
            ++_nameNavIconAnim;
            --x;

            if (_nameNavIconAnim > 11) {
                _nameNavIconAnim = 0;
            }
        }

        vs_menu_renameNavIconPulseRequest = 0;
        j = (_nameNavIconAnim >> 2);

        PC_MENU_VIEW_LAYER(PC_LAYER_MENU_RIGHT, {
        vs_battle_renderTextRawColor("1", vs_getXY(152, 51), color, 0);
        vs_battle_renderTextRawColor("L", vs_getXY(146, 51), color, 0);
        vs_battle_spriteItem(NULL, 128, (136 - j) | (48 << 16), vs_getWH(16, 16), VS_SPRITE_PAGE,
            (x << 0x10) | vs_getUV(0, 48));
        vs_battle_renderTextRawColor("1", vs_getXY(292, 51), color, 0);
        vs_battle_renderTextRawColor("R", vs_getXY(286, 51), color, 0);
        vs_battle_spriteItem(NULL, 128, (j + 296) | (48 << 16), vs_getWH(16, 16), VS_SPRITE_PAGE,
            (x << 0x10) | vs_getUV(16, 48));

        vs_menu_g4(-16, vs_getTpage(0, 0, 0, 0, 1), 0, vs_getRGB0(primPolyG4, 0, 0, 0), vs_getRGB888(208, 0, 30), 0,
            vs_getRGB888(232, 0, 32), 0xC0A080, vs_getRGB888(232, 0, 46), 0, vs_getRGB888(0, 1, 30));
        });

        if (++vs_menu_renameUnusedFrameCycle >= 12) {
            vs_menu_renameUnusedFrameCycle = 0;
        }
    }

    commandString = (char*)(_renderRenameMenuStrings + VS_rename_OFFSET_charTable);

    PC_MENU_VIEW_LAYER(PC_LAYER_MENU_RIGHT, {
    for (i = 0; i < 9; ++i) {
        for (j = 0; j < 14; ++j) {

            int temp_s8 = (xOffset + 0x82);

            vs_battle_printVariableWidthFontChar(commandString[i * 15 + j],
                temp_s8 + j * 12, (i * 16) + 78, vs_scratch_menu()->overlayOrderingTable - 8);
        }
    }

    for (j = 0; j < 16; j += 4) {
        vs_menu_g4(-1, vs_getTpage(0, 0, 0, 0, 1), 0, vs_getRGB0(primPolyG4, 0, 65, 107), xOffset + _backgroundHexCoords[j],
            vs_getRGB888(0, 5, 51), xOffset + _backgroundHexCoords[j + 1], vs_getRGB888(0, 5, 51),
            xOffset + _backgroundHexCoords[j + 2], vs_getRGB888(0, 5, 51), xOffset + _backgroundHexCoords[j + 3]);
    }
    });
#ifdef ROOD_PC
    pc_frame_ui_slide(pcGridRight, pc_frame_count(), PC_UI_MOTION_RENAME_GRID, xOffset, 0);
    if (pc_classic_site) {
        pc_frame_site(pcGridItems, pc_frame_count()); /* (its draw items too) */
        pc_classic_site(PC_CLASSIC_SITE_RENAME_GRID, &pcGrid, 0, 0, pcGridFirst,
            vs_scratch_menu()->primitiveCursor);
    }
#endif
}

/**
 * Draws the cursor box at the specified location.
 */
static void _highlightSelection(int x, int y, int w, int h)
{
#ifdef ROOD_PC
    /* PC_CLASSIC (classic_hook.h): the box, from its place and size. */
    pc_classic_rename_box pcBox = { x, y, w, h };
    void* pcBoxFirst = vs_scratch_menu()->primitiveCursor;
    int pcBoxItems = pc_frame_count();
#endif

    PC_MENU_VIEW_LAYER(PC_LAYER_MENU_RIGHT, /* (the grid's and the name's boxes hold the grid's edge) */
        vs_menu_g4(-16, vs_getTpage(0, 0, 0, semiTransparencyFull, ditheringOn), 1,
            vs_getRGB0(primPolyG4SemiTrans, 128, 160, 192), (x | (y << 16)), 0, (x + w) | (y << 16), 0, x | ((y + h) << 16),
            vs_getRGB888(128, 160, 192), (x + w) | ((y + h) << 16)));
#ifdef ROOD_PC
    if (pc_classic_site) {
        pc_frame_site(pcBoxItems, pc_frame_count());
        pc_classic_site(PC_CLASSIC_SITE_RENAME_BOX, &pcBox, 0, 0, pcBoxFirst,
            vs_scratch_menu()->primitiveCursor);
    }
#endif
}

/**
 * Highlights the currently selected character.
 *
 * @return The new cursor animation state.
 */
static int _highlightCharSelection(int cursorState, int column, int row)
{
    int x;
    int y;

    x = column * 12;
    y = row * 16;

    _highlightSelection(x + 128, y + 76, 10, 18);

#ifdef ROOD_PC
    pc_menu_cursor_hold(PC_LAYER_MENU_RIGHT); /* (the hand in the grid points at no row: it holds the grid's edge) */
    cursorState = vs_mainMenu_renderCursor(cursorState, (x + 112) | ((y + 66) << 16));
    pc_menu_cursor_hold(PC_LAYER_DEFAULT);
    return cursorState;
#else
    return vs_mainMenu_renderCursor(cursorState, (x + 112) | ((y + 66) << 16));
#endif
}

/**
 * Manages input during the confirmation screen.
 *
 * @return Positive row if selected, 0 otherwise.
 */
static int _confirmationScreen(int init)
{
    static char cursorState = 0;
    static int _0[] __attribute__((unused)) = { 0x01002AFA, 0x00E79CF1 }; // Junk string?

    static char state;
    static char selectedRow;
    static char _1[14] __attribute__((unused));

    int i;

    if (init != 0) {
        selectedRow = 0;
        state = 0;
    }

    switch (state) {
    case 0:
    case 1:
    case 2: {
        vs_battle_menuItem_t* menuItem =
            vs_battle_setMenuItem(state + 20, 320, (state * 16) + 128, 0x7E, 0,
                (char*)&_renderRenameMenuStrings
                    [_renderRenameMenuStrings[state + VS_rename_INDEX_optionYes]]);
        menuItem->state = 2;
        menuItem->targetPosition0 = 194;
        ++state;
        break;
    }

    case 3:
        state += vs_mainmenu_ready();
        break;

    case 4:
        for (i = 0; i < 3; ++i) {
            vs_battle_getMenuItem(i + 20)->selected = (selectedRow ^ i) == 0;
        }

        if (vs_main_buttonsPressed.all & (PADRright | PADRdown)) {

            for (i = 0; i < 3; ++i) {
                vs_mainMenu_menuItemFlyoutRight(i + 20);
            }

            if (vs_main_buttonsPressed.all & PADRdown) {
                selectedRow = 1;
            }

            return selectedRow + 1;
        }

        i = selectedRow;

        if (vs_main_buttonRepeat & PADLup) {
            i += 2;
        }

        if (vs_main_buttonRepeat & PADLdown) {
            ++i;
        }

        if (i >= 3) {
            i -= 3;
        }

        if (i != selectedRow) {
            vs_battle_playMenuChangeSfx();
            selectedRow = i;
        }

        cursorState = vs_battle_drawCursor(cursorState, i + 7);
        break;
    }
    return 0;
}

/**
 * Used both when selecting the controller buttons with the cursor,
 * and when selecting the row on the confirmation screen.
 */
static void _updateMenuSelection(int row)
{
    int i;

    if (row < 4) {
        _selectedControllerAction = row + 1;
    }

    for (i = 4; i < 9; ++i) {
        vs_battle_getMenuItem(i + 29)->selected = i == row;
    }
}

/**
 * Input handling for the rename screen.
 *
 * @return 1 if the rename is complete or cancelled, 0 otherwise.
 */
static int _renameMenuInput(int initialize)
{
    enum state {
        init,
        state1,
        state2,
        leaveRenameScreen,
        initConfirmationScreen,
        confirmationScreen,
        returnToRenameScreen
    };

    static char _nameBuffer[24];
    static char state;
    static char _cursorAnimState;
    static char _charTableColumn;
    static char _charTableRow;
    static u_char currentPos;
    static char vs_menu_renameUnusedEditorFlag __attribute__((unused));
    int selectedRow;
    int var_a1;
    int var_s1;
    vs_main_inventoryWeapon* weapon;

    if (initialize != 0) {
        _charTableColumn = 0;
        _charTableRow = 0;
        currentPos = 0;
        vs_menu_renameUnusedEditorFlag = 0;
        _cursorAnimState = 8;
        state = init;

        return 0;
    }

    switch (state) {
    case init:
        // _cursorAnimState miused as a delay
        if (_cursorAnimState != 0) {
            --_cursorAnimState;
        } else {
            state = 2;
        }
        break;

    case 1:
        currentPos = _insertDeleteHandler(currentPos);

        if (vs_main_buttonsPressed.all & PADstart) {
            vs_battle_playMenuSelectSfx();
            _updateMenuSelection(255);

            state = leaveRenameScreen;
            break;
        }

        if (vs_main_buttonRepeat & (1 << 6)) {
            vs_battle_playMenuChangeSfx();

            if (currentPos != 0) {

                --currentPos;

                for (var_s1 = currentPos; var_s1 < 19; ++var_s1) {
                    _stringBuf[var_s1] = _stringBuf[var_s1 + 1];
                }

                _stringBuf[19] = 0x8F;
            }
        }

        var_s1 = _charTableRow;

        if (vs_main_buttonsPressed.all & (1 << 13)) {

            vs_battle_playMenuChangeSfx();
            _updateMenuSelection(255);

            if (var_s1 == 3) {
                var_s1 = 1;
            } else {
                var_s1 = 0;
            }

            _charTableRow = var_s1;
            state = 2;

            break;
        }

        if (vs_main_buttonsPressed.all & (1 << 5)) {

            switch (var_s1) {
            case 0:
                vs_battle_playMenuSelectSfx();
                _updateMenuSelection(255);
                state = 3;
                break;

            case 1:
                if (currentPos != 0) {

                    --currentPos;

                    for (var_a1 = currentPos; var_a1 < 19; ++var_a1) {
                        _stringBuf[var_a1] = _stringBuf[var_a1 + 1];
                    }

                    _stringBuf[19] = vs_char_space;
                }

                break;

            case 2:
                for (var_a1 = currentPos; var_a1 < 0x13; ++var_a1) {
                    _stringBuf[var_a1] = _stringBuf[var_a1 + 1];
                }

                _stringBuf[19] = vs_char_space;
                break;

            case 3:
                for (var_a1 = 0x13; currentPos < var_a1; --var_a1) {
                    _stringBuf[var_a1] = _stringBuf[var_a1 - 1];
                }

                _stringBuf[currentPos] = vs_char_space;
                break;
            }

            if (state != 1) {
                break;
            }

            vs_battle_playMenuChangeSfx();
        }

        if (vs_main_buttonRepeat & (1 << 12)) {
            if (var_s1 == 0) {
                if (vs_main_buttonsPressed.all & (1 << 12)) {
                    var_s1 = 3;
                }
            } else {
                --var_s1;
            }
        }

        if (vs_main_buttonRepeat & (1 << 14)) {
            if (var_s1 == 3) {
                if (vs_main_buttonsPressed.all & (1 << 14)) {
                    var_s1 = 0;
                }
            } else {
                ++var_s1;
            }
        }

        if (var_s1 != _charTableRow) {
            vs_battle_playMenuChangeSfx();
            _charTableRow = var_s1;
        }

        _updateMenuSelection(var_s1);

        _cursorAnimState =
            vs_mainMenu_renderCursor(_cursorAnimState, ((var_s1 * 16) + 28) << 16);
        break;

    case 2:
        currentPos = _insertDeleteHandler(currentPos);

        if (vs_main_buttonsPressed.all & (1 << 11)) {
            vs_battle_playMenuSelectSfx();
            state = 3;
            break;
        }

        if (vs_main_buttonsPressed.all & (1 << 5)) {

            vs_battle_playMenuChangeSfx();

            var_s1 = _charTable[_charTableColumn + (_charTableRow * 15)];
            _stringBuf[currentPos] = var_s1;

            if (currentPos < 19) {
                ++currentPos;
            }
        }

        if (vs_main_buttonRepeat & (1 << 6)) {

            vs_battle_playMenuChangeSfx();

            if (currentPos != 0) {
                --currentPos;
                for (var_s1 = currentPos; var_s1 < 19; ++var_s1) {
                    _stringBuf[var_s1] = _stringBuf[var_s1 + 1];
                }

                _stringBuf[19] = vs_char_space;
            }
        }

        var_a1 = _charTableColumn + (_charTableRow * 14);

        if (vs_main_buttonRepeat & (1 << 12)) {
            if (_charTableRow != 0) {
                --_charTableRow;
            } else if (vs_main_buttonsPressed.all & (1 << 12)) {
                _charTableRow = 8;
            }
        }

        if (vs_main_buttonRepeat & (1 << 14)) {
            if (_charTableRow == 8) {
                if (vs_main_buttonsPressed.all & (1 << 14)) {
                    _charTableRow = state != 2;
                }
            } else {
                ++_charTableRow;
            }
        }

        if (vs_main_buttonRepeat & (1 << 15)) {
            if (_charTableColumn == 0) {
                if (vs_main_buttonsPressed.all & (1 << 15)) {

                    vs_battle_playMenuChangeSfx();

                    if (_charTableRow == 0) {
                        _charTableRow = 2;
                    } else {
                        _charTableRow = 3;
                    }

                    state = 1;
                    break;
                }
            } else {
                --_charTableColumn;
            }
        }

        if (vs_main_buttonRepeat & (1 << 13)) {
            if (_charTableColumn == 13) {
                if (vs_main_buttonsPressed.all & (1 << 13)) {
                    _charTableColumn = 0;
                }
            } else {
                ++_charTableColumn;
            }
        }

        if (var_a1 != (_charTableColumn + (_charTableRow * 14))) {
            vs_battle_playMenuChangeSfx();
        }

        break;

    case leaveRenameScreen:
        _updateMenuSelection(0);

        _showRenameInterface = 0;
        state = initConfirmationScreen;
        break;

    case initConfirmationScreen:
        if (_animStep != 10) {
            break;
        }

        if (_copyNormalizedString(_nameBuffer) != 0) {
            vs_battle_rMemcpy(_nameBuffer,
                vs_mainMenu_itemNames
                    + vs_main_inventory
                        .blades[vs_main_inventory.weapons[weaponId].blade - 1]
                        .id,
                0x18);
        }

        vs_battle_initInformationTextBox(1);

        vs_battle_stringContext.strings[0] = _nameBuffer;

        vs_battle_printf(vs_battle_stringBuf,
            (char*)(_renderRenameMenuStrings + VS_rename_OFFSET_confirmPrompt));

        vs_mainmenu_setInformationMessage(vs_battle_stringBuf);
        _confirmationScreen(1);

        state = confirmationScreen;
        break;

    case confirmationScreen:
        selectedRow = _confirmationScreen(0);

        if (selectedRow == 0) {
            break;
        }

        vs_battle_dismissTextBox(7);

        if (selectedRow == 2) {
            vs_battle_playMenuLeaveSfx();
            _showRenameInterface = 1;
            state = returnToRenameScreen;
            break;
        }

        weapon = &vs_main_inventory.weapons[weaponId];

        if (selectedRow == 1) {
            vs_main_playSfxDefault(0x7E, 0xD);
            vs_battle_rMemcpy(weapon->name, _nameBuffer, sizeof _nameBuffer);

            if (weapon->isEquipped != 0) {
                vs_battle_equipWeapon(weapon);
            }
        } else {
            vs_battle_playMenuLeaveSfx();

            if (weapon->name[0] == vs_char_terminator) {
                vs_battle_rMemcpy(weapon->name,
                    vs_mainMenu_itemNames
                        + vs_main_inventory.blades[weapon->blade - 1].id,
                    sizeof weapon->name);
            }
        }

        return 1;

    case returnToRenameScreen:
        if (_animStep == 0) {
            _charTableColumn = 0;
            _charTableRow = 0;
            state = 2;
        }
        break;
    }

    if (state == 2) {
        _cursorAnimState =
            _highlightCharSelection(_cursorAnimState, _charTableColumn, _charTableRow);
    }

    if (((state - 1)) < 2U) {
        _highlightSelection((currentPos * 6) + 161, 48, 8, 12);
    }

    return 0;
}

/**
 * Module entrypoint.
 *
 * @return Always 0, no handling for terminating main menu.
 */
int vs_menu8_execRename(char* state)
{
    int i;
    int currentState;
    char* var_v1;
    char* var_v0;
    int v1;

    currentState = *state;

    switch (*state) {
    case 0:
        weaponId = vs_battle_stringBuf[1];
        _charTable = (char*)(_renderRenameMenuStrings + VS_rename_OFFSET_charTable);

        vs_mainMenu_dismissInformationBox();

        v1 = vs_char_space;
        i = 19;
        var_v0 = &_stringBuf[i];

        for (; i >= 0; --i) {
            *var_v0-- = v1;
        }

        if (vs_battle_stringBuf[0] == 1) {
            var_v1 = vs_main_inventory.weapons[weaponId].name;
            for (i = 0; i < 20; ++i) {
                int c = *var_v1++;
                if (c == vs_char_terminator) {
                    break;
                } else if (c == vs_char_space) {
                    continue;
                } else if (c == vs_char_spacing) {
                    ++var_v1;
                } else {
                    _stringBuf[i] = c;
                }
            }
        }

        _showRenameInterface = 0;
        _animStep = 10;
        *state = 1;
        break;

    case 1:
        _renameMenuInput(1);

        _showRenameInterface = 1;
        *state = 2;
        break;

    case 2:
        if (_renameMenuInput(0) != 0) {
            vs_mainMenu_menuItemFlyoutRight(0xA);
            vs_mainMenu_menuItemFlyoutLeft(0);
            vs_mainMenu_initInformationBox();

            *state = 3;
        }
        break;

    case 3:
        if (_animStep == 10) {
            *state = 0;
            vs_battle_menuState.currentMenu = 13;
        }

        break;
    }

    if (_showRenameInterface != 0) {
        if (_animStep != 0) {
            --_animStep;
        }
#ifdef ROOD_PC
        int pcSlideFirst = pc_frame_count(); /* the rename panel slides while its offset is not 0 */
        _renderRenameMenu(vs_battle_rowAnimationSteps[_animStep]);
        if (vs_battle_rowAnimationSteps[_animStep] != 0)
            pc_frame_view_layer(pcSlideFirst, PC_LAYER_SLIDING_MENU);
#else
        _renderRenameMenu(vs_battle_rowAnimationSteps[_animStep]);
#endif
    } else if (_animStep < 10) {
        ++_animStep;
#ifdef ROOD_PC
        int pcSlideFirst = pc_frame_count();
        _renderRenameMenu(_animStep << 5);
        pc_frame_view_layer(pcSlideFirst, PC_LAYER_SLIDING_MENU);
#else
        _renderRenameMenu(_animStep << 5);
#endif
    }

    return 0;
}
