#include "pc/src/fixed_angle.h"
#include "4D8.h"
#ifdef ROOD_PC
#include "pc/src/psx_types.h"
#include "pc/src/snapshot.h"
#include "pc/src/draw_items.h"
#include "pc/src/widescreen.h"
#include "pc/src/gte_value.h"
#include "pc/src/ui/map_frame.h"
#endif
#include "pc/src/game/SLUS_010.40/main.h"
#include "pc/src/game/SLUS_010.40/31724.h"
#include "pc/src/game/SLUS_010.40/32154.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/2EA3C.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/573B8.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/game/MENU/MAINMENU.PRG/C48.h"
#include "pc/src/game/MENU/MAINMENU.PRG/2D10.h"
#include "pc/src/game/MENU/MAINMENU.PRG/58EC.h"
#include "build/assets/MENU/MENU5.PRG/mapNames.h"
#include "build/assets/MENU/MENU5.PRG/connectingMaps.h"
#include "build/assets/MENU/MENU5.PRG/doors.h"
#include "build/assets/MENU/MENU5.PRG/paling.h"
#include "build/src/include/lbas.h"
#include "build/src/include/asset_ids.h"
#include "gpu.h"
#include "pc/src/game/interfaceImages.h"
#include "pc/src/game/menuItem.h"
#include "pc/src/game/spriteItem.h"
#include <libetc.h>
#include <abs.h>
#ifdef ROOD_PC
#include "pc/src/classic/classic_hook.h"
#endif

/* Map panning on both axes, inverted by the PC port's setting qol_map_invert
 * (project_settings.cpp); the original's directions in the PS1 build. */
#ifdef ROOD_PC
extern int pc_qol_map_invert;
#define MAP_PAN_INVERT pc_qol_map_invert
#else
#define MAP_PAN_INVERT 0
#endif
#define MAP_PAN_STEP (MAP_PAN_INVERT ? -4 : 4)

static int _loadArmFile(void);
static int _menuManager(void);
/* A room's data: its offset is from the scene's start. */
#define vs_battle_roomDataOf(scene, room) ((void*)((char*)(scene) + (room)->dataOffset))
static void _snapMapToRoom(vs_battle_scene* scene, int roomId);
static void _scaleRoomVertices(vs_battle_scene* scene, int factor);
static int _getCurrentRoomIndex(vs_battle_scene* scene);
static void _updateRoomIndex(int searchForward);
static void _setCenterpoint(vs_battle_scene* scene, int roomId);
static void _smoothMapToCenterpoint(vs_battle_scene* scene);
static void _renderScreen(void);
static void _setCamera(void);
static int _mapSelectionMenu(int arg0);
static void _renderMap(vs_battle_scene* arg0);
static int _renderRoom(int arg0, void* arg1, int arg2, int arg3);
static void _buildYawMatrix(MATRIX* arg0, short arg1);
static void _buildPitchMatrix(MATRIX* arg0, short arg1);
static void _darkenBackground(void);
static void _applyPalingScreenEffect(void);

#ifdef ROOD_PC
/* Modern menus, the native Map frame (pc/src/ui/map_bridge.c, map_frame.h):
 * with ui_menus modern the shell's Map row opens this screen as before and
 * the shell draws its chrome around the game's own 3D map. _pcFramed is
 * latched at the start of a run (state 3) and is 0 on the original path,
 * where every hook below falls through to the original statements. */
static int _pcFramed;
/* The map's presenter (classic_hook.h pc_classic_map_rooms): how many times the room vertices jumped (a snap to a room, the scale): a host
 * count, not the game's state. */
static int _pcEpoch __attribute__((section(".data.rood_host")));
static int _pcRun;
/* the bridge lost the frame with the list open: MENU5's own list starts */
static int _pcListLost;
static int _pcFramedNow(void);
static int _pcMapSelection(void);
static u_short* _pcPalingText; /* _renderScreen's _paling, for the frame's header */
static void _pcPublish(void);
static void _pcPublishMap(vs_battle_scene* scene);
static int _pcApply(int phase, int padActive);
static void _pcListOpen(void);
static void _pcSetRoom(int roomIndex);
#endif

/**
 * Renders the map controls based on availability.
 */
static void _drawUIControls(void);

/**
 * Unclear special rendering.
 */
static void vs_menu_mapDrawDoorStateMarker(int x, int y, int arg2);

/**
 * Prepends a line to the ot at the top of the scratch memory.
 */
static void _insertLine(int x0, int y0, int x1, int y1);

/**
 * Renders the rotated compass.
 */
static void _renderCompass(int x, int y, int angle);

/**
 * Used to render the compass elements.
 */
static void _computeRotatedRect(int x, int y, int w, int h, int angle);

/**
 * Adds a label to the label list.
 *
 * @param type 0 == door, 1 == connecting map.
 */
static void _addMapLabel(int x, int y, int type, int doorId);

/**
 * Enumerates and renders the map label list.
 */
static void renderMapLabels(void);

/**
 * Some sort of flag retrieval, related to vs_menu_mapDrawDoorStateMarker.
 */
static int vs_menu_mapShouldDrawDoorStateMarker(int arg0, int arg1, int arg2);

/**
 * Renders icons that require size control, unlike _renderDefaultIcon.
 */
static void _renderIcon(int id, int x, int y);

/**
 * Sets or clears the action at the top of the menu.
 */
static void _setNextAction(int display)
{
    if (display != 0) {
        vs_mainMenu_setMenuCommand(menuActionMenu);
        vs_mainMenu_hideMenu = 0;
        return;
    }

    vs_mainMenu_setMenuCommand(menuActionNone);
    vs_mainMenu_hideMenu = 1;
}

/**
 * Renders icon from default texpage. In practice only used with
 * Ashley's current position icon == 0.
 */
static void _renderDefaultIcon(int id, int xy, int brightness, u_long* nextPrim)
{
    /* (its colour: the brightness word, a full colour as the map's icon sets it) */
    vs_battle_spriteColor(vs_battle_spriteItem(nextPrim, 128, xy, vs_getWH(16, 16), VS_SPRITE_PAGE,
                              ((id + 4) << 4) | (vs_fontClut(2, 16, 0) << 16) | 0x8000),
        (int)brightness, 0);
}

static int _currentMapRow = -1;

/**
 * Sets up the map selection menu.
 *
 * @param currentMap Packed value:
 *
 * - Bits 0-6: Current map ID
 *
 * - Bit 7: Disables highlighting the current map
 */
static void _configureMapMenu(int rowCount, int currentMap, char* menuText[])
{
    int rowTypes[rowCount];
    int i;
    int cursorMemory;

    if (_currentMapRow == -1) {
        _currentMapRow = currentMap;
    }

    for (i = 0; i < rowCount; ++i) {
        rowTypes[i] = 0;
    }

    if (!(currentMap & 0x80)) {
        if (_currentMapRow < rowCount) {
            rowTypes[_currentMapRow] |= 4;
        }
    }

    currentMap &= 0x7F;

    if ((rowCount < 9) || (currentMap < 8)) {
        vs_menu_frameworkMenuMemory.cursorMemories[0] = currentMap;
        vs_menu_frameworkMenuMemory.cursorMemories[1] = 0;
    } else if (currentMap >= (rowCount - 8)) {
        vs_menu_frameworkMenuMemory.cursorMemories[0] = currentMap - (rowCount - 9);
        vs_menu_frameworkMenuMemory.cursorMemories[1] = rowCount - 9;
    } else {
        vs_menu_frameworkMenuMemory.cursorMemories[0] = 4;
        vs_menu_frameworkMenuMemory.cursorMemories[1] = currentMap - 4;
    }

    cursorMemory = vs_main_settings.cursorMemory;
    vs_main_settings.cursorMemory = 1;

    vs_mainmenu_setMenuRows(rowCount, 256, menuText, rowTypes);

    vs_main_settings.cursorMemory = cursorMemory;
}

/**
 * Processes user input in the map selection menu.
 *
 * @return Negative if user cancels, or the selected row.
 */
static int _mapSelection(void)
{
    int row = vs_mainmenu_getSelectedRow();

    if (row < -1) {
        vs_mainMenu_clearMenuExcept(5);
    } else if (row >= 0) {
        vs_mainMenu_flyoutMenuRightAndHoistSelection(vs_menu_frameworkMenuMemory.cursorMemories[0], 1);
    }

    return row;
}

void _setMenuItemMapName(char* mapName, char fontColor)
{
    vs_battle_menuItem_t* menuItem = vs_battle_setMenuItem(10, 320, 34, 0x8C, 8, mapName);

    menuItem->state = 2;
    menuItem->targetPosition0 = 0xB4;
    menuItem->selected = 1;
    menuItem->fontColor = fontColor;
}

/**
 * Clears all rows except the title, unused.
 */
static void _clearMenu(void) __attribute__((unused));
static void _clearMenu(void) { vs_mainMenu_clearMenuExcept(5); }

static void _menuReady(void) { vs_mainmenu_ready(); }

static int _loadMapBackground(int arg0)
{
    static vs_main_DiscRead slot;
    static u_short* buf;
    static int state;
    PC_SNAPSHOT_POINTERS(buf, 1);

    if (arg0 != 0) {
        slot = vs_main_allocateAssetSlot(VS_MAPBG_BIN_ASSET, VS_MAPBG_BIN_SIZE);
        buf = vs_main_allocHeapR(VS_MAPBG_BIN_SIZE);
        vs_main_cdEnqueue(slot, buf);
        state = 0;
        return 0;
    }
    switch (state) {
    case 0:
        if (vs_main_cdSlotLoaded(slot)) {
            vs_main_freeCdQueueSlot(slot);
            vs_main_loadClut(buf, 3, 0, 256);
            vs_battle_renderImage(vs_getXY(640, 256), buf + 256, vs_getWH(160, 240), PC_IMAGE_TEXTURE, "menu.background");
            vs_mainMenu_setBackgroundRenderPriority(-4, 128);
            state = 1;
        }
        return 0;
    case 1:
        vs_main_freeHeapR(buf);
        buf = NULL;
        return 1;
    default:
        return 0;
    }
}

int vs_menu5_exec(u_char* state)
{
    enum state { init = 3 };

    static int armfileLoadDelay;
    static int armFileLoaded;
    static int vs_menu_mapMenuResult;
    static u_long* menuBgBackup;
    PC_SNAPSHOT_POINTERS(menuBgBackup, 1);
    static int _ __attribute__((unused));
    static RECT menuBgBackRects[2];

#ifdef ROOD_PC
    pc_ui_map_frame_stamp(*state);
#endif

    switch (*state) {
    case init:
#ifdef ROOD_PC
        _pcFramed = pc_ui_map_frame_begin(++_pcRun);
        _pcListLost = 0;
#endif
        _currentMapRow = -1;
        menuBgBackup = vs_main_allocHeapR(0xB600);
        menuBgBackRects[0].x = 768;
        menuBgBackRects[0].y = 227;
        menuBgBackRects[0].w = 256;
        menuBgBackRects[0].h = 1;
        (&menuBgBackRects[1])->x = 672;
        (&menuBgBackRects[1])->y = 256;
        (&menuBgBackRects[1])->w = 96;
        (&menuBgBackRects[1])->h = 240;

        pc_vram_read(&menuBgBackRects[0], menuBgBackup);
        pc_vram_read(&menuBgBackRects[1], menuBgBackup + 128); /* (the main menu's background texture: MAINMENU renders it there) */
        _loadMapBackground(1);

        *state = 4;
        break;

    case 4:
        if (_loadMapBackground(0) == 0) {
            break;
        }

        *state = 5;

        vs_mainMenu_toggleBackgroundFade(1);

        armfileLoadDelay = 8;
        armFileLoaded = 0;
        // Fallthrough

    case 5:
        if (armFileLoaded == 0) {
            armFileLoaded = _loadArmFile();
        }

        if (armfileLoadDelay != 0) {
            --armfileLoadDelay;
            break;
        } else if (armFileLoaded) {
            vs_field_setFieldRenderingEnabled(0);
            vs_battle_setHudHidden(1);

            vs_battle_hudSlideOffset = 0x200000;
            *state = 6;
        } else {
            break;
        }

        // Fallthrough

    case 6:
        *state += vs_mainmenu_ready();
        break;

    case 7:
        vs_menu_mapMenuResult = _menuManager();

        if (vs_menu_mapMenuResult != 0) {
            vs_mainMenu_setBackgroundRenderPriority(-4, 128);
            vs_battle_setHudHidden(0);

            vs_battle_hudSlideOffset = 0;

            vs_field_setFieldRenderingEnabled(1);
            vs_mainMenu_setMenuCommand(menuActionNone);
            vs_mainMenu_clearMenuExcept(vs_mainMenu_menuItemIds_none);

            armfileLoadDelay = 10;
            *state = 8;
        }

        break;

    case 8:
        vs_mainMenu_toggleBackgroundFade(0);
        *state = 9;
        break;

    case 9:
        if (vs_mainMenu_backgroundFadeStep == 0) {

            menuBgBackRects[0].x = 640;
            menuBgBackRects[0].y = 256;
            menuBgBackRects[0].w = 32;
            menuBgBackRects[0].h = 240;

            (&menuBgBackRects[1])->x = 768;
            (&menuBgBackRects[1])->y = 256;
            (&menuBgBackRects[1])->w = 32;
            (&menuBgBackRects[1])->h = 240;

            pc_surface_clear(menuBgBackRects, 0, 0, 0);
            pc_surface_clear(&menuBgBackRects[1], 0, 0, 0);
            vs_main_loadClut((u_short*)menuBgBackup, 3, 0, 0x100);
            vs_battle_renderImage(0x010002A0, menuBgBackup + 0x80, 0xF00060, PC_IMAGE_TEXTURE, "menu.background");

            *state = 10;
        }
        break;

    case 10:
#ifdef ROOD_PC
        if (_pcFramed) {
            pc_ui_map_frame_finish(vs_menu_mapMenuResult);
        }
        _pcFramed = 0;
#endif
        if (vs_menu_mapMenuResult == 2) {
            vs_battle_menuState.currentMenu = 6;
        }

        vs_main_freeHeapR(menuBgBackup);
        menuBgBackup = NULL;

        vs_mainMenu_hideMenu = 0;
        *state = 0;
        return 1;
    }
    return 0;
}

#include "pc/src/game/MENU/unused_vertices.h"
#include "pc/src/disc_text.h"

static vs_main_AssetFile const _sceneArmFiles[] = { { VS_DUMMY_ARM_ASSET, VS_DUMMY_ARM_SIZE },
    { VS_SCEN001_ARM_ASSET, VS_SCEN001_ARM_SIZE },
    { VS_SCEN002_ARM_ASSET, VS_SCEN002_ARM_SIZE },
    { VS_SCEN003_ARM_ASSET, VS_SCEN003_ARM_SIZE },
    { VS_SCEN004_ARM_ASSET, VS_SCEN004_ARM_SIZE },
    { VS_SCEN005_ARM_ASSET, VS_SCEN005_ARM_SIZE },
    { VS_SCEN006_ARM_ASSET, VS_SCEN006_ARM_SIZE },
    { VS_SCEN007_ARM_ASSET, VS_SCEN007_ARM_SIZE },
    { VS_SCEN008_ARM_ASSET, VS_SCEN008_ARM_SIZE },
    { VS_SCEN009_ARM_ASSET, VS_SCEN009_ARM_SIZE },
    { VS_SCEN010_ARM_ASSET, VS_SCEN010_ARM_SIZE },
    { VS_SCEN011_ARM_ASSET, VS_SCEN011_ARM_SIZE },
    { VS_SCEN012_ARM_ASSET, VS_SCEN012_ARM_SIZE },
    { VS_SCEN013_ARM_ASSET, VS_SCEN013_ARM_SIZE },
    { VS_SCEN014_ARM_ASSET, VS_SCEN014_ARM_SIZE },
    { VS_SCEN015_ARM_ASSET, VS_SCEN015_ARM_SIZE },
    { VS_SCEN016_ARM_ASSET, VS_SCEN016_ARM_SIZE },
    { VS_SCEN017_ARM_ASSET, VS_SCEN017_ARM_SIZE },
    { VS_SCEN018_ARM_ASSET, VS_SCEN018_ARM_SIZE },
    { VS_SCEN019_ARM_ASSET, VS_SCEN019_ARM_SIZE },
    { VS_SCEN020_ARM_ASSET, VS_SCEN020_ARM_SIZE },
    { VS_SCEN021_ARM_ASSET, VS_SCEN021_ARM_SIZE },
    { VS_SCEN022_ARM_ASSET, VS_SCEN022_ARM_SIZE },
    { VS_SCEN023_ARM_ASSET, VS_SCEN023_ARM_SIZE },
    { VS_SCEN024_ARM_ASSET, VS_SCEN024_ARM_SIZE },
    { VS_SCEN025_ARM_ASSET, VS_SCEN025_ARM_SIZE },
    { VS_SCEN026_ARM_ASSET, VS_SCEN026_ARM_SIZE },
    { VS_SCEN027_ARM_ASSET, VS_SCEN027_ARM_SIZE },
    { VS_SCEN028_ARM_ASSET, VS_SCEN028_ARM_SIZE },
    { VS_SCEN029_ARM_ASSET, VS_SCEN029_ARM_SIZE },
    { VS_SCEN030_ARM_ASSET, VS_SCEN030_ARM_SIZE },
    { VS_SCEN031_ARM_ASSET, VS_SCEN031_ARM_SIZE } };

static int const _ashleyIconBrightness[] = { 0x00404040, 0x00505050, 0x00606060,
    0x00707070, 0x00808080, 0x00808080, 0x00808080, 0x00808080, 0x00808080, 0x00808080,
    0x00808080, 0x00808080, 0x00707070, 0x00606060, 0x00505050, 0x00404040 };

// Junk? Same values are used elsewhere for gradient lerping.
static int const vs_menu_mapUnusedGlobal1[] __attribute__((unused)) = { 0x006B4100, 0x006C8219,
    0x00663040, 0x00203840, 0x00330500, 0x00262801, 0x00200808, 0x00081010 };

u_short _mapNames[] = {
#include "build/assets/MENU/MENU5.PRG/mapNames.vsString"
};
PC_DISC_TEXT(_mapNames, "MENU/MENU5.PRG/mapNames");

static int _menuState;
static int _currentRoomIndex;
static int _backgroundBrightness;
static int _menuFramesCounter;
static int _geomOffsetX;
static int _geomOffsetY;
static int _isCurrentScene;
static int _cameraDistance;
static int _currentScene;
static int _selectedMap;
static int _isPaling;
static int _triggerHideUi;
static int _currentSceneRow;
static int _hideUi;
static vs_battle_roomName* _roomNamesTable;
/* The map's heap pointers: the scene's file (BATTLE's vs_battle_sceneBuffer, which this menu allocates and frees), its
 * room names, which lie in it, and the arm file read before it is copied there. Each is cleared where it is freed. */
PC_SNAPSHOT_POINTERS(_roomNamesTable, 1);
PC_SNAPSHOT_POINTERS(vs_battle_sceneBuffer, 1);
static short _menuCommandsState;
static short _uiAnimationState;
static short _1[2] __attribute__((unused));
static SVECTOR _cameraAngles;
static SVECTOR _cameraPos;
static SVECTOR _centerPoint;
static vs_main_DiscRead _sceneCdQueueSlot;
static void* _armFileBuff;
PC_SNAPSHOT_POINTERS(_armFileBuff, 1);
static int _sceneRowIdMap[32];
static int _quitState;
static int _mapLabelY;
static int _2[2] __attribute__((unused));

/**
 *
 *
 * @return True if arm file is loaded.
 */
static int _loadArmFile(void)
{

    vs_main_stateFlags.mapPaling[0] = 1;

    if (vs_battle_sceneBuffer == NULL) {
        int paling;

        if (vs_main_mapStatus.roomFlags[1] & 0x800000) {
            vs_main_mapStatus.roomFlags[1] |= 0x400000;
        }

        _triggerHideUi = 0;
        _hideUi = 0;

        vs_main_bzero(&_cameraAngles, sizeof _cameraAngles);
        vs_main_bzero(&_cameraPos, sizeof _cameraPos);

        _cameraAngles.vx = 568;
        _currentRoomIndex = 0;
        _cameraAngles.vz = _cameraAngles.vy = 2048 - (u_short)vs_view.camera.angles.vy;

        _currentScene = vs_battle_getCurrentSceneId();

        if (_currentScene >= 32) {
            _currentScene = 0;
        }

        paling = vs_main_stateFlags.mapPaling[_currentScene];

        _currentSceneRow = _currentScene;
        _menuState = 0;
        _backgroundBrightness = 128;
        _menuFramesCounter = 0;
        _geomOffsetX = -384;
        _geomOffsetY = 0;
        _quitState = 1;
        _cameraDistance = ONE * 3 / 16;
        _menuCommandsState = 5;
        _uiAnimationState = 0;
        _isPaling = paling;

        vs_battle_sceneBuffer = vs_main_allocHeapR(_sceneArmFiles[_currentScene].size);
        _sceneCdQueueSlot = vs_main_allocateAssetFileSlot(&_sceneArmFiles[_currentScene]);
        vs_main_cdEnqueue(_sceneCdQueueSlot, vs_battle_sceneBuffer);

        return 0;
    }

    if (!vs_main_cdSlotLoaded(_sceneCdQueueSlot)) {
        return 0;
    }

    vs_main_freeCdQueueSlot(_sceneCdQueueSlot);

    _roomNamesTable = vs_battle_initSceneAndGetRoomNames(vs_battle_sceneBuffer);

    vs_battle_setRoomsUnk0(vs_battle_sceneBuffer);
    _scaleRoomVertices(vs_battle_sceneBuffer, 4);

    _currentRoomIndex = _getCurrentRoomIndex(vs_battle_sceneBuffer);

    _snapMapToRoom(vs_battle_sceneBuffer, _currentRoomIndex);
    vs_gte_set_near_depth_cue(768, vs_main_projectionDistance);
    _setMenuItemMapName((char*)&_mapNames[_mapNames[_currentScene]], 1);

    return 1;
}

/**
 * Processes most of the menu's logic including input.
 *
 * @return int
 */
static int _menuManager(void)
{
    enum state {
        init,
        processInput,
        displayMapMenu,
        quit,
        initNewMap,
        waitForMapAnimation
    };

    int var_s2;
    int roomIndex;
    int new_var2;


    _mapLabelY = 188;
    roomIndex = _currentRoomIndex;

    if (vs_main_buttonsPressed.all & PADselect) {
        _triggerHideUi ^= 1;
    }

    if (vs_main_stateFlags.mapPaling[_currentScene] != 0) {
        vs_mainMenu_setBackgroundRenderPriority(2046, 128);
    } else {
        vs_mainMenu_setBackgroundRenderPriority(2046, (_backgroundBrightness + 128) / 2);
    }

    if (_menuState != 1) {
        _menuCommandsState = 5;
    }

    switch (_menuState) {
    case init:
        if (_backgroundBrightness > 32) {
            _backgroundBrightness -= 16;
            _geomOffsetX += 64;
        } else {
            vs_battle_initTextBox(0, 0, 60, 224, 16, 1, 60, 224);
            vs_battle_setTextBox(0, _roomNamesTable[_currentRoomIndex].name);
            ++_menuState;
        }

        _renderScreen();
        break;

    case processInput:
        var_s2 = 0;

        if (_triggerHideUi != _hideUi) {
            _hideUi = _triggerHideUi;
            _setNextAction(_triggerHideUi == 0);
        }

#ifdef ROOD_PC
        /* The frame's discrete requests (an area, a room, the view reset, hide,
         * back, a tab): one per frame, only when no button went down. */
        if (_pcFramedNow() && vs_main_buttonsPressed.all == 0 && _pcApply(0, 0)) {
            _menuCommandsState = 5;
            _renderScreen();
            break;
        }
#endif

        if (vs_main_buttonsPressed.all & PADRright) {
            var_s2 = 5;

            vs_main_playSfxDefault(0x7E, 5);

            _menuState = displayMapMenu;

            if (_hideUi != 0) {
                _hideUi = 0;
                _setNextAction(1);
            }

#ifdef ROOD_PC
            /* the frame's own area list (map_bridge.c), not the menu rows */
            if (_pcFramedNow()) {
                _pcListOpen();
            } else
#endif
                _mapSelectionMenu(1);

        } else if (vs_main_buttonsPressed.all & (PADRup | PADRdown)) {

            vs_main_playSfxDefault(0x7E, 6);

            if (vs_main_buttonsPressed.all & PADRup) {
                _quitState = 2;
            }

            _menuState = quit;

            vs_battle_dismissTextBox(0);

        } else if (vs_main_stateFlags.mapPaling[_currentScene] != 0) {
            var_s2 = 5;
        } else {
            int lStickX;
            int lStickY;

            if ((lStickX = vs_main_stickPosBuf.lStickX - 128, ABS(lStickX)) > 64
                || (lStickY = vs_main_stickPosBuf.lStickY - 128, ABS(lStickY) > 64)) {

                var_s2 = 3;

                if ((vs_main_stickPosBuf.lStickX - 128) < -64) {
                    _cameraAngles.vy -= 64;
                } else if ((vs_main_stickPosBuf.lStickX - 128) > 64) {
                    _cameraAngles.vy += 64;
                }

                if ((vs_main_stickPosBuf.lStickY - 128) < -64) {
                    _cameraAngles.vx += 64;
                } else if ((vs_main_stickPosBuf.lStickY - 128) > 64) {
                    _cameraAngles.vx -= 64;
                }

                if (_cameraAngles.vx >= 0) {
                    if (_cameraAngles.vx > 1024) {
                        _cameraAngles.vx = 1024;
                    }
                } else {
                    _cameraAngles.vx = 0;
                }

            } else {
                if (vs_main_buttonsPreviousState & PADL2) {
                    int rstickX;
                    int rstickY;

                    var_s2 = 3;

                    if ((rstickX = vs_main_stickPosBuf.rStickX - 128, ABS(rstickX) > 64)
                        || (rstickY = vs_main_stickPosBuf.rStickY - 128,
                            ABS(rstickY) > 64)) {
                        if ((vs_main_stickPosBuf.rStickX - 128) < -64) {
                            _cameraAngles.vy -= 64;
                        } else if ((vs_main_stickPosBuf.rStickX - 128) > 64) {
                            _cameraAngles.vy += 64;
                        }
                        if ((vs_main_stickPosBuf.rStickY - 128) < -64) {
                            _cameraAngles.vx += 64;
                        } else if ((vs_main_stickPosBuf.rStickY - 128) > 64) {
                            _cameraAngles.vx -= 64;
                        }
                        if (_cameraAngles.vx < 0) {
                            _cameraAngles.vx = 0;
                            // dummy assignment to break deduplication optimization around
                            // line 184
                        } else if ((lStickX = _cameraAngles.vx) > 1024) {
                            _cameraAngles.vx = 1024;
                        }
                    } else {
                        if (vs_main_buttonsPreviousState & PADLleft) {
                            _cameraAngles.vy -= 64;
                        } else if (vs_main_buttonsPreviousState & PADLright) {
                            _cameraAngles.vy += 64;
                        }
                        if ((vs_main_buttonsPreviousState & PADLdown)
                            && (_cameraAngles.vx > 0)) {
                            _cameraAngles.vx -= 64;
                        } else if ((vs_main_buttonsPreviousState & PADLup)
                                   && (_cameraAngles.vx < 1024)) {
                            _cameraAngles.vx += 64;
                        }
                    }
                } else if (vs_main_buttonsPreviousState & PADR2) {
                    int rstickX;
                    int rstickY;

                    var_s2 = 2;

                    if ((rstickX = vs_main_stickPosBuf.rStickX - 128, ABS(rstickX) > 64)
                        || (rstickY = vs_main_stickPosBuf.rStickY - 128,
                            ABS(rstickY) > 64)) {

                        if ((vs_main_stickPosBuf.rStickY - 128) < -0x40) {
                            _cameraDistance -= ONE / 256;
                        } else if ((vs_main_stickPosBuf.rStickY - 128) > 64) {
                            _cameraDistance += ONE / 256;
                        }

                        if (_cameraDistance < ONE / 8) {
                            _cameraDistance = ONE / 8;
                        } else if (_cameraDistance > ONE / 4) {
                            _cameraDistance = ONE / 4;
                        }

                    } else {
                        if (vs_main_buttonsPreviousState & PADLup
                            && (_cameraDistance > ONE / 8)) {
                            _cameraDistance -= ONE / 256;
                        } else if ((vs_main_buttonsPreviousState & PADLdown)
                                   && (_cameraDistance < ONE / 4)) {
                            _cameraDistance += ONE / 256;
                        }
                    }
                } else if (vs_main_buttonsPreviousState & PADstart) {

                    _geomOffsetX = 0;
                    _geomOffsetY = 0;
                    _cameraDistance = ONE * 3 / 16;
                    _cameraAngles.vx = 0x238;
                    _cameraAngles.vy = 0x800 - (u_short)vs_view.camera.angles.vy;
                    _currentRoomIndex = _getCurrentRoomIndex(vs_battle_sceneBuffer);

                    _snapMapToRoom(vs_battle_sceneBuffer, _currentRoomIndex);

                } else {
                    int rstickX;
                    int rstickY;

                    if ((rstickX = vs_main_stickPosBuf.rStickX - 128, ABS(rstickX) > 64)
                        || (rstickY = vs_main_stickPosBuf.rStickY - 128,
                            ABS(rstickY) > 64)) {

                        if (rstickX < -64) {
                            _geomOffsetX -= MAP_PAN_STEP;
                        } else if (rstickX > 64) {
                            _geomOffsetX += MAP_PAN_STEP;
                        }

                        if ((vs_main_stickPosBuf.rStickY - 128) < -64) {
                            _geomOffsetY -= MAP_PAN_STEP;
                        } else if ((vs_main_stickPosBuf.rStickY - 128) > 64) {
                            _geomOffsetY += MAP_PAN_STEP;
                        }

                        if (_geomOffsetY < -80) {
                            _geomOffsetY = -80;
                        } else if (_geomOffsetY > 80) {
                            _geomOffsetY = 80;
                        }

                        if (_geomOffsetX < -96) {
                            _geomOffsetX = -96;
                        } else if (_geomOffsetX > 96) {
                            _geomOffsetX = 96;
                        }

                    } else {
                        if ((vs_main_buttonsPreviousState
                                & (MAP_PAN_INVERT ? PADLdown : PADLup))
                            && (_geomOffsetY > -80)) {
                            _geomOffsetY -= 4;
                        } else if ((vs_main_buttonsPreviousState
                                       & (MAP_PAN_INVERT ? PADLup : PADLdown))
                                   && (_geomOffsetY < 80)) {
                            _geomOffsetY += 4;
                        }

                        if ((vs_main_buttonsPreviousState
                                & (MAP_PAN_INVERT ? PADLright : PADLleft))
                            && (_geomOffsetX > -96)) {
                            _geomOffsetX -= 4;
                        } else if ((vs_main_buttonsPreviousState
                                       & (MAP_PAN_INVERT ? PADLleft : PADLright))
                                   && (_geomOffsetX < 96)) {
                            _geomOffsetX += 4;
                        }
                    }

                    if ((vs_main_buttonsPreviousState & (PADL1 | PADR1))
                        != (PADL1 | PADR1)) {

                        if (vs_main_buttonRepeat & 8) {
                            _updateRoomIndex(1);
                            _setCenterpoint(vs_battle_sceneBuffer, _currentRoomIndex);
                        } else if (vs_main_buttonRepeat & 4) {
                            _updateRoomIndex(-1);
                            _setCenterpoint(vs_battle_sceneBuffer, _currentRoomIndex);
                        }
                    }

                    if (roomIndex != _currentRoomIndex) {
                        vs_battle_setTextBox(0, _roomNamesTable[_currentRoomIndex].name);
                    }
                }
            }
        }

#ifdef ROOD_PC
        /* The right stick and the triggers (the game's stick buffer stays
         * centred on PC): Map controls Modern or Original (map_bridge.c
         * pc_ui_map_pad), framed or not; not on a paled area or leaving. */
        if (_menuState == processInput && var_s2 != 5) {
            var_s2 = pc_ui_map_pad(var_s2, &_cameraAngles.vx, &_cameraAngles.vy,
                &_cameraDistance, &_geomOffsetX, &_geomOffsetY);
        }
        /* The frame's drag and wheel (rotate, zoom, pan): one per frame; the
         * pad wins (while it moves the view or a button went down they are
         * dropped, 0 returned). */
        if (_pcFramedNow() && _menuState == processInput) {
            var_s2 |= _pcApply(1, var_s2 | vs_main_buttonsPressed.all);
        }
#endif

        _menuCommandsState = var_s2;

        _renderScreen();
        break;

    case displayMapMenu:
        _renderScreen();

        _selectedMap = new_var2 =
#ifdef ROOD_PC
            _pcMapSelection();
#else
            _mapSelectionMenu(0);
#endif

        if (new_var2 == -1) {
            break;
        } else if (new_var2 == -3) {

            _menuState = quit;
            _quitState = 2;

            vs_battle_dismissTextBox(0);

#ifdef ROOD_PC
        } else if (new_var2 == -4) {
            /* the frame's list left for a tab: Cross with the tab kept (map_bridge.c) */
            _menuState = quit;

            vs_battle_dismissTextBox(0);
#endif
        } else if (new_var2 == -2) {
            _menuState = processInput;

            _setMenuItemMapName((char*)&_mapNames[_mapNames[_currentScene]],
                _currentScene == _currentSceneRow);
        } else {

            _isPaling = vs_main_stateFlags.mapPaling[_currentScene];
            _currentScene = _sceneRowIdMap[new_var2];
            _menuState = initNewMap;

            _armFileBuff = vs_main_allocHeapR(_sceneArmFiles[_currentScene].size);
            _sceneCdQueueSlot =
                vs_main_allocateAssetFileSlot(&_sceneArmFiles[_currentScene]);
            vs_main_cdEnqueue(_sceneCdQueueSlot, _armFileBuff);
        }
        break;

    case quit:
        _uiAnimationState = 2;

        if (_backgroundBrightness >= 128) {
            vs_main_freeHeapR(vs_battle_sceneBuffer);

            vs_battle_sceneBuffer = NULL;
            _roomNamesTable = NULL;
            return _quitState;
        }

        _backgroundBrightness += 16;
        _geomOffsetX += 64;

        _renderScreen();
        break;

    case initNewMap:
        _geomOffsetX += 64;

        if ((vs_main_cdSlotLoaded(_sceneCdQueueSlot))
            && (_geomOffsetX >= 384)) {

            _isPaling = 0;

            vs_main_freeCdQueueSlot(_sceneCdQueueSlot);
            vs_main_freeHeapR(vs_battle_sceneBuffer);
            _roomNamesTable = NULL; /* (in the scene file: set again once the next one is read) */

            vs_battle_sceneBuffer =
                vs_main_allocHeapR(_sceneArmFiles[_currentScene].size);

            vs_main_memcpy(
                vs_battle_sceneBuffer, _armFileBuff, _sceneArmFiles[_currentScene].size);
            vs_main_freeHeapR(_armFileBuff);
            _armFileBuff = NULL;

            _roomNamesTable = vs_battle_initSceneAndGetRoomNames(vs_battle_sceneBuffer);

            vs_battle_setRoomsUnk0(vs_battle_sceneBuffer);
            _scaleRoomVertices(vs_battle_sceneBuffer, 4);

            _currentRoomIndex = _getCurrentRoomIndex(vs_battle_sceneBuffer);

            _snapMapToRoom(vs_battle_sceneBuffer, _currentRoomIndex);
            vs_battle_setTextBox(0, _roomNamesTable[_currentRoomIndex].name);

            _geomOffsetX = -384;
            _geomOffsetY = 0;
            _menuState = waitForMapAnimation;
        }

        _renderScreen();
        break;

    case waitForMapAnimation:
        _geomOffsetX += 64;

        if (_geomOffsetX >= 0) {
            _menuState = processInput;
        }

        _renderScreen();
        break;
    }

    ++_menuFramesCounter;

    _smoothMapToCenterpoint(vs_battle_sceneBuffer);

#ifdef ROOD_PC
    if (_pcFramedNow()) {
        _pcPublish();
    }
#endif

    return 0;
}

static u_short _connectingMaps[] = {
#include "build/assets/MENU/MENU5.PRG/connectingMaps.vsString"
};
PC_DISC_TEXT(_connectingMaps, "MENU/MENU5.PRG/connectingMaps");
static u_short _doors[] = {
#include "build/assets/MENU/MENU5.PRG/doors.vsString"
};
PC_DISC_TEXT(_doors, "MENU/MENU5.PRG/doors");

static u_short _paling[] = { /* (file scope: its text is registered to be filled from the disc at start-up) */
#include "build/assets/MENU/MENU5.PRG/paling.vsString"
};
PC_DISC_TEXT(_paling, "MENU/MENU5.PRG/paling");

/**
 * Updates the whole screen.
 */
static void _renderScreen(void)
{
    vs_main_flags_t* flags;
    int scene;

#ifdef ROOD_PC
    _pcPalingText = _paling;
    /* Widescreen: the controls help and the compass hug the left edge. The
     * Map frame draws its own controls, compass and JAMMING (ui_map_draw.cpp)
     * and leaves text box 0 where it was created (under its footer). */
    if (!_pcFramedNow()) {
        pc_ui_map_note_controls();
        int first = pc_frame_count();
        _drawUIControls();
        pc_frame_view_layer(first, PC_LAYER_MENU_LEFT);
    }
#else
    _drawUIControls();
#endif

    vs_menu_mask(0x7FF, 1); /* (the mask bit set: drawn last, as the packet at the table's far end) */

    flags = &vs_main_stateFlags;
    scene = _currentScene;

    do {
    } while (0);

    if (flags->mapPaling[scene] != 0) {
        _applyPalingScreenEffect();
        vs_battle_setTextBox(0, (char*)&_paling[_paling[0]]);
        return;
    }

    _setCamera();
    _darkenBackground();

    if (_isPaling == 0) {
        _renderMap(vs_battle_sceneBuffer);
    }
}

/* _setCamera's rotation and translation; _renderRoom adds the projection (the geometry offset _renderMap has set). */
static vs_gte_view _cameraView;
#ifdef ROOD_PC
static short _pcCamera[3]; /* (the yaw, pitch and distance _cameraView was built from: the shapes' camera, ui_shapes.c) */
#endif

/**
 * Applies the current camera values.
 */
static void _buildCamera(short yaw, short pitch, int distance, SVECTOR* pos, vs_gte_view* view)
{
    vs_gte_view rotation;
    SVECTOR sp10;
    MATRIX sp18;
    MATRIX sp38;

    pos->vx = (((vs_core_mathSineQ12(yaw) * distance) / ONE) * vs_core_mathCosineQ12(pitch)) / ONE;
    pos->vz = (((vs_core_mathCosineQ12(yaw) * -distance) / ONE) * vs_core_mathCosineQ12(pitch)) / ONE;
    pos->vy = (vs_core_mathSineQ12(pitch) * -distance) / ONE;

    _buildYawMatrix(&sp18, yaw);
    _buildPitchMatrix(&sp38, pitch);
    vs_core_mathMultiplyMatrixIntoRight(&sp38, &sp18);

    applyVector(&sp10, pos->vx, pos->vy, pos->vz, = -);

    rotation = vs_gte_view_rotation(&sp18, VS_GTE_NO_SCREEN);
    vs_gte_rotate_to((VECTOR*)sp38.t, &rotation, &sp10);
    /* The game camera lives in overlay memory. Leave its alignment bytes
     * alone when publishing the rotation, translation and projection. */
    __builtin_memcpy(view->rot, rotation.rot, sizeof view->rot);
    view->screen = VS_GTE_NO_SCREEN;
    view->t[0] = sp38.t[0];
    view->t[1] = sp38.t[1];
    view->t[2] = sp38.t[2];
}

static void _setCamera(void)
{
    _buildCamera(_cameraAngles.vy, _cameraAngles.vx, _cameraDistance, &_cameraPos, &_cameraView);
#ifdef ROOD_PC
    _pcCamera[0] = _cameraAngles.vy, _pcCamera[1] = _cameraAngles.vx, _pcCamera[2] = (short)_cameraDistance;
#endif
}

/**
 * Manages map selection.
 *
 * @return The selected map if user has chosen, -2 if there are no maps
 * for some reason, -1 otherwise.
 */
static int _mapSelectionMenu(int initialize)
{
    enum state { init, getSelection };

    static int state;
    static int selectedMap;

    char* menuText[64];
    int mapCount;
    int currentMap;
    int i;
    int areaVisited;

    if (initialize != 0) {
        state = init;
        selectedMap = 0;
    }

    switch (state) {
    case init:
        currentMap = 0;

        for (i = 1, mapCount = 0; i < 32; ++i) {

            areaVisited = vs_main_mapStatus.areaFlags[i >> 5] & (1 << (i & 0x1F));

            if (areaVisited) {

                _sceneRowIdMap[mapCount] = i;
                menuText[mapCount * 2] = (char*)&_mapNames[_mapNames[i]];
                menuText[mapCount * 2 + 1] = NULL;

                if (_currentScene == i) {
                    currentMap = mapCount;
                }

                ++mapCount;
            }
        }

        if (mapCount == 0) {
            return -2;
        }

        if (_currentSceneRow == 0) {
            currentMap = 0x80;
        }

        _configureMapMenu(mapCount, currentMap, menuText);

        ++state;
        break;

    case getSelection:
        selectedMap = _mapSelection();

        if (selectedMap != -1) {
            return selectedMap;
        }

        break;
    }

    return -1;
}

/**
 * Unused, purpose unclear.
 */
static void vs_menu_mapMarkAllRoomsVisited(int* data) __attribute__((unused));
static void vs_menu_mapMarkAllRoomsVisited(int* data)
{
    int count;
    int i;
    int* ptr;

    ptr = data + 1;
    count = *data;

    for (i = 0; i < count; ++i) {
        *ptr = 1;
        ptr += 3;
    }
}

static struct {
    int x;
    int y;
} _compassBounds[4];

static struct {
    short x;
    short y;
    short type;
    short id;
} _mapLabels[8];

static int _mapLabelCount;

/**
 * Enumerates and renders visited rooms.
 */
static void _renderRooms(vs_battle_scene* scene)
{
    int roomCount = scene->roomCount;
    int i;
    vs_battle_room* room = scene->rooms;

    for (i = 0; i < roomCount; ++i, ++room) {
        if (room->visited != 0) {
            _renderRoom(i, vs_battle_roomDataOf(scene, room), room->zoneId, room->mapId);
        }
    }
}

static void _renderMap(vs_battle_scene* scene)
{
    vs_battle_geomOffset prevOffset;
    vs_battle_geomOffset tmpOffset;

    tmpOffset.x = _geomOffsetX + 0x90;
    tmpOffset.y = _geomOffsetY + 0x88;

    vs_battle_getGeomOffset(&prevOffset);
    vs_battle_setGeomOffset(&tmpOffset);

    _mapLabelCount = 0;

#ifdef ROOD_PC
    if (_pcFramedNow()) {
        _pcPublishMap(scene); /* the Map frame's native render (reads only) */
    }
    {
        /* PC_CLASSIC (classic_hook.h): the rooms, with the camera they were projected from (a presenter draws them again from another). */
        pc_classic_map_rooms pcRooms = { _cameraAngles.vy, _cameraAngles.vx, _cameraDistance, _geomOffsetX, _geomOffsetY,
            _pcEpoch };
        PC_CLASSIC(PC_CLASSIC_SITE_MAP_ROOMS, &pcRooms, 0, 0, _renderRooms(scene));
    }
#else
    _renderRooms(scene);
#endif

    renderMapLabels();
    vs_battle_setGeomOffset(&prevOffset);
}

#ifdef ROOD_PC
/* The rooms again from a camera of the caller's (the classic look's claim: hud_bridge.c PC_HUD_CMD_MAP_ROOMS, at the game frame's own camera):
 * the yaw, pitch and distance and the screen pan. What the game's draw keeps is put back after: the labels it collects, the camera's view and
 * the geometry offset. */
void pc_menu5_map_rooms(int yaw, int pitch, int distance, int gx, int gy)
{
    vs_battle_scene* scene = vs_battle_sceneBuffer;
    vs_gte_view saved;
    vs_gte_view view;
    SVECTOR pos;
    vs_battle_geomOffset prevOffset;
    vs_battle_geomOffset offset;
    int keptCount = _mapLabelCount;
    typeof(_mapLabels) keptLabels;
    int i;

    __builtin_memcpy(&saved, &_cameraView, sizeof saved);
    for (i = 0; i < 8; ++i) {
        keptLabels[i] = _mapLabels[i];
    }
    _buildCamera((short)yaw, (short)pitch, distance, &pos, &view);
    _cameraView = view;
    short keptCamera[3] = { _pcCamera[0], _pcCamera[1], _pcCamera[2] };
    _pcCamera[0] = (short)yaw, _pcCamera[1] = (short)pitch, _pcCamera[2] = (short)distance;
    offset.x = gx + 0x90;
    offset.y = gy + 0x88;
    vs_battle_getGeomOffset(&prevOffset);
    vs_battle_setGeomOffset(&offset);
    _mapLabelCount = 0;
    _renderRooms(scene);
    vs_battle_setGeomOffset(&prevOffset);
    __builtin_memcpy(&_cameraView, &saved, sizeof _cameraView);
    _pcCamera[0] = keptCamera[0], _pcCamera[1] = keptCamera[1], _pcCamera[2] = keptCamera[2];
    _mapLabelCount = keptCount;
    for (i = 0; i < 8; ++i) {
        _mapLabels[i] = keptLabels[i];
    }
}
#endif

/* DpqColor with the far colour black (the map set it to 0, 0, 0): the colour faded toward black by `p` (GTE DPCS). */
static void _dpqColor(CVECTOR* in, int p, CVECTOR* out)
{
    *(unsigned*)out = vs_gte_dpcs(0, *(unsigned*)in, (unsigned)p);
}

static int _renderRoom(int roomIndex, void* roomData, int arg2, int arg3)
{
    CVECTOR colorIn;
    CVECTOR colorOut0;
    CVECTOR colorOut1;
    int sp28[4];
    psx_long sp38;
    psx_long sp3C;
    u_char* var_s3;
    int i;
    int j;
    int const* new_var;

    struct {
        short x, y, depth, fog;
    } projected_vertices[256]; /* Room faces index vertices with bytes. */
    int elementCount = *(int*)roomData;
    if (elementCount > (int)(sizeof projected_vertices / sizeof projected_vertices[0]))
        return 0;
    vs_gte_view view = _cameraView;
#ifdef ROOD_PC
    int pc_vertex_count = elementCount;
#endif
    roomData += 4;

    view.screen = vs_gte_screen_current();
#ifdef ROOD_PC
    const void* pc_vertices = roomData; /* (the corners' vertices: ui_shapes.c projects them again between game frames) */
    pc_ui_shapes_camera(_pcCamera[0], _pcCamera[1], _pcCamera[2], view.screen.ofx, view.screen.ofy, view.screen.h);
#endif
    for (i = 0; i < elementCount; ++i) {
        vs_gte_result projected = vs_gte_project(&view, (SVECTOR*)roomData);
        u_int v0 = projected.otz;
        projected_vertices[i].x = (short)projected.sxy;
        projected_vertices[i].y = (short)((unsigned)projected.sxy >> 16);
        projected_vertices[i].depth = v0;
        v0 -= 0x40;
        projected_vertices[i].fog = projected.ir0;

        if (v0 >= 0x7BF) {
            return 0;
        }

        roomData += 8;
    }

#ifdef ROOD_PC
    pc_ui_shapes_group(roomIndex << 10); /* (the room's faces and lines: drawn at the display's rate, ui_shapes.c) */
#endif
    if (roomIndex == _currentRoomIndex) {
        colorIn.r = 0;
        colorIn.g = 0x80;
        colorIn.b = 0x40;
    } else {
        colorIn.r = 0;
        colorIn.g = 0x40;
        colorIn.b = 0x80;
    }

    var_s3 = roomData;
    var_s3 += 4;
    elementCount = *(int*)roomData;

    for (i = 0; i < elementCount; ++i) {
        unsigned c0;
        unsigned c1;
        unsigned c2;

        sp38 = projected_vertices[var_s3[0]].depth;

        if (sp38 < projected_vertices[var_s3[1]].depth) {
            sp38 = projected_vertices[var_s3[1]].depth;
        }

        if (sp38 < projected_vertices[var_s3[2]].depth) {
            sp38 = projected_vertices[var_s3[2]].depth;
        }

        _dpqColor(&colorIn, projected_vertices[var_s3[0]].fog, &colorOut0);
        c0 = vs_getRGB888(colorOut0.r, colorOut0.g, colorOut0.b);

        _dpqColor(&colorIn, projected_vertices[var_s3[1]].fog, &colorOut0);
        c1 = vs_getRGB888(colorOut0.r, colorOut0.g, colorOut0.b);

        _dpqColor(&colorIn, projected_vertices[var_s3[2]].fog, &colorOut0);
        c2 = vs_getRGB888(colorOut0.r, colorOut0.g, colorOut0.b);

        vs_menu_g3(sp38, 0, 0, c0, vs_getXY(projected_vertices[var_s3[0]].x, projected_vertices[var_s3[0]].y), c1,
            vs_getXY(projected_vertices[var_s3[1]].x, projected_vertices[var_s3[1]].y), c2,
            vs_getXY(projected_vertices[var_s3[2]].x, projected_vertices[var_s3[2]].y));
#ifdef ROOD_PC
        pc_ui_shapes_refs(pc_vertices, var_s3[0], var_s3[1], var_s3[2], -1);
#endif

        var_s3 += 4;
    }

    elementCount = *(int*)var_s3;
    var_s3 += 4;

    for (i = 0; i < elementCount; ++i) {
        unsigned c0;
        unsigned c1;
        unsigned c2;
        unsigned c3;

        sp38 = projected_vertices[var_s3[0]].depth;

        if (sp38 < projected_vertices[var_s3[1]].depth) {
            sp38 = projected_vertices[var_s3[1]].depth;
        }

        if (sp38 < projected_vertices[var_s3[2]].depth) {
            sp38 = projected_vertices[var_s3[2]].depth;
        }

        if (sp38 < projected_vertices[var_s3[3]].depth) {
            sp38 = projected_vertices[var_s3[3]].depth;
        }

        /* (the corners in the packet's order: the third and fourth swapped) */
        _dpqColor(&colorIn, projected_vertices[var_s3[0]].fog, &colorOut0);
        c0 = vs_getRGB888(colorOut0.r, colorOut0.g, colorOut0.b);

        _dpqColor(&colorIn, projected_vertices[var_s3[1]].fog, &colorOut0);
        c1 = vs_getRGB888(colorOut0.r, colorOut0.g, colorOut0.b);

        _dpqColor(&colorIn, projected_vertices[var_s3[3]].fog, &colorOut0);
        c2 = vs_getRGB888(colorOut0.r, colorOut0.g, colorOut0.b);

        _dpqColor(&colorIn, projected_vertices[var_s3[2]].fog, &colorOut0);
        c3 = vs_getRGB888(colorOut0.r, colorOut0.g, colorOut0.b);

        vs_menu_g4(sp38, 0, 0, c0, vs_getXY(projected_vertices[var_s3[0]].x, projected_vertices[var_s3[0]].y), c1,
            vs_getXY(projected_vertices[var_s3[1]].x, projected_vertices[var_s3[1]].y), c2,
            vs_getXY(projected_vertices[var_s3[3]].x, projected_vertices[var_s3[3]].y), c3,
            vs_getXY(projected_vertices[var_s3[2]].x, projected_vertices[var_s3[2]].y));
#ifdef ROOD_PC
        pc_ui_shapes_refs(pc_vertices, var_s3[0], var_s3[1], var_s3[3], var_s3[2]);
#endif

        var_s3 += 4;
    }

    new_var = (int*)var_s3;
    elementCount = *new_var;
    var_s3 += 4;

    for (i = 0; i < elementCount; ++i) {
        int x0;
        int x1;
        int y0;
        int y1;
        unsigned c0;
        unsigned c1;

        sp38 = projected_vertices[var_s3[0]].depth - 1;

        if (sp38 < projected_vertices[var_s3[1]].depth) {
            sp38 = projected_vertices[var_s3[1]].depth - 1;
        }

        colorIn.g = 0x80;
        colorIn.r = 0;
        colorIn.b = 0xFF;

        _dpqColor(&colorIn, projected_vertices[var_s3[0]].fog, &colorOut0);
        _dpqColor(&colorIn, projected_vertices[var_s3[1]].fog, &colorOut1);
        c0 = vs_getRGB888(colorOut0.r, colorOut0.g, colorOut0.b);
        c1 = vs_getRGB888(colorOut1.r, colorOut1.g, colorOut1.b);

        x0 = projected_vertices[var_s3[0]].x;
        x1 = projected_vertices[var_s3[1]].x;
        y0 = projected_vertices[var_s3[0]].y;
        y1 = projected_vertices[var_s3[1]].y;

        /* (the line's four neighbours, a pixel left, up, right and down, then the line itself) */
        vs_menu_line_g(sp38, 0, 0, 1, c0, vs_getXY(x0 - 1, y0), c1, vs_getXY(x1 - 1, y1));
#ifdef ROOD_PC
        pc_ui_shapes_refs(pc_vertices, var_s3[0], var_s3[1], -1, -1);
#endif
        vs_menu_line_g(sp38, 0, 0, 1, c0, vs_getXY(x0, y0 - 1), c1, vs_getXY(x1, y1 - 1));
#ifdef ROOD_PC
        pc_ui_shapes_refs(pc_vertices, var_s3[0], var_s3[1], -1, -1);
#endif
        vs_menu_line_g(sp38, 0, 0, 1, c0, vs_getXY(x0 + 1, y0), c1, vs_getXY(x1 + 1, y1));
#ifdef ROOD_PC
        pc_ui_shapes_refs(pc_vertices, var_s3[0], var_s3[1], -1, -1);
#endif
        vs_menu_line_g(sp38, 0, 0, 1, c0, vs_getXY(x0, y0 + 1), c1, vs_getXY(x1, y1 + 1));
#ifdef ROOD_PC
        pc_ui_shapes_refs(pc_vertices, var_s3[0], var_s3[1], -1, -1);
#endif

        if (roomIndex == _currentRoomIndex) {
            colorIn.g = 0xFF;
            colorIn.r = 0;
            colorIn.b = 0x80;
            _dpqColor(&colorIn, projected_vertices[var_s3[0]].fog, &colorOut0);
            _dpqColor(&colorIn, projected_vertices[var_s3[1]].fog, &colorOut1);
            c0 = vs_getRGB888(colorOut0.r, colorOut0.g, colorOut0.b);
            c1 = vs_getRGB888(colorOut1.r, colorOut1.g, colorOut1.b);
        }

        vs_menu_line_g(sp38, 0, 0, 0, c0, vs_getXY(x0, y0), c1, vs_getXY(x1, y1));
#ifdef ROOD_PC
        pc_ui_shapes_refs(pc_vertices, var_s3[0], var_s3[1], -1, -1);
#endif

        var_s3 += 4;
    }

    elementCount = *(int*)var_s3;
    var_s3 += 4;

    for (i = 0; i < elementCount; ++i, var_s3 += 4) {

        sp38 = projected_vertices[var_s3[0]].depth - 1;

        if (sp38 < projected_vertices[var_s3[1]].depth) {
            sp38 = projected_vertices[var_s3[1]].depth - 1;
        }

        if (roomIndex == _currentRoomIndex) {
            colorIn.g = 0xFF;
        } else {
            colorIn.g = 0x40;
        }

        colorIn.r = 0;
        colorIn.b = 0x80;

        _dpqColor(&colorIn, projected_vertices[var_s3[0]].fog, &colorOut0);
        _dpqColor(&colorIn, projected_vertices[var_s3[1]].fog, &colorOut1);

        vs_menu_line_g(sp38, 0, 0, 1, vs_getRGB888(colorOut0.r, colorOut0.g, colorOut0.b),
            vs_getXY(projected_vertices[var_s3[0]].x, projected_vertices[var_s3[0]].y), vs_getRGB888(colorOut1.r, colorOut1.g, colorOut1.b),
            vs_getXY(projected_vertices[var_s3[1]].x, projected_vertices[var_s3[1]].y));
#ifdef ROOD_PC
        pc_ui_shapes_refs(pc_vertices, var_s3[0], var_s3[1], -1, -1);
#endif
    }

#ifdef ROOD_PC
    /* Place the markers, icons and labels in the centered 2D layer. */
    for (i = 0; i < pc_vertex_count; ++i) {
        projected_vertices[i].x = pc_view_overlay_x(projected_vertices[i].x);
    }
#endif
    elementCount = *(int*)var_s3;
    var_s3 += 4;

    for (i = 0; i < elementCount; ++i, var_s3 += 4) {
#ifdef ROOD_PC
        pc_ui_shapes_group(roomIndex << 10 | ((i + 1) & 0x3FF)); /* (each marker's own: one that blinks leaves the others' keys) */
#endif

        sp3C = 0;
        if ((var_s3[3] != 0) && (vs_menu_mapShouldDrawDoorStateMarker(var_s3[3], arg2, arg3) != 0)
            && (roomIndex == _currentRoomIndex)) {

            vs_menu_mapDrawDoorStateMarker(projected_vertices[var_s3[0]].x, projected_vertices[var_s3[0]].y - 0xE, var_s3[3]);

            sp3C = 1;
        }

        if (sp3C == 0) {
            if ((var_s3[2] & 4) && (roomIndex == _currentRoomIndex)) {

                _renderIcon(0, projected_vertices[var_s3[0]].x, projected_vertices[var_s3[0]].y - 0xE);
                _addMapLabel(projected_vertices[var_s3[0]].x, projected_vertices[var_s3[0]].y, 1, var_s3[1]);

                if ((roomIndex == _isCurrentScene) && (i == vs_battle_doorEntered)) {
                    if (_menuFramesCounter & 0x10) {
                        colorIn.r = 0xFF;
                        colorIn.g = 0;
                        colorIn.b = 0x80;
                        sp3C = 1;
                    }
                } else {
                    colorIn.r = 0;
                    colorIn.g = 0xC0;
                    colorIn.b = 0xC0;
                    sp3C = 1;
                }
            }

            if ((roomIndex == _currentRoomIndex) && (var_s3[2] == 0)) {
                if ((roomIndex == _isCurrentScene) && (i == vs_battle_doorEntered)) {
                    if (_menuFramesCounter & 0x10) {
                        colorIn.r = 0xFF;
                        colorIn.g = 0;
                        colorIn.b = 0x80;
                        sp3C = 1;
                    }
                } else {
                    colorIn.r = 0xC0;
                    colorIn.g = 0xC0;
                    colorIn.b = 0xC0;
                    sp3C = 1;
                }
            }

            j = 0;

            if ((var_s3[2] & 0xB) && (roomIndex == _isCurrentScene)) {
                sp28[j++] = 0;
            }

            if ((var_s3[2] & 2) && (roomIndex == _currentRoomIndex)) {
                sp28[j++] = 1;
            }

            if ((var_s3[2] & 8) && (roomIndex == _currentRoomIndex)) {
                sp28[j++] = 2;
                sp28[j++] = 1;
                sp28[j++] = 3;
            }

            if ((var_s3[2] & 0x10) && (roomIndex == _currentRoomIndex)) {
                sp28[j++] = 3;
            }

            if (j > 0) {

                colorIn.r = 0xA0;
                colorIn.g = 0xA0;
                colorIn.b = 0;
                sp3C = 1;

                switch (sp28[(_menuFramesCounter >> 5) % j]) {
                case 0:
                    _renderDefaultIcon(0,
                        ((projected_vertices[var_s3[0]].x - 8) & 0xFFFF)
                            | ((projected_vertices[var_s3[0]].y << 16) + 0xFFF80000),
                        *((_menuFramesCounter & 0xF) + (new_var = _ashleyIconBrightness)),
                        vs_scratch_menu()->orderingTable + 32);
                    break;

                case 1:
                    _renderIcon(2, projected_vertices[var_s3[0]].x, projected_vertices[var_s3[0]].y - 0xE);
                    break;

                case 2:
                    _renderIcon(1, projected_vertices[var_s3[0]].x, projected_vertices[var_s3[0]].y - 0xE);
                    break;

                case 3:
                    _renderIcon(3, projected_vertices[var_s3[0]].x, projected_vertices[var_s3[0]].y - 0xE);
                    break;
                }
            }

            if (sp3C != 0) {
                sp38 = projected_vertices[var_s3[0]].depth - 1;

                /* (the marker's two bars: its cross, one pixel thick) */
                vs_menu_tile(sp38, 0, 0, vs_getRGB888(colorIn.r, colorIn.g, colorIn.b),
                    vs_getXY(projected_vertices[var_s3[0]].x - 1, projected_vertices[var_s3[0]].y), vs_getWH(3, 1));
#ifdef ROOD_PC
                pc_ui_shapes_refs(pc_vertices, var_s3[0], -1, -1, -1);
#endif
                vs_menu_tile(sp38, 0, 0, vs_getRGB888(colorIn.r, colorIn.g, colorIn.b),
                    vs_getXY(projected_vertices[var_s3[0]].x, projected_vertices[var_s3[0]].y - 1), vs_getWH(1, 3));
#ifdef ROOD_PC
                pc_ui_shapes_refs(pc_vertices, var_s3[0], -1, -1, -1);
#endif
            }
        }
    }


    return 1;
}

static void _snapMapToRoom(vs_battle_scene* scene, int roomId)
{
    SVECTOR maxCorner;
    SVECTOR minCorner;
    int roomCount;
    int vertexCount;
    int i;
    int j;
    vs_battle_roomVertices* roomVertices;
    SVECTOR* vector;
    u_int zSum;
    vs_battle_room* room = scene->rooms;

    maxCorner.vx = 0x7FFF;
    maxCorner.vy = 0x7FFF;
    maxCorner.vz = 0x7FFF;
    minCorner.vx = -0x8000;
    minCorner.vy = -0x8000;
    minCorner.vz = -0x8000;
#ifdef ROOD_PC
    ++_pcEpoch; /* (the vertices jump: no in-between across it) */
#endif

    roomVertices = vs_battle_roomDataOf(scene, &room[roomId]);
    roomCount = scene->roomCount;
    vertexCount = roomVertices->vertexCount;
    vector = roomVertices->vertices;

    for (i = 0; i < vertexCount; ++i, ++vector) {
        if (maxCorner.vx > vector->vx) {
            maxCorner.vx = vector->vx;
        }
        if (maxCorner.vy > vector->vy) {
            maxCorner.vy = vector->vy;
        }
        if (maxCorner.vz > vector->vz) {
            maxCorner.vz = vector->vz;
        }
        if (minCorner.vx < vector->vx) {
            minCorner.vx = vector->vx;
        }
        if (minCorner.vy < vector->vy) {
            minCorner.vy = vector->vy;
        }
        if (minCorner.vz < vector->vz) {
            minCorner.vz = vector->vz;
        }
    }

    _centerPoint.vx = ((maxCorner.vx + minCorner.vx) / 2);
    zSum = maxCorner.vz + minCorner.vz;
    _centerPoint.vz = (int)(zSum + ((u_int)zSum >> 0x1F)) >> 1;
    _centerPoint.vy = minCorner.vy;

    for (j = 0; j < roomCount; ++j, ++room) {
        roomVertices = vs_battle_roomDataOf(scene, room);
        vertexCount = roomVertices->vertexCount;
        vector = (SVECTOR*)roomVertices;
        vector = (SVECTOR*)((short*)vector + 2);
        for (i = 0; i < vertexCount; ++i, ++vector) {
            vector->vx -= _centerPoint.vx;
            vector->vy -= _centerPoint.vy;
            vector->vz -= _centerPoint.vz;
        }
    }
    _centerPoint.vx = 0;
    _centerPoint.vz = 0;
    _centerPoint.vy = 0;
}

static void _setCenterpoint(vs_battle_scene* scene, int roomId)
{
    SVECTOR maxCorner;
    SVECTOR minCorner;
    int roomCount;
    int vertexCount;
    int i;
    vs_battle_roomVertices* roomVertices;
    SVECTOR* vector;
    u_int zSum;
    vs_battle_room* room = scene->rooms;

    maxCorner.vx = 0x7FFF;
    maxCorner.vy = 0x7FFF;
    maxCorner.vz = 0x7FFF;
    minCorner.vx = -0x8000;
    minCorner.vy = -0x8000;
    minCorner.vz = -0x8000;

    roomVertices = vs_battle_roomDataOf(scene, &room[roomId]);
    roomCount = scene->roomCount;
    vertexCount = roomVertices->vertexCount;
    vector = roomVertices->vertices;

    for (i = 0; i < vertexCount; ++i, ++vector) {
        if (maxCorner.vx > vector->vx) {
            maxCorner.vx = vector->vx;
        }
        if (maxCorner.vy > vector->vy) {
            maxCorner.vy = vector->vy;
        }
        if (maxCorner.vz > vector->vz) {
            maxCorner.vz = vector->vz;
        }
        if (minCorner.vx < vector->vx) {
            minCorner.vx = vector->vx;
        }
        if (minCorner.vy < vector->vy) {
            minCorner.vy = vector->vy;
        }
        if (minCorner.vz < vector->vz) {
            minCorner.vz = vector->vz;
        }
    }

    _centerPoint.vx = ((maxCorner.vx + minCorner.vx) / 2);
    zSum = maxCorner.vz + minCorner.vz;
    _centerPoint.vz = (int)(zSum + ((u_int)zSum >> 0x1F)) >> 1;
    _centerPoint.vy = minCorner.vy;
}

static void _smoothMapToCenterpoint(vs_battle_scene* scene)
{
    SVECTOR svector;
    int coord;
    int roomCount;
    int vertexCount;
    int j;
    int i;
    vs_battle_roomVertices* dataAddress;
    SVECTOR* vector;
    vs_battle_room* room;

    if (_centerPoint.vx == 0 && _centerPoint.vy == 0 && _centerPoint.vz == 0) {
        return;
    }

    coord = ABS(_centerPoint.vx);

    if (coord < 8) {
        svector.vx = _centerPoint.vx;
    } else {
        if (coord >= 0x81) {
            int var_v0 = _centerPoint.vx;
            if (_centerPoint.vx < 0) {
                var_v0 = _centerPoint.vx + 7;
            }
            svector.vx = var_v0 >> 3;
        } else if (_centerPoint.vx <= 0) {
            if (_centerPoint.vx < 0) {
                svector.vx = -8;
            }
        } else {
            svector.vx = 8;
        }
    }

    coord = ABS(_centerPoint.vy);

    if (coord < 8) {
        svector.vy = _centerPoint.vy;
    } else {
        if (coord >= 0x81) {
            int var_v0 = _centerPoint.vy;
            if (_centerPoint.vy < 0) {
                var_v0 = _centerPoint.vy + 7;
            }
            svector.vy = var_v0 >> 3;
        } else if (_centerPoint.vy <= 0) {
            if (_centerPoint.vy < 0) {
                svector.vy = -8;
            }
        } else {
            svector.vy = 8;
        }
    }

    coord = ABS(_centerPoint.vz);

    if (coord < 8) {
        svector.vz = _centerPoint.vz;
    } else {
        if (coord >= 0x81) {
            int var_v0 = _centerPoint.vz;
            do {
                if (_centerPoint.vz < 0) {
                    var_v0 = _centerPoint.vz + 7;
                }
                svector.vz = var_v0 >> 3;
            } while (0);
        } else if (_centerPoint.vz <= 0) {
            if (_centerPoint.vz < 0) {
                svector.vz = -8;
            }
        } else {
            svector.vz = 8;
        }
    }

    room = scene->rooms;
    roomCount = scene->roomCount;

    for (i = 0; i < roomCount; ++i) {
        dataAddress = vs_battle_roomDataOf(scene, room);
        vertexCount = dataAddress->vertexCount;
        vector = (SVECTOR*)dataAddress;
        vector = dataAddress->vertices;
        for (j = 0; j < vertexCount; ++j) {
            vector->vx -= svector.vx;
            vector->vy -= svector.vy;
            vector->vz -= svector.vz;
            ++vector;
        }
        ++room;
    }
    _centerPoint.vx -= svector.vx;
    _centerPoint.vy -= svector.vy;
    _centerPoint.vz -= svector.vz;
}

static void _scaleRoomVertices(vs_battle_scene* scene, int factor)
{
    SVECTOR* vector;
    int roomCount;
    int vertextCount;
    int j;
    int i;
    vs_battle_roomVertices* roomVertices;
    vs_battle_room* room;

    room = scene->rooms;
    roomCount = scene->roomCount;
#ifdef ROOD_PC
    ++_pcEpoch;
#endif

    for (i = 0; i < roomCount; ++i) {
        roomVertices = vs_battle_roomDataOf(scene, room);
        vertextCount = roomVertices->vertexCount;
        vector = (SVECTOR*)roomVertices;
        vector = (SVECTOR*)((int*)vector + 1);
        for (j = 0; j < vertextCount; ++j) {
            vector->vx *= factor;
            vector->vy *= factor;
            vector->vz *= factor;
            ++vector;
        }
        ++room;
    }
}

static void _buildYawMatrix(MATRIX* arg0, short arg1)
{
    int temp_s0 = vs_core_mathSineQ12(-arg1);
    int temp_v0 = vs_core_mathCosineQ12(-arg1);

    arg0->m[0][0] = temp_v0;
    arg0->m[0][1] = 0;
    arg0->m[0][2] = -temp_s0;
    arg0->m[1][0] = 0;
    arg0->m[1][1] = 0x1000;
    arg0->m[1][2] = 0;
    arg0->m[2][0] = temp_s0;
    arg0->m[2][1] = 0;
    arg0->m[2][2] = temp_v0;
}

static void _buildPitchMatrix(MATRIX* arg0, short arg1)
{
    int temp_s0 = vs_core_mathSineQ12(arg1);
    int temp_v0 = vs_core_mathCosineQ12(arg1);

    arg0->m[0][0] = 0x1000;
    arg0->m[0][1] = 0;
    arg0->m[0][2] = 0;
    arg0->m[1][0] = 0;
    arg0->m[1][1] = temp_v0;
    arg0->m[1][2] = -temp_s0;
    arg0->m[2][0] = 0;
    arg0->m[2][1] = temp_s0;
    arg0->m[2][2] = temp_v0;
}

static void _darkenBackground(void)
{
    /* The packets were linked with a draw mode in between; the chain drew the second sprite in the page the last one
     * named, the first in the one before it, and left the first mode (semi-transparency 3) set after them. */
    vs_menu_sprite(0x7FE, PC_ITEM_MODE(pc_frames_page(vs_main_frameBuf != 0 ? PC_FRAME_1 : PC_FRAME_0, 0, 0, 0)), 1, 1, 0, 0, 0, 192, 240, 0, 0, 0);
    {
        pc_item* first = pc_frame_item(pc_frame_count() - 1);
        if (first) {
            first->flags |= PC_ITEM_AFTER;
            first->after = (unsigned short)(PC_ITEM_MODE(getTPage(0, 3, 0, 0)) & 0x3fff);
        }
    }
    vs_menu_sprite(0x7FE, PC_ITEM_MODE(pc_frames_page(vs_main_frameBuf != 0 ? PC_FRAME_1 : PC_FRAME_0, 192, 0, 0)), 1, 1, 0, 192, 0, 128, 240, 0, 0, 0);
}

static int _getCurrentRoomIndex(vs_battle_scene* scene)
{
    int i;

    int roomCount = scene->roomCount;
    vs_battle_room* room = vs_battle_roomData.sectionF->rooms;
    int zoneId = room->zoneId;
    int mapId = room->mapId;
    room = scene->rooms;

    for (i = 0; i < roomCount; ++i, ++room) {
        if ((room->zoneId == zoneId) && (room->mapId == mapId)) {
            return _isCurrentScene = i;
        }
    }

    room = scene->rooms;
    _isCurrentScene = -1;
    mapId = 0;

    for (i = 0; i < roomCount; ++i, ++room) {
        if (room->visited != 0) {
            return i;
        }
    }
    return 0;
}

static void _updateRoomIndex(int searchForward)
{
    int currentIndex = _currentRoomIndex;
    vs_battle_room* room = ((vs_battle_scene*)vs_battle_sceneBuffer)->rooms;

    do {
        if (searchForward > 0) {
            _currentRoomIndex = _roomNamesTable[_currentRoomIndex].next;
        } else {
            _currentRoomIndex = _roomNamesTable[_currentRoomIndex].prev;
        }
    } while (room[_currentRoomIndex].visited == 0);

    if (currentIndex != _currentRoomIndex) {
        vs_main_playSfxDefault(0x7E, 0xB);
    }
}

static void _applyPalingScreenEffect(void)
{
    int y;

    /* (a draw mode alone, at the table's far end: what draws after it with no mode of its own has this one) */
    vs_menu_mode(0x7FE, PC_ITEM_MODE(getTPage(0, 3, 0, 0)));

    for (y = 0; y < 239; ++y) {
        int x;

        x = vs_core_mathSineQ12((_menuFramesCounter + y) << 6);
        if (y & 1) {
            if (x < 0) {
                x += 127;
            }
            x = x >> 7;
        } else {
            if (x < 0) {
                x += 127;
            }
            x = -(x >> 7);
        }

        /* (each sprite draws in the page the mode inserted after it names) */
        vs_menu_sprite(8, PC_ITEM_MODE(pc_frames_page(vs_main_frameBuf != 0 ? PC_FRAME_1 : PC_FRAME_0, 0, 0, 0)), 1, 0, 0x808080, x, y, 192, 1, 0, y,
            getClut(0, 0));

        x = vs_core_mathSineQ12((_menuFramesCounter + y) << 6);
        if (y & 1) {
            if (x < 0) {
                x += 127;
            }
            x = (x >> 7) + 192;
        } else {
            int offset;
            offset = x >> 7;
            if (x < 0) {
                offset = (x + 127) >> 7;
            }
            x = 192 - offset;
        }

        vs_menu_sprite(8, PC_ITEM_MODE(pc_frames_page(vs_main_frameBuf != 0 ? PC_FRAME_1 : PC_FRAME_0, 192, 0, 0)), 1, 0, 0x808080, x, y, 128, 1, 0, y,
            0);
    }
}

static void _drawUIControlsBackground(int x, int y, int w, int h)
{
    int i;
    int lineW;
    /* (the mode inserted at the slot's head after the four backgrounds is the one they draw in) */
    int mode = PC_ITEM_MODE(getTPage(2, 0, 192, 0));

    for (i = y, lineW = w; i < (y + h - 1); ++i, --lineW) {
        vs_menu_line_g(7, mode, 0, 0, vs_getRGB888(0x40, 0x38, 0x20), vs_getXY(x, i), vs_getRGB888(0x10, 0x10, 8),
            vs_getXY(x + lineW - 1, i));
    }
    x += 2;
    y += 2;
    vs_menu_f4(7, mode, 0, 0, vs_getXY(x, y), vs_getXY(x + w - 1, y), vs_getXY(x, y + h - 1), vs_getXY(x + w - h, y + h - 1));
}

#ifdef ROOD_PC
static char _legendControlsKey, _legendCompassKey; /* (the windows' keys: hud_bridge.c pc_ui_window_moved) */
#endif

static void _drawUIControls(void)
{
    static int uiXOffset;
#ifdef ROOD_PC
    static int visibleCommandsState;
    static int legendShift;
    if (_uiAnimationState == 0)
        legendShift = 0;
    int previousShift = legendShift;
    int previousX = _uiAnimationState == 0 ? -128 : uiXOffset;
#endif

    vs_battle_textBox* textBox = vs_battle_getTextBox(0);

    if (_uiAnimationState == 0) {

        uiXOffset = -128;
        ++_uiAnimationState;

    } else if (_uiAnimationState == 1) {
        if (uiXOffset < 0) {

            uiXOffset += 16;

            if (textBox != NULL) {
                textBox->y -= 8;
                textBox->yIndent -= 8;
            }
        }
    } else if (_uiAnimationState == 2) {
        if (uiXOffset >= -127) {

            uiXOffset -= 16;

            if (textBox != NULL) {
                textBox->y += 8;
                textBox->yIndent += 8;
            }
        }
    }

#ifdef ROOD_PC
    enum { legendHidden = -144, legendStep = 16 };
    if (_triggerHideUi && legendShift > legendHidden)
        legendShift -= legendStep;
    else if (!_triggerHideUi && legendShift < 0)
        legendShift += legendStep;
    if (legendShift == legendHidden && previousShift == legendHidden)
        return;
#else
    if (_triggerHideUi != 0)
        return;
#endif

    int displayX = uiXOffset;
    int commandsState = _menuCommandsState;
#ifdef ROOD_PC
    int controlsFirst = pc_frame_count();
    if (_uiAnimationState == 2) {
        /* Carry the last active legend off the screen with the background
         * transition. Its 130-pixel extent has six steps in which to clear. */
        enum { legendWidth = 130, closeSteps = (128 - 32) / 16 };
        int closeSpeed = (legendWidth + closeSteps - 1) / closeSteps;
        displayX = (displayX / 16) * closeSpeed;
        previousX = (previousX / 16) * closeSpeed;
        commandsState = visibleCommandsState;
    } else {
        visibleCommandsState = commandsState;
    }
    displayX += legendShift;
    previousX += previousShift;
#endif
    if (vs_main_stateFlags.mapPaling[_currentScene] == 0) {
        int index = displayX;

        vs_mainmenu_renderButton(
            buttonIdL1, index + 8, 15, vs_scratch_menu()->orderingTable + 24);
        vs_mainmenu_renderButton(
            buttonIdR1, displayX + 64, 15, vs_scratch_menu()->orderingTable + 24);
        vs_mainmenu_renderButton(
            buttonIdL2, displayX + 8, 33, vs_scratch_menu()->orderingTable + 24);
        vs_mainmenu_renderButton(
            buttonIdR2, displayX + 8, 52, vs_scratch_menu()->orderingTable + 24);
        vs_mainmenu_renderButton(
            buttonIdCircle, displayX + 8, 70, vs_scratch_menu()->orderingTable + 24);

        switch (commandsState) {
        case 0: {
            int v = ((displayX + 28) & 0xFFFF) | 0x120000;

            vs_battle_renderTextRawColor(
                "BACK", v, vs_getRGB888(128, 128, 128), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("NEXT", vs_getXY(displayX + 84, 18),
                vs_getRGB888(128, 128, 128), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("ROTATION", vs_getXY(displayX + 28, 36),
                vs_getRGB888(128, 128, 128), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("ZOOM", vs_getXY(displayX + 28, 54),
                vs_getRGB888(128, 128, 128), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("MENU", vs_getXY(displayX + 28, 72),
                vs_getRGB888(128, 128, 128), vs_scratch_menu()->orderingTable + 24);
            break;
        }

        case 1: {
            int v = ((displayX + 28) & 0xFFFF) | 0x120000;

            vs_battle_renderTextRawColor(
                "BACK", v, vs_getRGB888(128, 128, 128), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("NEXT", vs_getXY(displayX + 84, 18),
                vs_getRGB888(128, 128, 128), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("ROTATION", vs_getXY(displayX + 28, 36),
                vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("ZOOM", vs_getXY(displayX + 28, 54),
                vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("MENU", vs_getXY(displayX + 28, 72),
                vs_getRGB888(128, 128, 128), vs_scratch_menu()->orderingTable + 24);
            break;
        }

        case 2: {
            int v = ((displayX + 28) & 0xFFFF) | 0x120000;

            vs_battle_renderTextRawColor(
                "BACK", v, vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("NEXT", vs_getXY(displayX + 84, 18),
                vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("ROTATION", vs_getXY(displayX + 28, 36),
                vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("ZOOM", vs_getXY(displayX + 28, 54),
                vs_getRGB888(128, 128, 128), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("MENU", vs_getXY(displayX + 28, 72),
                vs_getRGB888(128, 128, 128), vs_scratch_menu()->orderingTable + 24);
            break;
        }

        case 3: {
            int v = ((displayX + 28) & 0xFFFF) | 0x120000;

            vs_battle_renderTextRawColor(
                "BACK", v, vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("NEXT", vs_getXY(displayX + 84, 18),
                vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("ROTATION", vs_getXY(displayX + 28, 36),
                vs_getRGB888(128, 128, 128), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("ZOOM", vs_getXY(displayX + 28, 54),
                vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("MENU", vs_getXY(displayX + 28, 72),
                vs_getRGB888(128, 128, 128), vs_scratch_menu()->orderingTable + 24);
            break;
        }

        case 4: {
            int v = ((displayX + 28) & 0xFFFF) | 0x120000;

            vs_battle_renderTextRawColor(
                "BACK", v, vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("NEXT", vs_getXY(displayX + 84, 18),
                vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("ROTATION", vs_getXY(displayX + 28, 36),
                vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("ZOOM", vs_getXY(displayX + 28, 54),
                vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("MENU", vs_getXY(displayX + 28, 72),
                vs_getRGB888(128, 128, 128), vs_scratch_menu()->orderingTable + 24);
            break;
        }

        case 5: {
            int v = ((displayX + 28) & 0xFFFF) | 0x120000;

            vs_battle_renderTextRawColor(
                "BACK", v, vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("NEXT", vs_getXY(displayX + 84, 18),
                vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("ROTATION", vs_getXY(displayX + 28, 36),
                vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("ZOOM", vs_getXY(displayX + 28, 54),
                vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            vs_battle_renderTextRawColor("MENU", vs_getXY(displayX + 28, 72),
                vs_getRGB888(32, 32, 32), vs_scratch_menu()->orderingTable + 24);
            break;
        }
        }

        _drawUIControlsBackground(displayX + 16, 18, 114, 12);
        _drawUIControlsBackground(displayX + 16, 36, 96, 12);
        _drawUIControlsBackground(displayX + 16, 54, 78, 12);
        _drawUIControlsBackground(displayX + 16, 72, 60, 12);

#ifdef ROOD_PC
        /* (the controls and the compass slide in and out as windows: drawn each image where they are between the game frames) */
        pc_ui_window_moved(&_legendControlsKey, controlsFirst, pc_frame_count(), displayX - previousX, 0);
        int compassFirst = pc_frame_count();
        _renderCompass(62 + legendShift, 184, _cameraAngles.vy);
        pc_ui_window_moved(&_legendCompassKey, compassFirst, pc_frame_count(), legendShift - previousShift, 0);
#else
        _renderCompass(62, 184, _cameraAngles.vy);
#endif

    } else {
        vs_battle_renderTextRawColor("JAMMING", vs_getXY(displayX + 28, 18),
            vs_getRGB888(128, 128, 128), vs_scratch_menu()->orderingTable + 24);
#ifdef ROOD_PC
        pc_ui_window_moved(&_legendControlsKey, controlsFirst, pc_frame_count(), displayX - previousX, 0);
#endif
    }
}

static RECT _iconRects[] = { { 104, 144, 18, 8 }, { 144, 216, 44, 7 }, { 128, 56, 22, 8 },
    { 218, 144, 36, 8 } };
static RECT vs_menu_mapDoorMarkerUpperRects[] = { { 160, 144, 16, 16 }, { 176, 144, 16, 16 } };
static RECT vs_menu_mapDoorMarkerLowerRects[] = { { 192, 144, 26, 8 }, { 216, 160, 39, 8 } };

static void _renderIcon(int id, int x, int y)
{
    RECT* icon = &_iconRects[id];

    vs_menu_ft4(7, 0, vs_iconsPage(0), vs_fontClut(0, 16, 0), 0, 1, 0, vs_getXY(x - icon->w / 2, y),
        vs_getXY(icon->w + (x - icon->w / 2), y), vs_getXY(x - icon->w / 2, y + 8), vs_getXY(icon->w + (x - icon->w / 2), y + 8),
        icon->x | (icon->y << 8), (icon->x + icon->w) | (icon->y << 8), icon->x | ((icon->y + 8) << 8),
        (icon->x + icon->w) | ((icon->y + 8) << 8));
}

static void vs_menu_mapDrawDoorStateMarker(int x, int y, int id)
{
    RECT* rect0;
    RECT* rect1;
    int temp;
    int s6 = (id - 1);

    id = vs_main_stateFlags.doorLockStates[id] & 1;
    rect0 = &vs_menu_mapDoorMarkerUpperRects[id];

    temp = s6 & 0x7F;

    vs_menu_ft4(7, 0, vs_iconsPage(0), vs_fontClut(2, 16, 0), 0, 1, 0, vs_getXY(x - (rect0->w / 2), y),
        vs_getXY(rect0->w + (x - rect0->w / 2), y), vs_getXY(x - (rect0->w / 2), rect0->h + y),
        vs_getXY(rect0->w + (x - rect0->w / 2), rect0->h + y), rect0->x | (rect0->y << 8),
        (rect0->x + rect0->w) | (rect0->y << 8), rect0->x | ((rect0->y + rect0->h) << 8),
        (rect0->x + rect0->w) | ((rect0->y + rect0->h) << 8));

    y += rect0->h;
    rect1 = &vs_menu_mapDoorMarkerLowerRects[id];

    vs_menu_ft4(7, 0, vs_iconsPage(0), vs_fontClut(0, 32, 0), 0, 1, 0, vs_getXY(x - (rect1->w / 2), y),
        vs_getXY(rect1->w + (x - rect1->w / 2), y), vs_getXY(x - (rect1->w / 2), rect1->h + y),
        vs_getXY(rect1->w + (x - rect1->w / 2), rect1->h + y), rect1->x | (rect1->y << 8),
        (rect1->x + rect1->w) | (rect1->y << 8), rect1->x | ((rect1->y + rect1->h) << 8),
        (rect1->x + rect1->w) | ((rect1->y + rect1->h) << 8));

    _addMapLabel(x, y, 0, temp);
}

/**
 * Renders the door name and line.
 */
static void _renderDoorName(int x, int y, int doorId)
{
    int linePivotX;
    int xOffset = 186 - x;
    vs_battle_menuItem_t* menuItem;

    if (xOffset < 0) {
        xOffset += 3;
    }

    linePivotX = xOffset >> 2;

    if (linePivotX >= 0) {
        linePivotX = 186 - linePivotX;
    } else {
        linePivotX = 186;
    }

    _insertLine(x, y, linePivotX, _mapLabelY + 8);
    _insertLine(linePivotX, _mapLabelY + 8, 194, _mapLabelY + 8);

    menuItem =
        vs_battle_setMenuItem(0, 194, _mapLabelY, 128, 0, (char*)&_doors[_doors[doorId]]);
    menuItem->backgroundWidth = 16;

    _mapLabelY -= 16;

    vs_battle_renderMenuItem(menuItem);
    vs_battle_getMenuItem(0)->state = 0;
}

static void _insertLine(int x0, int y0, int x1, int y1)
{
    vs_menu_line(8, 0, 0, vs_getRGB888(128, 128, 128), vs_getXY(x0, y0), vs_getXY(x1, y1));
}

static void _renderCompass(int x, int y, int angle)
{
    int i;
    int uCoords[] = { 0x30, 0x40, 0x48, 0x38 };
    int v;
    int new_var4;

    for (i = 0; i < 8; ++i) {

        _computeRotatedRect(x, y, 43, 3, angle + (i * 256));

        new_var4 = 45;

        if (!(i & 3)) {
            v = 128;
        } else {
            v = 132;
        }

        vs_menu_ft4(7, 0, vs_battleSheetPage(1), vs_fontClut(2, 0, 1), 1, 1, 0,
            vs_getXY(_compassBounds[0].x, _compassBounds[0].y), vs_getXY(_compassBounds[1].x, _compassBounds[1].y),
            vs_getXY(_compassBounds[2].x, _compassBounds[2].y), vs_getXY(_compassBounds[3].x, _compassBounds[3].y), 2 | (v << 8),
            new_var4 | (v << 8), 2 | ((v + 3) << 8), new_var4 | ((v + 3) << 8));
    }

    _computeRotatedRect(x, y, 39, 39, angle + 0x200);

    for (i = 0; i < 4; ++i) {

        vs_menu_ft4(6, 0, vs_battleSheetPage(0), i == 0 ? vs_fontClut(2, 0, 2) : vs_fontClut(2, 48, 3), 0, 1, 0,
            vs_getXY(_compassBounds[i].x - 3, _compassBounds[i].y - 3), vs_getXY(_compassBounds[i].x + 4, _compassBounds[i].y - 3),
            vs_getXY(_compassBounds[i].x - 3, _compassBounds[i].y + 4), vs_getXY(_compassBounds[i].x + 4, _compassBounds[i].y + 4),
            uCoords[i] | (128 << 8), (uCoords[i] + 7) | (128 << 8), uCoords[i] | (135 << 8), (uCoords[i] + 7) | (135 << 8));

        vs_menu_ft4(6, 0, vs_battleSheetPage(1), i == 0 ? vs_fontClut(2, 16, 1) : vs_fontClut(2, 0, 1), 1, 1, 0,
            vs_getXY(_compassBounds[i].x - 6, _compassBounds[i].y - 6), vs_getXY(_compassBounds[i].x + 7, _compassBounds[i].y - 6),
            vs_getXY(_compassBounds[i].x - 6, _compassBounds[i].y + 7), vs_getXY(_compassBounds[i].x + 7, _compassBounds[i].y + 7),
            1 | (137 << 8), 14 | (137 << 8), 1 | (150 << 8), 14 | (150 << 8));
    }

    _computeRotatedRect(x, y, 15, 15, (angle - _cameraAngles.vz) + 0x200);
    _computeRotatedRect(
        _compassBounds[0].x, _compassBounds[0].y, 15, 17, angle - _cameraAngles.vz);

    vs_menu_ft4(6, 0, vs_battleSheetPage(0), vs_fontClut(2, 32, 1), 1, 1, 0, vs_getXY(_compassBounds[0].x, _compassBounds[0].y),
        vs_getXY(_compassBounds[1].x, _compassBounds[1].y), vs_getXY(_compassBounds[2].x, _compassBounds[2].y),
        vs_getXY(_compassBounds[3].x, _compassBounds[3].y), 0x14 | (0x88 << 8), 0x23 | (0x88 << 8), 0x14 | (0x99 << 8),
        0x23 | (0x99 << 8));
}

static void _computeRotatedRect(int arg0, int arg1, int arg2, int arg3, int arg4)
{
    int i;
    int temp_s1 = vs_core_mathSineQ12(arg4);
    int temp_v0 = vs_core_mathCosineQ12(arg4);

    _compassBounds[0].x = (-arg2 * temp_v0) + (arg3 * temp_s1);
    _compassBounds[0].y = (-arg3 * temp_v0) - (arg2 * temp_s1);
    _compassBounds[1].x = (arg2 * temp_v0) + (arg3 * temp_s1);
    _compassBounds[1].y = (-arg3 * temp_v0) + (arg2 * temp_s1);
    _compassBounds[2].x = -_compassBounds[1].x;
    _compassBounds[2].y = -_compassBounds[1].y;
    _compassBounds[3].x = -_compassBounds[0].x;
    _compassBounds[3].y = -_compassBounds[0].y;

    for (i = 0; i < 4; ++i) {
        _compassBounds[i].x = _compassBounds[i].x / ONE / 2;
        _compassBounds[i].y = _compassBounds[i].y / ONE / 2;
        _compassBounds[i].x = _compassBounds[i].x + arg0;
        _compassBounds[i].y = _compassBounds[i].y + arg1;
    }
}

/**
 * Renders the map name and line.
 */
static void _renderConnectingMapName(int x, int y, int mapId)
{
    int linePivotX;
    vs_battle_menuItem_t* menuItem;
    int areaVisited;
    int xOffset = 170 - x;

    if (xOffset < 0) {
        xOffset += 3;
    }

    linePivotX = xOffset >> 2;

    if (linePivotX < 0) {
        linePivotX = 170;
    } else {
        linePivotX = 170 - linePivotX;
    }

    _insertLine(x, y, linePivotX, _mapLabelY + 8);
    _insertLine(linePivotX, _mapLabelY + 8, 194, _mapLabelY + 8);

    areaVisited = vs_main_mapStatus.areaFlags[mapId >> 5] & (1 << (mapId & 0x1F));

    if (!areaVisited) {
        mapId = VS_connectingMaps_INDEX_notVisited;
    }

    menuItem = vs_battle_setMenuItem(
        0, 178, _mapLabelY, 144, 0, (char*)&_connectingMaps[_connectingMaps[mapId]]);
    menuItem->backgroundWidth = 8;

    _mapLabelY -= 16;

    vs_battle_renderMenuItem(menuItem);
    vs_battle_getMenuItem(0)->state = 0;
}

static void _addMapLabel(int x, int y, int type, int labelId)
{
    _mapLabels[_mapLabelCount].x = x;
    _mapLabels[_mapLabelCount].y = y;
    _mapLabels[_mapLabelCount].type = type;
    _mapLabels[_mapLabelCount].id = labelId;
    ++_mapLabelCount;
}

static void renderMapLabels(void)
{
    int i;

    if ((_menuCommandsState == 5) || (_triggerHideUi != 0)) {
        return;
    }

    for (i = 0; i < _mapLabelCount; ++i) {
        if (_mapLabels[i].type == 0) {
            _renderDoorName(_mapLabels[i].x, _mapLabels[i].y, _mapLabels[i].id);
        }
    }

    for (i = 0; i < _mapLabelCount; ++i) {
        if (_mapLabels[i].type != 0) {
            _renderConnectingMapName(_mapLabels[i].x, _mapLabels[i].y, _mapLabels[i].id);
        }
    }
}

static int vs_menu_mapShouldDrawDoorStateMarker(int arg0, int arg1, int arg2)
{
    u_int temp_a2 = arg0 - 0x41;

    if ((temp_a2 < 7) && ((vs_field_roomSigilDoorUnlockByte(arg1, arg2, temp_a2) != 0))) {
        return 0;
    }
    return vs_main_stateFlags.doorLockStates[arg0] < 2;
}

#ifdef ROOD_PC
/* The Map frame's side of MENU5 (pc/src/ui/map_bridge.c). Everything here is
 * MENU5's own statements, run at MENU5's own input point (processInput), so
 * the game state ends as the pad would leave it. */

/* Framed only while both sides agree: MENU5's latch and the bridge's frame of
 * this run. A save state brings MENU5's statics back but not the host's
 * model; then MENU5 falls back to its own controls help and list for the
 * rest of the run (its list initialised when it was open). */
static int _pcFramedNow(void)
{
    if (_pcFramed && !pc_ui_map_framed(_pcRun)) {
        _pcFramed = 0;
        _pcListLost = _menuState == 2; /* displayMapMenu */
    }
    return _pcFramed;
}

/* displayMapMenu's list: the frame's, or MENU5's own. */
static int _pcMapSelection(void)
{
    if (_pcFramedNow()) {
        return pc_ui_map_frame_list();
    }
    if (_pcListLost) {
        _pcListLost = 0;
        return _mapSelectionMenu(1);
    }
    return _mapSelectionMenu(0);
}

/* What the frame draws, read once per _menuManager frame (no writes). */
static void _pcPublish(void)
{
    pc_ui_map_game g;
    vs_battle_scene* scene = vs_battle_sceneBuffer;

    g.exec_state = 7;
    g.menu_state = _menuState;
    g.scene = _currentScene;
    g.scene_row = _currentSceneRow;
    g.room = _currentRoomIndex;
    g.is_current_scene = _isCurrentScene;
    g.yaw = _cameraAngles.vy;
    g.pitch = _cameraAngles.vx;
    g.yaw0 = _cameraAngles.vz;
    g.distance = _cameraDistance;
    g.gx = _geomOffsetX;
    g.gy = _geomOffsetY;
    g.hide_ui = _triggerHideUi;
    g.is_paling = _isPaling;
    g.paled = vs_main_stateFlags.mapPaling[_currentScene];
    g.quit_state = _quitState;
    g.cmd_state = _menuCommandsState;
    g.room_count = scene != NULL ? scene->roomCount : 0;
    g.rooms = scene != NULL ? scene->rooms : NULL;
    g.room_names = _roomNamesTable;
    g.paling_text = _pcPalingText;
    pc_ui_map_frame_publish(&g);
}

/* The rooms for the frame's native render (map_frame.h pc_ui_map_frame_view):
 * the view _renderRoom projects with (the geometry offset _renderMap has just
 * set is in the screen), each visited room's data, and its points as
 * _renderRoom decides them (1526-1634; reads only): a locked door (the
 * padlock, the door's name), an exit (its tag and the other area's name), a
 * door, the door Ashley came by (blinking), a marked spot's tags (cycled by
 * the game, listed here). */
static void _pcPublishMap(vs_battle_scene* scene)
{
    vs_gte_screen screen = vs_gte_screen_current();
    vs_battle_room* room = scene->rooms;
    int i;
    int k;

    pc_ui_map_frame_view((const short(*)[3])_cameraView.rot, _cameraView.t, screen.ofx, screen.ofy, screen.h,
        screen.dqa, screen.dqb, _currentRoomIndex, _isCurrentScene, _pcEpoch);
    for (i = 0; i < scene->roomCount; ++i, ++room) {
        u_char* p;
        int n;
        int list;
        int current = i == _currentRoomIndex;
        int ashley = i == _isCurrentScene;

        if (room->visited == 0) {
            continue;
        }
        p = vs_battle_roomDataOf(scene, room);
        pc_ui_map_frame_room(i, p);
        n = *(int*)p;
        p += 4 + n * 8;
        for (list = 0; list < 4; ++list) { /* triangles, quads, edges, lines */
            n = *(int*)p;
            p += 4 + n * 4;
        }
        n = *(int*)p;
        p += 4;
        for (k = 0; k < n; ++k, p += 4) {
            int kind = 0;
            int tags[5];
            int tagCount = 0;
            int entered = ashley && k == vs_battle_doorEntered;
            int mapId;

            if (p[3] != 0 && current && vs_menu_mapShouldDrawDoorStateMarker(p[3], room->zoneId, room->mapId) != 0) {
                pc_ui_map_frame_mark(i, p[0], PC_UI_MAP_MARK_LOCK, tags, 0, vs_main_stateFlags.doorLockStates[p[3]] & 1,
                    &_doors[_doors[(p[3] - 1) & 0x7F]]);
                continue;
            }
            if ((p[2] & 4) && current) {
                kind |= PC_UI_MAP_MARK_EXIT | (entered ? PC_UI_MAP_MARK_ENTERED : 0);
            }
            if (current && p[2] == 0) {
                kind |= PC_UI_MAP_MARK_DOOR | (entered ? PC_UI_MAP_MARK_ENTERED : 0);
            }
            if ((p[2] & 0xB) && ashley) {
                tags[tagCount++] = PC_UI_MAP_TAG_ASHLEY;
            }
            if ((p[2] & 2) && current) {
                tags[tagCount++] = PC_UI_MAP_TAG_ICON2;
            }
            if ((p[2] & 8) && current) {
                tags[tagCount++] = PC_UI_MAP_TAG_ICON1;
                tags[tagCount++] = PC_UI_MAP_TAG_ICON2;
                tags[tagCount++] = PC_UI_MAP_TAG_ICON3;
            }
            if ((p[2] & 0x10) && current) {
                tags[tagCount++] = PC_UI_MAP_TAG_ICON3;
            }
            if (tagCount > 0) {
                kind |= PC_UI_MAP_MARK_SPOT;
            }
            if (kind == 0) {
                continue;
            }
            mapId = p[1];
            if ((kind & PC_UI_MAP_MARK_EXIT)
                && !(vs_main_mapStatus.areaFlags[mapId >> 5] & (1 << (mapId & 0x1F)))) {
                mapId = VS_connectingMaps_INDEX_notVisited; /* _renderConnectingMapName */
            }
            pc_ui_map_frame_mark(i, p[0], kind, tags, tagCount, 0,
                (kind & PC_UI_MAP_MARK_EXIT) ? &_connectingMaps[_connectingMaps[mapId]] : NULL);
        }
    }
    pc_ui_map_frame_view_end();
}

/* A visited room of the shown area (room rows, the frame's < >): as R1 / L1
 * end (_updateRoomIndex: the step sound; _setCenterpoint, 773-783; the room
 * name's text box, 785-787). */
static void _pcSetRoom(int roomIndex)
{
    vs_battle_scene* scene = vs_battle_sceneBuffer;

    if (roomIndex < 0 || roomIndex >= scene->roomCount
        || scene->rooms[roomIndex].visited == 0 || roomIndex == _currentRoomIndex) {
        return;
    }
    vs_main_playSfxDefault(0x7E, 0xB);
    _currentRoomIndex = roomIndex;
    _setCenterpoint(vs_battle_sceneBuffer, _currentRoomIndex);
    vs_battle_setTextBox(0, _roomNamesTable[_currentRoomIndex].name);
}

/* Start (processInput 712-721): the view and the room back to the opening's. */
static void _pcResetView(void)
{
    _geomOffsetX = 0;
    _geomOffsetY = 0;
    _cameraDistance = ONE * 3 / 16;
    _cameraAngles.vx = 0x238;
    _cameraAngles.vy = 0x800 - (u_short)vs_view.camera.angles.vy;
    _currentRoomIndex = _getCurrentRoomIndex(vs_battle_sceneBuffer);

    _snapMapToRoom(vs_battle_sceneBuffer, _currentRoomIndex);
}

/* Circle's area list (_mapSelectionMenu's init, 1009-1044, and
 * _configureMapMenu, 133-163): the same rows, the same current row, the
 * same cursor memories written; the list itself is the frame's
 * (map_bridge.c, MAINMENU 58EC.c's rows list ported), so no menu rows are
 * set up (vs_mainmenu_setMenuRows' cursorMemory save / restore nets zero). */
static void _pcListOpen(void)
{
    int ids[32];
    int count = 0;
    int currentMap = 0;
    int highlight;
    int i;

    for (i = 1; i < 32; ++i) {
        if (vs_main_mapStatus.areaFlags[i >> 5] & (1 << (i & 0x1F))) {
            _sceneRowIdMap[count] = i;
            ids[count] = i;
            if (_currentScene == i) {
                currentMap = count;
            }
            ++count;
        }
    }
    if (count == 0) { /* _mapSelectionMenu returns -2 before configuring */
        pc_ui_map_frame_list_open(ids, 0, 0x80, 0, 0);
        return;
    }
    if (_currentSceneRow == 0) {
        currentMap = 0x80;
    }
    if (_currentMapRow == -1) {
        _currentMapRow = currentMap;
    }
    highlight = 0x80;
    if (!(currentMap & 0x80) && _currentMapRow < count) {
        highlight = _currentMapRow;
    }
    currentMap &= 0x7F;
    if ((count < 9) || (currentMap < 8)) {
        vs_menu_frameworkMenuMemory.cursorMemories[0] = currentMap;
        vs_menu_frameworkMenuMemory.cursorMemories[1] = 0;
    } else if (currentMap >= (count - 8)) {
        vs_menu_frameworkMenuMemory.cursorMemories[0] = currentMap - (count - 9);
        vs_menu_frameworkMenuMemory.cursorMemories[1] = count - 9;
    } else {
        vs_menu_frameworkMenuMemory.cursorMemories[0] = 4;
        vs_menu_frameworkMenuMemory.cursorMemories[1] = currentMap - 4;
    }
    pc_ui_map_frame_list_open(ids, count, highlight, vs_menu_frameworkMenuMemory.cursorMemories[0],
        vs_menu_frameworkMenuMemory.cursorMemories[1]);
}

/* The frame's requests (map_frame.h), from processInput. Phase 0: one
 * discrete request (returns 1 when one was taken: the frame's input this
 * frame). Phase 1: one rotate, zoom or pan (returns the controls state the
 * pad's would set: 3 rotate, 2 zoom, 0 pan), dropped while the pad moves the
 * view (padActive or a camera button / the right stick held). */
static int _pcApply(int phase, int padActive)
{
    pc_ui_map_req req;
    vs_battle_scene* scene = vs_battle_sceneBuffer;
    int roomIndex = _currentRoomIndex;
    int i;

    if (phase == 0) {
        if (!pc_ui_map_frame_take(&req, 1)) {
            return 0;
        }
        switch (req.kind) {
        case PC_UI_MAP_REQ_AREA:
        case PC_UI_MAP_REQ_LIST:
            /* Circle (583-595); an area's row is then confirmed by the list */
            vs_main_playSfxDefault(0x7E, 5);
            _menuState = 2; /* displayMapMenu */
            if (_hideUi != 0) {
                _hideUi = 0;
                _setNextAction(1);
            }
            _pcListOpen();
            return 1;
        case PC_UI_MAP_REQ_QUIT:
        case PC_UI_MAP_REQ_TAB:
            /* Cross / Triangle (597-607); a tab is Cross with the tab kept */
            vs_main_playSfxDefault(0x7E, 6);
            if (req.kind == PC_UI_MAP_REQ_QUIT && req.a == 2) {
                _quitState = 2;
            }
            _menuState = 3; /* quit */
            vs_battle_dismissTextBox(0);
            return 1;
        case PC_UI_MAP_REQ_HIDE:
            _triggerHideUi ^= 1; /* Select (547) */
            return 1;
        }
        if (vs_main_stateFlags.mapPaling[_currentScene] != 0) {
            return 1; /* a paled area takes nothing else (609) */
        }
        switch (req.kind) {
        case PC_UI_MAP_REQ_ROOM:
            _pcSetRoom(req.a);
            break;
        case PC_UI_MAP_REQ_STEP:
            /* R1 / L1 (773-787); _updateRoomIndex never ends without a visited room */
            for (i = 0; i < scene->roomCount; ++i) {
                if (scene->rooms[i].visited != 0) {
                    break;
                }
            }
            if (i < scene->roomCount) {
                _updateRoomIndex(req.a > 0 ? 1 : -1);
                _setCenterpoint(vs_battle_sceneBuffer, _currentRoomIndex);
                if (roomIndex != _currentRoomIndex) {
                    vs_battle_setTextBox(0, _roomNamesTable[_currentRoomIndex].name);
                }
            }
            break;
        case PC_UI_MAP_REQ_RESET:
            _pcResetView();
            break;
        }
        return 1;
    }

    if (padActive
        || (vs_main_buttonsPreviousState
            & (PADL1 | PADR1 | PADL2 | PADR2 | PADstart | PADLup | PADLdown | PADLleft
                | PADLright))
        || ABS(vs_main_stickPosBuf.rStickX - 128) > 64
        || ABS(vs_main_stickPosBuf.rStickY - 128) > 64) {
        while (pc_ui_map_frame_take(&req, 0)) { }
        return 0;
    }
    if (!pc_ui_map_frame_take(&req, 0)) {
        return 0;
    }
    switch (req.kind) {
    case PC_UI_MAP_REQ_ORBIT: /* the left stick / L2 (615-680) */
        _cameraAngles.vy += req.a;
        i = _cameraAngles.vx + req.b;
        _cameraAngles.vx = i < 0 ? 0 : i > 1024 ? 1024 : i;
        return 3;
    case PC_UI_MAP_REQ_ZOOM: /* R2 (681-711) */
        i = _cameraDistance + req.a;
        _cameraDistance = i < ONE / 8 ? ONE / 8 : i > ONE / 4 ? ONE / 4 : i;
        return 2;
    case PC_UI_MAP_REQ_PAN: /* the right stick / D-pad (723-771): steps of 4, so
                             * the D-pad's check-then-add still stops at the clamps */
        i = _geomOffsetX + req.a / 4 * 4;
        _geomOffsetX = i < -96 ? -96 : i > 96 ? 96 : i;
        i = _geomOffsetY + req.b / 4 * 4;
        _geomOffsetY = i < -80 ? -80 : i > 80 ? 80 : i;
        return 0;
    }
    return 0;
}
#endif
