#include "pc/src/gte_value_core.h"
#include "pc/src/game/immediateItem.h"
#include "pc/src/hud/ui_damage.h"
#include "22C.h"
void pc_frame_table_draw(unsigned* head);
void pc_vram_rect(int x, int y, int w, int h, int r, int g, int b);
#include "titleData.h"
#include "../SLUS_010.40/main.h"
#include "../SLUS_010.40/sfx.h"
#include "../BATTLE/BATTLE.PRG/func_8006B57C_t.h"
#include "../BATTLE/BATTLE.PRG/mod/inventory.h"
#include "gpu.h"
#include "build/src/include/lbas.h"
#include "build/src/include/asset_ids.h"
#include "vs_string.h"
#include "build/assets/MENU/MCMAN.BIN.h"
#include "pc/src/memory_card.h"
#include "pc/src/game_save_live.h"
#ifdef VS_BIG_INVENTORY
#include "pc/src/bigbag.h"
#endif
#include <libds.h>
#include <libetc.h>
#include <libpress.h>
#include <libspu.h>
#include <strings.h>
#ifdef ROOD_PC
#include "pc/src/widescreen.h"
#include "pc/src/classic/classic_hook.h"
#include "pc/src/ui/container_resident.h"
#include "pc/src/movie.h"
#include <memory.h>
#include <string.h>
#endif

static void _playNewGameSfx(void)
{
    vs_main_playSfxDefault(0x7E, 1);
    vs_main_playSfxDefault(0x7E, 2);
    vs_main_playSfxDefault(0x7E, 3);
}

static void _playMenuChangeSfx(void) { vs_main_playSfxDefault(0x7E, VS_SFX_MENUCHANGE); }

static void _playMenuSelectSfx(void) { vs_main_playSfxDefault(0x7E, VS_SFX_MENUSELECT); }

static void _playMenuLeaveSfx(void) { vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE); }


enum memcardEventHandler_e {
    memcardEventPending = 0,
    memcardEventIoEnd = 1,
    memcardEventTimeout = 2,
    memcardEventUnformatted = 3
};

static u_int _keystreamBits(int value)
{
    static u_int _keystreamState = 0x19660D;
    u_int seed = _keystreamState;

    _keystreamState = seed * 0x19660D;
    return seed >> (32 - value);
}

static void _drawImage(int xy, void* buffer, int wh)
{
    RECT rect;

    *(int*)&rect.x = xy;
    *(int*)&rect.w = wh;
    pc_texture_upload(&rect, buffer);
}

static void _readImage(int xy, void* buffer, int wh)
{
    RECT rect;

    *(int*)&rect.x = xy;
    *(int*)&rect.w = wh;
    pc_vram_read(&rect, buffer);
}

static void _rMemcpy(void* dst, void const* src, int count)
{
    do {
        --count;
        ((char*)dst)[count] = ((char const*)src)[count];
    } while (count != 0);
}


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
    char reservedF;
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
    char reserved44[0x1C];
    char iconHeaderBytes[0x20];
} saveFileInfo_t;

typedef struct {
    u_short locationCluts[2][256];
    char fileIconPalettes[7][32];
    char fileIconBitmaps[7][128];
    char reserved860[7][128];
    char reservedBe0[8][128];
    char reservedFe0[32];
    u_short textTable[0x800];
    saveFileInfo_t saveFileInfo[5];
} mcdata_t;

enum { VS_SPMCIMG_FILE_MENU_OFFSET = 0x11400 };
static char* _spmcimg;
static mcdata_t* _mcData;
static u_short* _textTable;
static char _0[4] __attribute__((unused));
static saveFileInfo_t* _saveFileInfo;

static u_int _getNewestSaveFile(void)
{
    u_int i;
    u_int maxCounter = 0;
    u_int fileIndex = 0;

    for (i = 0; i < 5; ++i) {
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
    for (i = 0; i < 5; ++i) {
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
}

static int _initSaveFileInfo(int port)
{
    for (int file = 1; file <= 5; ++file) {
        saveFileInfo_t* info = &_saveFileInfo[file - 1];
        memset(info, 0, sizeof *info);
        pc_game_save preview;
        int status = pc_native_save_read(port - 1, file, &preview);
        if (status == PC_NATIVE_SAVE_ABSENT)
            info->summary.base.slotState = slotStateAvailable;
        else if (status == PC_NATIVE_SAVE_OK)
            _nativeSaveSummary(info, &preview);
        else
            info->summary.base.slotState = slotStateTemporary;
    }
    return 0;
}

static int _createSaveFile(int port, int id)
{
    (void)id;
    return pc_native_save_can_write(port - 1) ? 0 : -1;
}

static enum memcardEventHandler_e _memcardEventHandler(int initPort)
{
    enum state { checking, reading_directory, status_reported };
    static char state;
    static char slot;
    static char attempts;
    static char idle_frames;

    if (initPort != 0) {
        slot = initPort - 1;
        state = checking;
        attempts = 0;
        return memcardEventPending;
    }
    switch (state) {
    case checking:
        if (++attempts >= 4)
            return memcardEventTimeout;
        if (pc_save_card_probe(slot))
            state = reading_directory;
        break;
    case reading_directory: {
        pc_save_card_status status = pc_save_card_get_status(slot);
        if (status == PC_SAVE_CARD_ABSENT) {
            state = checking;
            break;
        }
        state = status_reported;
        idle_frames = 0;
        return status == PC_SAVE_CARD_READY ? memcardEventIoEnd : memcardEventUnformatted;
    }
    case status_reported:
        if (idle_frames++ > 64)
            state = checking;
        break;
    }
    return memcardEventPending;
}

static int _pcLoadPort, _pcLoadFile;

static int _applyLoadedSaveFile(int apply)
{
    if (apply) {
        pc_game_save_apply_live(&_nativeLoadedSave);
#ifdef VS_BIG_INVENTORY
        pc_bigbag_loaded(_pcLoadPort, _pcLoadFile); /* the second half joins the bag (pc/src/bigbag.h) */
#endif
    }
    return 0;
}

static void _packageGameSaveData(int targetFile)
{
    static const u_short D_8006886C[] = { 0x7582, 0x6082, 0x6682, 0x7182, 0x6082, 0x6D82,
        0x7382, 0x4081, 0x7282, 0x7382, 0x6E82, 0x7182, 0x7882, 0x4081, 0x6582, 0x6882,
        0x6B82, 0x6482, 0x4081, 0x5082, 0x4081, 0x4081, 0x4081, 0x4F82, 0x4F82, 0x4681,
        0x4F82, 0x4F82, 0x4681, 0x4F82, 0x4F82, 0x4081 };

    pc_game_save* save = &_nativePendingSave;
    const pc_store* resident = pc_resident_save_begin();
    vs_main_gametime.all = 0;
    vs_main_settings.menuFlags &= 0xFFDF;
    vs_main_stateFlags.puzzleMode = ~(*(u_int*)&vs_main_settings >> 3) & 1;
    memset(&vs_main_inventory.misc, 0, sizeof vs_main_inventory.misc);
    memset(&vs_main_inventoryIndices.misc, 0, sizeof vs_main_inventoryIndices.misc);
    if (!vs_main_settings.slotState) {
        vs_main_settings.slotState = _keystreamBits(0x20);
        if (vs_main_settings.slotState < 3)
            vs_main_settings.slotState = 0x17385CA9;
    }
    vs_main_settings.key = _keystreamBits(0x20);

    unsigned generation = 0;
    for (int index = 0; index < 5; ++index) {
        const saveBase_t* base = &_saveFileInfo[index].summary.base;
        if (base->slotState >= slotStateInUse && base->generation > generation)
            generation = base->generation;
    }
    if (generation != (unsigned)-1)
        ++generation;
    vs_main_settings.saveFileGeneration = generation;
    if (vs_main_settings.cumulativeSaveCount < 9999)
        ++vs_main_settings.cumulativeSaveCount;
    vs_main_settings.currentGameSaveCount = 0;
    pc_game_save_capture_live(save, 0x30, 0);

    _rMemcpy(save->cardArt.titleGlyphs, D_8006886C, sizeof save->cardArt.titleGlyphs);
    u_short* tail = save->cardArt.titleGlyphs + 16;
    tail[3] += targetFile << 8;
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
    _rMemcpy(save->cardArt.iconPalette, _mcData->fileIconPalettes[targetFile], sizeof save->cardArt.iconPalette);
    _rMemcpy(save->cardArt.iconPixels, _mcData->fileIconBitmaps[targetFile], sizeof save->cardArt.iconPixels);
    _nativePendingStorage = &pc_native_loaded_storage;
    if (resident != NULL) {
        pc_store_copy(&pc_native_loaded_storage, resident);
        /* Clear saves reset the first quarter of the original misc slots. */
        int reset = (int)(sizeof save->container.misc / sizeof save->container.misc[0] / 4);
        while (reset-- > 0 && pc_store_count(&pc_native_loaded_storage, itemCategoryMisc))
            pc_store_remove(&pc_native_loaded_storage, itemCategoryMisc, 0);
    } else {
        pc_store_clear(&pc_native_loaded_storage);
    }
#ifdef VS_BIG_INVENTORY
    _nativePendingStorage = pc_bigbag_storage(&pc_native_loaded_storage); /* + the bag's second half */
#endif
    pc_store_to_card(_nativePendingStorage, &save->container);

    /* The old save cipher advanced the menu RNG used by presentation. */
    for (int i = 0; i < PC_LEGACY_SAVE_CIPHER_BYTES; ++i)
        (void)_keystreamBits(8);
}

static char _loadSaveDataErrorOffset;
static char _1 __attribute__((unused));
static u_short _fileProgressTarget;
static u_short _filePreviousProgressCounter;
static u_short _fileProgressPosition;
static int _fileProgressCounter;

static int _loadSaveData(int portFile)
{
    if (portFile != 0) {
        _pcLoadPort = (portFile >> 12) != 0;
        _pcLoadFile = portFile & 7;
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
        slot = (portFile >> 12) != 0;
        file = portFile & 7;
        _loadSaveDataErrorOffset = 0;
        _fileProgressPosition = 80;
        _filePreviousProgressCounter = 0;
        _fileProgressTarget = 384;
        return 0;
    }
    if (pc_native_save_write(slot, file, &_nativePendingSave, _nativePendingStorage))
        return -1;
    pc_resident_saved();
#ifdef VS_BIG_INVENTORY
    pc_bigbag_saved(slot, file);
#endif
    return 1;
}

static int _initMemcard(int init)
{
    enum state {
        none = 0,
        queueReady = 1,
        enqueued = 2,
    };

    static char state;
    static char _[3] __attribute__((unused));
    static vs_main_CdQueueSlot* cdQueueSlot;

    if (init != 0) {
        _spmcimg = vs_main_allocHeap(VS_SPMCIMG_BIN_SIZE);
        _mcData = (mcdata_t*)(_spmcimg + VS_SPMCIMG_FILE_MENU_OFFSET);
        _textTable = _mcData->textTable;
        _saveFileInfo = _mcData->saveFileInfo;
        cdQueueSlot = vs_main_allocateAssetSlot(VS_SPMCIMG_BIN_ASSET, VS_SPMCIMG_BIN_SIZE);
        vs_main_cdEnqueue(cdQueueSlot, _spmcimg);
        state = none;
        return 0;
    }

    switch (state) {
    case none:
        if (vs_main_cdSlotLoaded(cdQueueSlot)) {
            vs_main_freeCdQueueSlot(cdQueueSlot);
            _drawImage(vs_getXY(800, 256), _spmcimg, vs_getWH(224, 256));
            state = queueReady;
        }
        return 0;
    case queueReady:
        // MCMAN.BIN must immediately follow MCDATA.BIN on the disk
        cdQueueSlot = vs_main_allocateAssetSlot(VS_MCDATA_BIN_ASSET, VS_MCDATA_BIN_SIZE + VS_MCMAN_BIN_SIZE);
        vs_main_cdEnqueue(cdQueueSlot, _mcData);
        state = enqueued;
        break;
    case enqueued:
        break;
    default:
        return 0;
    }

    if (vs_main_cdSlotLoaded(cdQueueSlot)) {
        vs_main_freeCdQueueSlot(cdQueueSlot);
        vs_main_enableReset(0);

        return 1;
    }
    return 0;
}

static void _shutdownMemcard(void)
{
    vs_main_enableReset(1);
    vs_main_freeHeap(_spmcimg);
}

enum fileMenuElementState_e {
    fileMenuElementStateInactive = 0,
    fileMenuElementStateStatic = 1,
    fileMenuElementStateAnimateX = 2,
    fileMenuElementStateAnimateY = 3,
    fileMenuElementStateAnimateNegX = 4
};

typedef struct {
    char state;
    char slotId;
    char outertextBlendFactor;
    char innertextBlendFactor;
    char selected;
    char slotUnavailable;
    char saveLocation;
    char reserved7;
    short targetPosition;
    short reservedA;
    short x;
    short y;
    short w;
    short h;
    char text[32];
} fileMenuElements_t;

static fileMenuElements_t _fileMenuElements[10];
static char _2[8] __attribute__((unused));

static void _drawSprtWithFade(int xy, int uvClut, int wh, int tpage, int fade)
{
    int first = vs_now_begin();
    int brightness = 0x80 - (tpage >> 16);
    vs_now_sprite(tpage & 0x9FF, 0, brightness * 0x010101, xy, uvClut, wh);
#ifdef ROOD_PC
    if (fade >= 0)
        pc_frame_ui_brightness(first, pc_frame_count(), fade, brightness, brightness, 1);
#endif
    vs_now_end(first);
}

static void _drawSprt(int xy, int uvClut, int wh, int tpage)
{
    _drawSprtWithFade(xy, uvClut, wh, tpage, -1);
}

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

static char _menuElementStops[] = { 0, 1, 2, 4, 8, 16, 32, 56, 80, 104, 128, 152, 176,
    200, 224, 248, 255, 255, 255, 255 };
static signed char _cursorFileOpSaturation[] = { 0, -56, -112, -104, -96, -88, -80, -72,
    -64, -56, -48, -40, -32, -24, -16, -8 };
#ifdef ROOD_PC
extern int pc_qol_file_flash_fix; /* project_settings.cpp */
/* The completion flash's colour at step `counter` (-16 .. -1) of its fade: -_cursorFileOpSaturation[counter + 17]. The table has 16 entries; the
 * last step (-1) reads the byte after it, whatever the build has there, and drew a bright band above the file for two frames (its
 * colour followed the picture behind it: pink after one load, yellow after another). qol_file_flash_fix (default 1) ends the fade at
 * 0, where the table's own pattern goes (8, then 0); 0 reads the byte as the game does. */
static int _fileFlashColour(int counter)
{
    int step = counter + 17;
    if (step < (int)sizeof _cursorFileOpSaturation)
        return -_cursorFileOpSaturation[step];
    return pc_qol_file_flash_fix ? 0 : -(&_cursorFileOpSaturation[0])[step];
}
#endif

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

    _drawSprt(xy, _saveInfoUVClut[id], _saveInfoWh[id],
        getTPage(clut4Bit, semiTransparencyHalf, 768, 0));
}

static void _drawInteger(int xy, u_int value, u_int placeDivisor)
{
    do {
        _drawSprt(xy, vs_getUV0Clut(((value / placeDivisor) * 6), 0, 832, 223),
            vs_getWH(6, 10), getTPage(0, 0, 768, 0));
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

static void _drawHPMP(int xy, enum statType_e stat, u_int currentValue, u_int maxValue)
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
            (((currentValue / placeDivisor) << 3) + 64) | (getClut(832, 223) << 16),
            vs_getWH(7, 12), getTPage(0, 0, 768, 0));
        currentValue = currentValue % placeDivisor;
        placeDivisor /= 10;
        xy += 6;
    } while (placeDivisor != 0);
    _drawSaveInfoUI(xy + 1, vs_uiids_dot);
    _drawInteger(xy + 6, maxValue, _digitDivisors[maxValueDigits]);
}

static int _selectCursorXy;
static char* _memoryCardMessage;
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
        /* (a colour past 24 bits made the packet's code another one: those words stay as they were) */
        if ((colour0 >> 24) == 0) {
            vs_now_tile(vs_getTpage(0, 0, clut4Bit, semiTransparencyFull, ditheringOn), 1, colour0,
                y | 64, vs_getWH(256, 32));
        } else {
            unsigned words[4] = { vs_getTpage(0, 0, clut4Bit, semiTransparencyFull, ditheringOn),
                vs_getRGB0Raw(primTileSemiTrans, colour0), y | 64, vs_getWH(256, 32) };
            vs_now_words(words, 4);
        }
        vs_now_end(first);
    }

    for (i = 0; i < 2; ++i) {
        int first = vs_now_begin();
        yOfst = y + vs_getXY(0, -8);
        if ((colour1 >> 24) == 0) {
            vs_now_g4(PC_ITEM_INHERIT, 1, colour1, yOfst | 64, colour1, yOfst | 320, colour0, y | 64, colour0,
                y | 320);
        } else { /* (a colour past 24 bits made the packet's code another one: those words stay as they were) */
            unsigned words[8] = { vs_getRGB0Raw(primPolyG4SemiTrans, colour1), yOfst | 64, colour1, yOfst | 320,
                colour0, y | 64, colour0, y | 320 };
            vs_now_words(words, 8);
        }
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
    _memoryCardMessage = NULL;
    _selectCursorColor = 0;
    _selectCursorXy = 0;
    _fileProgressCounter = 0;
    _fileMenuScreenFade = 0;
    _fileProgressTarget = 384;
    memset(_fileMenuElements, 0, sizeof _fileMenuElements);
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

    if (text != NULL) {
        for (i = 0; i < 32;) {
            c = *text++;
            if (c == vs_char_spacing) {
                element->text[i++] = c;
                do {
                    c = *(text++);
                } while (0);
            } else {
                if (c == vs_char_terminator) {
                    element->text[i] = vs_char_printString;
                    return element;
                }
                if (c >= vs_char_nonPrinting) {
                    continue;
                }
            }
            element->text[i++] = c;
        }
    } else {
        element->text[0] = vs_char_printString;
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
    if (pc_classic_immediate_held && pc_classic_immediate_held())
        return; /* (held back for a classic claim: its own glyphs report themselves) */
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

enum _findCurrentSave_e {
    findSaveTimeout = -2,
    findSaveNotFound = -1,
    findSavePending = 0
};

static int _findCurrentSave(int init)
{
    static char state;
    static char subState;

    int port;
    int currentSave;
    int event;
    int realPort;

    if (init != 0) {
        state = 0;
        subState = 0;
        return 0;
    }

    realPort = state >> 1;
    port = realPort + 1;

    if ((state & 1) == 0) {
        _memoryCardMessage =
            (char*)(_textTable + _textTable[VS_MCMAN_BIN_INDEX_accessing0 - 1 + port]);
        _memcardEventHandler(realPort + 1);
        ++state;
    } else {
        event = _memcardEventHandler(0) & 3;

        if (event != memcardEventPending) {
            if (event == memcardEventIoEnd) {
                if (_initSaveFileInfo(realPort + 1) == 0) {
                    currentSave = _findCurrentSaveOnActiveMemcard();
                    if (currentSave != 0) {
                        return currentSave + (realPort * 16);
                    }
                }
            } else if (event == memcardEventTimeout) {
                if (state != 1) {
                    if (subState != 0) {
                        return findSaveTimeout;
                    }
                } else {
                    subState = state;
                }
            }
            ++state;
        }
    }
    return state != 4 ? findSavePending : findSaveNotFound;
}

enum _memcardEventMask_e {
    memcardEventMaskIgnoreNoEvent = 0x30,
    memcardEventMaskAll = 0x70
};

enum _memcardMaskedHandler_e {
    memcardMaskedHandlerError = -1,
    memcardMaskedHandlerPending = 0,
    memcardMaskedHandlerComplete = 1
};

static int _memcardMaskedHandler(int portMask)
{
    static char mask;
    static char _ __attribute__((unused));

    int event;

    if (portMask != 0) {
        _memcardEventHandler(portMask & 3);
        mask = (portMask >> 4);
        return 0;
    }
    event = _memcardEventHandler(0);
    if (event != memcardEventPending) {
        switch (event & mask) {
        case memcardEventIoEnd:
            return 1;
        case memcardEventTimeout:
            _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_insertError);
            break;
        case memcardEventUnformatted:
            _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_noData);
            break;
        default:
            _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_removed);
            break;
        }
        return -1;
    }
    return 0;
}

#ifdef ROOD_PC
static char* _pcArrowState; /* _printString's blink step (the classic records':
                               PC_CLASSIC_IMMEDIATE) */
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
    u_short* locationClut;
    int new_var;

    if (element->selected != 0) {
        element->outertextBlendFactor = 8;
    } else if (element->outertextBlendFactor != 0) {
        --element->outertextBlendFactor;
    }
    if (element->slotUnavailable != 0) {
        element->outertextBlendFactor = 0;
    }
    if ((element->slotId >= 5) || ((element->y - 72) < 0x51U)) {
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
        if (var2 < 5) {
            _readImage(vs_getXY(768, 227), clut, vs_getWH(256, 1));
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
            _drawImage(vs_getXY(768, 227), locationClut, vs_getWH(256, 1));
            if (location < 0) {
                uvClut = (~location << 13) | vs_getUV0Clut(64, 0, 768, 227);
                xy = (element->x - 64) | y;
                _drawSprt(xy, uvClut, vs_getWH(64, 32),
                    ((8 - element->outertextBlendFactor) << 19) | 0x9C);
            } else {
                int v0;
                uvClut = ((location & 8) * 8) | ((location & 7) << 0xD)
                       | vs_getUV0Clut(0, 0, 768, 227);
                xy = (element->x - 64) | y;
                new_var = (((location & 0x30) * 4) + 832) & 0x3FF;
                v0 = new_var >> 6;
                var_a3 = (((8 - element->outertextBlendFactor) << 19) | 0x90);
                _drawSprt(xy, uvClut, vs_getWH(64, 32), v0 | var_a3);
            }
            _drawImage(vs_getXY(768, 227), clut, vs_getWH(256, 1));
            _drawSaveInfoUI((element->x - 22) | y, vs_uiids_number);
            _drawInteger((element->x - 9) | y, var2 + 1, 0xAU);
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
                _printString(
                    (char*)&_textTable[_textTable[element->saveLocation
                                                  + VS_MCMAN_BIN_INDEX_saveLocations]],
                    element->x + 6, element->y + 4, 0);
                _drawSaveInfoUI(y | 172, vs_uiids_map);
                _drawSaveInfoUI(y | 189, vs_uiids_colon);
                var1 = saveInfo->summary.stats.mapCompletion;

                if (var1 == 100) {
                    _drawInteger(y | 192, 100, 100);
                    _drawSaveInfoUI((y + 0xFFFF0000) | 207, vs_uiids_percent);
                } else {
                    _drawInteger(y | 192, var1, 10);
                    _drawSaveInfoUI((y + 0xFFFF0000) | 202, vs_uiids_percent);
                }
                _drawSaveInfoUI(y | 217, vs_uiids_save);
                _drawSaveInfoUI(y | 239, vs_uiids_colon);
                _drawInteger(y | 242, saveInfo->summary.stats.cumulativeSaveCount, 1000);
                _drawSaveInfoUI(y | 267, vs_uiids_clear);
                _drawSaveInfoUI(y | 293, vs_uiids_colon);
                _drawInteger(y | 296, saveInfo->summary.stats.clearCount, 10);
                y += 13 << 16;
                if (saveInfo->summary.stats.clearCount != 0) {
                    _drawSprt(y | 69, vs_getUV0Clut(240, 16, 912, 223), vs_getWH(16, 16),
                        getTPage(clut4Bit, semiTransparencyHalf, 768, 0));
                }
                _drawSaveInfoUI(y | 240, vs_uiids_time);
                var1 = saveInfo->summary.stats.gameTime.t.h;
                if (var1 == 100) {
                    _drawInteger(y | 263, var1, 100);
                } else {
                    _drawInteger(y | 268, var1, 10);
                }
                _drawSaveInfoUI(y | 279, vs_uiids_colon);
                _drawInteger(y | 282, saveInfo->summary.stats.gameTime.t.m, 10);
                _drawSaveInfoUI(y | 293, vs_uiids_colon);
                _drawInteger(y | 296, saveInfo->summary.stats.gameTime.t.s, 10);
                _drawHPMP(y | 88, statTypeHP, saveInfo->summary.stats.currentHP,
                    saveInfo->summary.stats.maxHP);
                _drawHPMP(y | 158, statTypeMP, saveInfo->summary.stats.currentMP,
                    saveInfo->summary.stats.maxMP);
                y -= 17 << 16;
            }
            if ((element->selected != 0) && (_fileProgressCounter != 0)) {
                if (_fileProgressCounter < 0) {
#ifdef ROOD_PC
                    _fileProcessingCompleteAnim(_fileFlashColour(_fileProgressCounter++), y);
#else
                    signed char* p = (_cursorFileOpSaturation + _fileProgressCounter++);
                    _fileProcessingCompleteAnim(-p[17], y);
#endif
                } else {
                    int new_var3 = 0x140;
                    _fileProcessingAnim(
                        _fileProgressPosition
                            + (((_fileProgressCounter - _filePreviousProgressCounter)
                                   * ((_loadSaveDataErrorOffset * 0x14)
                                       - (_fileProgressPosition - new_var3)))
                                / _fileProgressTarget),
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
 * game's words as codes. The title's copy of MENU7's (260.c): its LOAD screen and the
 * clear-data save, the ranges marked as the title's (pc_classic_immediate_screen). */
static void _pcScreen(int title)
{
    if (pc_classic_immediate_screen)
        pc_classic_immediate_screen(title);
}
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
    if (!pc_classic_immediate_begin) {
        PC_MENU_VIEW_NOW(layer, _drawFileMenuElement(element));
        return;
    }
    memset(&record, 0, sizeof record);
    record.edge = pc_menu_edges ? pc_classic_edge_code(layer) : 0;
    record.id = element - _fileMenuElements;
    record.inner = element->innertextBlendFactor;
    record.arrow = _pcArrowState ? *_pcArrowState : 0;
    if (_fileProgressCounter < 0) { /* (as the draw reads it: p[17] from the step) */
        record.progress_colour = _fileFlashColour(_fileProgressCounter);
    }
    slot = element->slotId;
    if (element->selected != 0 && _fileProgressCounter != 0) {
        record.progress = _fileProgressCounter < 0 ? 2 : 1;
        record.progress_x = _fileProgressPosition
                          + (_fileProgressTarget
                                  ? ((_fileProgressCounter - _filePreviousProgressCounter)
                                        * ((_loadSaveDataErrorOffset * 0x14)
                                            - (_fileProgressPosition - 0x140)))
                                        / _fileProgressTarget
                                  : 0);
    }
    if (slot < 5 && _saveFileInfo != NULL && _textTable != NULL && _mcData != NULL) {
        info = &_saveFileInfo[slot];
        record.slot_state = info->summary.base.slotState;
        record.map = info->summary.stats.mapCompletion;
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
            _pcCodes(record.place, sizeof record.place,
                (char*)&_textTable[_textTable[element->saveLocation
                                              + VS_MCMAN_BIN_INDEX_saveLocations]],
                vs_char_terminator);
        memcpy(record.cluts, _mcData->locationCluts, sizeof record.cluts);
    }
    _pcScreen(1);
    pc_classic_immediate_begin(PC_CLASSIC_SITE_FILE_ELEMENT);
    PC_MENU_VIEW_NOW(layer, _drawFileMenuElement(element));
    record.x = element->x;
    record.y = element->y;
    record.w = element->w;
    record.h = element->h;
    record.selected = element->selected;
    record.unavailable = element->slotUnavailable;
    record.outer = element->outertextBlendFactor;
    record.slot = slot;
    record.location = element->saveLocation;
    record.saving = _isSaving;
    _pcCodes(record.text, sizeof record.text, element->text, 0xFF);
    if (pc_classic_immediate_site)
        pc_classic_immediate_site(PC_CLASSIC_SITE_FILE_ELEMENT, &record);
    _pcScreen(0);
}
#define _drawFileMenuElement _pcFileElement
static pc_classic_file_menu _pcFileMenu;
static int _pcFileMenuOn;
static void _pcFileMenuBegin(int part)
{
    _pcFileMenuOn = pc_classic_immediate_begin != 0;
    if (!_pcFileMenuOn)
        return;
    memset(&_pcFileMenu, 0, sizeof _pcFileMenu);
    _pcFileMenu.part = part;
    _pcFileMenu.cursor_color = _selectCursorColor;
    _pcFileMenu.arrow = _pcArrowState ? *_pcArrowState : 0;
    _pcScreen(1);
    pc_classic_immediate_begin(PC_CLASSIC_SITE_FILE_MENU);
}
/* menu_edges: the edge the hand holds, that of the Yes / No bar it points at (the files' hand stays the game's with their panels). */
static pc_view_layer _pcHandLayer(void)
{
    int hy = _selectCursorXy >> 16, nearest = 13, i;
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
    _pcFileMenu.hand_edge = pc_menu_edges ? pc_classic_edge_code(_pcHandLayer()) : 0;
    _pcFileMenu.x = framebuf != 0 ? 320 : 0;
    _pcFileMenu.cursor_xy = _selectCursorXy;
    _pcFileMenu.fade = _fileMenuScreenFade;
    _pcFileMenu.has_message = _memoryCardMessage != 0;
    _pcCodes(_pcFileMenu.message, sizeof _pcFileMenu.message, _memoryCardMessage,
        vs_char_terminator);
    if (pc_classic_immediate_site)
        pc_classic_immediate_site(PC_CLASSIC_SITE_FILE_MENU, &_pcFileMenu);
    _pcScreen(0);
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
    PC_MENU_VIEW_NOW(PC_LAYER_MENU_LEFT, /* (the caution and the message hold the left edge) */
        _drawSprt(vs_getXY(10, 181), vs_getUV0Clut(64, 145, 848, 223), vs_getWH(33, 7),
            getTPage(clut4Bit, semiTransparencyHalf, 768, 0))); // "Caution"
    {
        int first = vs_now_begin();
        vs_now_tile(PC_ITEM_INHERIT, 0, vs_getRGB0(primTile, 0, 0, 0), vs_getXY(0, 187), vs_getWH(320, 52));
        vs_now_end(first); // Message dialog background
    }
    if (_selectCursorXy != 0) {
        PC_MENU_VIEW_NOW(_pcHandLayer(),
            _drawSprt(_selectCursorXy, vs_getUV0Clut(32, 48, 896, 223), vs_getWH(16, 16),
                (_cursorFileOpSaturation[_selectCursorColor] << 16)
                    | getTPage(clut4Bit, semiTransparencyHalf, 768, 0)));
        _selectCursorColor = (_selectCursorColor + 1) & 0xF;
        if (vs_main_buttonsPressed.all & PADRup) {
            vs_main_playSfxDefault(0x7E, VS_SFX_INVALID);
        }
    } else {
        _selectCursorColor = 0;
    }
    if (_memoryCardMessage != NULL) {
        PC_MENU_VIEW_NOW(PC_LAYER_MENU_LEFT, _printString(_memoryCardMessage, 16, 192, 0));
    }
    if (_fileMenuScreenFade != 0) {
        int first = vs_now_begin();
        vs_now_tile(vs_getTpage(0, 0, direct16Bit, semiTransparencySubtract, ditheringOff), 1,
            _fileMenuScreenFade * vs_getRGB888(8, 8, 8), vs_getXY(0, 0), vs_getWH(320, 224));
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

static int _showLoadFilesMenu(int initPort)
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
    static char port;
    static char page;
    static char selectedSlot;
    static char leaveTimer;
    static char completeTimer;

    fileMenuElements_t* element;
    int currentSlot;
    int i;

    if (initPort != 0) {
        port = initPort;
        selectedSlot = _getNewestSaveFile();
        page = 0;
        if (selectedSlot == 4) {
            page = 2;
            selectedSlot = 2;
        } else if (selectedSlot != 0) {
            page = selectedSlot - 1;
            selectedSlot = 1;
        }
        fileLoaded = -1;
        completeTimer = 0;
        state = init;
        return 0;
    }
    switch (state) {
    case init:
        for (i = 0; i < 5; ++i) {
            element = _initFileMenuElement(
                i + 5, ((72 + i * 40) << 16) | 64, vs_getWH(256, 32), 0);
            element->slotId = i;
            element->slotUnavailable =
                _saveFileInfo[i].summary.base.slotState < slotStateInUse;
            element->saveLocation = _saveFileInfo[i].summary.stats.saveLocation;
        }
        state = handleInput;
        _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_selectFile);
        // fallthrough
    case handleInput:
        if (vs_main_buttonsPressed.all & PADRdown) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
            for (i = 5; i < 10; ++i) {
                _clearFileMenuElement(i);
            }
            _selectCursorXy = 0;
            return -1;
        }
        for (i = 0; i < 5; ++i) {
            _fileMenuElements[i + 5].y = (((i - page) * 40) + 72);
            _fileMenuElements[i + 5].selected = 0;
        }

        currentSlot = selectedSlot + page;

        if (vs_main_buttonsPressed.all & PADRright) {
            if (_saveFileInfo[currentSlot].summary.base.slotState >= slotStateInUse) {
                vs_main_playSfxDefault(0x7E, VS_SFX_MENUSELECT);
                _fileMenuElements[currentSlot + 5].selected = 1;
                _selectCursorXy = 0;
                _memcardMaskedHandler(port + memcardEventMaskAll);
                state = startLoad;
                break;
            }
            vs_main_playSfxDefault(0x7E, VS_SFX_INVALID);
        }
        if (vs_main_buttonRepeat & PADLup) {
            if (selectedSlot == 0) {
                if (page != 0) {
                    --page;
                }
            } else {
                --selectedSlot;
            }
        }
        if (vs_main_buttonRepeat & PADLdown) {
            if (selectedSlot == 2) {
                if (page < 2) {
                    ++page;
                }
            } else {
                ++selectedSlot;
            }
        }
        if (currentSlot != (selectedSlot + page)) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENUCHANGE);
        }
        _selectCursorXy = ((selectedSlot * 40 + 62) << 16) | 24;
        _fileMenuElements[currentSlot + 5].selected = 1;
        break;
    case startLoad:
        currentSlot = _memcardMaskedHandler(0);
        if (currentSlot != memcardMaskedHandlerPending) {
            if (currentSlot >= memcardMaskedHandlerPending) {
                int new_var;
                _loadSaveData(
                    ((selectedSlot + page) + 1) | (new_var = ((port - 1) << 16) | 256));
                state = applyLoad;
                _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_loading);
            } else {
                state = loaded;
            }
        }
        break;
    case applyLoad:
        currentSlot = _loadSaveData(0);
        ++_fileProgressCounter;
        if (currentSlot != 0) {
            _fileProgressCounter = 0;
            do {
                leaveTimer = 0;
                if (currentSlot < 0) {
                    _memoryCardMessage =
                        (char*)(_textTable + VS_MCMAN_BIN_OFFSET_loadfailed);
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

static long _selectLoadMemoryCard(int initPort)
{
    enum state {
        init = 0,
        waitForUnselectedAnimation = 1,
        pollEventsInit = 2,
        pollEvents = 3,
        leave = 4,
        returnNotSelected = 5,
        pollSuccess = 6,
        selectFile = 7
    };

    static char state;
    static u_char port;

    int i;

    if (initPort != 0) {
        port = initPort;
        _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_checking);
        state = init;
        return 0;
    }
    switch (state) {
    case init:
        _fileMenuElements[port].state = fileMenuElementStateAnimateX;
        _fileMenuElements[port].targetPosition = 180;
        _fileMenuElements[port].innertextBlendFactor = 1;
        _fileMenuElements[3 - port].state = fileMenuElementStateAnimateX;
        _fileMenuElements[3 - port].targetPosition = 320;
        state = waitForUnselectedAnimation;
        break;

    case waitForUnselectedAnimation:
        if (_fileMenuElementsActive() == 0) {
            break;
        }
        if (port == 2) {
            _fileMenuElements[2].state = fileMenuElementStateAnimateY;
            _fileMenuElements[2].targetPosition = 50;
        }
        state = pollEventsInit;
        break;

    case pollEventsInit:
        if (_fileMenuElementsActive() == 0) {
            break;
        }
        _memcardMaskedHandler(port + memcardEventMaskIgnoreNoEvent);
        state = pollEvents;
        break;

    case pollEvents:
        i = _memcardMaskedHandler(0);
        if (i != memcardMaskedHandlerPending) {
            state = i + leave + 1;
        }
        break;

    case leave:
        if ((vs_main_buttonsPressed.pad[0].low) == 0) {
            break;
        }
        vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
        for (i = 1; i < 3; ++i) {
            _fileMenuElements[i].state = fileMenuElementStateAnimateX;
            _fileMenuElements[i].targetPosition = 320;
        }
        state = returnNotSelected;
        break;

    case returnNotSelected:
        if (_fileMenuElementsActive() != 0) {
            return -1;
        }
        break;

    case pollSuccess:
        if (_initSaveFileInfo(port) != 0) {
            _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_loadfailed);
            state = leave;
            break;
        }
        for (i = 0; i < 5; ++i) {
            if (_saveFileInfo[i].summary.base.slotState > slotStateAvailable) {
                break;
            }
        }

        if (i == 5) {
            _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_noData);
            state = leave;
        } else {
            _showLoadFilesMenu(port);
            state = 7;
        }
        break;

    case selectFile:
        i = _showLoadFilesMenu(0);
        if (i == 0) {
            break;
        }
        if (i < 0) {
            for (i = 1; i < 3; ++i) {
                _fileMenuElements[i].state = fileMenuElementStateAnimateX;
                _fileMenuElements[i].targetPosition = 320;
            }
            state = returnNotSelected;
            break;
        }
        return 1;
    }
    return 0;
}

static int _loadFileMenu(int initFadeout)
{
    enum state {
        init = 0,
        displaySlot1 = 1,
        displaySlot2 = 2,
        waitForSlotAnimation = 3,
        handleInput = 4,
        slotSelected = 5,
        exit = 6,
        fadeAndReturnSelected = 7,
        fadeAndReturnNotSelected = 8,
    };

    static char state;
    static u_char selectedFile;
    static char fadeout;
    static char _[5] __attribute__((unused));

    fileMenuElements_t* element;
    int i;

    if (initFadeout != 0) {
        fadeout = initFadeout - 1;
        selectedFile = 1;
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
        state = displaySlot1;
        break;
    case displaySlot1:
        if (_fileMenuElementsActive() != 0) {
            element = _initFileMenuElement(1, vs_getXY(320, 50), vs_getWH(126, 12),
                (char*)(_textTable + VS_MCMAN_BIN_OFFSET_slot1));
            element->state = fileMenuElementStateAnimateX;
            element->targetPosition = 194;
            state = displaySlot2;
        }
        break;
    case displaySlot2:
        element = _initFileMenuElement(2, vs_getXY(320, 66), vs_getWH(126, 12),
            (char*)(_textTable + VS_MCMAN_BIN_OFFSET_slot2));
        element->state = fileMenuElementStateAnimateX;
        element->targetPosition = 194;
        state = waitForSlotAnimation;
        break;
    case waitForSlotAnimation:
        if (_fileMenuElementsActive() != 0) {
            state = handleInput;
            _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_selectSlot);
        }
        break;
    case handleInput:
        _fileMenuElements[selectedFile].selected = 1;
        _fileMenuElements[3 - selectedFile].selected = 0;
        if (vs_main_buttonsPressed.all & PADRdown) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
            _selectCursorXy = 0;
            for (i = 0; i < 3; ++i) {
                _fileMenuElements[i].state = fileMenuElementStateAnimateX;
                _fileMenuElements[i].targetPosition = 320;
            }
            state = exit;
        } else if (vs_main_buttonsPressed.all & PADRright) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENUSELECT);
            _selectLoadMemoryCard(selectedFile);
            _selectCursorXy = 0;
            state = slotSelected;
        } else {
            if (vs_main_buttonRepeat & (PADLup | PADLdown)) {
                vs_main_playSfxDefault(0x7E, VS_SFX_MENUCHANGE);
                selectedFile = 3 - selectedFile;
            }
            _selectCursorXy = ((((selectedFile + 1) * 16) + 10) << 16) | 180;
        }
        break;
    case slotSelected:
        element = (fileMenuElements_t*)_selectLoadMemoryCard(0);
        if (element != 0) {
            if ((long)element < 0) {
                state = displaySlot1;
            } else {
                state = fadeAndReturnSelected;
            }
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
        if (vs_main_buttonsPressed.all & (PADRdown | PADRright)) {
            _selectCursorXy = 0;
            for (i = 3; i < 5; ++i) {
                _fileMenuElements[i].state = 4;
                _fileMenuElements[i].targetPosition = -126;
            }
            if (vs_main_buttonsPressed.all & PADRright) {
                if (cancelled == 0) {
                    vs_main_playSfxDefault(0x7E, VS_SFX_MENUSELECT);
                    return 1;
                }
            }
            vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
            return -1;
        }
        if (vs_main_buttonRepeat & (PADLup | PADLdown)) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENUCHANGE);
            cancelled = 1 - cancelled;
        }
        _selectCursorXy = (cancelled * 16 + 10) << 16;
        break;
    }
    return 0;
}

static int _promptOverwrite(int init)
{
    static int confirmed;
    static char state;
    static char initialized;

    if (init != 0) {
        initialized = 1;
        _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_overwritePrompt);
        _promptConfirm(1);
        state = 0;
        return 0;
    }
    switch (state) {
    case 0:
        confirmed = _promptConfirm(0);
        if (confirmed != 0) {
            state = 1;
        }
        return 0;
    case 1:
        if (_fileMenuElementsActive() != 0) {
            return confirmed;
        }
        return 0;
    default:
        return 0;
    }
}

static int _promptFormat(int initPort)
{
    enum state { promptConfirm = 0, initEvents = 1, handleEvents = 2, format = 3 };

    static char state;
    static char port;
    static int _ __attribute__((unused));

    int val;

    if (initPort != 0) {
        port = initPort;
        _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_formatPrompt);
        _promptConfirm(1);
        state = promptConfirm;
        return 0;
    }

    switch (state) {
    case promptConfirm:
        val = _promptConfirm(0);

        if (val != 0) {
            if (val < 0) {
                _memoryCardMessage =
                    (char*)(_textTable + VS_MCMAN_BIN_OFFSET_formatCancelled);
                return -1;
            }

            state = initEvents;
        }
        return 0;
    case initEvents:
        if (_fileMenuElementsActive() != 0) {
            _memcardEventHandler(port);
            state = handleEvents;
        }
        return 0;
    case handleEvents:
        val = _memcardEventHandler(0);

        if (val != 0) {
            if (val == memcardEventUnformatted) {
                state = format;
                _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_formatting);
            } else {
                if (val == memcardEventTimeout) {
                    _memoryCardMessage =
                        (char*)(_textTable + VS_MCMAN_BIN_OFFSET_insertError);
                } else {
                    _memoryCardMessage =
                        (char*)(_textTable + VS_MCMAN_BIN_OFFSET_removed);
                }
                return -1;
            }
        }
        return 0;
    case format:
        if (pc_save_card_format(port - 1) == 0) {
            _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_formatFailed);
            return -1;
        }
        return 1;
    default:
        return 0;
    }
}

static char _dataNotSaved;
static char _containerDataEmpty;
static char _backupMainSetting;

static int _showSaveFilesMenu(int initPort)
{
    enum state {
        init = 0,
        handleInput = 1,
        slotSelected = 2,
        overwritePrompt = 3,
        initOverwrite = 4,
        save = 5,
        validate = 6,
        leaveWithTimer = 7,
        leave = 8,
        format = 9,
        leaveError = 10
    };

    static vs_main_settings_t settingsBackup;
    static int saveSuccessful;
    static char state;
    static char port;
    static char page;
    static char fileSlot;
    static char leaveTimer;

    fileMenuElements_t* element;
    int val;
    int saveId;
    int i;

    if (initPort != 0) {
        port = initPort;
        fileSlot = _findCurrentSaveOnActiveMemcard();
        if (fileSlot) {
            --fileSlot;
        }
        page = 0;
        if (fileSlot == 4) {
            page = 2;
            fileSlot = 2;
        } else if (fileSlot != 0) {
            page = fileSlot - 1;
            fileSlot = 1;
        }
        saveSuccessful = -1;
        leaveTimer = 0;
        state = init;
        return 0;
    }
    switch (state) {
    case init:
        for (i = 0; i < 5; ++i) {
            element = _initFileMenuElement(
                i + 5, vs_getXY(64, i * 40 + 72), vs_getWH(256, 32), 0);
            element->slotId = i;
            element->slotUnavailable =
                _saveFileInfo[i].summary.base.slotState == slotStateUnavailable;
            element->saveLocation = _saveFileInfo[i].summary.stats.saveLocation;
        }
        state = handleInput;
        /* fallthrough */
    case handleInput:
        _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_selectFile);
        if (vs_main_buttonsPressed.all & PADRdown) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
            _selectCursorXy = 0;
            state = leave;
        } else {
            for (i = 0; i < 5; ++i) {
                _fileMenuElements[i + 5].y = ((i - page) * 40) + 72;
                _fileMenuElements[i + 5].selected = 0;
            }
            val = fileSlot + page;
            if (vs_main_buttonsPressed.all & PADRright) {
                if (_saveFileInfo[val].summary.base.slotState != slotStateUnavailable) {
                    vs_main_playSfxDefault(0x7E, VS_SFX_MENUSELECT);
                    _fileMenuElements[val + 5].selected = 1;
                    _selectCursorXy = 0;
                    _memcardMaskedHandler(port + memcardEventMaskAll);
                    state = slotSelected;
                    break;
                } else {
                    vs_main_playSfxDefault(0x7E, VS_SFX_INVALID);
                }
            }
            if (vs_main_buttonRepeat & PADLup) {
                if (fileSlot == 0) {
                    if (page != 0) {
                        --page;
                    }
                } else {
                    --fileSlot;
                }
            }
            if (vs_main_buttonRepeat & PADLdown) {
                if (fileSlot == 2) {
                    if (page < 2) {
                        ++page;
                    }
                } else {
                    ++fileSlot;
                }
            }
            if (val != (fileSlot + page)) {
                vs_main_playSfxDefault(0x7E, VS_SFX_MENUCHANGE);
            }
            _selectCursorXy = vs_getXY(24, fileSlot * 40 + 62);
            _fileMenuElements[val + 5].selected = 1;
        }
        break;
    case slotSelected:
        val = _memcardMaskedHandler(0);
        if (val != memcardMaskedHandlerPending) {
            if (_memoryCardMessage == (char*)(_textTable + VS_MCMAN_BIN_OFFSET_noData)) {
                _promptFormat(port);
                state = format;
            } else if (val > memcardMaskedHandlerError) {
                val = fileSlot + page;
                if (_saveFileInfo[val].summary.base.slotState == slotStateAvailable) {
                    if (_createSaveFile(port, val + 1) != 0) {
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
            } else {
                state = leaveWithTimer;
            }
        }
        break;
    case overwritePrompt:
        val = _promptOverwrite(0);
        if (val != 0) {
            if (val == 1) {
                _memcardMaskedHandler(port + memcardEventMaskAll);
                state = initOverwrite;
            } else {
                state = handleInput;
            }
        }
        break;
    case initOverwrite:
        val = _memcardMaskedHandler(0);
        if (val != memcardMaskedHandlerPending) {
            if (val > memcardMaskedHandlerError) {
                _dataNotSaved |=
                    (_findCurrentSaveOnActiveMemcard() == (fileSlot + page + 1));
                state = save;
            } else {
                state = leaveWithTimer;
            }
        }
        break;
    case save:
        val = fileSlot + page;
        _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_saving);
        _rMemcpy(&settingsBackup, &vs_main_settings, sizeof settingsBackup);
        if (_containerDataEmpty != 0) {
            _backupMainSetting = (*(u_int*)&vs_main_settings >> 4) & 1;
            *(int*)&vs_main_settings |= 0x10;
        }
        _packageGameSaveData(val);
        _saveFile((val + 1) | ((port - 1) << 0x10));
        state = validate;
        break;
    case validate:
        val = _saveFile(0);
        ++_fileProgressCounter;
        if (val != 0) {
            vs_main_stateFlags.doorEntered = 0;
            saveId = fileSlot + page;
            if (val < 0) {
                if (_containerDataEmpty != 0) {
                    char v = _backupMainSetting & 1;
                    *(int*)&vs_main_settings =
                        (*(int*)&vs_main_settings & ~0x10) | (v * 0x10);
                }
                memset(&_saveFileInfo[saveId], 0, sizeof _saveFileInfo[saveId]);
                _saveFileInfo[saveId].summary.base.slotState = slotStateTemporary;
                _fileMenuElements[saveId + 5].saveLocation = 0;
                _fileProgressCounter = 0;
                _rMemcpy(&vs_main_settings, &settingsBackup, sizeof vs_main_settings);
                pc_resident_rekey();
                _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_saveFailed);
            } else {
                _dataNotSaved = 0;
                _fileProgressCounter = -16;
                _nativeSaveSummary(&_saveFileInfo[saveId], &_nativePendingSave);
                _fileMenuElements[saveId + 5].saveLocation =
                    _saveFileInfo[saveId].summary.stats.saveLocation;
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
    case format:
        val = _promptFormat(0);
        if (val != 0) {
            if (val < 0) {
                state = leaveError;
            } else if (_createSaveFile(port, page + fileSlot + 1) != 0) {
                state = leaveWithTimer;
                _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_saveFailed);
            } else {
                state = save;
            }
        }
        break;
    case leaveError:
        if (vs_main_buttonsPressed.pad[0].low != 0) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
            for (i = 5; i < 10; ++i) {
                _clearFileMenuElement(i);
            }
            return -1;
        }
        break;
    }
    return 0;
}

static int _selectSaveMemoryCard(int initPort)
{
    enum state {
        init = 0,
        waitForUnselectedAnimation = 1,
        waitForAnimation = 2,
        handleEvents = 3,
        animateLeave = 4,
        leave = 5,
        initSaveMenu = 6,
        showSaveMenu = 7
    };

    static char state;
    static u_char port;

    int i, j;

    if (initPort != 0) {
        port = initPort;
        _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_checking);
        state = init;
        return 0;
    }

    switch (state) {
    case init:
        _fileMenuElements[port].state = fileMenuElementStateAnimateX;
        _fileMenuElements[port].targetPosition = 180;
        _fileMenuElements[port].innertextBlendFactor = 1;
        _fileMenuElements[3 - port].state = fileMenuElementStateAnimateX;
        _fileMenuElements[3 - port].targetPosition = 320;
        state = waitForUnselectedAnimation;
        break;
    case waitForUnselectedAnimation:
        if (_fileMenuElementsActive() == 0) {
            break;
        }
        if (port == 2) {
            _fileMenuElements[2].state = fileMenuElementStateAnimateY;
            _fileMenuElements[2].targetPosition = 50;
        }
        state = waitForAnimation;
        break;
    case waitForAnimation:
        if (_fileMenuElementsActive() != 0) {
            _memcardEventHandler(port);
            state = handleEvents;
        }
        break;
    case handleEvents:
        i = _memcardEventHandler(0) & 3;
        if (i == 0) {
            break;
        }
        switch (i) {
        case memcardEventIoEnd:
            state = initSaveMenu;
            break;
        case memcardEventTimeout:
            state = animateLeave;
            _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_insertError);
            break;
        case memcardEventUnformatted:
            memset(_saveFileInfo, 0, sizeof *_saveFileInfo * 5);
            j = slotStateAvailable;
            for (i = 4; i >= 0; --i) {
                _saveFileInfo[i].summary.base.slotState = j;
            }
            _showSaveFilesMenu(port);
            state = showSaveMenu;
            break;
        }
        break;
    case animateLeave:
        if (vs_main_buttonsPressed.pad[0].low == 0) {
            break;
        }
        vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
        for (i = 1; i < 3; ++i) {
            _fileMenuElements[i].state = fileMenuElementStateAnimateX;
            _fileMenuElements[i].targetPosition = 320;
        }
        state = leave;
        break;
    case leave:
        if (_fileMenuElementsActive() != 0) {
            return -1;
        }
        break;
    case initSaveMenu:
        if (_initSaveFileInfo(port) != 0) {
            state = animateLeave;
            _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_loadfailed);
            break;
        }
        for (i = 0; i < 5; ++i) {
            if (_saveFileInfo[i].summary.base.slotState != slotStateUnavailable) {
                break;
            }
        }
        if (i == 5) {
            state = animateLeave;
            _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_cardFull);
            break;
        }
        _showSaveFilesMenu(port);
        state = showSaveMenu;
        break;
    case showSaveMenu:
        i = _showSaveFilesMenu(0);
        if (i == 0) {
            break;
        }
        if (i < 0) {
            for (i = 1; i < 3; ++i) {
                _fileMenuElements[i].state = fileMenuElementStateAnimateX;
                _fileMenuElements[i].targetPosition = 320;
            }
            state = leave;
            break;
        }
        return 1;
    }
    return 0;
}

static int _showSaveMenu(int initState)
{
    enum state {
        init = 0,
        saveExists = 1,
        loadSave = 2,
        initSlot1 = 3,
        initSlot2 = 4,
        waitForSlotAnimation = 5,
        handleInput = 6,
        selectCard = 7,
        returnNoSave = 8,
        containerWarn = 9,
        eraseContainerData = 10,
        discardChanges = 11,
    };

    static char state;
    static u_char selectedFile;
    static char _[3] __attribute__((unused));

    fileMenuElements_t* element;
    int currentSave;
    int val;

    if (initState != 0) {
        selectedFile = 1;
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
        _memoryCardMessage = NULL;
        return 0;
    }

    switch (state) {
    case init:
        if (*(int*)&vs_main_settings & 0x10) {
            memset(&_nativeLoadedSave.container, 0, sizeof _nativeLoadedSave.container);
            state = initSlot1;
        } else if (_fileMenuElementsActive() != 0) {
            if (vs_main_settings.slotState != slotStateUnavailable) {
                _findCurrentSave(1);
                state = saveExists;
            } else {
                state = initSlot1;
            }
        }
        break;
    case saveExists:
        currentSave = _findCurrentSave(0);
        if (currentSave == findSavePending) {
            break;
        }
        if (currentSave < findSavePending) {
            _memoryCardMessage = (char*)(_textTable
                                         + (currentSave == findSaveTimeout
                                                 ? VS_MCMAN_BIN_OFFSET_insertError
                                                 : VS_MCMAN_BIN_OFFSET_emptyCard));
            state = containerWarn;
        } else {
            _loadSaveData((currentSave & 7) | ((currentSave & 16) << 12));
            state = loadSave;
        }
        break;
    case loadSave:
        val = _loadSaveData(0);
        if (val != 0) {
            if ((val <= 0) || (_applyLoadedSaveFile(0) != 0)) {
                state = containerWarn;
                _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_emptyCard);
            } else {
                state = initSlot1;
            }
        }
        break;
    case initSlot1:
        if (_fileMenuElementsActive() != 0) {
            element = _initFileMenuElement(1, vs_getXY(320, 50), vs_getWH(126, 12),
                (char*)(_textTable + VS_MCMAN_BIN_OFFSET_slot1));
            element->state = fileMenuElementStateAnimateX;
            element->targetPosition = 194;
            state = initSlot2;
        }
        break;
    case initSlot2:
        element = _initFileMenuElement(2, vs_getXY(320, 66), vs_getWH(126, 12),
            (char*)(_textTable + VS_MCMAN_BIN_OFFSET_slot2));
        element->state = fileMenuElementStateAnimateX;
        element->targetPosition = 194;
        state = waitForSlotAnimation;
        break;
    case waitForSlotAnimation:
        if (_fileMenuElementsActive() != 0) {
            state = handleInput;
            _memoryCardMessage = (char*)(_textTable + VS_MCMAN_BIN_OFFSET_selectSlot);
        }
        break;
    case handleInput:
        _fileMenuElements[selectedFile].selected = 1;
        _fileMenuElements[3 - selectedFile].selected = 0;
        if (vs_main_buttonsPressed.all & PADRdown) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENULEAVE);
            val = _dataNotSaved;
            _selectCursorXy = 0;
            if (val < 3) {
                do {
                    _fileMenuElements[val].state = fileMenuElementStateAnimateX;
                    _fileMenuElements[val].targetPosition = 320;
                    ++val;
                } while (val < 3);
            }
            if (_dataNotSaved != 0) {
                _memoryCardMessage =
                    (char*)(_textTable + VS_MCMAN_BIN_OFFSET_containerWarnDataLoss);
                _promptConfirm(1);
                state = discardChanges;
            } else {
                state = returnNoSave;
            }
        } else if (vs_main_buttonsPressed.all & PADRright) {
            vs_main_playSfxDefault(0x7E, VS_SFX_MENUSELECT);
            _selectSaveMemoryCard(selectedFile);
            _selectCursorXy = 0;
            state = selectCard;
        } else {
            if (vs_main_buttonRepeat & (PADLup | PADLdown)) {
                vs_main_playSfxDefault(0x7E, VS_SFX_MENUCHANGE);
                selectedFile = 3 - selectedFile;
            }
            _selectCursorXy = vs_getXY(180, (selectedFile + 1) * 16 + 10);
        }
        break;
    case selectCard:
        val = _selectSaveMemoryCard(0);
        if (val != 0) {
            if (val < 0) {
                state = initSlot1;
                break;
            }
            _initFileMenu();
            return 1;
        }
        break;
    case returnNoSave:
        if (_fileMenuElementsActive() != 0) {
            return -1;
        }
        break;
    case containerWarn:
        if (vs_main_buttonsPressed.pad[0].low != 0) {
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
            state = initSlot1;
        }
        break;
    }
    return 0;
}

static char _frameBuf;
static char _3 __attribute__((unused));

static void _initSaveScreen(void)
{
    RECT rect;

    _frameBuf = 0;
    vs_main_setDisplay(320, 0, 320, 240, 224, 0);
    vs_main_setDrawArea(0, 0, 320, 240, 10, 0, 0, 0, 0);
    setRECT(&rect, 0, 0, 640, 240);
    pc_surface_clear(&rect, 0, 0, 0);
    vs_main_setDisplayOn(1);
}

static void _saveScreenSwapBuf(void)
{
    int offset;

    _frameBuf = (1 - _frameBuf);
    offset = _frameBuf * 320;
    vs_main_setDisplay(320 - offset, 0, 320, 240, 224, 0);
    vs_main_setDrawArea(offset, 0, 320, 240, 10, 0, 0, 0, 0);
}

typedef struct {
    char data[220][256 / 2];
    u_short clut[16][16];
} fontTable_t;

typedef struct {
    char page0[224][256 / 2];
    char page1[256][256 / 2];
} uiTable_t;

typedef struct {
    u_short clut[256];
    char data[240][192];
} menuBg_t;

extern fontTable_t _fontTable[2];
/* The overlay's picture data, at file scope with the sizes its image gives (splat.yaml): the publisher logo (32 bytes of CLUT, then 256 x 48 4-bit
 * pixels), the developer logo (to titleData), the title screen's run-length coded background (to _menuCopyright), the copyright line (180 x 24 15-bit
 * pixels). StCdIntrFlag is the executable's, set by the CD interrupt (libcd/C_002.c). */
extern char publisher_clut[6176];
extern char developer[896];
extern u_int _titleScreenBg[55733];
extern u_short _menuCopyright[4320];
extern int StCdIntrFlag;
extern u_long _debugFont[4928]; /* 256 x 154 4-bit pixels */
extern uiTable_t _uiTable;
extern menuBg_t _saveMenuBg_clut;

static void _initTitleCardScreen(void)
{
    RECT rect;
    _drawImage(vs_getXY(768, 0), &_uiTable.page0, vs_getWH(64, 224));
    _drawImage(vs_getXY(448, 256), &_uiTable.page1, vs_getWH(64, 256));
    _drawImage(vs_getXY(832, 0), &_fontTable[0], vs_getWH(64, 224));
    _drawImage(vs_getXY(896, 0), &_fontTable[1], vs_getWH(64, 224));
    _drawImage(vs_getXY(960, 66), _debugFont, vs_getWH(64, 158));
    _drawImage(vs_getXY(768, 227), &_saveMenuBg_clut.clut, vs_getWH(256, 1));
    setRECT(&rect, 640, 256, 32, 240);
    pc_surface_clear(&rect, 0, 0, 0);
    setRECT(&rect, 768, 256, 32, 240);
    pc_surface_clear(&rect, 0, 0, 0);
    _drawImage(vs_getXY(672, 256), &_saveMenuBg_clut.data, vs_getWH(96, 240));
    _initSaveScreen();
}

int vs_main_beginGametimeFieldWait(int);
void vs_main_endGametimeFieldWait(void);

static int _titleCardFields;
static int _titleCardGametime;

static void _waitCardField(int gametime)
{
    _titleCardGametime = gametime;
    if (gametime) {
        _titleCardFields = vs_main_beginGametimeFieldWait(2);
    } else {
        vs_main_elapsedTicks();
        _titleCardFields = 2;
    }
}

static int _cardFieldReady(void)
{
    if (_titleCardFields > 0) {
        --_titleCardFields;
        return 0;
    }
    if (_titleCardGametime)
        vs_main_endGametimeFieldWait();
    return 1;
}

enum titleCardLoadPhase { cardLoadInit, cardLoadMenu, cardLoadFiles };
static enum titleCardLoadPhase _titleCardLoadPhase;

static void _beginGameLoadScreen(void)
{
    _initTitleCardScreen();
    _titleCardLoadPhase = cardLoadInit;
    _waitCardField(1);
}

static int _stepGameLoadScreen(int* result)
{
    int exit;

    if (!_cardFieldReady())
        return 0;
    _saveScreenSwapBuf();
    vs_main_processPadState();
    switch (_titleCardLoadPhase) {
    case cardLoadInit:
        _initMemcard(1);
        _titleCardLoadPhase = cardLoadMenu;
        break;
    case cardLoadMenu:
        if (_initMemcard(0) != 0) {
            _initFileMenu();
            _loadFileMenu(2);
            _titleCardLoadPhase = cardLoadFiles;
        }
        break;
    case cardLoadFiles:
        exit = _loadFileMenu(0);
        if (exit != 0) {
            _shutdownMemcard();
            vs_main_setDisplayOn(0);
            *result = exit;
            return 1;
        }
        _drawFileMenuBg();
        _drawFileMenu(_frameBuf);
        break;
    }
    _waitCardField(1);
    --_titleCardFields;
    return 0;
}

static int _titleCardPort;
static int _titleCardEvent;

static void _beginSaveFileProbe(void)
{
    _initMemcard(1);
    _titleCardPort = 0;
    _waitCardField(1);
}

static int _stepSaveFileProbe(int* present)
{
    if (!_cardFieldReady())
        return 0;

    if (_titleCardPort == 0) {
        if (_initMemcard(0) == 0) {
            _waitCardField(1);
            --_titleCardFields;
            return 0;
        }
        _memcardEventHandler(++_titleCardPort);
    } else if (_titleCardEvent != memcardEventPending) {
        if (_titleCardEvent == memcardEventIoEnd) {
            for (int file = 1; file <= 5; ++file) {
                if (pc_native_save_read(_titleCardPort - 1, file, NULL) == PC_NATIVE_SAVE_OK) {
                    *present = 1;
                    _shutdownMemcard();
                    return 1;
                }
            }
        }
        if (_titleCardPort == 2) {
            *present = 0;
            _shutdownMemcard();
            return 1;
        }
        _memcardEventHandler(++_titleCardPort);
    }
    _titleCardEvent = _memcardEventHandler(0) & 3;
    _waitCardField(0);
    --_titleCardFields;
    return 0;
}

static int _saveScreenConfirmation(int init)
{
    enum state {
        initSlot1 = 0,
        initSlot2 = 1,
        waitForSlotAnimation = 2,
        handleInput = 3,
        returnSelectedOption = 4
    };

    static char state;
    static u_char confirm;
    static char _[5] __attribute__((unused));

    fileMenuElements_t* elem;
    int i;

    if (init != 0) {
        confirm = 1;
        state = initSlot1;
        return 0;
    }

    switch (state) {
    case initSlot1:
    case initSlot2:
        elem = _initFileMenuElement(state + 1, vs_getXY(320, state * 16 + 146),
            vs_getWH(126, 12),
            (char*)&_textTable[_textTable[state + VS_MCMAN_BIN_INDEX_yesOption]]);
        elem->state = fileMenuElementStateAnimateX;
        elem->targetPosition = 194;
        ++state;
        break;
    case waitForSlotAnimation:
        state += _fileMenuElementsActive();
        break;
    case handleInput:
        _fileMenuElements[confirm].selected = 1;
        _fileMenuElements[3 - confirm].selected = 0;
        if (vs_main_buttonsPressed.all & PADRdown) {
            vs_main_playSfxDefault(0x7E, VS_SFX_INVALID);
        }
        if (vs_main_buttonsPressed.all & PADRright) {
            state = returnSelectedOption;
        }
        if (state == returnSelectedOption) {
            if (confirm == 1) {
                _playMenuSelectSfx();
            } else {
                _playMenuLeaveSfx();
            }
            _selectCursorXy = 0;
            for (i = 1; i < 3; ++i) {
                _fileMenuElements[i].state = fileMenuElementStateAnimateX;
                _fileMenuElements[i].targetPosition = 320;
            }
            break;
        }
        if (vs_main_buttonRepeat & (PADLup | PADLdown)) {
            _playMenuChangeSfx();
            confirm = 3 - confirm;
        }
        _selectCursorXy = vs_getXY(180, (confirm + 7) * 16 + 10);
        break;
    case returnSelectedOption:
        if (_fileMenuElementsActive() != 0) {
            return confirm;
        }
        break;
    }
    return 0;
}

static void _saveScreenExitScreen(void)
{
#ifdef ROOD_PC
    pc_draw_area_background(PC_VIEW_BACKGROUND_SIDE_MATTE);
#endif
    _drawSprt(vs_getXY(256, 0), 0, vs_getWH(64, 224),
        getTPage(direct16Bit, semiTransparencySubtract, (1 - _frameBuf) * 320 + 256, 0));
    _drawSprt(0, 0, vs_getWH(256, 224),
        getTPage(direct16Bit, semiTransparencySubtract, (1 - _frameBuf) * 320, 0));
    {
        int first = vs_now_begin();
        vs_now_tile(PC_ITEM_INHERIT, 1, vs_getRGB0(primTileSemiTrans, 8, 8, 8), 0, vs_getWH(320, 224));
        vs_now_end(first);
    }
}

enum titleCardSavePhase { cardSaveInit, cardSaveLoading, cardSaveLoaded, cardSaveConfirmation, cardSaveExit };
static enum titleCardSavePhase _titleCardSavePhase;
static int _titleCardSaveFade;

static void _beginGameSaveScreen(void)
{
    _initTitleCardScreen();
    _titleCardSavePhase = cardSaveInit;
    _waitCardField(1);
}

static int _stepGameSaveScreen(void)
{
    int val;

    if (!_cardFieldReady())
        return 0;
    _saveScreenSwapBuf();
    vs_main_processPadState();
    _keystreamBits(0);

    switch (_titleCardSavePhase) {
    case cardSaveInit:
        _initMemcard(1);
        _titleCardSavePhase = cardSaveLoading;
        break;
    case cardSaveLoading:
        if (_initMemcard(0) != 0) {
            _initFileMenu();
            _showSaveMenu(1);
            _titleCardSavePhase = cardSaveLoaded;
        }
        break;
    case cardSaveLoaded:
        val = _showSaveMenu(0);
        if (val != 0) {
            if (val < 0) {
                _memoryCardMessage =
                    (char*)(_textTable + VS_MCMAN_BIN_OFFSET_savePrompt);
                _saveScreenConfirmation(1);
                _titleCardSavePhase = cardSaveConfirmation;
            } else {
                _shutdownMemcard();
                _saveScreenExitScreen();
                _titleCardSaveFade = 30;
                _titleCardSavePhase = cardSaveExit;
                break;
            }
        }
        _drawFileMenuBg();
        _drawFileMenu(_frameBuf);
        break;
    case cardSaveConfirmation:
        val = _saveScreenConfirmation(0);
        if (val != 0) {
            if (val != 1) {
                _shutdownMemcard();
                _saveScreenExitScreen();
                _titleCardSaveFade = 30;
                _titleCardSavePhase = cardSaveExit;
                break;
            }
            _showSaveMenu(1);
            _titleCardSavePhase = cardSaveLoaded;
        }
        _drawFileMenuBg();
        _drawFileMenu(_frameBuf);
        break;
    case cardSaveExit:
        _saveScreenExitScreen();
        if (--_titleCardSaveFade == 0) {
            vs_main_setDisplayOn(0);
            return 1;
        }
        break;
    }
    _waitCardField(1);
    --_titleCardFields;
    return 0;
}

static u_int _introMovieDisplayedAt;
static int _introMoviePlaying;

enum titleLogoPhase { logoBegin, logoPublisherStart, logoPublisher, logoDeveloper };
static enum titleLogoPhase _titleLogoPhase;
static int _titleLogoFrame;

static void _swapLogoBuffers(int frame)
{
    vs_main_setDisplay(0, (frame & 1) * 256, 320, 240, 224, 0);
    vs_main_setDrawArea(0, (1 - (frame & 1)) * 256, 320, 240, 10, 0, 0, 0, 0);
}

/* Each return of zero leaves one completed logo field for the title dispatcher. */
static int _stepTitleLogos(void)
{
    if (_titleLogoPhase == logoBegin) {
#ifdef ROOD_PC_BOOT_DIAGNOSTIC
        extern int pc_skip_logos;
        if (pc_skip_logos)
            return 1;
#endif
        RECT rect = { 0, 0, 320, 512 };
        pc_surface_clear(&rect, 0, 0, 0);
        _drawImage(vs_getXY(320, 64), publisher_clut, vs_getWH(16, 1));
        _drawImage(vs_getXY(320, 0), publisher_clut + 32, vs_getWH(256 / 4, 48));
        vs_main_setDisplay(0, 256, 320, 240, 224, 0);
        vs_main_setDrawArea(0, 0, 320, 240, 10, 0, 0, 0, 0);
        _titleLogoPhase = logoPublisherStart;
    } else {
        if (_titleLogoPhase == logoPublisherStart) {
            vs_main_setDisplayOn(1);
            _titleLogoFrame = 0;
            _titleLogoPhase = logoPublisher;
        } else {
            if (_titleLogoPhase == logoDeveloper)
                vs_main_processPadState();
            _swapLogoBuffers(_titleLogoFrame++);
        }

        if (_titleLogoFrame == 364) {
            if (_titleLogoPhase == logoDeveloper) {
                vs_main_setDisplayOn(0);
                return 1;
            }

            /* Both publisher buffers must be cleared before drawing the smaller logo. */
            for (int i = 0; i < 2; ++i)
                pc_vram_rect(32, i * 256 + 88, 256, 48, 0, 0, 0);
            _drawImage(vs_getXY(0, 240), developer, vs_getWH(128 / 4, 14));
            _titleLogoPhase = logoDeveloper;
            _titleLogoFrame = 0;
        }

        int fade = 0;
        if (_titleLogoFrame < 32)
            fade = (31 - _titleLogoFrame) * 4;
        else if (_titleLogoFrame > 331)
            fade = (_titleLogoFrame - 331) * 4;

        if (_titleLogoPhase == logoPublisher) {
            _drawSprtWithFade(vs_getXY(32, 88), vs_getUV0Clut(0, 0, 320, 64), vs_getWH(256, 48),
                (fade << 16) | (320 / 64), PC_UI_MOTION_PUBLISHER_LOGO);
        } else {
            if (_titleLogoFrame >= 32 && _titleLogoFrame <= 331 && (vs_main_buttonsState & 0xFFFF) != 0)
                _titleLogoFrame = 331;
            _drawSprtWithFade(vs_getXY(96, 104), vs_getUV0Clut(0, 240, 0, 253), vs_getWH(128, 13),
                fade << 16, PC_UI_MOTION_DEVELOPER_LOGO);
        }
    }
    vs_main_elapsedTicks();
    return 0;
}

static void _stopIntroMovie(void)
{
#ifdef ROOD_PC_BOOT_DIAGNOSTIC
    extern int pc_skip_movies;
    if (pc_skip_movies) {
        return;
    }
#endif

    SpuSetCommonMasterVolume(0, 0);
    _introMoviePlaying = 0;
    pc_movie_stop();
    SpuSetCommonMasterVolume(0x3FFF, 0x3FFF);
}

static void _stopMovieIfComplete(void)
{
    if ((_introMoviePlaying != 0) && ((vs_main_frameCount() - _introMovieDisplayedAt) >= 4401)) {
        _stopIntroMovie();
    }
}

static u_int _pollMoviePad(void)
{
    vs_main_processPadState();
    return vs_main_buttonsPressed.all;
}

static void _unmaskDisplay(void) { vs_main_setDisplayOn(1); }

static int _stepIntroMovie(void)
{
    switch (pc_movie_step(_pollMoviePad, _unmaskDisplay, _introMovieDisplayedAt, 0x8F5,
        PADRright | PADstart)) {
    case PC_MOVIE_PRIMED:
        _introMoviePlaying = 1;
        _introMovieDisplayedAt = vs_main_frameCount();
        return 0;
    case PC_MOVIE_WAIT:
        return 0;
    case PC_MOVIE_LIMIT:
    case PC_MOVIE_SKIP:
        return 1;
    }
    return 0;
}

enum menuItemState_e {
    menuItemStateStatic = 0,
    menuItemStateUpper = 1,
    menuItemStateLower = 2,
    menuItemStateSubmenu = 3
};

typedef struct {
    char enabled;
    char state;
    char textSaturation;
    char outlineSaturation;
    char textPos;
    char targetPos;
    char outlinePos;
    char textBlendFactor;
} menuItemState_t;

static menuItemState_t _menuItemStates[10];

static void _setMenuItemFadeIn(int menuItem, char pos)
{
    _menuItemStates[menuItem].enabled = 1;
    _menuItemStates[menuItem].state = menuItemStateStatic;
    _menuItemStates[menuItem].textSaturation = 0;
    _menuItemStates[menuItem].outlineSaturation = 0;
    _menuItemStates[menuItem].textPos = pos;
    _menuItemStates[menuItem].targetPos = pos;
    _menuItemStates[menuItem].outlinePos = pos;
    _menuItemStates[menuItem].textBlendFactor = 0;
}

static void _copyTitleBgData(void)
{
    RECT rect;
    int j;
    u_int pixelCounts;
    u_int i;
    u_long* data;
    u_long* p;

    i = 0;
    data = vs_main_allocHeap(544 * (512 + 64) * sizeof(u_short));
    p = data;

#ifndef MENUBGSZ
#define MENUBGSZ 222932 * sizeof int
#endif

    for (; i < MENUBGSZ / sizeof(int);) {

        pixelCounts = _titleScreenBg[i++];
        for (j = pixelCounts & 0xFFFF; j != 0; --j) {
            *p++ = 0;
        }

        for (j = pixelCounts >> 16; j != 0; --j) {
            *p++ = _titleScreenBg[i++];
        }
    }
    setRECT(&rect, 480, 0, 544, 512);
#ifdef ROOD_PC
    pc_surface_upload(&rect, data, PC_UPLOAD_SCREEN_PICTURE);
#else
    pc_texture_upload(&rect, data);
#endif
    setRECT(&rect, 0, 448, 544, 64);
    pc_texture_upload(&rect, data + 0x22000); // Outlines and menu BG

    for (i = 0; i < 8; ++i) {
        setRECT(&rect, 480, i + 384, 16, 1);
        pc_texture_upload(&rect, _menuItemTextClut);
    }
    setRECT(&rect, 480, 394, 16, 1);
    pc_texture_upload(&rect, _menuItemTextClut[2]);
    vs_main_freeHeap(data);
}

enum { titleMenuDrawX = 512, titleMenuDrawY = 0 };

static void _initTitleScreen(void)
{
    while (vs_main_elapsedTicks() < 248)
        ;
    vs_main_setDisplay(512, 16, 512, 480, 224, 1);
    vs_main_setDrawArea(titleMenuDrawX, titleMenuDrawY, 512, 480, 10, 0, 0, 0, 0);
}

static void* _initMenu(int menuItem)
{
    RECT rect;
    u_long* p;
    u_long* offset;
    int i;

    for (i = 9; i >= 0; --i) {
        _menuItemStates[i].enabled = 0;
    }

    _setMenuItemFadeIn(menuItem, 64);
    _setMenuItemFadeIn((menuItem + 1) & 3, 96);
    _setMenuItemFadeIn((menuItem + 3) & 3, 32);
    p = vs_main_allocHeap(0x22380);
    offset = p + 160 * 64;
    setRECT(&rect, 192, 448, 160, 64);
    pc_vram_read(&rect, offset);
    offset += 160 * 64 / sizeof(u_short);
    setRECT(&rect, 352, 448, 160, 64);
    pc_vram_read(&rect, offset);
    setRECT(&rect, 678, 376, 180, 24);
    pc_frame_read(&rect, offset + 160 * 64 * 3 / sizeof(u_short));
    return p;
}

static void _freeHeap(void* arg0) { vs_main_freeHeap(arg0); }

static void _fadeInMenu(u_short* bgData, int textBlendFactor)
{
    RECT rect;
    int g0;
    int b0;
    int bdiff;
    int rdiff;
    int r0;
    int gdiff;
    int i;
    u_short* src;
    u_short* dst;
    int r1, g1, b1;

    i = 0;
    src = bgData + (160 * 64 * 2);
    dst = src + (160 * 64 * 2);

    for (i = 0; i < (160 * 64 * 2); ++i) {
        r0 = bgData[i];
        r1 = src[i];
        g0 = r0 & 0x3E0;
        b0 = r0 & 0x7C00;
        r0 &= 0x1F;
        g1 = r1 & 0x3E0;
        b1 = r1 & 0x7C00;
        r1 &= 0x1F;
        rdiff = (r0 - r1) * textBlendFactor;
        gdiff = (g0 - g1) * textBlendFactor;
        bdiff = (b0 - b1) * textBlendFactor;
        dst[i] = ((u_int)((((r1 << 5) + rdiff) & 0x3E0) | (((g1 << 5) + gdiff) & 0x7C00)
                          | (((b1 << 5) + bdiff) & 0xF8000))
                     >> 5)
               | 0x8000;
    }
    setRECT(&rect, 192, 448, 160, 64);
    pc_texture_upload(&rect, dst);
    setRECT(&rect, 352, 448, 160, 64);
    pc_texture_upload(&rect, dst + 160 * 64);
}

static void _prepareMenuCopyright(u_short* arg0, int textBlendFactor)
{
    int i;
    int g0;
    int b0;
    int bdiff;
    int rdiff;
    int gdiff;
    int r1;
    int r0;
    int g1, b1;
    u_short* src;
    u_short* dst;

    src = arg0 + 0xF000;
    dst = src + (180 * 24);

    for (i = 0; i < (180 * 24); ++i) {

        r1 = src[i];
        r0 = _menuCopyright[i];
        g0 = r0 & 0x3E0;
        b0 = r0 & 0x7C00;
        g1 = r1 & 0x3E0;
        b1 = r1 & 0x7C00;
        r1 &= 0x1F;
        r0 &= 0x1F;
        rdiff = (r1 - r0) * textBlendFactor;
        gdiff = (g1 - g0) * textBlendFactor;
        bdiff = (b1 - b0) * textBlendFactor;
        dst[i] = ((u_int)((((r0 << 5) + rdiff) & 0x3E0) | (((g0 << 5) + gdiff) & 0x7C00)
                          | (((b0 << 5) + bdiff) & 0xF8000))
                  >> 5);
    }
}

static void _uploadMenuCopyright(u_short* data)
{
    RECT rect = { 678, 376, 180, 24 };
    u_short* dst = data + 0xF000 + 180 * 24;
#ifdef ROOD_PC
    pc_surface_upload(&rect, dst, PC_UPLOAD_SCREEN_IMAGE);
#else
    pc_texture_upload(&rect, dst);
#endif
}

static void _setMenuItemClut(int menuItem, int textBlendFactor, int clut0, int clut1)
{
    RECT rect;
    short clut[16];
    int i;
    int r0;
    int g0;
    int b0;
    int r1;
    int g1;
    int b1;
    int rdiff;
    int gdiff;
    int bdiff;

    clut[0] = 0;

    for (i = 1; i < 16; ++i) {
        r0 = _menuItemTextClut[clut0][i];
        r1 = _menuItemTextClut[clut1][i];
        g0 = r0 & 0x3E0;
        b0 = r0 & 0x7C00;
        r0 &= 0x1F;
        g1 = r1 & 0x3E0;
        b1 = r1 & 0x7C00;
        r1 &= 0x1F;
        rdiff = (r1 - r0) * textBlendFactor;
        gdiff = (g1 - g0) * textBlendFactor;
        bdiff = (b1 - b0) * textBlendFactor;
        clut[i] = 0x1F0;
        clut[i] = ((((r0 * 16 + rdiff) & 0x1F0) | ((g0 * 16 + gdiff) & 0x3E00)
                       | ((b0 * 16 + bdiff) & 0x7C000))
                      >> 4)
                | 0x8000;
    }
    setRECT(&rect, 480, menuItem + 384, 16, 1);
    pc_texture_upload(&rect, clut);
}

static menuItemState_t _titleMenuBefore[PC_UI_TITLE_LABELS];

static void _setTitleMenuState(void)
{
    int i;
    int saturation;
    int textBlendFactor;

    memcpy(_titleMenuBefore, _menuItemStates, sizeof _titleMenuBefore);
    i = 0;

    for (i = 0; i < 10; ++i) {
        if (_menuItemStates[i].enabled == 0) {
            continue;
        }
        saturation = _menuItemStates[i].textSaturation + 8;

        if (saturation > 128) {
            saturation = 128;
        }

        _menuItemStates[i].textSaturation = saturation;

        switch (_menuItemStates[i].state) {
        case menuItemStateStatic:
            if (saturation != 128 || _menuItemStates[i].textPos != 64) {
                break;
            }
            _menuItemStates[i].outlinePos = _menuItemStates[i].textPos;
            textBlendFactor = _menuItemStates[i].textBlendFactor;
            if (textBlendFactor < 16) {
                _menuItemStates[i].outlineSaturation = textBlendFactor * 16;
                textBlendFactor += 4;
                if (textBlendFactor > 16) {
                    textBlendFactor = 16;
                }
                _menuItemStates[i].textBlendFactor = textBlendFactor;
            }
            break;
        case menuItemStateUpper:
            _menuItemStates[i].textPos -= 4;
            if (_menuItemStates[i].textPos == _menuItemStates[i].targetPos) {
                _menuItemStates[i].state = menuItemStateStatic;
            }
            break;
        case menuItemStateLower:
            _menuItemStates[i].textPos += 4;
            if (_menuItemStates[i].textPos == _menuItemStates[i].targetPos) {
                _menuItemStates[i].state = menuItemStateStatic;
            }
            break;
        }

        textBlendFactor = _menuItemStates[i].textBlendFactor;

        if (_menuItemStates[i].state < menuItemStateSubmenu) {
            _setMenuItemClut(i, textBlendFactor, 0, 1);
        }
        if ((textBlendFactor != 0) && (_menuItemStates[i].textPos != 64)) {
            _menuItemStates[i].textBlendFactor = textBlendFactor - 1;
        }

        if (_menuItemStates[i].outlineSaturation != 0) {
            if (_menuItemStates[i].outlinePos != _menuItemStates[i].textPos) {
                _menuItemStates[i].outlineSaturation -= 16;

                if (_menuItemStates[i].outlinePos < _menuItemStates[i].textPos) {
                    _menuItemStates[i].outlinePos += 2;
                } else {
                    _menuItemStates[i].outlinePos -= 2;
                }
            } else if ((_menuItemStates[i].textBlendFactor == 16)
                       && (_menuItemStates[i].outlineSaturation > 128)) {
                _menuItemStates[i].outlineSaturation -= 16;
            }
        }
    }
}

static void _drawTitleMenuItems(void)
{
    int textUv;
    int j;
    menuItemState_t* menuState;
    int x;
    int wh;
    int i;
    int saturation;
    int first;

    for (i = 9; i >= 0; --i) {
        if ((_menuItemStates[i].enabled == 0)
            || (_menuItemStates[i].outlineSaturation == 0)) {
            continue;
        }
        first = vs_now_begin();
        vs_now_sprite(outlineTpages[i], 1,
            _menuItemStates[i].outlineSaturation * vs_getRGB888(1, 1, 1),
            _menuItemStates[i].state == menuItemStateSubmenu
                ? (outlineXys[i] + (_menuItemStates[i].outlinePos << 16)) + 64
                : outlineXys[i] + _menuItemStates[i].outlinePos * vs_getXY(1, 1),
            outlineUvs[i], outlineWhs[i]);
        vs_now_end(first);
    }

    for (i = 9; i >= 0; --i) {
        menuState = _menuItemStates;
        if (menuState[i].enabled == 0) {
            continue;
        }
        saturation = menuState[i].textSaturation;
        x = 192;
        if (menuState[i].state != 3) {
            x = menuState[i].textPos + 128;
        }

        textUv = textUvs[i];
        wh = 128;
        if (x < 176) {
            textUv += 176 - x;
            wh = x - 48;
            x = 176;
        }
        if ((x + wh) > 336) {
            wh = 336 - x;
        }
        wh |= vs_getWH(0, 1);

        for (j = 0; j < 32; ++j) {
            int new_var = j + menuState[i].textPos;
            int rgb = 0;
            int semi = 1;

            switch ((new_var >> 5) & 3) {
            case 0:
                continue; /* (an empty packet: nothing drawn) */
            case 1:
                rgb = ((saturation * (new_var - 32)) >> 5) * vs_getRGB888(1, 1, 1);
                break;
            case 2:
                rgb = saturation * vs_getRGB888(1, 1, 1);
                if (saturation == 128) {
                    semi = 0;
                }
                break;
            case 3:
                rgb = ((saturation * (127 - new_var)) >> 5) * vs_getRGB888(1, 1, 1);
                break;
            }

            if (menuState[i].state == 3) {
                rgb = saturation * vs_getRGB888(1, 1, 1);
                semi = saturation != 128;
            }
            first = vs_now_begin();
            vs_now_sprite(textTpages[i], semi, rgb, x | ((new_var + 240) << 16), textUv + (j << 8), wh);
            vs_now_end(first);
        }
    }
}

extern int pc_present_menus_on(void);

static pc_ui_title_pose title_pose(const menuItemState_t* state)
{
    return (pc_ui_title_pose){
        state->enabled, state->state == menuItemStateSubmenu,
        state->outlinePos, state->outlineSaturation, state->textPos, state->textSaturation,
    };
}

static void publish_title_menu(const menuItemState_t before[PC_UI_TITLE_LABELS], int field)
{
    if (!pc_present_menus_on())
        return;
    pc_ui_record record = {
        .kind = PC_UI_TITLE_MENU,
        .title = {
            .field = field, .draw_x = titleMenuDrawX, .draw_y = titleMenuDrawY,
            .background = {
                { .x = 176, .y = 256, .w = 160, .h = 64,
                    .u = 0, .v = 192, .tex_w = 160, .tex_h = 64, .bgr = 0x808080,
                    .tpage = vs_getTpage(192, 256, direct16Bit, semiTransparencyHalf, ditheringOff) },
                { .x = 176, .y = 320, .w = 160, .h = 64,
                    .u = 32, .v = 192, .tex_w = 160, .tex_h = 64, .bgr = 0x808080,
                    .tpage = vs_getTpage(320, 256, direct16Bit, semiTransparencyHalf, ditheringOff) },
            },
        },
    };
    for (int i = 0; i < PC_UI_TITLE_LABELS; ++i) {
        record.title.labels[i] = (pc_ui_title_label){
            .outline_xy = outlineXys[i], .outline_wh = outlineWhs[i],
            .outline_page = outlineTpages[i], .outline_uv = outlineUvs[i],
            .text_page = textTpages[i], .text_uv = textUvs[i],
            .before = title_pose(&before[i]), .now = title_pose(&_menuItemStates[i]),
        };
    }
    pc_frame_ui_add_immediate(&record);
    pc_frame_ui_submit();
}

static void _drawTitleMenuBuffer(int field)
{
    int first;
    first = vs_now_begin();
    vs_now_sprite(vs_getTpage(192, 256, direct16Bit, semiTransparencyHalf, ditheringOff), 0,
        vs_getRGB0(primSprt, 128, 128, 128), vs_getXY(176, 256), vs_getUV0Clut(0, 192, 0, 0),
        vs_getWH(160, 64));
    vs_now_end(first);
    first = vs_now_begin();
    vs_now_sprite(vs_getTpage(320, 256, direct16Bit, semiTransparencyHalf, ditheringOff), 0,
        vs_getRGB0(primSprt, 128, 128, 128), vs_getXY(176, 320), vs_getUV0Clut(32, 192, 0, 0),
        vs_getWH(160, 64));
    vs_now_end(first);
    _drawTitleMenuItems();
    publish_title_menu(_titleMenuBefore, field);
}

enum menuItems {
    menuItemTimeout = -1,
    menuItemNewGame = 0,
    menuItemContinue = 1,
    menuItemVibration = 2,
    menuItemSound = 3,
    menuItemSoundMono = 4,
    menuItemVibrationOff = 5,
    menuItemVibrationOn = 6,
    menuItemSoundStereo = 7
};

enum titleSettingsPhase {
    settingsSlideIn, settingsSettle, settingsHighlight, settingsInput,
    settingsToggle, settingsSlideOut, settingsOutline, settingsDone
};
static enum titleSettingsPhase _settingsPhase;
static int _settingsItem;
static int _settingsSelection;
static int _settingsFrame;
static int _settingsDrawPass;

static void _beginTitleSettings(int item)
{
    int before = (item + 3) & 3;
    int after = (item + 1) & 3;
    int first = item == menuItemSound ? menuItemSoundStereo : menuItemVibrationOn;
    int second = 11 - first;

    _menuItemStates[before].state = menuItemStateUpper;
    _menuItemStates[after].state = menuItemStateLower;
    _menuItemStates[before].targetPos = 0;
    _menuItemStates[after].targetPos = 128;
    _menuItemStates[item].state = menuItemStateSubmenu;
    _setMenuItemFadeIn(first, 64);
    _setMenuItemFadeIn(second, 96);
    _menuItemStates[first].state = menuItemStateSubmenu;
    _menuItemStates[second].state = menuItemStateSubmenu;
    _setMenuItemClut(second, 0, 0, 0);
    _setMenuItemClut(first, 0, 0, 0);

    _settingsItem = item;
    _settingsSelection = item == menuItemSound
        ? menuItemSoundStereo - vs_main_settings.monoSound * 3
        : menuItemVibrationOff + vs_main_settings.vibrationOn;
    _settingsFrame = 1;
    _settingsDrawPass = 0;
    _settingsPhase = settingsSlideIn;
}

static void _titleSettingsHighlight(int frame)
{
    menuItemState_t* active = &_menuItemStates[_settingsSelection];
    _setMenuItemClut(_settingsSelection, frame * 2, 0, 1);
    active->outlineSaturation = frame < 4 ? frame * 64 : active->outlineSaturation - 16;
}

static void _titleSettingsFadeOption(int item)
{
    menuItemState_t* option = &_menuItemStates[item];
    option->textSaturation = option->textSaturation < 24 ? 0 : option->textSaturation - 24;
    if (option->outlineSaturation != 0)
        option->outlineSaturation -= 16;
}

/* Returns zero after the next field is drawn, one after the submenu closes. */
static int _stepTitleSettings(void)
{
    int item = _settingsItem;
    int before = (item + 3) & 3;
    int after = (item + 1) & 3;
    int first = item == menuItemSound ? menuItemSoundMono : menuItemVibrationOff;
    int second = 11 - first;

    if (_settingsDrawPass == 1) {
        vs_main_setVibrateParams();
        _drawTitleMenuBuffer(1);
        _stopMovieIfComplete();
        if (_settingsPhase == settingsDone) {
            _menuItemStates[item].textBlendFactor = 16;
            _menuItemStates[item].state = menuItemStateStatic;
            return 1;
        }
        _settingsDrawPass = 2;
        vs_main_elapsedTicks();
        return 0;
    }
    int haveInput = _settingsDrawPass == 2;
    if (haveInput)
        vs_main_processPadState();

    for (;;) {
        int frame = _settingsFrame;
        switch (_settingsPhase) {
        case settingsSlideIn:
            if (frame == 9) {
                for (int i = 0; i < 4; ++i) {
                    if (i != item)
                        _menuItemStates[i].state = menuItemStateStatic;
                }
                _settingsPhase = settingsSettle;
                _settingsFrame = 1;
                continue;
            }
            _setMenuItemClut(item, frame * 2, 1, 3);
            _menuItemStates[item].textPos -= 4;
            ++_settingsFrame;
            break;
        case settingsSettle:
            if (frame == 9) {
                _settingsPhase = settingsHighlight;
                _settingsFrame = 0;
                continue;
            }
            ++_settingsFrame;
            break;
        case settingsHighlight:
            if (frame == 8) {
                _settingsPhase = settingsInput;
                haveInput = 0; /* the input loop begins with its own draw */
                continue;
            }
            _titleSettingsHighlight(frame);
            ++_settingsFrame;
            break;
        case settingsInput:
            if (haveInput && (vs_main_buttonsState & (PADstart | PADRright | PADRdown))) {
                if (vs_main_buttonsState & (PADstart | PADRright)) {
                    _playMenuSelectSfx();
                    if (item == menuItemSound) {
                        int mono = (_settingsSelection + 1) & 1;
                        vs_main_settings.monoSound = mono;
                        vs_main_setMonoSound(mono);
                        vs_sound_setCdVol(0x7F);
                    } else {
                        vs_main_settings.vibrationOn = _settingsSelection - menuItemVibrationOff;
                        if (_settingsSelection == menuItemVibrationOn)
                            vs_input_playVibrationPreset(0);
                    }
                } else {
                    _playMenuLeaveSfx();
                }
                _setMenuItemFadeIn(before, 0);
                _setMenuItemFadeIn(after, 128);
                _menuItemStates[before].state = menuItemStateLower;
                _menuItemStates[before].targetPos = 32;
                _menuItemStates[after].state = menuItemStateUpper;
                _menuItemStates[after].targetPos = 96;
                _settingsPhase = settingsSlideOut;
                _settingsFrame = 1;
                continue;
            }
            if (haveInput && (vs_main_buttonsPressed.all & (PADLup | PADLdown | PADselect))) {
                _settingsSelection = 11 - _settingsSelection;
                _playMenuChangeSfx();
                _settingsPhase = settingsToggle;
                _settingsFrame = 1;
                continue;
            }
            break;
        case settingsToggle: {
            int other = 11 - _settingsSelection;
            _setMenuItemClut(_settingsSelection, frame * 2, 0, 1);
            _setMenuItemClut(other, frame * 2, 1, 0);
            menuItemState_t* active = &_menuItemStates[_settingsSelection];
            active->outlineSaturation = frame < 4 ? frame * 64 : active->outlineSaturation - 16;
            _menuItemStates[other].outlineSaturation -= 16;
            if (frame == 7) {
                _settingsPhase = settingsInput;
                haveInput = 0;
                continue;
            }
            ++_settingsFrame;
            break;
        }
        case settingsSlideOut:
            if (frame == 9) {
                _menuItemStates[first].enabled = 0;
                _menuItemStates[second].enabled = 0;
                _menuItemStates[item].outlinePos = 64;
                _settingsPhase = settingsOutline;
                _settingsFrame = 1;
                continue;
            }
            _setMenuItemClut(item, frame * 2, 3, 1);
            _menuItemStates[item].textPos += 4;
            _titleSettingsFadeOption(first);
            _titleSettingsFadeOption(second);
            ++_settingsFrame;
            break;
        case settingsOutline:
            _menuItemStates[item].outlineSaturation = frame * 64;
            ++_settingsFrame;
            if (frame == 3)
                _settingsPhase = settingsDone;
            break;
        case settingsDone:
            return 1;
        }
        _setTitleMenuState();
        _drawTitleMenuBuffer(0);
        _settingsDrawPass = 1;
        vs_main_elapsedTicks();
        return 0;
    }
}

static void _initGameData(void);
static void _setTitleExitFlags(int arg0);

static int _nop(void) { return 0; }

static void _initEnvironment(void)
{
    int vibrationOn = vs_main_settings.vibrationOn;
    int monoSound = vs_main_settings.monoSound;
    memset(&vs_main_settings, 0, sizeof vs_main_settings);
    vs_main_settings.menuFlags = 0x2D8;
    vs_main_settings.information = 1;
    vs_main_settings.simpleMap = 3;
    vs_main_settings.containerEmpty = 1;
#ifdef ROOD_PC
    pc_resident_new_game();
#endif
    vs_main_settings.abilityTimingDisplay = 1;
    vs_main_settings.cursorMemory = 1;
    if (vs_main_titleScreenCount != 0) {
        vs_main_settings.monoSound = monoSound != 0;
        vs_main_settings.vibrationOn = vibrationOn != 0;
    }
}

static void _finishEnvironment(void)
{
    if (vs_main_titleScreenCount == 0)
        vs_main_settings.vibrationOn = 1;
    vs_main_setMonoSound(vs_main_settings.monoSound);
    vs_sound_setCdVol(0x7F);
    memset(&vs_main_inventoryIndices, 0, sizeof vs_main_inventoryIndices);
    vs_main_stateFlags.difficulty = 1;
    vs_main_stateFlags.puzzleMode = 1;
}

enum titleFadePhase {
    titleFadeDisplay, titleFadeCopyright, titleFadeCapture, titleFadeItems,
    titleFadeDraw, titleFadeDrawSecond, titleFadeSync
};
static enum titleFadePhase _titleFadePhase;
static void* _titleFadeMenuData;
static int _titleFadeFields;
static int _titleFadeBlend;
static int _titleFadeWarmup;

static void _waitTitleFade(int fields)
{
    vs_main_elapsedTicks();
    _titleFadeFields = fields;
}

/* Copyright uploads follow two fields. Menu images are uploaded before their
 * four fields. Each menu draw still spans the same two buffers. */
static int _stepMenuFadeIn(int menuItem)
{
    RECT rect;

    for (;;) {
        if (_titleFadeFields > 0) {
            --_titleFadeFields;
            return 0;
        }
        switch (_titleFadePhase) {
        case titleFadeDisplay:
            vs_main_setDisplayOn(1);
            _titleFadeMenuData = _initMenu(menuItem);
            _titleFadeBlend = 32;
            _prepareMenuCopyright(_titleFadeMenuData, _titleFadeBlend);
            _titleFadePhase = titleFadeCopyright;
            _waitTitleFade(2);
            break;
        case titleFadeCopyright:
            vs_main_processPadState();
            _uploadMenuCopyright(_titleFadeMenuData);
            _titleFadeBlend -= 2;
            if (_titleFadeBlend >= 0) {
                _prepareMenuCopyright(_titleFadeMenuData, _titleFadeBlend);
                _waitTitleFade(2);
            } else {
                _titleFadePhase = titleFadeCapture;
                _waitTitleFade(1);
            }
            break;
        case titleFadeCapture:
            setRECT(&rect, 688, 256, 160, 128);
            pc_frame_read(&rect, _titleFadeMenuData);
            _titleFadeBlend = 32;
            _titleFadeWarmup = 0;
            _titleFadePhase = titleFadeItems;
            _waitTitleFade(1);
            break;
        case titleFadeItems:
            _fadeInMenu(_titleFadeMenuData, _titleFadeBlend);
            _titleFadePhase = titleFadeDraw;
            _waitTitleFade(4);
            break;
        case titleFadeDraw:
            if (_titleFadeMenuData)
                vs_main_processPadState();
            _setTitleMenuState();
            _drawTitleMenuBuffer(0);
            _titleFadePhase = titleFadeDrawSecond;
            _waitTitleFade(1);
            break;
        case titleFadeDrawSecond:
            vs_main_setVibrateParams();
            _drawTitleMenuBuffer(1);
            _stopMovieIfComplete();
            if (!_titleFadeMenuData) {
                _titleFadePhase = titleFadeSync;
                _waitTitleFade(1);
            } else if ((_titleFadeBlend -= 4) >= 0) {
                _titleFadePhase = titleFadeItems;
            } else {
                _freeHeap(_titleFadeMenuData);
                _titleFadeMenuData = NULL;
                _titleFadePhase = titleFadeDraw;
            }
            break;
        case titleFadeSync:
            vs_main_processPadState();
            if (++_titleFadeWarmup == 8)
                return 1;
            _titleFadePhase = titleFadeDraw;
            break;
        }
    }
}

enum titlePhase {
    titleEnter,
    titleCardSave,
    titleCardProbe,
    titleCardLoad,
    titleLogos,
    titleBeginIntro,
    titleMovieDelay,
    titleMovieStep,
    titleMenu,
    titleMenuPoll,
    titleSettings,
    titleMenuSecondBuffer,
    titleMenuScrollSecondBuffer,
    titleMenuScrollPoll,
    titleFadeOut
};
static enum titlePhase _titlePhase;
static int _titleMovieDelay;
static int _titleMenuItem;
static int _titleMenuScrollDraws;
static int _titleSelectedOption;
static int _titleFadeOutDraws;

void vs_title_begin(void)
{
    _titlePhase = titleEnter;
}

int vs_title_exec(int* result)
{
    static int buttonsLastPressed;
    static int introMovieLastPlayed;

    int i;
    int menuItem = _titleMenuItem;
    int selectedOption;

titleStep:
    switch (_titlePhase) {
    case titleEnter:
        if (vs_main_saveGameClearData != 0) {
            vs_main_saveGameClearData = 0;
            vs_main_titleScreenCount = 0;
            _beginGameSaveScreen();
            _titlePhase = titleCardSave;
            goto titleStep;
        }
        goto titleInitialize;
    case titleCardSave:
        if (!_stepGameSaveScreen())
            return 0;
titleInitialize:
        _initGameData();
        _initEnvironment();
        _titleLogoPhase = logoBegin;
        _titlePhase = titleLogos;
        /* fall through */
    case titleLogos:
        if (vs_main_titleScreenCount == 0 && !_stepTitleLogos())
            return 0;
        _finishEnvironment();
        _introMoviePlaying = 0;
        ++vs_main_titleScreenCount;
        _beginSaveFileProbe();
        _titlePhase = titleCardProbe;
        /* fall through */
    case titleCardProbe:
        if (!_stepSaveFileProbe(&menuItem))
            return 0;
        _titleMenuItem = menuItem;
#ifdef ROOD_PC
        { /* spike: the standalone studio starts a New Game with no title (studio.cpp) */
            extern int pc_studio_boot_skip_title(void) __attribute__((weak));
            if (pc_studio_boot_skip_title && pc_studio_boot_skip_title()) {
                _setTitleExitFlags(menuItemNewGame);
                *result = menuItemNewGame;
                return 1;
            }
        }
#endif
        /* fall through */
    case titleBeginIntro:
        for (i = 7; i >= 0; --i) {
            _menuItemStates[i].enabled = 0;
        }
        _copyTitleBgData();
#ifdef ROOD_PC_BOOT_DIAGNOSTIC
        {
            extern int pc_skip_movies;
            extern void pc_log(const char*);
            if (pc_skip_movies) {
                pc_log("intro movie explicitly disabled for diagnostic");
                _introMoviePlaying = 0;
                goto titleMenuReady;
            }
        }
#endif
        vs_main_elapsedTicks();
        _titleMovieDelay = 3;
        _titlePhase = titleMovieDelay;
        /* fall through */
    case titleMovieDelay:
        if (_titleMovieDelay-- > 0)
            return 0;
        pc_movie_start(VS_TITLE_STR_ASSET);
        _titlePhase = titleMovieStep;
        return 0;
    case titleMovieStep:
        if (!_stepIntroMovie())
            return 0;
        break;
    case titleMenu:
        goto titleFadeInStep;
    case titleMenuPoll:
        goto titleMenuPollStep;
    case titleSettings:
        goto titleSettingsStep;
    case titleMenuSecondBuffer:
        goto titleMenuSecondStep;
    case titleMenuScrollSecondBuffer:
        goto titleMenuScrollSecondStep;
    case titleMenuScrollPoll:
        goto titleMenuScrollPollStep;
    case titleFadeOut:
        goto titleFadeOutStep;
    case titleCardLoad:
        goto titleCardLoadStep;
    }

#ifdef ROOD_PC_BOOT_DIAGNOSTIC
titleMenuReady:
#endif
    _initTitleScreen();
    _titlePhase = titleMenu;
    _titleFadePhase = titleFadeDisplay;
    _waitTitleFade(1);
titleFadeInStep:
    if (!_stepMenuFadeIn(menuItem))
        return 0;
    vs_main_padDisconnectAll();
#ifdef ROOD_PC_BOOT_DIAGNOSTIC
    {
        extern void pc_title_menu_ready(void);
        extern void pc_title_selection(int);
        pc_title_menu_ready();
        pc_title_selection(menuItem); /* the cursor: Continue when a save exists */
    }
#endif
    introMovieLastPlayed = vs_main_frameCount();
    buttonsLastPressed = vs_main_frameCount();

    _titlePhase = titleMenuPoll;
    vs_main_elapsedTicks();
    return 0;

titleMenuPollStep:
    vs_main_processPadState();
    if (_introMoviePlaying != 0) {
        introMovieLastPlayed = vs_main_frameCount();
    }
    if ((vs_main_buttonsState & 0xFFFF) != 0) {
        buttonsLastPressed = vs_main_frameCount();
    }
    if (((vs_main_frameCount() - buttonsLastPressed) > 1000)
        && ((vs_main_frameCount() - introMovieLastPlayed) > 100)) {
        selectedOption = menuItemTimeout;
        goto titleChoice;
    }
    if (vs_main_buttonsState & (PADRright | PADstart)) {
        if (menuItem < menuItemVibration) {
            selectedOption = menuItem == menuItemNewGame ? _nop() : menuItemContinue;
            goto titleChoice;
        }
        _playMenuSelectSfx();
        _beginTitleSettings(menuItem);
        _titlePhase = titleSettings;
        goto titleSettingsStep;
    }
    goto titleMenuMovement;

titleSettingsStep:
    if (!_stepTitleSettings())
        return 0;
    buttonsLastPressed = vs_main_frameCount();

titleMenuMovement:
    i = 0;
    if (vs_main_buttonsState & (PADLup | PADLleft)) {
        --i;
    }
    if (vs_main_buttonsState & (PADselect | PADLright | PADLdown)) {
        ++i;
    }
    if (i != 0) {
        menuItem = (menuItem + i) & 3;
#ifdef ROOD_PC_BOOT_DIAGNOSTIC
        {
            extern void pc_title_selection(int);
            pc_title_selection(menuItem);
        }
#endif
        _playMenuChangeSfx();
        if (i == 1) {
            _setMenuItemFadeIn((menuItem + 1) & 3, 0x80);
            for (i = 0; i < 4; ++i) {
                _menuItemStates[i].state = menuItemStateUpper;
                _menuItemStates[i].targetPos = _menuItemStates[i].textPos - 32;
            }
        } else {
            _setMenuItemFadeIn((menuItem - 1) & 3, 0);
            for (i = 0; i < 4; ++i) {
                _menuItemStates[i].state = menuItemStateLower;
                _menuItemStates[i].targetPos = _menuItemStates[i].textPos + 32;
            }
        }
        _titleMenuItem = menuItem;
        _titleMenuScrollDraws = 10;
        goto titleMenuScrollFirstStep;
    }

titleMenuFirstStep:
    _setTitleMenuState();
    _drawTitleMenuBuffer(0);
    _titlePhase = titleMenuSecondBuffer;
    vs_main_elapsedTicks();
    return 0;

titleMenuSecondStep:
    vs_main_setVibrateParams();
    _drawTitleMenuBuffer(1);
    _stopMovieIfComplete();
    _titlePhase = titleMenuPoll;
    vs_main_elapsedTicks();
    return 0;

titleMenuScrollFirstStep:
    _setTitleMenuState();
    _drawTitleMenuBuffer(0);
    _titlePhase = titleMenuScrollSecondBuffer;
    vs_main_elapsedTicks();
    return 0;

titleMenuScrollSecondStep:
    vs_main_setVibrateParams();
    _drawTitleMenuBuffer(1);
    _stopMovieIfComplete();
    _titlePhase = titleMenuScrollPoll;
    vs_main_elapsedTicks();
    return 0;

titleMenuScrollPollStep:
    vs_main_processPadState();
    if (--_titleMenuScrollDraws > 0)
        goto titleMenuScrollFirstStep;
    goto titleMenuFirstStep;

titleChoice:
    if (selectedOption >= menuItemNewGame) {
        if (_introMoviePlaying != 0) {
            _stopIntroMovie();
        }
        if (selectedOption == menuItemContinue) {
            _playMenuSelectSfx();
        } else {
            _playNewGameSfx();
            _setTitleExitFlags(selectedOption);
        }
    }

    if (selectedOption == menuItemTimeout) {
        selectedOption = 4 - (vs_main_titleScreenCount & 1);
        _setTitleExitFlags(selectedOption);
    }
    _titleMenuItem = menuItem;
    _titleSelectedOption = selectedOption;
    _titleFadeOutDraws = 64;
    _titlePhase = titleFadeOut;
    vs_main_elapsedTicks();
    return 0;
titleFadeOutStep:
    if (_titleFadeOutDraws > 0) {
        --_titleFadeOutDraws;
        vs_main_processPadState();
        int first = vs_now_begin();
        vs_now_tile(vs_getTpage(320, 0, direct16Bit, semiTransparencySubtract, ditheringOff), 1,
            vs_getRGB0(primTileSemiTrans, 8, 8, 8), vs_getXY(0, 0), vs_getWH(640, 480));
        vs_now_end(first);
        vs_main_setVibrateParams();
        vs_main_elapsedTicks();
        return 0;
    }
    vs_main_setDisplayOn(0);
    selectedOption = _titleSelectedOption;
    if (selectedOption == menuItemContinue) {
        _beginGameLoadScreen();
        _titlePhase = titleCardLoad;
        goto titleCardLoadStep;
    }
    goto titleDone;

titleCardLoadStep:
    if (!_stepGameLoadScreen(&selectedOption))
        return 0;
    if (selectedOption == menuItemContinue)
        _setTitleExitFlags(menuItemContinue);

titleDone:
    if (selectedOption < menuItemNewGame) {
        _titleMenuItem = menuItem;
        _titlePhase = titleBeginIntro;
        goto titleStep;
    }
    *result = selectedOption;
    return 1;
}

static void _initScreen(int w, int h, int distance, int r, int g, int b)
{
    RECT rect = (RECT) { 0, 0, 1024, 512 };
    vs_main_setDisplayOn(0);
    vs_gte_set_projection_origin(w / 2, h / 2);
    vs_gte_set_projection_distance(distance);
    vs_main_setFrames(w, h, 1, r, g, b);
    pc_surface_clear(&rect, 0, 0, 0);
    vs_main_showFrame(vs_main_frameBuf);
}

static int _renderScreen(u_long* ot)
{
    int _[2] __attribute__((unused));
    int vsync;

    vs_main_frameBuf = vs_main_frameBuf == 0;
    vsync = vs_main_gametimeUpdate(0);
    vs_main_showFrame(vs_main_frameBuf);
    pc_frame_table_draw(ot);
    return vsync;
}

static void _initGameData(void)
{
    int i;
    int j;
    char* v0;

    _initScreen(640, 240, 512, 0, 0, 0);
    i = 0x43F;
    v0 = ((char*)&vs_main_stateFlags) + i;
    do {
        *v0-- = 0;
    } while (--i >= 0);

    vs_main_memcpy(vs_main_actionsLearned, actionsLearned, sizeof actionsLearned);
    vs_main_bzero(&vs_main_mapStatus, sizeof vs_main_mapStatus);
    vs_main_bzero(&vs_main_gametime, sizeof vs_main_gametime);
    vs_main_bzero(&vs_main_scoredata, sizeof vs_main_scoredata);
    vs_state_currentRoomStateSlot = 0;
    vs_main_bzero(vs_state_recentRoomEnemyStates, sizeof vs_state_recentRoomEnemyStates);
    vs_main_bzero(&vs_main_artsStatus, sizeof vs_main_artsStatus);

    for (i = 0; i < 8; ++i) {
        for (j = 0; j < 3; ++j) {
            vs_main_scoredata.bossTimeTrialScores[i][j].time = -8388608; // int24_min
            vs_main_scoredata.bossTimeTrialScores[i][j].round = 0;
            vs_main_scoredata.bossTimeTrialScores[i][j].difficulty = 0;
        }
    }

    for (i = 0; i < 1; ++i) {
        vs_main_bzero((char*)&vs_state_ashleySnapshot + i * sizeof vs_state_ashleySnapshot, 0x50);
    }

    vs_main_bzero(&vs_state_savedEntryDoor, sizeof vs_state_savedEntryDoor);
#ifdef VS_BIG_INVENTORY
    vs_inventory_newGame(&vs_main_inventory, (vs_main_savedInventory_t*)vs_title_newGameInventoryTemplate);
#else
    vs_main_memcpy(&vs_main_inventory, vs_title_newGameInventoryTemplate, sizeof vs_main_inventory);
#endif

    vs_gametime_tickspeed = 2;
    vs_state_savedEntryDoor.entryTileX = 4;
    vs_state_savedEntryDoor.entryWord.entry.entryTileZ = 2;
    vs_state_savedEntryDoor.tileLocation.entrySurface = 0;
    vs_state_savedEntryDoor.entryFacing = 2;
}

static void _setTitleExitFlags(int cause)
{
#ifdef ROOD_PC_BOOT_DIAGNOSTIC
    extern void pc_title_start(int);
    pc_title_start(cause);
#endif

    switch (cause) {
    case 0: // New Game
        vs_main_stateFlags.opaqueC = 0;
        vs_main_stateFlags.opaqueD = 0;
        vs_state_savedEntryDoor.zndId = 1;
        vs_state_savedEntryDoor.mpdId = 0;
        return;
    case 3: // Timeout cutscene1
        vs_main_stateFlags.opaqueC = 0;
        vs_main_stateFlags.opaqueD = 1;
        vs_main_stateFlags.opaqueE = 1;
        vs_state_savedEntryDoor.zndId = 20;
        vs_state_savedEntryDoor.mpdId = 0;
        return;
    case 4: // Timeout cutscene2
        vs_main_stateFlags.opaqueC = 0;
        vs_main_stateFlags.opaqueD = 1;
        vs_main_stateFlags.opaqueE = 1;
        vs_state_savedEntryDoor.zndId = 2;
        vs_state_savedEntryDoor.mpdId = 1;
        return;
    case 1: // Continue
        vs_main_stateFlags.opaqueC = 0;
        vs_main_stateFlags.opaqueD = 0;
        return;
    default:
        vs_main_stateFlags.opaqueC = 0;
        vs_main_stateFlags.opaqueD = 0;
        return;
    }
}
