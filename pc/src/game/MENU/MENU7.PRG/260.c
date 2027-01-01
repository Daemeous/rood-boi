#include "pc/src/game/menuItem.h"
#include "pc/src/game/immediateItem.h"
#include "260.h"
#include "pc/src/snapshot.h"
#include "pc/src/game/SLUS_010.40/sfx.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/573B8.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/func_8006B57C_t.h"
#include "pc/src/game/MENU/MAINMENU.PRG/C48.h"
#include "pc/src/game/MENU/MAINMENU.PRG/2D10.h"
#include "pc/src/game/MENU/MAINMENU.PRG/58EC.h"
#include "build/assets/MENU/MENU7.PRG/container.h"
#include "build/assets/MENU/MCMAN.BIN.h"
#include "build/src/include/lbas.h"
#include "build/src/include/asset_ids.h"
#include "vs_string.h"
#include "gpu.h"
#include <memory.h>
#include "pc/src/memory_card.h"
#include "pc/src/save_picture.h"
#include "pc/src/game_save_live.h"
#include <string.h>
#include "pc/src/pad_input.h"

#ifdef ROOD_PC
#include "pc/src/classic/classic_hook.h"
#include "pc/src/ui/container_caps.h"
#include "pc/src/ui/container_resident.h"
/* Modern menus, the native Data screen (pc/src/ui/data_menu7.h,
 * data_bridge.c): framed, this screen runs unchanged with its drawing gated. */
#include "pc/src/ui/data_menu7.h"
#include "pc/src/game/spriteItem.h"
#include "pc/src/disc_text.h"
#include "pc/src/hud/ui_damage.h"
#include "pc/src/game/interfaceImages.h"

static int _pcNoDraw;
static int _pcFramed;
static unsigned _pcGated;
static int _pcRun;
static int _pcPictureDone;
static char _pcSaveRefusal[96]; /* why a save off a save point is refused, in the plugin's words; "" none */
#define vs_battle_renderTextRaw(s, xy, ot)                                                       \
    ((void)(_pcNoDraw ? (++_pcGated, 0) : (vs_battle_renderTextRaw(s, xy, ot), 0)))
#define vs_mainmenu_setInformationMessage(s)                                                     \
    ((void)(_pcNoDraw ? (++_pcGated, 0) : (vs_mainmenu_setInformationMessage(s), 0)))
/* the Container's _promptYesNo cursor (container_bridge.c), stepped as the real one */
#define vs_battle_drawCursor(a, b) \
    (_pcNoDraw ? (++_pcGated, ((a) + 1) & 0xF) : vs_battle_drawCursor(a, b))
/* A draw at once: made, then given back undrawn, so the code around it steps as it does unframed. */
static void _pcNowEnd(int first)
{
    if (_pcNoDraw) {
        ++_pcGated;
        pc_frame_rewind(first);
    } else
        vs_now_end(first);
}
#define vs_now_end _pcNowEnd
#endif

enum slotState_e {
    slotStateUnavailable = 0,
    slotStateAvailable = 1,
    slotStateTemporary = 2,
    slotStateInUse = 3
};

typedef struct {
    enum slotState_e slotState;
    u_int generation;
    int formatSignature;
} saveBase_t;

typedef struct {
    vs_Gametime_t gameTime;
    u_short cumulativeSaveCount;
    u_short currentGameSaveCount;
    u_short currentHP;
    u_short maxHP;
    char saveLocation;
    char clearCount;
    char mapCompletion;
    char unk1B;
    u_short currentMP;
    u_short maxMP;
} stats_t;

typedef struct {
    saveBase_t base;
    stats_t stats;
    u_short cardTitleTail[16];
} saveFileSubInfo_t;

typedef struct {
    u_int key;
    saveFileSubInfo_t summary;
    unsigned char zone, room; /* a room save's (saveLocation PC_SAVE_LOCATION_ROOM) */
    char reserved46[0x1A];
    char iconHeaderBytes[0x20];
} saveFileInfo_t;

enum fileMenuElementState_e {
    fileMenuElementStateInactive = 0,
    fileMenuElementStateStatic = 1,
    fileMenuElementStateAnimateX = 2,
    fileMenuElementStateAnimateY = 3,
    fileMenuElementStateAnimateNegX = 4
};

typedef struct {
    char state;
    unsigned char slotId;
    char outertextBlendFactor;
    char innertextBlendFactor;
    char selected;
    char slotUnavailable;
    char saveLocation;
    char picture; /* 1 + the row picture cell the panel draws instead of the place's own, 0 none */
    short targetPosition;
    short unkA;
    short x;
    short y;
    short w;
    short h;
    char text[32];
} fileMenuElements_t;

typedef struct {
    u_short locationCluts[2][256];
    char fileIconPalettes[7][32];
    char fileIconBitmaps[7][128];
    char unk860[7][128];
    char unkBE0[8][128];
    char unkFE0[32];
    u_short textTable[0x800];
    saveFileInfo_t saveFileInfo[5];
} mcdata_t;


static void _renderClut(int xy, void* arg1, int wh, const char* name)
{
    RECT rect;

    *(int*)&rect.x = xy;
    *(int*)&rect.w = wh;
    pc_palette_upload(&rect, arg1, name);
}

static void _rMemcpy(void* dst, void const* src, int count)
{
    do {
        --count;
        ((char*)dst)[count] = ((char const*)src)[count];
    } while (count != 0);
}

enum { VS_SPMCIMG_FILE_MENU_OFFSET = 0x11400 };
static char* _spmcimg;
static mcdata_t* _mcData;
static u_short* _textTable;
PC_SNAPSHOT_POINTERS(_spmcimg, 1);
PC_SNAPSHOT_POINTERS(_mcData, 1);
PC_SNAPSHOT_POINTERS(_textTable, 1);
static char _0[4] __attribute__((unused));
static saveFileInfo_t* _saveFileInfo;
PC_SNAPSHOT_POINTERS(_saveFileInfo, 1); /* (_pcFiles: a static) */


#define PC_LIST_MAX 220 /* (99 files a folder, 20 autosaves and a NEW row) */
/* The list the file screens show: one row per save, the newest first, and in save mode a NEW row before them. A row's
 * info, and where its file is (the folder, the file number). The rows' pictures are the saves' own, one
 * picture cell (save_picture.h pc_save_picture_bind) for each of the five row elements. */
static saveFileInfo_t _pcFiles[PC_LIST_MAX + 1];
static unsigned char _pcSlots[PC_LIST_MAX + 1], _pcFileNo[PC_LIST_MAX + 1];
static int _pcCount, _pcNewRow, _pcNewFile;
static int _pcBindCell(int j, fileMenuElements_t* element);
static int _pcPictureToken; /* the room's picture taken at this Data screen (save_picture.h pc_save_picture_begin's token; 0 none): game state, so a
                              * state put back names the picture its timeline took */

static u_int _getNewestSaveFile(void)
{
    int i;
    u_int maxCounter = 0;
    u_int fileIndex = 0;

    for (i = 0; i < _pcCount; ++i) {
        if (_saveFileInfo[i].summary.base.slotState >= 3) {
            if (maxCounter < _saveFileInfo[i].summary.base.generation) {
                maxCounter = _saveFileInfo[i].summary.base.generation;
                fileIndex = i;
            }
        }
    }
    return fileIndex;
}


static int _findCurrentSaveOnActiveMemcard(void)
{
    int i;
    for (i = 0; i < _pcCount; ++i) {
        if ((_saveFileInfo[i].summary.base.slotState >= slotStateInUse)
            && (_saveFileInfo[i].summary.base.slotState == vs_main_settings.slotState)
            && (_saveFileInfo[i].key == vs_main_settings.key)
            && (_saveFileInfo[i].summary.stats.cumulativeSaveCount
                == vs_main_settings.cumulativeSaveCount)
            && (_saveFileInfo[i].summary.base.generation
                == vs_main_settings.saveFileGeneration)) {
            return i + 1;
        }
    }
    return 0;
}

static pc_game_save _nativeLoadedSave;
static pc_game_save _nativePendingSave;
static const pc_store* _nativePendingStorage;
PC_SNAPSHOT_POINTERS(_nativePendingStorage, 1); /* (the resident storage or pc_native_loaded_storage: statics) */

static void _nativeSaveSummary(saveFileInfo_t* info, const pc_game_save* save)
{
    memset(info, 0, sizeof *info);
    info->key = save->fileIdentity.key;
    info->summary.base.slotState = save->fileIdentity.slotState;
    info->summary.base.generation = save->fileIdentity.generation;
    info->summary.stats = (stats_t){
        .gameTime = save->playTime,
        .cumulativeSaveCount = save->fileIdentity.cumulativeSaveCount,
        .currentGameSaveCount = save->settings.currentGameSaveCount,
        .currentHP = save->ashley.currentHP,
        .maxHP = save->ashley.maxHP,
        .saveLocation = save->saveLocation,
        .clearCount = save->scriptFlags[__builtin_offsetof(vs_main_flags_t, clearCount)],
        .mapCompletion = save->mapCompletion,
        .currentMP = save->ashley.currentMP,
        .maxMP = save->ashley.maxMP
    };
    if (save->place.kind == PC_SAVE_PLACE_ROOM) {
        info->summary.stats.saveLocation = PC_SAVE_LOCATION_ROOM;
        info->zone = save->place.zone;
        info->room = save->place.room;
    }
}


/* Where a save was made, as its row says it: the save point's or the container's text, or the room's name. */
static char* _saveLocationText(const saveFileInfo_t* info, unsigned char room[PC_SAVE_ROOM_TEXT])
{
    int location = info->summary.stats.saveLocation;
    if (location == PC_SAVE_LOCATION_ROOM)
        return (char*)pc_save_room_text(info->zone, info->room, room);
    return (char*)&_textTable[_textTable[location + VS_MCMAN_BIN_INDEX_saveLocations]];
}

static int _createSaveFile(int port, int id)
{
    (void)id;
    return pc_native_save_can_write(port - 1) ? 0 : -1;
}


static int _pcLoadPort, _pcLoadFile;

static int _applyLoadedSaveFile(int apply)
{
    if (apply)
        pc_game_save_apply_live(&_nativeLoadedSave);
    return 0;
}

static void _packageGameSaveData(int targetFile)
{
    static const u_short vs_menu_saveCardTitleTemplate[] = { 0x7582, 0x6082, 0x6682, 0x7182, 0x6082, 0x6D82,
        0x7382, 0x4081, 0x7282, 0x7382, 0x6E82, 0x7182, 0x7882, 0x4081, 0x6582, 0x6882,
        0x6B82, 0x6482, 0x4081, 0x5082, 0x4081, 0x4081, 0x4081, 0x4F82, 0x4F82, 0x4681,
        0x4F82, 0x4F82, 0x4681, 0x4F82, 0x4F82, 0x4081 };

    pc_game_save* save = &_nativePendingSave;
    const pc_store* resident = pc_resident_save_begin();
    vs_save_captureAshleySnapshot();
    if (!vs_main_settings.slotState) {
        vs_main_settings.slotState = vs_battle_keystreamBits(0x20);
        if (vs_main_settings.slotState < 3)
            vs_main_settings.slotState = 0x17385CA9;
    }
    vs_main_settings.key = vs_battle_keystreamBits(0x20);

    unsigned generation = 0;
    for (int index = 0; index < _pcCount; ++index) {
        const saveBase_t* base = &_saveFileInfo[index].summary.base;
        if (base->slotState >= slotStateInUse && base->generation > generation)
            generation = base->generation;
    }
    if (generation != (unsigned)-1)
        ++generation;
    vs_main_settings.saveFileGeneration = generation;
    if (vs_main_settings.cumulativeSaveCount < 9999)
        ++vs_main_settings.cumulativeSaveCount;
    if (vs_main_settings.currentGameSaveCount < 9999)
        ++vs_main_settings.currentGameSaveCount;
    pc_game_save_capture_live(save, vs_menu_saveLocationId, vs_battle_getMapCompletion());
    save->place.facing = vs_actors_actorRecords[0]->instance.facing & 0xFFF;

    _rMemcpy(save->cardArt.titleGlyphs, vs_menu_saveCardTitleTemplate, sizeof save->cardArt.titleGlyphs);
    u_short* tail = save->cardArt.titleGlyphs + 16;
    tail[3] += (targetFile % 10) << 8;
    if (vs_main_gametime.t.h == 100) {
        tail[6] = 0x5082;
    } else {
        tail[7] += (vs_main_gametime.t.h / 10) << 8;
        tail[8] += (vs_main_gametime.t.h % 10) << 8;
        tail[10] += (vs_main_gametime.t.m / 10) << 8;
        tail[11] += (vs_main_gametime.t.m % 10) << 8;
        tail[13] += (vs_main_gametime.t.s / 10) << 8;
        tail[14] += (vs_main_gametime.t.s % 10) << 8;
    }
    tail[15] = 0;
    _rMemcpy(save->cardArt.iconPalette, _mcData->fileIconPalettes[targetFile % 5], sizeof save->cardArt.iconPalette);
    _rMemcpy(save->cardArt.iconPixels, _mcData->fileIconBitmaps[targetFile % 5], sizeof save->cardArt.iconPixels);
    _nativePendingStorage = resident;
    if (resident) {
        pc_store_to_card(resident, &save->container);
    } else {
        save->container = _nativeLoadedSave.container;
        pc_store_from_card(&pc_native_loaded_storage, &save->container);
        _nativePendingStorage = &pc_native_loaded_storage;
    }
    pc_resident_rekey();

    /* The old save cipher advanced the menu RNG used by presentation. */
    for (int i = 0; i < PC_LEGACY_SAVE_CIPHER_BYTES; ++i)
        (void)vs_battle_keystreamBits(8);
}

static char _loadSaveDataErrorOffset;
static char _1[1] __attribute__((unused));
static u_short _fileProgressTarget;
static u_short _filePreviousProgressCounter;
static u_short _fileProgressPosition;
static int _fileProgressCounter;
#ifdef ROOD_PC
/* The beat after the select sound before a chosen file is read or written (main.c pc_file_cue_hold): the card's
 * access time stood there on the PS1. */
static unsigned _pcFileCue[3];
#endif

/* The first save after this overlay loads divides by _fileProgressTarget
 * before setting it (0). MIPS div does not trap: by zero the quotient is -1
 * for a non-negative dividend, else 1. */
static int _progressDiv(int a, int b) { return b ? a / b : (a >= 0 ? -1 : 1); }
#define _PROGRESS_DIV(a, b) _progressDiv(a, b)

static int _loadSaveData(int portFile)
{
    if (portFile != 0) {
        _pcLoadPort = _pcSlots[portFile - 1]; /* (the list row + 1) */
        _pcLoadFile = _pcFileNo[portFile - 1];
        _loadSaveDataErrorOffset = 0;
        _fileProgressPosition = 80;
        _filePreviousProgressCounter = 0;
        _fileProgressTarget = 384;
        return 0;
    }
    int status = pc_native_save_read_storage(_pcLoadPort, _pcLoadFile, &_nativeLoadedSave, &pc_native_loaded_storage);
    return status == PC_NATIVE_SAVE_OK ? 1 : -1;
}

static int _saveFile(int portFile)
{
    static int slot, file;
    if (portFile != 0) {
        slot = _pcSlots[portFile - 1]; /* (the list row + 1) */
        file = _pcFileNo[portFile - 1];
        _loadSaveDataErrorOffset = 0;
        _fileProgressPosition = 80;
        _filePreviousProgressCounter = 0;
        _fileProgressTarget = 384;
        return 0;
    }
    /* the room's picture goes first: the JSON says it is there */
    {
        unsigned short width = 0, height = 0;
        _nativePendingSave.picture.present = pc_save_picture_commit(_pcPictureToken, slot, file, &width, &height);
        _nativePendingSave.picture.width = width;
        _nativePendingSave.picture.height = height;
    }
    if (pc_native_save_write(slot, file, &_nativePendingSave, _nativePendingStorage)) {
        pc_save_picture_revert(); /* nothing changes on disk when the save fails */
        return -1;
    }
    pc_resident_saved();
    pc_save_picture_keep_for_room(_pcPictureToken, _nativePendingSave.place.zone, _nativePendingSave.place.room);
    return 1;
}

static int _initMemcard(int init)
{
    enum state {
        none = 0,
        queueReady = 1,
        enqueued = 2,
    };

    static char _initMemcardState;
    static char _[3] __attribute__((unused));
    static vs_main_DiscRead _initMemcardCdQueueSlot;

    if (init != 0) {
        vs_render_reserveTexturePages(0x1D, 3, 6);
        _spmcimg = VS_HEAP_BYTES(spmcimg_file, VS_SPMCIMG_BIN_SIZE);
        _mcData = (mcdata_t*)(_spmcimg + VS_SPMCIMG_FILE_MENU_OFFSET);
        _textTable = _mcData->textTable;
        _saveFileInfo = _pcFiles;
        _initMemcardCdQueueSlot = vs_main_allocateAssetSlot(VS_SPMCIMG_BIN_ASSET, VS_SPMCIMG_BIN_SIZE);
        vs_main_cdEnqueue(_initMemcardCdQueueSlot, _spmcimg);
        _initMemcardState = none;
        return 0;
    }

    switch (_initMemcardState) {
    case none: /* (the picture is in: a read is in when it is queued) */
        vs_main_freeCdQueueSlot(_initMemcardCdQueueSlot);
        pc_image_write(pc_image_create("card.sheet", 224, 256), 0, 0, 224, 256, _spmcimg);
        _initMemcardState = queueReady;
        return 0;
    case queueReady:
        // the data and its text (MCMAN.BIN) after it: main.c reads each from its own file
        _initMemcardCdQueueSlot = vs_main_allocateAssetSlot(VS_MCDATA_BIN_ASSET, VS_MCDATA_BIN_SIZE + VS_MCMAN_BIN_SIZE);
        vs_main_cdEnqueue(_initMemcardCdQueueSlot, _mcData);
        _initMemcardState = enqueued;
        /* (the files are in: a read is in when it is queued) */
        vs_main_freeCdQueueSlot(_initMemcardCdQueueSlot);
        vs_main_enableReset(0);
        return 1;
    default: /* (enqueued: done, the read freed) */
        return 0;
    }
}

static char* _memoryCardMessage; /* (defined with the file menu's state below) */

static void _shutdownMemcard(void)
{
    vs_main_enableReset(1);
    vs_main_freeHeap(_spmcimg);
    _spmcimg = NULL; /* (the card data, its text and a message from it lie in the block) */
    _mcData = NULL;
    _textTable = NULL;
    _memoryCardMessage = 0;
    vs_render_retireTexturePages(0x1D, 3, 6);
    pc_image_release_named("card.sheet");
}

static fileMenuElements_t _fileMenuElements[10];
static char _2[8] __attribute__((unused));

static void _drawSprt(int xy, int uvClut, int wh, int tpage)
{
    int first = vs_now_begin();
    vs_now_sprite(tpage & 0x9FF, 0, (0x80 - (tpage >> 16)) * 0x010101, xy, uvClut, wh);
    vs_now_end(first);
}

static char _menuElementStops[] = { 0, 1, 2, 4, 8, 16, 32, 56, 80, 104, 128, 152, 176,
    200, 224, 248, 255, 255, 255, 255 };
static signed char _cursorFileOpSaturation[] = { 0, -56, -112, -104, -96, -88, -80, -72,
    -64, -56, -48, -40, -32, -24, -16, -8 };
#ifdef ROOD_PC
extern int pc_mainmenu_picture_hold; /* MAINMENU 58EC.c: the menu's fade held for the save's picture */
/* The completion flash's colour at step `counter` (-16 .. -1) of its fade: -_cursorFileOpSaturation[counter + 17]. The table has 16 entries; the
 * last step (-1) reads the byte after it, whatever the build has there, and drew a bright band above the file for two frames (its
 * colour followed the picture behind it: pink after one load, yellow after another). The port ends the fade at 0 there, where the
 * table's own pattern goes (8, then 0). */
static int _fileFlashColour(int counter)
{
    int step = counter + 17;
    if (step < (int)sizeof _cursorFileOpSaturation)
        return -_cursorFileOpSaturation[step];
    return 0;
}
#endif

enum vs_fileMenuUiIds_e {
    vs_uiids_colon = 0,
    vs_uiids_number = 1,
    vs_uiids_map = 2,
    vs_uiids_save = 3,
    vs_uiids_clear = 4,
    vs_uiids_time = 5,
    vs_uiids_percent = 6,
    vs_uiids_hp = 7,
    vs_uiids_mp = 8,
    vs_uiids_dot = 9,
};

static void _drawSaveInfoUI(int xy, enum vs_fileMenuUiIds_e id)
{
    static int _saveInfoUVClut[] = { vs_getUV0Clut(248, 8, 832, 223),
        vs_getUV0Clut(242, 0, 832, 223), vs_getUV0Clut(224, 120, 848, 223),
        vs_getUV0Clut(128, 56, 848, 223), vs_getUV0Clut(224, 112, 848, 223),
        vs_getUV0Clut(104, 56, 848, 223), vs_getUV0Clut(170, 76, 864, 223),
        vs_getUV0Clut(144, 0, 864, 223), vs_getUV0Clut(160, 0, 864, 223),
        vs_getUV0Clut(32, 9, 832, 223) };
    static int _saveInfoWh[] = { vs_getXY(3, 8), vs_getXY(13, 8), vs_getXY(17, 8),
        vs_getXY(22, 8), vs_getXY(26, 8), vs_getXY(19, 8), vs_getXY(10, 10),
        vs_getXY(16, 9), vs_getXY(18, 9), vs_getXY(5, 7) };
    _drawSprt(xy, _saveInfoUVClut[id], _saveInfoWh[id], 0xC);
}

static void _renderInteger(int xy, u_int value, u_int placeDivisor)
{
    do {
        _drawSprt(xy, vs_getUV0Clut(((value / placeDivisor) * 6), 0, 832, 223),
            vs_getWH(6, 10), vs_iconsPage(0));
        value = value % placeDivisor;
        placeDivisor /= 10;
        xy += 5;
    } while (placeDivisor != 0);
}

static int _countDigits(int val)
{
    int i;

    i = 0;
    do {
        val /= 10;
        ++i;
    } while (val != 0);
    return i;
}

enum statType_e { statTypeHP = 0, statTypeMP = 1 };

void _drawHPMP(int xy, enum statType_e stat, u_int currentValue, u_int maxValue)
{
    static char _digitDivisors[] = { 0, 1, 10, 100 };

    int currentValueFactor;
    int maxValueDigits;
    u_int rgb1;
    u_int currentValueDigits;
    u_int rgb0;
    int wh;
    u_int placeDivisor;
    int x1y1;
    int red;
    int new_var4;

    if (maxValue != 0) {
        currentValueDigits = (((currentValue * 64) + maxValue) - 1) / maxValue;
    } else {
        currentValueDigits = 0;
    }

    rgb0 = ((207 << 16) | (224 << 8)) | 45;
    if (stat != statTypeHP) {
        rgb0 = ((159 << 16) | (120 << 8)) | 220;
    }

    red = (rgb0 & 0xFF);
    currentValueFactor = 64 - currentValueDigits;
    rgb1 =
        ((((currentValueDigits * 255) + (red * currentValueFactor)) >> 6)
            | ((((currentValueDigits * 240) + (((rgb0 >> 8) & 0xFF) * currentValueFactor))
                   >> 6)
                << 8))
        | ((((2 * (currentValueDigits * 79)) + ((rgb0 >> 16) * currentValueFactor)) >> 6)
            << 16);

    {
        int first = vs_now_begin();
        wh = vs_getWH(66, 5);
        x1y1 = (currentValueDigits + vs_getXY(0, 9));
        vs_now_tile(vs_getTpage(0, 0, clut4Bit, semiTransparencyHalf, ditheringOn), 0,
            vs_getRGB0(primTile, 0, 40, 64), xy++ + vs_getXY(0, 8), wh);
        vs_now_g4(PC_ITEM_INHERIT, 0, rgb1, xy + vs_getXY(0, 9), rgb0, xy + x1y1, rgb1,
            xy + vs_getXY(0, 12), rgb0, xy + (currentValueDigits + vs_getXY(0, 12)));
        vs_now_end(first);
    }

    currentValueDigits = _countDigits(currentValue);
    maxValueDigits = _countDigits(maxValue);
    _drawSaveInfoUI(xy - 1, stat + vs_uiids_hp);
    wh = currentValueDigits * 6;
    new_var4 = 55;
    xy = (xy - (wh - new_var4)) - (maxValueDigits * 5);
    placeDivisor = _digitDivisors[currentValueDigits];
    do {
        _drawSprt(xy - vs_getXY(0, 1),
            (((currentValue / placeDivisor) << 3) + 64) | (vs_fontClut(0, 0, 0) << 16),
            vs_getWH(7, 12), vs_iconsPage(0));
        currentValue = currentValue % placeDivisor;
        placeDivisor /= 10;
        xy += 6;
    } while (placeDivisor != 0);
    _drawSaveInfoUI(xy + 1, vs_uiids_dot);
    _renderInteger(xy + 6, maxValue, _digitDivisors[maxValueDigits]);
}

static int _selectCursorXy;
static char* _memoryCardMessage;
PC_SNAPSHOT_POINTERS(_memoryCardMessage, 1); /* (into the card text, or a line copied from it) */
static char _isSaving;

static void _fileProcessingAnim(int x, int y)
{
    char* new_var __attribute__((unused));
    int gradientColor1;
    int gradientColor2;
    u_int leftEdge;
    u_int i;

    leftEdge = x - 48;
    new_var = &_isSaving;

    if (leftEdge < 64) {
        leftEdge = 64;
    }

    gradientColor1 = 0;
    gradientColor2 = vs_getRGB888(224, 255, 0);

    if (_isSaving != 0) {
        gradientColor2 = vs_getRGB888(255, 0, 127);
    }

    for (i = 0; i < 2; ++i) {
        int first = vs_now_begin();
        vs_now_g4(vs_getTpage(0, 0, clut4Bit, semiTransparencyFull, ditheringOn), 1, gradientColor1,
            leftEdge | y, gradientColor2, x | y, gradientColor1, leftEdge | (y + vs_getXY(0, 32)),
            gradientColor2, x | (y + vs_getXY(0, 32)));
        vs_now_end(first);
        leftEdge = x;
        x += 16;
        gradientColor1 = gradientColor2;
        gradientColor2 = 0;
    }
}

static void _fileProcessingCompleteAnim(int colour, int y)
{
    int yOfst;
    int colour0;
    u_int i;
    int colour1 = 0;

    if (_isSaving != 0) {
        colour0 = colour + (colour << 15);
    } else {
        colour0 = (colour - (colour >> 3)) + (colour << 8);
    }

    {
        int first = vs_now_begin();
        /* (`colour` is _fileFlashColour's, 0 .. 112: no colour reaches past 24 bits into the packet's code) */
        vs_now_tile(vs_getTpage(0, 0, clut4Bit, semiTransparencyFull, ditheringOn), 1, colour0, y | 64,
            vs_getWH(256, 32));
        vs_now_end(first);
    }

    for (i = 0; i < 2; ++i) {
        int first = vs_now_begin();
        yOfst = y + vs_getXY(0, -8);
        vs_now_g4(PC_ITEM_INHERIT, 1, colour1, yOfst | 64, colour1, yOfst | 320, colour0, y | 64, colour0, y | 320);
        vs_now_end(first);
        y += vs_getXY(0, 40);
        colour1 = colour0;
        colour0 = 0;
    }
}

static u_char _selectCursorColor;
static char _fileMenuScreenFade;

static void _initFileMenu(void)
{
    _memoryCardMessage = 0;
    _selectCursorColor = 0;
    _selectCursorXy = 0;
    _fileProgressCounter = 0;
    _fileMenuScreenFade = 0;
    _fileProgressTarget = 0x180;
    memset(&_fileMenuElements, 0, sizeof _fileMenuElements);
}

static fileMenuElements_t* _initFileMenuElement(int id, int xy, int wh, char* text)
{
    fileMenuElements_t* element;
    int i;
    u_int c;

    element = &_fileMenuElements[id];
    memset(element, 0, sizeof *element);
    element->state = 1;
    element->slotId = -1;
    *(int*)&element->x = xy;
    *(int*)&element->w = wh;

    if (text != 0) {
        for (i = 0; i < 32;) {
            c = *text++;
            if (c == vs_char_spacing) {
                element->text[i++] = c;
                do {
                    c = *(text++);
                } while (0);
            } else {
                if (c == vs_char_terminator) {
                    element->text[i] = 0xFF;
                    return element;
                }
                if (c >= vs_char_nonPrinting) {
                    continue;
                }
            }
            element->text[i++] = c;
        }
    } else {
        element->text[0] = 0xFF;
    }
    return element;
}

static void _clearFileMenuElement(int id)
{
    memset(&_fileMenuElements[id], 0, sizeof _fileMenuElements[id]);
}

static int _fileMenuElementsActive(void)
{
    int i;

    for (i = 0; i < 10 && _fileMenuElements[i].state < fileMenuElementStateAnimateX; ++i)
        ;
    return i == 10;
}

#ifdef ROOD_PC
/* ui_text_layout line (pc/src/ui_text.c): each character this printer sets (DrawPrim:
 * drawn at once). */
extern void pc_text_glyph(void* const* commands, int count, int glyph, int x, int y,
    int next_x, int advance) __attribute__((weak));
static void pc_text_char(
    void* const* commands, int count, int glyph, int x, int y, int advance)
{
    if (_pcNoDraw)
        return;
    /* (reported whether or not a classic claim holds the draw back: the pen and the string serial are saved state, and the game's state
     * must not depend on which presenter draws its glyphs; the claim's own glyphs report themselves on the host's pen) */
    if (pc_text_glyph)
        pc_text_glyph(
            commands, count, glyph, x << 16, y << 16, (x + advance) << 16, advance);
}
#endif

static int _printCharacter(u_int c, int x, int y, int clut)
{
    static int glyphWidths[] = { 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
        6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
        6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 12, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
        6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 12, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
        6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
        6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
        6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 12, 12, 12, 12, 12,
        12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 8, 5, 7, 8, 7, 7, 7, 6, 6, 6, 7, 7, 7, 9,
        7, 7, 7, 7, 6, 7, 7, 6, 8, 7, 8, 8, 9, 8, 8, 4, 7, 5, 7, 7, 6, 8, 7, 7, 7, 6, 8,
        6, 8, 8, 7, 6, 7, 6, 8, 8, 7, 7, 8, 7, 5, 6, 7, 6, 7, 7, 7, 8, 12, 7, 7, 7, 7, 7,
        7, 7, 7, 7, 6, 6, 6, 6, 7, 7, 7, 7, 7, 7, 7, 7, 7, 12, 7, 7, 7, 7, 7, 8, 8, 8, 8,
        7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12,
        12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 6, 12, 12, 12, 12,
        12, 12, 8, 12, 6, 5, 4, 12, 12, 12, 12, 4, 6, 6, 12, 12, 6, 6, 3, 3, 3, 4, 6, 12,
        6, 6, 6, 12, 5, 6, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12,
        12, 12, 12 };

    if ((c >> 8) == 14) {
        return x + (char)c;
    }
#ifdef ROOD_PC
    if (c == vs_char_space)
        pc_text_char(NULL, 0, -1, x, y, glyphWidths[c]);
#endif
    if (c != vs_char_space) {
        int first = vs_now_begin();
        vs_now_sprite(vs_getTpage(832, 0, clut4Bit, semiTransparencyFull, ditheringOff), 1,
            vs_getRGB0(primSprtSemtTrans, 128, 128, 128), (u_short)x | y << 16,
            vs_getUV0Clut((c % 21) * 12, (c / 21) * 12, clut * 16 + 896, 222), vs_getWH(12, 12));
#ifdef ROOD_PC
        pc_text_char((void* const[]) { vs_now_command(first) }, 1, c, x, y, glyphWidths[c]);
#endif
        vs_now_end(first);
    }
    return x + glyphWidths[c];
}



#ifdef ROOD_PC
static char* _pcArrowState; /* _printString's blink step (the classic records':
                               PC_CLASSIC_IMMEDIATE) */
PC_SNAPSHOT_POINTERS(_pcArrowState, 1); /* (its own arrowState: a static) */
#endif

static void _printString(char* text, int x, int y, int clut)
{
    static char arrowState = 0;

    char tempArrowState;
    u_int c;
    int startX = x;
    int nextX = x;
#ifdef ROOD_PC
    _pcArrowState = &arrowState;
#endif

    while (1) {
        c = *text++;
        if (c < vs_char_control) {
            if (c < vs_char_nonPrinting) {
                nextX = _printCharacter(c, nextX, y, clut);
            } else if (c == vs_char_confirm) {
                tempArrowState = (arrowState + 1) % 12;
                c = vs_char_arrow - (tempArrowState >> 2);
                arrowState = tempArrowState;
                nextX = _printCharacter(c, nextX, y, clut);
            } else if (c != vs_char_terminator) {
                if (c == vs_char_newline) {
                    y += 13;
                    nextX = startX;
                }
            } else {
                break;
            }
        } else {
            u_int control = *text++;
            if (c == vs_char_spacing) {
                if (control >= 0xF0) {
                    nextX -= 256 - control;
                } else {
                    nextX += control;
                }
            }
        }
    }
}

static u_int _interpolateRGB(u_int colour1, u_int colour2, u_int factor)
{
    int component;
    u_int i;
    u_int colourOut;

    colourOut = 0;
    for (i = 0; i < 3; ++i) {
        component = ((colour1 >> 16) & 0xFF) * (8 - factor);
        colour1 <<= 8;
        colourOut =
            (colourOut << 8) + ((component + (((colour2 >> 16) & 0xFF) * factor)) >> 3);
        colour2 <<= 8;
    }
    return colourOut;
}

static u_int _intepolateMenuItemBgColour(u_int outerFactor, u_int innerFactor)
{
    static int colors1[] = { vs_getRGB888(0x40, 0x30, 0x66),
        vs_getRGB888(0x40, 0x38, 0x20) };
    static int colors2[] = {
        vs_getRGB888(0x08, 0x08, 0x20),
        vs_getRGB888(0x10, 0x10, 0x08),
    };

    u_int color1;
    u_int color2;

    if (innerFactor < 9) {
        color1 = _interpolateRGB(
            vs_getRGB888(0, 65, 107), vs_getRGB888(25, 130, 108), innerFactor);
        color2 =
            _interpolateRGB(vs_getRGB888(0, 5, 51), vs_getRGB888(1, 40, 38), innerFactor);
    } else {
        color1 = colors1[((innerFactor >> 3) - 2)];
        color2 = colors2[((innerFactor >> 3) - 2)];
    }
    return _interpolateRGB(color1, color2, outerFactor);
}

static void _drawFileMenuElement(fileMenuElements_t* element)
{
    u_long clut[130];
    saveFileInfo_t* saveInfo;
    int xy;
    int var_a3;
    int location;
    int x;
    int y;
    int var1;
    int var2;
    int uvClut;
    int slotState;
    void* locationClut;
    int new_var;

    if (element->selected != 0) {
        element->outertextBlendFactor = 8;
    } else if (element->outertextBlendFactor != 0) {
        --element->outertextBlendFactor;
    }
    if (element->slotUnavailable != 0) {
        element->outertextBlendFactor = 0;
    }
    if ((element->slotId >= PC_LIST_MAX) || ((element->y - 72) < 0x51U)) {
        y = element->innertextBlendFactor;
        var1 = _intepolateMenuItemBgColour(8 - element->outertextBlendFactor, y);
        var2 = _intepolateMenuItemBgColour(element->outertextBlendFactor, y);
        if (y & 7) {
            element->innertextBlendFactor = y + 1;
        }
        y = element->y << 16;

        {
            int first = vs_now_begin();
            vs_now_tile(vs_getTpage(0, 0, clut4Bit, semiTransparencyHalf, ditheringOn), 0,
                vs_getRGB0(primTile, 0, 0, 0), ((element->x + 2) & 0xFFFF) | (element->y + 2) << 16,
                element->w | (element->h << 0x10));
            vs_now_g4(PC_ITEM_INHERIT, 0, var1, (u_short)element->x | y, var2,
                ((element->x + element->w) & 0xFFFF) | y, var1,
                (u_short)element->x | ((element->y + element->h) << 0x10), var2,
                ((element->x + element->w) & 0xFFFF) | ((element->y + element->h) << 0x10));
            vs_now_end(first);
        }

        x = element->x + 6;
        for (var1 = 0; var1 < 32; ++var1) {
            var2 = element->text[var1];
            if (var2 == vs_char_spacing) {
                x += element->text[++var1];
            } else if (var2 != 0xFF) {
                x = _printCharacter(var2, x, element->y, 0);
            } else {
                break;
            }
        }
        var2 = element->slotId;
        if (var2 < PC_LIST_MAX) {
            /* the row's palette kept, the location palette in its place for the picture, the palette put back */
            pc_image palette = pc_image_create("card.palette", 256, 1), location_palette = pc_image_create("card.location_palette", 256, 1);
            pc_image_read(palette, 0, 0, 256, 1, clut);
            saveInfo = &_saveFileInfo[var2];
            location = element->saveLocation - 1;
            var1 = saveInfo->summary.base.slotState;
            if (saveInfo->summary.base.slotState < 3) {
                if (saveInfo->summary.base.slotState == 0) {
                    location = -2;
                } else if (saveInfo->summary.base.slotState == 2) {
                    location = -4;
                } else if (_isSaving != 0) {
                    location = -1;
                } else {
                    location = -5;
                }
            } else if (location >= 48) {
                location = -3;
            }
            if (location >= 32u) {
                locationClut = _mcData->locationCluts[1];
            } else {
                locationClut = _mcData->locationCluts[0];
            }
            pc_image_write(location_palette, 0, 0, 256, 1, locationClut);
            if (element->picture != 0 && _pcBindCell(element->picture - 1, element)) {
                int cellPage, cellU, cellV;
                cellPage = pc_save_picture_cell_page(element->picture - 1, &cellU, &cellV);
                _drawSprt((element->x - 64) | y, cellU | (cellV << 8) | (int)((unsigned)PC_SAVE_PICTURE_CLUT(element->picture - 1) << 16), vs_getWH(64, 32),
                    cellPage | 0x100 | ((8 - element->outertextBlendFactor) << 19));
            } else if (location < 0) {
                uvClut = (~location << 13) | (64 | (unsigned)pc_image_palette_word(location_palette, 0, 0) << 16);
                xy = (element->x - 64) | y;
                _drawSprt(xy, uvClut, vs_getWH(64, 32),
                    ((8 - element->outertextBlendFactor) << 19) | 0x9C);
            } else {
                int v0;
                uvClut = ((location & 8) * 8) | ((location & 7) << 0xD)
                       | ((unsigned)pc_image_palette_word(location_palette, 0, 0) << 16);
                xy = (element->x - 64) | y;
                new_var = (((location & 0x30) * 4) + 832) & 0x3FF;
                v0 = new_var >> 6;
                var_a3 = (((8 - element->outertextBlendFactor) << 19) | 0x90);
                _drawSprt(xy, uvClut, vs_getWH(64, 32), v0 | var_a3);
            }
            pc_image_write(palette, 0, 0, 256, 1, clut);
            if (pc_native_save_is_auto(_pcFileNo[var2])) {
                _printString((char*)pc_save_auto_text(_pcFileNo[var2], (unsigned char[PC_SAVE_AUTO_TEXT]) { 0 }), element->x + PC_SAVE_AUTO_TEXT_X, element->y - 2, element->slotUnavailable != 0 ? 3 : 0);
            } else {
                _drawSaveInfoUI((element->x - 22) | y, vs_uiids_number);
                _renderInteger((element->x - 9) | y, _pcFileNo[var2], 0xAU);
            }
            slotState = saveInfo->summary.base.slotState;
            if (slotState == slotStateUnavailable) {
                _printString((char*)(_textTable + VS_MCMAN_BIN_OFFSET_inUse),
                    element->x + 6, element->y + 10, 3);
            } else if (slotState == slotStateAvailable) {
                if (_isSaving == 0) {
                    _printString((char*)(_textTable + VS_MCMAN_BIN_OFFSET_empty),
                        element->x + 6, element->y + 10, 3);
                } else {
                    _printString((char*)(_textTable + VS_MCMAN_BIN_OFFSET_new),
                        element->x + 6, element->y + 10, 0);
                }
            } else {
                y += 4 << 16;
                _printString(_saveLocationText(saveInfo, (unsigned char[PC_SAVE_ROOM_TEXT]) { 0 }), element->x + 6, element->y + 4, element->slotUnavailable != 0 ? 3 : 0);
                if (element->saveLocation != PC_SAVE_LOCATION_ROOM) { /* (a room's name can reach over the column) */
                    _drawSaveInfoUI(y | 172, vs_uiids_map);
                    _drawSaveInfoUI(y | 189, vs_uiids_colon);
                    var1 = saveInfo->summary.stats.mapCompletion;

                    if (var1 == 100) {
                        _renderInteger(y | 192, 100, 100);
                        _drawSaveInfoUI((y + 0xFFFF0000) | 207, vs_uiids_percent);
                    } else {
                        _renderInteger(y | 192, var1, 10);
                        _drawSaveInfoUI((y + 0xFFFF0000) | 202, vs_uiids_percent);
                    }
                }
                _drawSaveInfoUI(y | 217, vs_uiids_save);
                _drawSaveInfoUI(y | 239, vs_uiids_colon);
                _renderInteger(y | 242, saveInfo->summary.stats.cumulativeSaveCount, 1000);
                _drawSaveInfoUI(y | 267, vs_uiids_clear);
                _drawSaveInfoUI(y | 293, vs_uiids_colon);
                _renderInteger(y | 296, saveInfo->summary.stats.clearCount, 10);
                y += 13 << 16;
                if (saveInfo->summary.stats.clearCount != 0) {
                    _drawSprt(y | 69, vs_getUV0Clut(240, 16, 912, 223), vs_getWH(16, 16),
                        vs_iconsPage(semiTransparencyHalf));
                }
                _drawSaveInfoUI(y | 240, vs_uiids_time);
                var1 = saveInfo->summary.stats.gameTime.t.h;
                if (var1 == 100) {
                    _renderInteger(y | 263, var1, 100);
                } else {
                    _renderInteger(y | 268, var1, 10);
                }
                _drawSaveInfoUI(y | 279, vs_uiids_colon);
                _renderInteger(y | 282, saveInfo->summary.stats.gameTime.t.m, 10);
                _drawSaveInfoUI(y | 293, vs_uiids_colon);
                _renderInteger(y | 296, saveInfo->summary.stats.gameTime.t.s, 10);
                _drawHPMP(y | 88, statTypeHP, saveInfo->summary.stats.currentHP,
                    saveInfo->summary.stats.maxHP);
                _drawHPMP(y | 158, statTypeMP, saveInfo->summary.stats.currentMP,
                    saveInfo->summary.stats.maxMP);
                y -= 17 << 16;
            }
            if ((element->selected != 0) && (_fileProgressCounter != 0)) {
                if (_fileProgressCounter < 0) {
                    _fileProcessingCompleteAnim(_fileFlashColour(_fileProgressCounter++), y);
                } else {
                    int new_var3 = 0x140;
                    _fileProcessingAnim(
                        _fileProgressPosition
                            + _PROGRESS_DIV(
                                ((_fileProgressCounter - _filePreviousProgressCounter)
                                    * ((_loadSaveDataErrorOffset * 0x14)
                                        - (_fileProgressPosition - new_var3))),
                                _fileProgressTarget),
                        y);
                }
            }
        }
    }
}

#ifdef ROOD_PC
/* The classic look drawn in Lua (classic_hook.h PC_CLASSIC_IMMEDIATE): the file menu
 * draws at once, so each piece is a range of its own, recorded (and held back while
 * rood.classic draws it): an element's panel here, the frame's two parts in _drawFileMenu
 * below. The records carry what the draw reads, as it reads it (the blend factors, the
 * hand's colour, the blink step: before the draw steps them; the rest after), and the
 * game's words as codes. Not while the modern Data screen gates the drawing. */
static void _pcCodes(unsigned char* out, int size, const char* text, int end)
{
    int i;
    for (i = 0; i < size; ++i) {
        out[i] = text ? text[i] : end;
        if (out[i] == end)
            break;
    }
}
static void _pcFileElement(fileMenuElements_t* element)
{
    static pc_classic_file_element record;
    saveFileInfo_t* info;
    int slot;
    pc_view_layer layer = pc_menu_file_element_edge(element->slotId, element->x, element->w);
    if (_pcNoDraw || !pc_classic_immediate_begin) {
        PC_MENU_VIEW_NOW(layer, _drawFileMenuElement(element));
        return;
    }
    memset(&record, 0, sizeof record);
    record.edge = pc_classic_edge_code(layer);
    memcpy(record.palette, "card.palette", sizeof "card.palette");
    memcpy(record.location_palette, "card.location_palette", sizeof "card.location_palette");
    record.id = element - _fileMenuElements;
    record.inner = element->innertextBlendFactor;
    record.arrow = _pcArrowState ? *_pcArrowState : 0;
    if (_fileProgressCounter < 0) { /* (as the draw reads it: p[17] from the step) */
        record.progress_colour = _fileFlashColour(_fileProgressCounter);
    }
    slot = element->slotId;
    if (element->selected != 0 && _fileProgressCounter != 0) {
        record.progress = _fileProgressCounter < 0 ? 2 : 1;
        record.progress_x =
            _fileProgressPosition
            + _PROGRESS_DIV(((_fileProgressCounter - _filePreviousProgressCounter)
                                * ((_loadSaveDataErrorOffset * 0x14)
                                    - (_fileProgressPosition - 0x140))),
                _fileProgressTarget);
    }
    if (slot < PC_LIST_MAX && _saveFileInfo != NULL && _textTable != NULL && _mcData != NULL) {
        info = &_saveFileInfo[slot];
        record.slot_state = info->summary.base.slotState;
        record.map = element->saveLocation == PC_SAVE_LOCATION_ROOM ? -1 : info->summary.stats.mapCompletion;
        record.saves = info->summary.stats.cumulativeSaveCount;
        record.clears = info->summary.stats.clearCount;
        record.hours = info->summary.stats.gameTime.t.h;
        record.minutes = info->summary.stats.gameTime.t.m;
        record.seconds = info->summary.stats.gameTime.t.s;
        record.hp = info->summary.stats.currentHP;
        record.hp_max = info->summary.stats.maxHP;
        record.mp = info->summary.stats.currentMP;
        record.mp_max = info->summary.stats.maxMP;
        _pcCodes(record.in_use, sizeof record.in_use,
            (char*)(_textTable + VS_MCMAN_BIN_OFFSET_inUse), vs_char_terminator);
        _pcCodes(record.empty, sizeof record.empty,
            (char*)(_textTable + VS_MCMAN_BIN_OFFSET_empty), vs_char_terminator);
        _pcCodes(record.fresh, sizeof record.fresh,
            (char*)(_textTable + VS_MCMAN_BIN_OFFSET_new), vs_char_terminator);
        if (record.slot_state != slotStateUnavailable
            && record.slot_state != slotStateAvailable) /* (a temporary file's too) */
            _pcCodes(record.place, sizeof record.place, _saveLocationText(info, (unsigned char[PC_SAVE_ROOM_TEXT]) { 0 }), vs_char_terminator);
        memcpy(record.cluts, _mcData->locationCluts, sizeof record.cluts);
    }
    pc_ui_window_now_begin(element, element->x, element->y); /* (a panel sliding, or its colours stepping: drawn at each image) */
    pc_classic_immediate_begin(PC_CLASSIC_SITE_FILE_ELEMENT);
    PC_MENU_VIEW_NOW(layer, _drawFileMenuElement(element));
    record.x = element->x;
    record.y = element->y;
    record.w = element->w;
    record.h = element->h;
    record.selected = element->selected;
    record.unavailable = element->slotUnavailable;
    record.outer = element->outertextBlendFactor;
    record.slot = slot < PC_LIST_MAX ? slot : -1;
    if (slot < PC_LIST_MAX) {
        record.number = _pcFileNo[slot];
        record.auto_x = PC_SAVE_AUTO_TEXT_X;
        if (pc_native_save_is_auto(record.number))
            _pcCodes(record.auto_name, sizeof record.auto_name, (char*)pc_save_auto_text(record.number, (unsigned char[PC_SAVE_AUTO_TEXT]) { 0 }), vs_char_terminator);
    }
    if (element->picture != 0 && _pcBindCell(element->picture - 1, element)) {
        record.picture = element->picture;
        record.picture_page = pc_save_picture_cell_page(element->picture - 1, &record.picture_u, &record.picture_v) | 0x100;
    }
    record.location = element->saveLocation;
    record.saving = _isSaving;
    _pcCodes(record.text, sizeof record.text, element->text, 0xFF);
    if (pc_classic_immediate_site)
        pc_classic_immediate_site(PC_CLASSIC_SITE_FILE_ELEMENT, &record);
    pc_ui_window_now_end();
}
#define _drawFileMenuElement _pcFileElement
static pc_classic_file_menu _pcFileMenu;
static int _pcFileMenuOn;
static void _pcFileMenuBegin(int part)
{
    _pcFileMenuOn = !_pcNoDraw && pc_classic_immediate_begin;
    if (!_pcFileMenuOn)
        return;
    memset(&_pcFileMenu, 0, sizeof _pcFileMenu);
    _pcFileMenu.part = part;
    _pcFileMenu.cursor_color = _selectCursorColor;
    _pcFileMenu.arrow = _pcArrowState ? *_pcArrowState : 0;
    pc_classic_immediate_begin(PC_CLASSIC_SITE_FILE_MENU);
}
/* menu_edges: the edge the hand holds, that of the Yes / No bar it points at (the files' hand stays the game's with their panels). The
 * game sets the 16-pixel hand 8 pixels above the bar it points at (_promptConfirm: y 10 for YES at 18, 26 for NO at 34): its middle is
 * matched with the 12-pixel bar's. */
static pc_view_layer _pcHandLayer(void)
{
    int hy = (_selectCursorXy >> 16) + 8, nearest = 13, i;
    pc_view_layer best = PC_LAYER_DEFAULT;
    for (i = 3; i < 5; ++i) {
        int d = hy - (_fileMenuElements[i].y + 6);
        d = d < 0 ? -d : d;
        if (_fileMenuElements[i].state != fileMenuElementStateInactive && d < nearest) {
            nearest = d;
            best = pc_menu_file_element_edge(_fileMenuElements[i].slotId, _fileMenuElements[i].x, _fileMenuElements[i].w);
        }
    }
    return best;
}
static void _pcFileMenuEnd(int framebuf)
{
    if (!_pcFileMenuOn)
        return;
    _pcFileMenu.hand_edge = pc_classic_edge_code(_pcHandLayer());
    _pcFileMenu.x = framebuf != 0 ? 320 : 0;
    _pcFileMenu.cursor_xy = _selectCursorXy;
    _pcFileMenu.fade = _fileMenuScreenFade;
    _pcFileMenu.has_message = _memoryCardMessage != 0;
    _pcCodes(_pcFileMenu.message, sizeof _pcFileMenu.message, _memoryCardMessage,
        vs_char_terminator);
    if (pc_classic_immediate_site)
        pc_classic_immediate_site(PC_CLASSIC_SITE_FILE_MENU, &_pcFileMenu);
}
#endif

static void _drawFileMenu(int framebuf)
{
    int _[2];
    fileMenuElements_t* element;
    int j;
    int i;
    u_int x;
    int state;
    int new_var;

    element = _fileMenuElements;
    x = 0;
    if (framebuf != 0) {
        x = 320;
    }
#ifdef ROOD_PC
    _pcFileMenuBegin(0);
#endif
    _drawSprt(vs_getXY(256, 176), vs_getUV0Clut(0, 176, 768, 227), vs_getWH(64, 64),
        getTPage(clut8Bit, semiTransparencyHalf, 768, 256));
    _drawSprt(vs_getXY(0, 176), vs_getUV0Clut(0, 176, 768, 227), vs_getWH(256, 64),
        getTPage(clut8Bit, semiTransparencyHalf, 640, 256));
#ifdef ROOD_PC
    _pcFileMenuEnd(framebuf);
#endif

    for (i = 0; i < 10; ++i, ++element) {
        state = element->state;
        if (state == fileMenuElementStateAnimateX) {
            if (element->x < element->targetPosition) {
                element->x += 32;
                if (element->x >= element->targetPosition) {
                    element->x = element->targetPosition;
                    element->state = fileMenuElementStateStatic;
                }
            } else {

                for (j = 1; j < 16; ++j) {
                    if ((element->targetPosition + _menuElementStops[j]) >= element->x) {
                        break;
                    }
                }
                element->x = element->targetPosition + _menuElementStops[j - 1];
                if (element->w < (320 - element->x)) {
                    element->w = 320 - element->x;
                }
                if (element->x == element->targetPosition) {
                    element->state = fileMenuElementStateStatic;
                }
            }
        }
        if (state == fileMenuElementStateAnimateY) {
            if (element->y > element->targetPosition) {
                for (j = 1; j < 16; ++j) {
                    if ((element->targetPosition + _menuElementStops[j]) >= element->y) {
                        break;
                    }
                }
                element->y = (element->targetPosition + _menuElementStops[j - 1]);
            }
            if (element->y == element->targetPosition) {
                element->state = fileMenuElementStateStatic;
            }
        }
        if (state == fileMenuElementStateAnimateNegX) {
            if (element->x < element->targetPosition) {
                for (j = 1; j < 16; ++j) {
                    if (element->x >= -_menuElementStops[j]) {
                        break;
                    }
                }
                element->x = -_menuElementStops[j - 1];
                if (element->x == 0) {
                    element->state = fileMenuElementStateStatic;
                }
            } else {
                element->x = element->x - 32;
                if (element->targetPosition >= element->x) {
                    element->x = element->targetPosition;
                    element->state = fileMenuElementStateStatic;
                }
            }
        }
        if (state != fileMenuElementStateInactive) {
            _drawFileMenuElement(element);
        }
    }

#ifdef ROOD_PC
    _pcFileMenuBegin(1);
#endif
    for (i = 1; i < 4; ++i) {
        new_var = 256;
        _drawSprt(vs_getXY(0, 187 - i), (187 - i) << 8, vs_getWH(256, 1),
            (x >> 6) | (((4 - i) << 21) | new_var));
        _drawSprt(vs_getXY(256, 187 - i), (187 - i) << 8, vs_getWH(64, 1),
            (((int)(x + new_var)) >> 6) | (((4 - i) << 21) | new_var));
    }
    {
        int first = vs_now_begin();
        vs_now_tile(PC_ITEM_INHERIT, 0, vs_getRGB0(primTile, 0, 0, 0), vs_getXY(0, 187), vs_getWH(320, 52));
        vs_now_end(first); // Message dialog background
    }
#ifdef ROOD_PC
    _pcFileMenuEnd(framebuf);
    _pcFileMenuBegin(3);
    pc_ui_hand_now_begin(); /* (the hand, its own part: published to glide between its places, as the other menus' hands; after the part's begin, which sets the title flag the hand's screen key reads) */
#endif
    if (_selectCursorXy != 0) {
        PC_MENU_VIEW_NOW(_pcHandLayer(),
            _drawSprt(_selectCursorXy, vs_getUV0Clut(32, 48, 896, 223), vs_getWH(16, 16),
                (_cursorFileOpSaturation[_selectCursorColor] << 16)
                    | vs_iconsPage(semiTransparencyHalf)));
        _selectCursorColor = (_selectCursorColor + 1) & 0xF;
        if (vs_main_buttonsPressed.all & PAD_TRIANGLE) {
            vs_main_playSfxDefault(0x7E, VS_SFX_INVALID);
        }
    } else {
        _selectCursorColor = 0;
    }
#ifdef ROOD_PC
    _pcFileMenuEnd(framebuf);
    pc_ui_hand_now_end();
    _pcFileMenuBegin(4);
#endif
    if (_memoryCardMessage != 0) {
        PC_MENU_VIEW_NOW(PC_LAYER_MENU_LEFT, _printString(_memoryCardMessage, 16, 192, 0));
    }
    if (_fileMenuScreenFade != 0) {
        int first = vs_now_begin();
        vs_now_tile(vs_getTpage(0, 0, direct16Bit, semiTransparencySubtract, ditheringOff), 1,
            _fileMenuScreenFade * vs_getRGB888(8, 8, 8), vs_getXY(0, 0), vs_getWH(320, 224));
        if (!_pcFileMenuOn) /* (with rood.classic's site the game's own draw is taken by it, and it publishes its own) */
            pc_screen_fade_immediate(first, _fileMenuScreenFade * 8, 0);
        vs_now_end(first);
    }
#ifdef ROOD_PC
    _pcFileMenuEnd(framebuf);
#endif
}

static void _drawFileMenuBg(void)
{
#ifdef ROOD_PC
    pc_draw_area_background(PC_VIEW_BACKGROUND_SIDE_MATTE);
    _pcFileMenuBegin(2);
#endif
    _drawSprt(vs_getXY(256, 0), vs_getUV0Clut(0, 0, 768, 227), vs_getWH(64, 176),
        getTPage(clut8Bit, semiTransparencyHalf, 768, 256));
    _drawSprt(vs_getXY(0, 0), vs_getUV0Clut(0, 0, 768, 227), vs_getWH(256, 176),
        getTPage(clut8Bit, semiTransparencyHalf, 640, 256));
#ifdef ROOD_PC
    _pcFileMenuEnd(0);
#endif
}

/* The list: every save of both folders newest first (a save the codec cannot read is a row of its own, last), and in
 * save mode a NEW row first while a file number is free. */
static unsigned _pcRowOrder(const saveFileInfo_t* info)
{
    return info->summary.base.slotState >= slotStateInUse ? info->summary.base.generation : 0;
}

static int _pcBuildList(void)
{
    unsigned char slots[PC_LIST_MAX], files[PC_LIST_MAX];
    pc_game_save preview;
    int count, base = 0, i;

    pc_save_card_probe(0);
    pc_save_card_probe(1);
    pc_save_picture_cache_clear();
    memset(_pcFiles, 0, sizeof _pcFiles);
    _pcNewRow = 0;
    _pcNewFile = 0;
    if (_isSaving != 0 && pc_native_save_can_write(0) && (_pcNewFile = pc_native_save_next_file(0)) != 0) {
        _pcFiles[0].summary.base.slotState = slotStateAvailable;
        _pcSlots[0] = 0;
        _pcFileNo[0] = _pcNewFile;
        _pcNewRow = 1;
        base = 1;
    }
    count = pc_native_save_list(slots, files, PC_LIST_MAX - 1);
    for (i = 0; i < count; ++i) {
        saveFileInfo_t* info = &_pcFiles[base + i];
        if (pc_native_save_read(slots[i], files[i], &preview) == PC_NATIVE_SAVE_OK) {
            _nativeSaveSummary(info, &preview);
        } else {
            memset(info, 0, sizeof *info);
            info->summary.base.slotState = slotStateTemporary;
        }
        _pcSlots[base + i] = slots[i];
        _pcFileNo[base + i] = files[i];
    }
    _pcCount = base + count;
    for (i = base + 1; i < _pcCount; ++i) {
        saveFileInfo_t moved = _pcFiles[i];
        unsigned char slot = _pcSlots[i], file = _pcFileNo[i];
        int j = i - 1;
        while (j >= base && _pcRowOrder(&_pcFiles[j]) < _pcRowOrder(&moved)) {
            _pcFiles[j + 1] = _pcFiles[j];
            _pcSlots[j + 1] = _pcSlots[j];
            _pcFileNo[j + 1] = _pcFileNo[j];
            --j;
        }
        _pcFiles[j + 1] = moved;
        _pcSlots[j + 1] = slot;
        _pcFileNo[j + 1] = file;
    }
    return _pcCount;
}

/* A message's first line: the card warnings that follow it in the game's words do not apply to files. */
static char _pcLines[3][64];
static char* _pcFirstLine(int which, int offset)
{
    const unsigned char* from = (const unsigned char*)(_textTable + offset);
    char* to = _pcLines[which];
    int i = 0;
    while (i < 60 && from[i] != 0xE8 && from[i] != vs_char_terminator) {
        to[i] = from[i];
        if (from[i] == vs_char_spacing && i + 1 < 60) {
            ++i;
            to[i] = from[i];
        }
        ++i;
    }
    to[i] = vs_char_terminator;
    return to;
}

/* The five row elements take the list's rows page - 1 .. page + 3, each its row's number mod five, so that a row keeps
 * its element (and its highlight) as the list scrolls; the rows seen are the three from page. */
#define _PC_ELEMENT(row) (&_fileMenuElements[5 + (row) % 5])

/* Cell j's picture (save_picture.h pc_save_picture_bind: the renderer's own texture of it) for the element's row: 1 when it has one. */
static int _pcBindCell(int j, fileMenuElements_t* element)
{
    int row = element->slotId;
    int isNew = _pcNewRow != 0 && row == 0;
    int key = _pcSlots[row] * 256 + _pcFileNo[row] + (isNew ? 1 << 20 : 0);
    int inUse = _pcFiles[row].summary.base.slotState >= slotStateInUse;
    return pc_save_picture_bind(j, key, inUse ? _pcSlots[row] : -1, _pcFileNo[row], isNew ? _pcPictureToken : 0);
}

static void _pcBindPictures(void)
{
    int j;
    for (j = 0; j < PC_SAVE_PICTURE_CELLS; ++j) {
        fileMenuElements_t* element = &_fileMenuElements[5 + j];
        element->picture = 0;
        if (element->state == fileMenuElementStateInactive || element->slotId >= PC_LIST_MAX) {
            continue;
        }
        element->picture = _pcBindCell(j, element) ? j + 1 : 0;
    }
}

static void _pcBindRows(int page)
{
    int j;
    for (j = 0; j < PC_SAVE_PICTURE_CELLS; ++j) {
        int row = page - 1 + (((j - (page - 1)) % 5) + 5) % 5;
        fileMenuElements_t* element = &_fileMenuElements[5 + j];
        if (row < 0 || row >= _pcCount) {
            if (element->state != fileMenuElementStateInactive) {
                _clearFileMenuElement(5 + j);
            }
            continue;
        }
        if (element->state == fileMenuElementStateInactive || element->slotId != row) {
            element = _initFileMenuElement(
                5 + j, vs_getXY(64, (row - page) * 40 + 72), vs_getWH(256, 32), 0);
            element->slotId = row;
            element->slotUnavailable = _isSaving != 0
                ? _pcFiles[row].summary.base.slotState == slotStateUnavailable || pc_native_save_is_auto(_pcFileNo[row])
                : _pcFiles[row].summary.base.slotState < slotStateInUse;
            element->saveLocation = _pcFiles[row].summary.stats.saveLocation;
        }
        element->y = (row - page) * 40 + 72;
        element->selected = 0;
    }
    _pcBindPictures();
}

/* The window (three rows from page; the hand on its slot) with `row` in it, as the game set the hand on the file. */
static void _pcPlace(int row, short* page, char* slot)
{
    if (row <= 0) {
        *page = 0;
        *slot = 0;
    } else if (_pcCount >= 3 && row >= _pcCount - 1) {
        *page = _pcCount - 3;
        *slot = 2;
    } else if (_pcCount < 3) {
        *page = 0;
        *slot = row;
    } else {
        *page = row - 1;
        *slot = 1;
    }
}

/* Up and Down in the list: the hand moves in the window, then the window along the list. */
static void _pcMoveHand(short* page, char* slot)
{
    if (vs_main_buttonRepeat & PAD_UP) {
        if (*slot == 0) {
            if (*page != 0) {
                --*page;
            }
        } else {
            --*slot;
        }
    }
    if (vs_main_buttonRepeat & PAD_DOWN) {
        if (*slot == 2) {
            if (*page + 3 < _pcCount) {
                ++*page;
            }
        } else if (*page + *slot + 1 < _pcCount) {
            ++*slot;
        }
    }
}


static int _promptConfirm(int arg0)
{
    enum state {
        initYes = 0,
        initNo = 1,
        waitForAnimation = 2,
        handleInput = 3,
    };

    static char state;
    static char cancelled;
    static char _[2] __attribute__((unused));

    fileMenuElements_t* temp_v0;
    int i;

    if (arg0 != 0) {
        cancelled = 1;
        state = initYes;
        return 0;
    }

    switch (state) {
    case initYes:
    case initNo:
        temp_v0 = _initFileMenuElement(state + 3,
            vs_getXY(-126 & 0xFFFF, state * 16 + 18), vs_getWH(126, 12),
            (char*)&_textTable[_textTable[state + VS_MCMAN_BIN_INDEX_yesIndent]]);
        temp_v0->state = 4;
        temp_v0->targetPosition = 0;
        ++state;
        break;
    case waitForAnimation:
        state += _fileMenuElementsActive();
        break;
    case handleInput:
        _fileMenuElements[cancelled + 3].selected = 1;
        _fileMenuElements[4 - cancelled].selected = 0;
        if (vs_main_buttonsPressed.all & (PAD_CROSS | PAD_CIRCLE)) {
            _selectCursorXy = 0;
            for (i = 3; i < 5; ++i) {
                _fileMenuElements[i].state = 4;
                _fileMenuElements[i].targetPosition = -126;
            }
            if (vs_main_buttonsPressed.all & PAD_CIRCLE) {
                if (cancelled == 0) {
                    vs_main_playSfxDefault(0x7E, VS_SFX_MENUSELECT);
                    return 1;
                }
            }
            vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
            return -1;
        }
        if (vs_main_buttonRepeat & (PAD_UP | PAD_DOWN)) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENUCHANGE);
            cancelled = 1 - cancelled;
        }
        _selectCursorXy = (cancelled * 16 + 10) << 16;
        break;
    }
    return 0;
}

static int _promptOverwrite(int arg0)
{
    static int confirmed;
    static char state;
    static char initialized;

    int temp_v0;

    if (arg0 != 0) {
        initialized = 1;
        _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_overwritePrompt);
        _promptConfirm(1);
        state = 0;
        return 0;
    }
    switch (state) {
    case 0:
        temp_v0 = _promptConfirm(0);
        confirmed = temp_v0;
        if (temp_v0 != 0) {
            state = 1;
        }
        break;
    case 1:
        if (_fileMenuElementsActive() != 0) {
            return confirmed;
        }
        break;
    }
    return 0;
}


static char _dataNotSaved;
static char _containerDataEmpty;
static char _backupMainSetting;


static int _showSaveFilesMenu(int initFlag)
{
    enum state {
        init = 0,
        handleInput = 1,
        overwritePrompt = 3,
        save = 5,
        validate = 6,
        leaveWithTimer = 7,
        leave = 8
    };

    static vs_main_settings_t settingsBackup;
    static int saveSuccessful;
    static char state;
    static short page;
    static char slot;
    static char leaveTimer;

    int val;
    int saveId;
    int i;

    if (initFlag != 0) {
        int current = _findCurrentSaveOnActiveMemcard();
        if (current != 0 && pc_native_save_is_auto(_pcFileNo[current - 1])) {
            current = 0; /* (the journey goes on from an autosave: a file of the player's own) */
        }
        _pcPlace(current != 0 ? current - 1 : 0, &page, &slot);
        saveSuccessful = -1;
        leaveTimer = 0;
        state = init;
        return 0;
    }
    switch (state) {
    case init:
        _pcBindRows(page);
        state = handleInput;
        /* fallthrough */
    case handleInput:
        _memoryCardMessage = _pcFirstLine(0, VS_MCMAN_BIN_OFFSET_selectFile);
        if (vs_main_buttonsPressed.all & PAD_CROSS) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
            _selectCursorXy = 0;
            state = leave;
        } else {
            _pcBindRows(page);
            val = slot + page;
            if (vs_main_buttonsPressed.all & PAD_CIRCLE) {
                if (_PC_ELEMENT(val)->slotUnavailable == 0) { /* (in use, or an autosave) */
                    vs_main_playSfxDefault(0x7E, VS_SFX_MENUSELECT);
                    _PC_ELEMENT(val)->selected = 1;
                    _selectCursorXy = 0;
                    if (_saveFileInfo[val].summary.base.slotState == slotStateAvailable) {
                        if (_createSaveFile(_pcSlots[val] + 1, _pcFileNo[val]) != 0) {
                            state = leaveWithTimer;
                            _memoryCardMessage =
                                (char*)(_textTable + VS_MCMAN_BIN_OFFSET_saveFailed);
                        } else {
                            state = save;
                        }
                    } else {
                        _promptOverwrite(1);
                        state = overwritePrompt;
                    }
                    break;
                } else {
                    vs_battle_playInvalidSfx();
                }
            }
            _pcMoveHand(&page, &slot);
            if (val != (slot + page)) {
                vs_main_playSfxDefault(0x7E, VS_SFX_MENUCHANGE);
            }
            _pcBindRows(page);
            _selectCursorXy = vs_getXY(24, slot * 40 + 62);
            _PC_ELEMENT(slot + page)->selected = 1;
        }
        break;
    case overwritePrompt:
        val = _promptOverwrite(0);
        if (val != 0) {
            if (val == 1) {
                _dataNotSaved |= (_findCurrentSaveOnActiveMemcard() == (slot + page + 1));
                state = save;
            } else {
                state = handleInput;
            }
        }
        break;
    case save:
        val = slot + page;
        _memoryCardMessage = _pcFirstLine(1, VS_MCMAN_BIN_OFFSET_saving);
        _rMemcpy(&settingsBackup, &vs_main_settings, sizeof settingsBackup);
        if (_containerDataEmpty != 0) {
            _backupMainSetting = (*(u_int*)&vs_main_settings >> 4) & 1;
            *(int*)&vs_main_settings |= 0x10;
        }
        _packageGameSaveData(_pcFileNo[val] - 1);
        _saveFile(val + 1);
#ifdef ROOD_PC
        pc_file_cue_begin(_pcFileCue);
#endif
        state = validate;
        break;
    case validate:
#ifdef ROOD_PC
        if (pc_file_cue_hold(_pcFileCue)) {
            ++_fileProgressCounter;
            break;
        }
#endif
        val = _saveFile(0);
        ++_fileProgressCounter;
        if (val != 0) {
            vs_main_stateFlags.doorEntered = 0;
            saveId = slot + page;
            if (val < 0) {
                if (_containerDataEmpty != 0) {
                    char v = _backupMainSetting & 1;
                    *(int*)&vs_main_settings =
                        (*(int*)&vs_main_settings & ~0x10) | (v * 0x10);
                }
                memset(&_saveFileInfo[saveId], 0, sizeof _saveFileInfo[saveId]);
                _saveFileInfo[saveId].summary.base.slotState = slotStateTemporary;
                _PC_ELEMENT(saveId)->saveLocation = 0;
                _fileProgressCounter = 0;
                _rMemcpy(&vs_main_settings, &settingsBackup, sizeof vs_main_settings);
                pc_resident_rekey();
                _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_saveFailed);
            } else {
                _dataNotSaved = 0;
                _fileProgressCounter = -16;
                _nativeSaveSummary(&_saveFileInfo[saveId], &_nativePendingSave);
                _PC_ELEMENT(saveId)->saveLocation =
                    _saveFileInfo[saveId].summary.stats.saveLocation;
                if (saveId == 0) {
                    _pcNewRow = 0;
                }
                pc_save_picture_unbind(); /* (the save just written has a new picture) */
                _pcBindPictures();
                vs_main_playSfxDefault(0x7E, VS_SFX_FILEOPCOMPLETE);
                saveSuccessful = 1;
                _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_saved);
            }
            state = leaveWithTimer;
        }
        break;
    case leaveWithTimer:
        if (saveSuccessful == 1) {
            ++leaveTimer;
        }
        if (vs_main_buttonsPressed.pad[0].low == 0) {
            if (leaveTimer != 150) {
                break;
            }
        }
        vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
        state = leave;
        break;
    case leave:
        if (_fileProgressCounter == 0) {
            for (i = 5; i < 10; ++i) {
                _clearFileMenuElement(i);
            }
            return saveSuccessful;
        }
        break;
    }
    return 0;
}


static int _showSaveMenu(int initState)
{
    enum state {
        init = 0,
        saveExists = 1,
        loadSave = 2,
        startFiles = 3,
        showFiles = 4,
        returnNoSave = 5,
        containerWarn = 6,
        eraseContainerData = 7,
        discardChanges = 8,
        noFiles = 9,
    };

    static char state;
    static char _[3] __attribute__((unused));

    /* the empty message: the information box copies 96 bytes from it (MAINMENU vs_mainmenu_setInformationMessage), so it holds 96.
     * A two-byte local let the copy take the stack after it, which is whatever the host last left there: the drawing done between
     * game frames changed the menu's statics */
    static const u_char clear[96] = { vs_char_terminator, vs_char_terminator };
    fileMenuElements_t* element;
    int currentSave;
    int val;

    if (initState != 0) {
        _containerDataEmpty = 0;
        _dataNotSaved = 0;
        _isSaving = 1;
        state = (initState - 1) * 3;
        element = _initFileMenuElement(0, vs_getXY(320, 34), vs_getWH(140, 12),
            (char*)(_textTable + VS_MCMAN_BIN_OFFSET_save));
        element->state = fileMenuElementStateAnimateX;
        element->targetPosition = 180;
        element->innertextBlendFactor = 8;
        element->selected = 1;
        _memoryCardMessage = 0;
        vs_mainmenu_setInformationMessage((char*)clear);
        return 0;
    }

    switch (state) {
    case init:
        if (*(int*)&vs_main_settings & 0x10) {
            memset(&_nativeLoadedSave.container, 0, sizeof _nativeLoadedSave.container);
            state = startFiles;
        } else if (_fileMenuElementsActive() != 0) {
            if (vs_main_settings.slotState != slotStateUnavailable) {
                state = saveExists;
            } else {
                state = startFiles;
            }
        }
        break;
    case saveExists:
        _pcBuildList();
        currentSave = _findCurrentSaveOnActiveMemcard();
        if (currentSave != 0) {
            _loadSaveData(currentSave);
            state = loadSave;
        } else if (pc_resident_get()) { /* (the file is gone, the container is not: the game holds it) */
            state = startFiles;
        } else {
            _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_emptyCard);
            state = containerWarn;
        }
        break;
    case loadSave:
        val = _loadSaveData(0);
        if (val != 0) {
            if (((val <= 0) || (_applyLoadedSaveFile(0) != 0)) && !pc_resident_get()) {
                state = containerWarn;
                _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_emptyCard);
            } else {
                state = startFiles;
            }
        }
        break;
    case startFiles:
        if (_fileMenuElementsActive() != 0) {
            _pcBuildList();
            vs_mainmenu_setInformationMessage((char*)clear);
            if (_pcCount == 0) {
                _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_emptyCard);
                state = noFiles;
            } else {
                _showSaveFilesMenu(1);
                state = showFiles;
            }
        }
        break;
    case noFiles:
        if (vs_main_buttonsPressed.pad[0].low != 0) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
            _fileMenuElements[0].state = fileMenuElementStateAnimateX;
            _fileMenuElements[0].targetPosition = 320;
            state = returnNoSave;
        }
        break;
    case showFiles:
        val = _showSaveFilesMenu(0);
        if (val == 0) {
            break;
        }
        if (val > 0) {
            _initFileMenu();
            return 1;
        }
        /* backed out of the list: the Data screen, as the card rows' Circle did */
        _selectCursorXy = 0;
        _fileMenuElements[0].state = fileMenuElementStateAnimateX;
        _fileMenuElements[0].targetPosition = 320;
        if (_dataNotSaved != 0) {
            _fileMenuElements[0].targetPosition = 320;
            _memoryCardMessage =
                (char*)(_textTable + VS_MCMAN_BIN_OFFSET_containerWarnDataLoss);
            _promptConfirm(1);
            state = discardChanges;
        } else {
            state = returnNoSave;
        }
        break;
    case returnNoSave:
        if (_fileMenuElementsActive() != 0) {
            return -1;
        }
        break;
    case containerWarn:
        if (vs_main_buttonsPressed.pad[0].low != 0) {
            vs_mainmenu_setInformationMessage((char*)clear);
            _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_containerWarn);
            _promptConfirm(1);
            state = eraseContainerData;
        }
        break;
    case eraseContainerData:
    case discardChanges:
        val = _promptConfirm(0);
        if (val != 0) {
            if (state == discardChanges) {
                if (val > 0) {
                    *(int*)&vs_main_settings = *(int*)&vs_main_settings | 0x10;
                }
                val = -val;
            }
            if (val < 0) {
                _fileMenuElements[0].state = fileMenuElementStateAnimateX;
                _fileMenuElements[0].targetPosition = 320;
                state = returnNoSave;
                break;
            }
            if (state == eraseContainerData) {
                _containerDataEmpty = 1;
                memset(&_nativeLoadedSave.container, 0, sizeof _nativeLoadedSave.container);
            }
            state = startFiles;
        }
        break;
    }
    return 0;
}

static int _showLoadFilesMenu(int initFlag)
{
    enum state {
        init = 0,
        handleInput = 1,
        startLoad = 2,
        applyLoad = 3,
        loaded = 4,
        exiting = 5
    };

    static vs_Gametime_t backupTime;
    static int fileLoaded;
    static char state;
    static short page;
    static char selectedSlot;
    static char leaveTimer;
    static char completeTimer;

    int currentSlot;
    int i;

    if (initFlag != 0) {
        _pcPlace(_getNewestSaveFile(), &page, &selectedSlot);
        fileLoaded = -1;
        completeTimer = 0;
        state = init;
        return 0;
    }
    switch (state) {
    case init:
        _pcBindRows(page);
        state = handleInput;
        _memoryCardMessage = _pcFirstLine(0, VS_MCMAN_BIN_OFFSET_selectFile);
        // fallthrough
    case handleInput:
        if (vs_main_buttonsPressed.all & PAD_CROSS) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
            for (i = 5; i < 10; ++i) {
                _clearFileMenuElement(i);
            }
            _selectCursorXy = 0;
            return -1;
        }
        _pcBindRows(page);

        currentSlot = selectedSlot + page;

        if (vs_main_buttonsPressed.all & PAD_CIRCLE) {
            if (_saveFileInfo[currentSlot].summary.base.slotState >= slotStateInUse) {
                vs_main_playSfxDefault(0x7E, VS_SFX_MENUSELECT);
                _PC_ELEMENT(currentSlot)->selected = 1;
                _selectCursorXy = 0;
                state = startLoad;
                break;
            }
            vs_main_playSfxDefault(0x7E, VS_SFX_INVALID);
        }
        _pcMoveHand(&page, &selectedSlot);
        if (currentSlot != (selectedSlot + page)) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENUCHANGE);
        }
        _pcBindRows(page);
        _selectCursorXy = ((selectedSlot * 40 + 62) << 16) | 24;
        _PC_ELEMENT(selectedSlot + page)->selected = 1;
        break;
    case startLoad:
        _loadSaveData((selectedSlot + page) + 1);
#ifdef ROOD_PC
        pc_file_cue_begin(_pcFileCue);
#endif
        state = applyLoad;
        _memoryCardMessage = _pcFirstLine(2, VS_MCMAN_BIN_OFFSET_loading);
        break;
    case applyLoad:
#ifdef ROOD_PC
        if (pc_file_cue_hold(_pcFileCue)) {
            ++_fileProgressCounter;
            break;
        }
#endif
        currentSlot = _loadSaveData(0);
        ++_fileProgressCounter;
        if (currentSlot != 0) {
            _fileProgressCounter = 0;
            do {
                leaveTimer = 0;
                if (currentSlot < 0) {
                    _memoryCardMessage = _pcFirstLine(1, VS_MCMAN_BIN_OFFSET_loadfailed);
                    break;
                }
                switch (_applyLoadedSaveFile(1)) {
                case 0:
                    _fileProgressCounter = -16;
                    vs_main_playSfxDefault(0x7E, VS_SFX_FILEOPCOMPLETE);
                    leaveTimer = 16;
                    fileLoaded = 1;
                    _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_loaded);
                    break;
                case 1:
                    _memoryCardMessage =
                        (char*)(_textTable + VS_MCMAN_BIN_OFFSET_fileCorruptDescription);
                    break;
                }
            } while (0);

            backupTime.t = vs_main_gametime.t;
            state = loaded;
        }
        break;
    case loaded:
        if (leaveTimer != 0) {
            --leaveTimer;
        }
        if (fileLoaded == 1) {
            ++completeTimer;
        }
        if ((vs_main_buttonsPressed.pad[0].low != 0) || (completeTimer == 150)) {
            if (fileLoaded < 0) {
                vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
            }
            state = exiting;
        }
        break;
    case exiting:
        if (leaveTimer != 0) {
            --leaveTimer;
            break;
        }
        if (fileLoaded == 1) {
            vs_main_gametime.t = backupTime.t;
        } else {
            for (i = 5; i < 10; ++i) {
                _clearFileMenuElement(i);
            }
        }
        return fileLoaded;
    }
    return 0;
}


static int _loadFileMenu(int initFadeout)
{
    enum state {
        init = 0,
        waitForHeader = 1,
        showFiles = 2,
        noSaves = 3,
        exit = 4,
        fadeAndReturnSelected = 5,
        fadeAndReturnNotSelected = 6,
    };

    static char state;
    static char fadeout;
    static char _[2] __attribute__((unused));

    fileMenuElements_t* element;
    int i;

    if (initFadeout != 0) {
        fadeout = initFadeout - 1;
        _isSaving = 0;
        state = init;
        return 0;
    }
    switch (state) {
    case init:
        element = _initFileMenuElement(0, vs_getXY(320, 34), vs_getWH(140, 12),
            (char*)(_textTable + VS_MCMAN_BIN_OFFSET_load));
        element->state = fileMenuElementStateAnimateX;
        element->targetPosition = 180;
        element->selected = 1;
        element->innertextBlendFactor = 8;
        state = waitForHeader;
        break;
    case waitForHeader:
        if (_fileMenuElementsActive() != 0) {
            _pcBuildList();
            for (i = 0; i < _pcCount && _saveFileInfo[i].summary.base.slotState < slotStateInUse; ++i)
                ;
            if (i == _pcCount) {
                _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_emptyCard);
                state = noSaves;
            } else {
                _showLoadFilesMenu(1);
                state = showFiles;
            }
        }
        break;
    case noSaves:
        if (vs_main_buttonsPressed.pad[0].low != 0) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
            _fileMenuElements[0].state = fileMenuElementStateAnimateX;
            _fileMenuElements[0].targetPosition = 320;
            state = exit;
        }
        break;
    case showFiles:
        i = _showLoadFilesMenu(0);
        if (i == 0) {
            break;
        }
        if (i < 0) {
            _fileMenuElements[0].state = fileMenuElementStateAnimateX;
            _fileMenuElements[0].targetPosition = 320;
            state = exit;
        } else {
            state = fadeAndReturnSelected;
        }
        break;
    case exit:
        if (_fileMenuElementsActive() != 0) {
            if (fadeout == 0) {
                return -1;
            }
            state = fadeAndReturnNotSelected;
        }
        break;
    case fadeAndReturnSelected:
        if (++_fileMenuScreenFade > 30) {
            return 1;
        }
        break;
    case fadeAndReturnNotSelected:
        if (++_fileMenuScreenFade < 31) {
            break;
        }
        return -1;
    }
    return 0;
}

static int _loadIntroSaveFile(int action)
{
    static vs_main_DiscRead _opmcimgSlot;
    static unsigned char* _opMcImg;
    PC_SNAPSHOT_POINTERS(_opMcImg, 1);

    void* new_var2;
    vs_Gametime_t gametime;
    int asset;

    switch (action) {
    case 0:
        vs_main_freeCdQueueSlot(_opmcimgSlot); /* (in: a read is in when it is queued) */
        gametime.t = vs_main_gametime.t;
        pc_game_save intro;
        if (pc_game_save_from_intro(_opMcImg, VS_OPMCIMG1_BIN_SIZE, &intro) == 0)
            pc_game_save_apply_state(&intro); /* (the journey goes on with its own settings, below, and its own container) */
        vs_main_gametime.t = gametime.t;
        new_var2 = _opMcImg;
        vs_main_freeHeapR(new_var2);
        _opMcImg = NULL;
        return 1;
    case 1: // First combat in courtyard
        asset = VS_OPMCIMG1_BIN_ASSET;
        break;
    case 2: // D'tok
        asset = VS_OPMCIMG2_BIN_ASSET;
        break;
    default:
        return 0;
    }

    _opmcimgSlot = vs_main_allocateAssetSlot(asset, VS_OPMCIMG1_BIN_SIZE);
    new_var2 = VS_HEAP_BYTES_R(opmcimg_file, VS_OPMCIMG1_BIN_SIZE);
    _opMcImg = new_var2;
    vs_main_cdEnqueue(_opmcimgSlot, _opMcImg);
    return 0;
}

static u_short _menuItemTextClut[][16] = {
    { vs_getRGB5551(0, 0, 0, 0), vs_getRGB5551(1, 1, 1, 1), vs_getRGB5551(1, 1, 3, 1),
        vs_getRGB5551(3, 1, 0, 1), vs_getRGB5551(1, 0, 6, 1), vs_getRGB5551(6, 1, 1, 1),
        vs_getRGB5551(11, 2, 0, 1), vs_getRGB5551(16, 5, 0, 1),
        vs_getRGB5551(19, 8, 0, 1), vs_getRGB5551(23, 10, 0, 1),
        vs_getRGB5551(24, 10, 0, 1), vs_getRGB5551(24, 11, 0, 1),
        vs_getRGB5551(26, 11, 0, 1), vs_getRGB5551(25, 11, 3, 1),
        vs_getRGB5551(27, 14, 0, 1), vs_getRGB5551(27, 13, 2, 1) },
    { vs_getRGB5551(0, 0, 0, 0), vs_getRGB5551(1, 1, 1, 1), vs_getRGB5551(1, 1, 3, 1),
        vs_getRGB5551(3, 1, 0, 1), vs_getRGB5551(1, 0, 6, 1), vs_getRGB5551(6, 1, 1, 1),
        vs_getRGB5551(11, 2, 0, 1), vs_getRGB5551(16, 5, 0, 1),
        vs_getRGB5551(19, 8, 0, 1), vs_getRGB5551(23, 10, 0, 1),
        vs_getRGB5551(24, 10, 0, 1), vs_getRGB5551(24, 11, 0, 1),
        vs_getRGB5551(26, 11, 0, 1), vs_getRGB5551(25, 11, 3, 1),
        vs_getRGB5551(27, 14, 0, 1), vs_getRGB5551(27, 13, 2, 1) },
    { vs_getRGB5551(0, 0, 0, 0), vs_getRGB5551(0, 0, 2, 1), vs_getRGB5551(0, 0, 4, 1),
        vs_getRGB5551(0, 0, 6, 1), vs_getRGB5551(0, 0, 8, 1), vs_getRGB5551(0, 0, 10, 1),
        vs_getRGB5551(0, 0, 12, 1), vs_getRGB5551(0, 0, 14, 1),
        vs_getRGB5551(0, 0, 15, 1), vs_getRGB5551(0, 0, 17, 1),
        vs_getRGB5551(0, 0, 20, 1), vs_getRGB5551(0, 0, 22, 1),
        vs_getRGB5551(0, 0, 24, 1), vs_getRGB5551(0, 0, 23, 1),
        vs_getRGB5551(0, 0, 29, 1), vs_getRGB5551(0, 0, 31, 1) },
    { vs_getRGB5551(0, 0, 0, 0), vs_getRGB5551(1, 1, 3, 1), vs_getRGB5551(2, 2, 7, 1),
        vs_getRGB5551(4, 3, 2, 1), vs_getRGB5551(5, 4, 7, 1), vs_getRGB5551(8, 6, 6, 1),
        vs_getRGB5551(13, 10, 9, 1), vs_getRGB5551(19, 14, 10, 1),
        vs_getRGB5551(23, 18, 12, 1), vs_getRGB5551(27, 21, 14, 1),
        vs_getRGB5551(29, 22, 15, 1), vs_getRGB5551(31, 23, 13, 1),
        vs_getRGB5551(31, 24, 16, 1), vs_getRGB5551(29, 25, 21, 1),
        vs_getRGB5551(31, 26, 18, 1), vs_getRGB5551(31, 27, 22, 1) }
};

static int _initGameOver(int arg0)
{

    static vs_main_DiscRead queueSlot;
    static u_int* gameOverBin;
    static int state;
    static char _[8] __attribute__((unused));
    PC_SNAPSHOT_POINTERS(gameOverBin, 1);

    if (arg0 != 0) {
        queueSlot = vs_main_allocateAssetSlot(VS_GAMEOVER_BIN_ASSET, VS_GAMEOVER_BIN_SIZE);
        gameOverBin = VS_HEAP_BYTES_R(gameover_file, VS_GAMEOVER_BIN_SIZE);
        vs_main_cdEnqueue(queueSlot, gameOverBin);
        state = 0;
        return 0;
    }
    switch (state) {
    case 0: /* (the file is in: a read is in when it is queued) */
        vs_main_freeCdQueueSlot(queueSlot);
        vs_battle_renderImage(vs_getXY(832, 256), gameOverBin, vs_getWH(24, 128), PC_IMAGE_TEXTURE, "game_over.words");
        vs_battle_renderImage(vs_getXY(832, 384), _menuItemTextClut, vs_getWH(48, 1), PC_IMAGE_PALETTE, "game_over.text_palette");
        state = 1;
        return 0;
    case 1:
        vs_main_freeHeapR(gameOverBin);
        gameOverBin = NULL;
        return 1;
    default:
        return 0;
    }
}

static void _setMenuItemClut(
    short* clut, int textBlendFactor, u_short* clut0, u_short* clut1)
{
    int r0;
    int r1;
    int g0;
    int g1;
    int b0;
    int b1;
    int rdiff;
    int gdiff;
    int bdiff;
    int i;

    clut[0] = 0;

    for (i = 1; i < 16; ++i) {
        r0 = clut0[i];
        r1 = clut1[i];
        g0 = r0 & 0x3E0;
        b0 = r0 & 0x7C00;
        r0 &= 0x1F;
        g1 = r1 & 0x3E0;
        b1 = r1 & 0x7C00;
        r1 &= 0x1F;
        rdiff = (r1 - r0) * textBlendFactor;
        gdiff = (g1 - g0) * textBlendFactor;
        bdiff = (b1 - b0) * textBlendFactor;
        clut[i] = ((((r0 * 16 + rdiff) & 0x1F0) | ((g0 * 16 + gdiff) & 0x3E00)
                       | ((b0 * 16 + bdiff) & 0x7C000))
                      >> 4)
                | 0x8000;
    }
}

static void _drawGameOverChoices(u_long* nextPrim, const int levels[3], const int previous[3] __attribute__((unused)))
{
#ifdef ROOD_PC
    int first = pc_frame_count();
#endif
    vs_battle_spriteItem(nextPrim, levels[0], vs_getXY(112, 128), vs_getWH(96, 32),
        vs_getTpage(832, 256, clut4Bit, semiTransparencyHalf, ditheringOff), vs_getRGB0(primTile, 0, 0, 52));

    vs_battle_spriteItem(nextPrim, levels[0], vs_getXY(112, 160), vs_getWH(96, 32),
        vs_getTpage(832, 256, clut4Bit, semiTransparencyHalf, ditheringOff), vs_getRGB0(primTile, 0, 32, 53));

#ifdef ROOD_PC
    pc_frame_screen_art(first, pc_frame_count(), PC_UI_ART_GAME_OVER_CHOICES, levels[0], previous[0], 0);
    first = pc_frame_count();
#endif
    vs_battle_spriteItem(nextPrim, levels[1] | 256, vs_getXY(112, 128), vs_getWH(96, 32),
        vs_getTpage(832, 256, clut4Bit, semiTransparencyHalf, ditheringOff), vs_getRGB0(primTile, 0, 64, 54));

#ifdef ROOD_PC
    pc_frame_screen_art(first, pc_frame_count(), PC_UI_ART_GAME_OVER_CONTINUE, levels[1], previous[1], 0);
    first = pc_frame_count();
#endif
    vs_battle_spriteItem(nextPrim, levels[2] | 256, vs_getXY(112, 160), vs_getWH(96, 32),
        vs_getTpage(832, 256, clut4Bit, semiTransparencyHalf, ditheringOff), vs_getRGB0(primTile, 0, 96, 54));

#ifdef ROOD_PC
    pc_frame_screen_art(first, pc_frame_count(), PC_UI_ART_GAME_OVER_QUIT, levels[2], previous[2], 0);
#endif
}

static int _displayGameOverScreen(int init)
{
    static short clut[2][16];
    static int color1;
    static int color2;
    static int color3;
    static int blendFactor1;
    static int blendFactor2;
    static int selectedOption;
    static char _[8];

    u_long* nextPrim = vs_scratch_menu()->overlayOrderingTable;

    if (init != 0) {
        color1 = 0;
        color2 = 0;
        color3 = 0;
        blendFactor1 = 0;
        blendFactor2 = 0;
        selectedOption = 0;
        return 0;
    }
    if (color1 < 0) {
#ifdef ROOD_PC
        /* Keep the choices in their layer while the underlying picture
         * darkens. Each buffer otherwise drops the text on its next draw. */
        int gain = -color1;
        int oldGain = gain < 128 ? gain + 8 : 128;
        int levels[3] = { gain, (color2 * gain) / 128, (color3 * gain) / 128 };
        int previous[3] = { oldGain, (color2 * oldGain) / 128, (color3 * oldGain) / 128 };
        _drawGameOverChoices(nextPrim, levels, previous);
#endif
#ifdef ROOD_PC
        const int firstFade = pc_frame_count();
#endif
        vs_menu_tile(vs_menu_depth(nextPrim), vs_getTpage(0, 0, direct16Bit, semiTransparencySubtract, ditheringOff), 1,
            (color1 + 128) * 0x020202, vs_getXY(0, 0), vs_getWH(320, 240));
#ifdef ROOD_PC
        pc_screen_fade(firstFade, (color1 + 128) * 2, 0, 1);
#endif
        color1 += 8;
        if (color1 == 0) {
            vs_main_setDisplayOn(0);
            return selectedOption + 1;
        }
        return 0;
    }
    int previous[3] = { color1, color2, color3 };
    if (color1 < 128) {
        color1 += 8;
    } else {
        if (vs_main_buttonsPressed.all & (PAD_START | PAD_CIRCLE)) {
            vs_battle_playMenuSelectSfx();
            vs_audio_fadeMusicSlotVolume(1, 0, 60);
#ifdef ROOD_PC
            _drawGameOverChoices(nextPrim, previous, previous);
#endif
            color1 = -128;
            return 0;
        }
        if (vs_main_buttonsPressed.all & (PAD_SELECT | PAD_UP | PAD_DOWN)) {
            vs_battle_playMenuChangeSfx();
            selectedOption = 1 - selectedOption;
        }
        if (selectedOption == 0) {
            if (blendFactor1 < 16) {
                color2 = blendFactor1 * 16;
                blendFactor1 += 4;
                if (blendFactor1 > 16) {
                    blendFactor1 = 16;
                }
            } else {
                if (color2 >= 144) {
                    color2 -= 16;
                } else {
                    color2 = 128;
                }
                if (color3 < 16) {
                    color3 = 0;
                } else {
                    color3 -= 16;
                }
            }
            if (blendFactor2 != 0) {
                --blendFactor2;
            }
        } else {
            if (blendFactor2 < 16) {
                color3 = blendFactor2 * 16;
                blendFactor2 += 4;
                if (blendFactor2 > 16) {
                    blendFactor2 = 16;
                }
            } else {
                if (color3 >= 144) {
                    color3 -= 16;
                } else {
                    color3 = 128;
                }
                if (color2 < 16) {
                    color2 = 0;
                } else {
                    color2 -= 16;
                }
            }
            if (blendFactor1 != 0) {
                --blendFactor1;
            }
        }
    }

    _setMenuItemClut(clut[0], blendFactor1, _menuItemTextClut[0], _menuItemTextClut[3]);
    _setMenuItemClut(clut[1], blendFactor2, _menuItemTextClut[0], _menuItemTextClut[3]);
    vs_battle_renderImage(vs_getXY(832, 384), &clut, vs_getWH(32, 1), PC_IMAGE_PALETTE, "game_over.text_palette");

    int levels[3] = { color1, color2, color3 };
    _drawGameOverChoices(nextPrim, levels, previous);
    return 0;
}

int vs_menu7_gameOver(u_char* state)
{
    enum state {
        init,
        loadAssets,
        displayGameOver,
        initFileMenu,
        displayFileMenu,
        selectFile,
        restartIntro,
        returnToTitle
    };

    static u_short clutBuf[256];
    static vs_main_settings_t settingsBackup;
    static int resetDelay;
    static int _difficulty;

    RECT rect;
    int option;

    switch (*state) {
    case init:
        vs_render_retireTexturePages(0x1F, 1, 6);
        vs_field_setFieldRenderingEnabled(0);
        settingsBackup = vs_main_settings;
        _difficulty = vs_main_stateFlags.difficulty;
        _initGameOver(1);
        *state = loadAssets;
        break;
    case loadAssets:
        if (_initGameOver(0) == 0) {
            break;
        }
        *state = displayGameOver;
        _displayGameOverScreen(1);
        // Fallthrough
    case displayGameOver:
        option = _displayGameOverScreen(0);
        if (option == 0) {
            break;
        }
        resetDelay = 16;
        if (option != 2) {
            option = vs_main_stateFlags.introState;
            if (((option - 1) < 2U) && (vs_main_stateFlags.clearCount == 0)) {
                _loadIntroSaveFile(option);
                *state = restartIntro;
            } else {
                *state = initFileMenu;
            }
        } else {
            *state = returnToTitle;
        }
        break;
    case initFileMenu:
#ifdef ROOD_PC
        /* Both frame buffers black first, as the title's own LOAD screen
         * clears them (TITLE _initSaveScreen): the file menu's background
         * leaves its black texels undrawn, and the Game Over screen left the
         * room showing beside its banner (x 280-320, rows 90-135; each buffer
         * its own last frame), so one buffer kept a piece of the room and it
         * flickered at 30 Hz under the LOAD menu. */
        setRECT(&rect, 0, 0, 640, 240);
        pc_surface_clear(&rect, 0, 0, 0);
#endif
        _initMemcard(1);
        _initFileMenu();
        setRECT(&rect, 640, 511, 256, 1);
        pc_vram_read(&rect, (u_long*)clutBuf);
        vs_main_loadClut(clutBuf, 3, 0, 256);
        *state = displayFileMenu;
        break;
    case displayFileMenu:
        if (_initMemcard(0) != 0) {
            _loadFileMenu(2);
            *state = selectFile;
            _drawFileMenuBg();
            _drawFileMenu(vs_main_frameBuf);
        }
        break;
    case selectFile:
        vs_main_setDisplayOn(1);
        option = _loadFileMenu(0);
        if (option != 0) {
            _shutdownMemcard();
            vs_main_setDisplayOn(0);
            if (option < 0) {
                resetDelay = 1;
                *state = returnToTitle;
                break;
            }
            vs_main_freeMusic(1);
            vs_main_stateFlags.gameOver = 0;
            vs_main_jumpToBattle();
        } else {
            _drawFileMenuBg();
            _drawFileMenu(vs_main_frameBuf);
        }
        break;
    case restartIntro:
        if (_loadIntroSaveFile(0) != 0) {
            vs_main_settings = settingsBackup;
            vs_main_stateFlags.difficulty = _difficulty;
            vs_main_freeMusic(1);
            vs_main_setMonoSound(vs_main_settings.monoSound);
            vs_main_stateFlags.gameOver = 0;
            vs_main_jumpToBattle();
        }
        break;
    case returnToTitle:
        if (resetDelay != 0) {
            --resetDelay;
        } else {
            vs_main_freeMusic(1);
            vs_main_resetGame();
        }
        break;
    }
    vs_main_stateFlags.gameOver = 1;
    return 0;
}

static u_short _containerStrings[] = {
#include "build/assets/MENU/MENU7.PRG/container.vsString"
};
PC_DISC_TEXT(_containerStrings, "MENU/MENU7.PRG/container");

static int _promptYesNo(int initParams)
{
    enum state { init, animWait, handleInput, returnSelection };

    static char cursorAnimation = 0;
    static int selectedOption;
    static char state;
    static char cancelWithMenuButton;
    static char _[34] __attribute__((unused));

    vs_battle_menuItem_t* menuItem;
    u_int buttons;

    if (initParams != 0) {
        menuItem = vs_battle_setMenuItem(0x1E, 320, 146, 0x7E, 0,
            (char*)&_containerStrings[VS_container_OFFSET_yesOption]);
        menuItem->state = 2;
        menuItem->targetPosition0 = 194;
        state = init;
        selectedOption = (initParams - 1) & 1;
        cancelWithMenuButton = initParams >> 2;
        return 0;
    }
    switch (state) {
    case init:
        menuItem = vs_battle_setMenuItem(0x1F, 320, 162, 0x7E, 0,
            (char*)&_containerStrings[VS_container_OFFSET_noOption]);
        menuItem->state = 2;
        menuItem->targetPosition0 = 194;
        state = animWait;
        break;
    case animWait:
        state += vs_mainmenu_ready();
        break;
    case handleInput:
        vs_battle_getMenuItem(30 + selectedOption)->selected = 1;
        vs_battle_getMenuItem(31 - selectedOption)->selected = 0;
        buttons = vs_main_buttonsPressed.all;
        if (cancelWithMenuButton == 0) {
            if (buttons & PAD_TRIANGLE) {
                buttons -= PAD_TRIANGLE;
                vs_battle_playInvalidSfx();
            }
        }
        if (buttons & (PAD_TRIANGLE | PAD_CIRCLE | PAD_CROSS)) {
            if ((selectedOption != 0) || (buttons & (PAD_TRIANGLE | PAD_CROSS))) {
                vs_battle_playMenuLeaveSfx();
                vs_mainMenu_clearMenuExcept(vs_mainMenu_menuItemIds_none);
                selectedOption = -1;
            } else {
                vs_battle_playMenuSelectSfx();
                vs_mainMenu_clearMenuExcept(0);
                selectedOption = 1;
            }
            state = returnSelection;
        } else {
            cursorAnimation = vs_battle_drawCursor(cursorAnimation, selectedOption + 8);
            if (vs_main_buttonRepeat & (PAD_UP | PAD_DOWN)) {
                vs_battle_playMenuChangeSfx();
                selectedOption = 1 - selectedOption;
            }
        }
        break;
    case returnSelection:
        if (vs_mainmenu_ready() != 0) {
            return selectedOption;
        }
        break;
    }
    return 0;
}

#ifdef ROOD_PC
static int _pcContainerMenu(u_char* state);
#define vs_menu7_saveContainerMenu _pcContainerMenu
#endif
int vs_menu7_saveContainerMenu(u_char* state)
{
    enum state {
        init,
    };

    int option;
    u_short* message;
    int var_v0;

    switch (*state) {
    case init:
        vs_battle_playSfx10();
        vs_mainMenu_containerEmptyBackup = vs_main_settings.containerEmpty;
        /* the working containers are 999 slots of every category: far more than the game's heap holds, and not this overlay's
         * statics (they start again whenever MENU7 loads: when MENUD hands back) */
        vs_menu_inventoryStorage = pc_resident_working_storage();
        vs_battle_rMemzero(vs_menu_inventoryStorage, sizeof *vs_menu_inventoryStorage);
        vs_mainMenu_populateBaseStats(16);
        vs_battle_initInformationTextBox(1);
        _promptYesNo(5);
        vs_mainmenu_setInformationMessage(
            (char*)&_containerStrings[VS_container_OFFSET_checkContainer]);
        *state = 1;
        break;
    case 1:
        option = _promptYesNo(0);
        if (option != 0) {
            if (option >= 0) {
                vs_battle_menuItem_t* menuItem;
                _initMemcard(1);
                vs_mainMenu_toggleBackgroundFade(1);
                vs_mainMenu_setMenuCommand(menuActionMenu);
                menuItem = vs_battle_setMenuItem(0, 0x140, 0x12, 0x7E, 8,
                    (char*)&_containerStrings[VS_container_OFFSET_container]);
                menuItem->state = 2;
                menuItem->targetPosition0 = 180;
                menuItem->selected = 1;
                *state = 2;
            } else {
                *state = 16;
            }
        }
        break;
    case 2:
        if ((vs_mainmenu_ready() != 0) && (_initMemcard(0) != 0)) {
            vs_field_setFieldRenderingEnabled(0);
            vs_battle_setHudHidden(1);
            vs_battle_hudSlideOffset = 0x200000;
            vs_mainMenu_setBackgroundRenderPriority(2046, 128);
            _initFileMenu();
            if ((*(u_int*)&vs_main_settings) & 0x10) {
                memset(&_nativeLoadedSave.container, 0, sizeof _nativeLoadedSave.container);
                *state = 7;
            } else {
                *state = 3;
            }
        }
        break;
    case 3:
        _pcBuildList();
        option = _findCurrentSaveOnActiveMemcard();
        if (option != 0) {
            _loadSaveData(option);
            *state = 6;
        } else if (pc_resident_get()) { /* (the file is gone, the container is not: the game holds it) */
            *state = 7;
        } else {
            message = _textTable + VS_MCMAN_BIN_OFFSET_emptyCard;
            vs_mainmenu_setInformationMessage((char*)message);
            *state = 4;
        }
        break;
    case 4:
        if (vs_main_buttonsPressed.pad[0].low != 0) {
            vs_mainmenu_setInformationMessage(
                (char*)(_textTable + VS_MCMAN_BIN_OFFSET_containerWarn));
            _promptYesNo(2);
            *state = 5;
        }
        break;
    case 5:
        option = _promptYesNo(0);
        if (option != 0) {
            if (option < 0) {
                *state = 14;
            } else {
                (*(u_int*)&vs_main_settings) |= 0x10;
                memset(&_nativeLoadedSave.container, 0, sizeof _nativeLoadedSave.container);
#ifdef ROOD_PC
                pc_resident_new_game(); /* no container was found for this journey: an empty one begins */
#endif
                *state = 7;
            }
        }
        break;
    case 6:
        option = _loadSaveData(0);
        if (option != 0) {
            if (((option > 0) && (_applyLoadedSaveFile(0) == 0)) || pc_resident_get()) {
                *state = 7;
                break;
            }
            message = _textTable + VS_MCMAN_BIN_OFFSET_emptyCard;
            vs_mainmenu_setInformationMessage((char*)message);
            *state = 4;
        }
        break;
    case 7: {
        vs_menu_InventoryStorageView* storage = vs_menu_inventoryStorageView(vs_menu_inventoryStorage);
        vs_battle_memcpy(storage->savedInventory, &vs_main_inventory,
            sizeof storage->savedInventory);
        vs_battle_memcpy(&storage->savedInventoryIndices, &vs_main_inventoryIndices,
            sizeof storage->savedInventoryIndices);
        /* the journey's container, from the resident store (an empty one when the player chose that); when the store does
         * not belong to this journey (a restored save state) it is loaded from the save file just read */
        if (!(*(u_int*)&vs_main_settings & 0x10)) {
            if (!pc_resident_get()) {
                pc_game_save_apply_container(&_nativeLoadedSave);
            }
            pc_resident_open(&storage->storedContainer, NULL);
        }
        _shutdownMemcard();
        *state = 8;
        vs_battle_menuState.returnState = vs_battle_menuState.currentMenu;
        vs_battle_menuState.currentMenu = 14;
        break;
    }
    case 8:
        if (vs_mainmenu_ready() != 0) {
            _initMemcard(1);
            *state = 9;
        }
        break;
    case 9:
        if (_initMemcard(0) != 0) {
            option = vs_battle_menuState.returnState;
            if (option != 0) {
                vs_battle_initInformationTextBox(1);
                if (option == 1) {
                    _promptYesNo(1);
                    vs_mainmenu_setInformationMessage(
                        (char*)&_containerStrings[VS_container_OFFSET_cancelWarning]);
                    *state = 12;
                } else {
                    *state = 10;
                }
            } else {
                *state = 13;
            }
        }
        break;
    case 10: {
        vs_menu_InventoryStorageView* storage = vs_menu_inventoryStorageView(vs_menu_inventoryStorage);
        /* what MENUD produced is the container the save carries (the journey's own is replaced once that save is verified) */
        pc_resident_stage(&storage->container.data, &storage->container.indices);
        _showSaveMenu(2);
        *state = 11;
        break;
    }
    case 11:
        option = _showSaveMenu(0);
        if (option != 0) {
            if ((_dataNotSaved == 0) && (option < 0)) {
                vs_battle_initInformationTextBox(1);
                _promptYesNo(1);
                vs_mainmenu_setInformationMessage(
                    (char*)&_containerStrings[VS_container_OFFSET_cancelWarning]);
                *state = 12;
            } else {
                *state = 14;
            }
        }
        _drawFileMenu(vs_main_frameBuf);
        break;
    case 12:
        option = _promptYesNo(0);
        if (option != 0) {
            if (option == 1) {
                *state = 10;
                break;
            }
            *state = 13;
        }
        break;
    case 13: {
        vs_menu_InventoryStorageView* storage = vs_menu_inventoryStorageView(vs_menu_inventoryStorage);
        vs_main_settings.containerEmpty = vs_mainMenu_containerEmptyBackup;
        vs_battle_memcpy(&vs_main_inventory, storage->savedInventory,
            sizeof storage->savedInventory);
        vs_battle_memcpy(&vs_main_inventoryIndices, &storage->savedInventoryIndices,
            sizeof storage->savedInventoryIndices);
    }
        /* fallthrough */
    case 14:
        pc_resident_abandon(); /* whatever was staged and not saved is dropped */
        vs_field_setFieldRenderingEnabled(1);
        vs_battle_setHudHidden(0);
        vs_battle_hudSlideOffset = 0;
        vs_mainMenu_clearMenuExcept(vs_mainMenu_menuItemIds_none);
        vs_mainMenu_setBackgroundRenderPriority(-4, 0x80);
        *state = 15;
        break;
    case 15:
        vs_mainMenu_setMenuCommand(menuActionNone);
        vs_mainMenu_dismissInformationBox();
        vs_mainMenu_toggleBackgroundFade(0);
        if (vs_mainmenu_ready() != 0) {
            _shutdownMemcard();
            *state = 16;
        }
        break;
    case 16:
        if ((vs_battle_dismissTextBox(7) == 0) && (vs_mainMenu_backgroundFadeStep == 0)) {
            *state = init;
            return 1;
        }
        break;
    }
    return 0;
}

static void _drawPlayTime(void)
{
    /* The original writes into this string literal; host literals are
     * read-only, so give it a writable copy. */
    static char _playTimeText[] = "00:00:00:00";
    static char* _playTime = _playTimeText;

    char time[4];
    int digits;
    int i;

    *(int*)&time = vs_main_gametime.all;
    if (time[3] >= 100) {
        *(int*)&time = 0;
        time[3] = 0;
        PC_MENU_VIEW_LAYER(PC_LAYER_MENU_RIGHT, vs_battle_renderTextRaw("1", 0xC800D8, vs_scratch_menu()->orderingTable - 0x14));
    } else {
        time[0] = ((((time[0] << 14) + vs_battle_keystreamBits(15)) * 5u) >> 14) / 3;
    }
    for (i = 0; i < 4; ++i) {
        digits = vs_battle_toBCD(time[i]);
        // BUG: invalid write to .rodata
        _playTime[9 - i * 3] = (digits >> 4) + 48;
        _playTime[10 - i * 3] = (digits & 0xF) + 48;
    }
    /* (the block beside the right-hand column's rows holds the right edge) */
    PC_MENU_VIEW_LAYER(PC_LAYER_MENU_RIGHT, {
        vs_battle_renderTextRaw(_playTime, 0xC800E0, vs_scratch_menu()->orderingTable - 0x14);
        vs_battle_renderTextRaw("PLAY    TIME", 0xBC00E0, vs_scratch_menu()->orderingTable - 0x14);
    });
}

#ifdef ROOD_PC
/* The game's vs_menu7_dataMenu runs renamed under this wrapper; the bridge
 * reads MENU7's statics through _pcStatics (data_menu7.h). */
PC_UI_DATA_MENU7_LAYOUT(saveFileInfo_t, fileMenuElements_t);
static const pc_ui_data_menu7 _pcStatics = { &_pcNoDraw, &_pcFramed, &_pcGated, &_pcRun,
    &_textTable, &_saveFileInfo, &_pcCount, _pcSlots, _pcFileNo, _fileMenuElements, &_memoryCardMessage,
    &_selectCursorXy,
    &_dataNotSaved, &_fileMenuScreenFade, &_loadSaveDataErrorOffset,
    &_fileProgressCounter, &_fileProgressTarget, &_filePreviousProgressCounter,
    &_fileProgressPosition, _fileMenuElementsActive, _findCurrentSaveOnActiveMemcard,
    _getNewestSaveFile, _progressDiv };
static int _pcDataMenu(u_char* state);
int vs_menu7_dataMenu(u_char* state)
{
    return pc_ui_data_call(&_pcStatics, state, _pcDataMenu);
}
#define vs_menu7_dataMenu _pcDataMenu
/* the Container's run, framed the same way (pc/src/ui/container_bridge.c) */
#undef vs_menu7_saveContainerMenu
int vs_menu7_saveContainerMenu(u_char* state)
{
    return pc_ui_container_call(&_pcStatics, state, _pcContainerMenu);
}
#endif

int vs_menu7_dataMenu(u_char* state)
{
    enum state {
        none = 0,
        init = 3,
        loadWait,
        initSaveMenu = 7,
        showSaveMenu,
        initLoadMenu,
        handleInput
    };

    char* menuStrings[4];
    int rowTypes[2];
    RECT rect;
    int row;

#ifdef ROOD_PC
    /* (not on the frame that asks for the room's picture: the time would show for that frame alone, then go while it is taken) */
    if (*state < 11 && !(*state == init && pc_mainmenu_picture_hold != 0)) {
#else
    if (*state < 11) {
#endif
        _drawPlayTime();
    }

    switch (*state) {
    case init:
#ifdef ROOD_PC
        /* Where a save can be made: the room's picture for a save, taken as the Data screen opens (the field is drawn now
         * and not once this screen turns it off), once the menu's fade covers the field (save_picture.cpp start). */
        if (!_pcFramed && !_pcPictureDone
            && ((vs_field_currentSavePointId() != 0 && vs_main_stateFlags.saveDisabled == 0) || pc_save_anywhere_ok())) {
            _pcPictureToken = pc_save_picture_begin(vs_field_currentSavePointId());
            *state = 15;
            break;
        }
        if (!_pcPictureDone)
            pc_mainmenu_picture_hold = 0; /* (no picture: the fade goes on; after one, the fade's own count runs out its tail) */
        _pcPictureDone = 0;
#endif
        _initMemcard(1);
        *state = loadWait;
        break;

    case 15:
        if (pc_save_picture_poll()) {
            pc_mainmenu_picture_hold = pc_save_picture_tail_frames(); /* (the fade goes on once the window shows the game's frames again) */
            _pcPictureDone = 1;
            *state = init;
        }
        break;

    case loadWait:
        if ((vs_mainmenu_ready() == 0) || (_initMemcard(0) == 0)) {
            break;
        }
    // Fallthrough
    case 5:
        for (row = 0; row < 2; ++row) {
            menuStrings[row * 2] = (char*)(&_textTable[_textTable[row * 2]]);
            menuStrings[row * 2 + 1] =
                (char*)(&_textTable[VS_MCMAN_BIN_OFFSET_saveDisabled]);
            rowTypes[row] = 0;
        }

        vs_menu_saveLocationId = vs_field_currentSavePointId();
        if (!vs_menu_saveLocationId || (vs_main_stateFlags.saveDisabled != 0)) {
            rowTypes[0] |= 1;
        }
#ifdef ROOD_PC
        /* off a save point, a plugin can offer it (save_place.h): on, or greyed with its words */
        _pcSaveRefusal[0] = 0;
        if (!vs_menu_saveLocationId) {
            pc_ext_status status;
            if (pc_save_anywhere_status(&status)) {
                if (status.enabled) {
                    rowTypes[0] = 0;
                } else {
                    memcpy(_pcSaveRefusal, status.reason, sizeof _pcSaveRefusal);
                    menuStrings[1] = pc_ext_classic_help(0, _pcSaveRefusal);
                }
            }
        }
        /* framed: the chooser is the bridge's list (no menu rows, the cursor
         * memory untouched) */
        if (_pcFramed) {
            pc_ui_data_frame_ops(
                !(rowTypes[0] & 1), vs_menu_saveLocationId != 0, vs_main_stateFlags.saveDisabled != 0, _pcSaveRefusal);
            vs_field_setFieldRenderingEnabled(0);
            *state = 6;
            break;
        }
#endif
        row = vs_main_settings.cursorMemory;
        if ((*state) != loadWait) {
            vs_main_settings.cursorMemory = 1;
        }

        vs_mainmenu_setMenuRows(2, 0x143, menuStrings, rowTypes);
        vs_main_settings.cursorMemory = row;
        vs_field_setFieldRenderingEnabled(0);
        *state = 6;
        break;

    case 6:
#ifdef ROOD_PC
        if (_pcFramed) {
            row = pc_ui_data_frame_op();
        } else
#endif
            row = vs_mainmenu_getSelectedRow() + 1;
        if (row != 0) {
            if (row > 0) {
                vs_mainMenu_clearMenuExcept(6);
                _initFileMenu();
                switch (row) {
                case 1:
                    *state = initSaveMenu;
                    break;

                case 2:
                    *state = initLoadMenu;
                    break;
                }

            } else {
                vs_field_setFieldRenderingEnabled(1);
                vs_mainMenu_clearMenuExcept(vs_mainMenu_menuItemIds_none);
                if (row == -2) {
                    *state = 12;
                } else {
                    *state = 11;
                }
            }
        } else {
#ifdef ROOD_PC
            if (_pcFramed) {
                break; /* the frame says why Save is off */
            }
#endif
            if (((vs_menu_saveLocationId != 0 && vs_main_stateFlags.saveDisabled != 0) || _pcSaveRefusal[0])
                && (vs_mainMenu_getConfirmedRow() == 0)) {
                vs_battle_initInformationTextBox(1);
                vs_battle_textBoxes[7].state = 11;
            } else {
                vs_battle_textBoxes[7].state = 0;
            }
        }
        break;

    case initSaveMenu:
        if (vs_mainmenu_ready() != 0) {
            _showSaveMenu(1);
            *state = showSaveMenu;
        }
        break;

    case showSaveMenu:
        if (_showSaveMenu(0) != 0) {
            *state = 5;
        }
        _drawFileMenu(vs_main_frameBuf);
        break;

    case initLoadMenu:
        if (vs_mainmenu_ready() != 0) {
            _loadFileMenu(1);
            *state = handleInput;
        }
        break;

    case handleInput:
        row = _loadFileMenu(0);
        if (row != 0) {
            if (row < 0) {
                *state = 5;
                break;
            }
#ifdef ROOD_PC
            /* the jump never returns here: the frame ends before the loading
             * screen, the real pad back */
            pc_ui_data_call_loading();
#endif
            setRECT(&rect, 0, 0, 640, 240);
            pc_surface_clear(&rect, 0, 0, 0);
            _shutdownMemcard();
            *state = 0;
            vs_main_jumpToBattle();
            break;
        }
        _drawFileMenu(vs_main_frameBuf);
        break;

    case 11:
        pc_save_picture_clear();
        pc_mainmenu_picture_hold = 0;
        vs_mainMenu_setMenuCommand(menuActionNone);
        vs_mainMenu_dismissInformationBox();
        vs_mainMenu_toggleBackgroundFade(0);
        *state = 13;
        break;

    case 12:
        pc_save_picture_clear();
        pc_mainmenu_picture_hold = 0;
        vs_mainMenu_setMenuCommand(menuActionNone);
        vs_mainMenu_dismissInformationBox();
        vs_mainMenu_toggleBackgroundFade(0);
        *state = 14;
        break;

    case 13:
    case 14:
        if (vs_mainMenu_backgroundFadeStep != 0) {
            break;
        }
        _shutdownMemcard();
        if (*state == 14) {
            vs_battle_menuState.currentMenu = 7;
        }
        *state = none;
        return 1;
    }

    return 0;
}
