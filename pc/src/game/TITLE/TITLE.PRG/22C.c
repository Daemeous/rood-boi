#include "pc/src/gte_value_core.h"
#include "pc/src/game/immediateItem.h"
#include "pc/src/hud/ui_damage.h"
#include "pc/src/snapshot.h"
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
#include "pc/src/save_picture.h"
#include "pc/src/game_save_live.h"
#ifdef VS_BIG_INVENTORY
#include "pc/src/bigbag.h"
#endif
#include <libds.h>
#include "pc/src/pad_input.h"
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


static u_int _keystreamBits(int value)
{
    static u_int _keystreamState = 0x19660D;
    u_int seed = _keystreamState;

    _keystreamState = seed * 0x19660D;
    return seed >> (32 - value);
}

/* The whole of a new w x h image named `name` (pc/src/images.h), from `words`. */
static void _titleImage(const char* name, void* words, int w, int h) { pc_image_write(pc_image_create(name, w, h), 0, 0, w, h, words); }
/* The title's copies of the interface (its file menu: the save screen and its card): title.ui_page0's page word (the icons, digits and
 * words) with the blend mode, and the palette word of a CLUT in title.font0's last rows (`x` its first colour). */
static u_short _titleIconsPage(int blend) { return pc_image_page_word(pc_image_named("title.ui_page0"), blend); }
static u_short _titleFontClut(int x) { return pc_image_palette_word(pc_image_named("title.font0"), x, 223); }
/* A sprite's texel (u, v) in its page and its CLUT, the one the image `palette` holds at (x, y), as a draw takes them (vs_getUV0Clut). */
static int _titleUVClut(int u, int v, const char* palette, int x, int y) { return (u | (v << 8)) | (pc_image_palette_word(pc_image_named(palette), x, y) << 16); }
/* The page word of the image `name` at its word column `x` and row `y`, with its texel size and blend mode (the sprite's u, v there: *u, *v). */
static u_short _titlePage(const char* name, int x, int y, int depth, int blend, int* u, int* v)
{
    return pc_image_page_word_as(pc_image_named(name), x, y, depth, blend, u, v);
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
    unsigned char zone, room; /* a room save's (saveLocation PC_SAVE_LOCATION_ROOM) */
    char reserved46[0x1A];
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
    static const u_short vs_save_memoryCardSaveTitleTemplate[] = { 0x7582, 0x6082, 0x6682, 0x7182, 0x6082, 0x6D82,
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
    if (!vs_main_settings.key) { /* the player's first save of the journey */
        u_int id = _keystreamBits(0x20);
        if (!vs_main_settings.slotState) /* (an autosave before it gave one: the number is drawn all the same) */
            vs_main_settings.slotState = id < 3 ? 0x17385CA9 : id;
    }
    vs_main_settings.key = _keystreamBits(0x20);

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
    vs_main_settings.currentGameSaveCount = 0;
    pc_game_save_capture_live(save, 0x30, 0);

    _rMemcpy(save->cardArt.titleGlyphs, vs_save_memoryCardSaveTitleTemplate, sizeof save->cardArt.titleGlyphs);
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
#ifdef ROOD_PC
/* The beat after the select sound before a chosen file is read or written (main.c pc_file_cue_hold): the card's
 * access time stood there on the PS1. */
static unsigned _pcFileCue[3];
#endif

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
        _nativePendingSave.picture.present = pc_save_picture_commit(0, slot, file, &width, &height); /* (the title takes no picture) */
        _nativePendingSave.picture.width = width;
        _nativePendingSave.picture.height = height;
    }
    if (pc_native_save_write(slot, file, &_nativePendingSave, _nativePendingStorage)) {
        pc_save_picture_revert(); /* nothing changes on disk when the save fails */
        return -1;
    }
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
    static vs_main_DiscRead cdQueueSlot;

    if (init != 0) {
        _spmcimg = VS_HEAP_BYTES(spmcimg_file, VS_SPMCIMG_BIN_SIZE);
        _mcData = (mcdata_t*)(_spmcimg + VS_SPMCIMG_FILE_MENU_OFFSET);
        _textTable = _mcData->textTable;
        _saveFileInfo = _pcFiles;
        cdQueueSlot = vs_main_allocateAssetSlot(VS_SPMCIMG_BIN_ASSET, VS_SPMCIMG_BIN_SIZE);
        vs_main_cdEnqueue(cdQueueSlot, _spmcimg);
        state = none;
        return 0;
    }

    switch (state) {
    case none: /* (the picture is in: a read is in when it is queued) */
        vs_main_freeCdQueueSlot(cdQueueSlot);
        _titleImage("title.card_sheet", _spmcimg, 224, 256);
        state = queueReady;
        return 0;
    case queueReady:
        // the data and its text (MCMAN.BIN) after it: main.c reads each from its own file
        cdQueueSlot = vs_main_allocateAssetSlot(VS_MCDATA_BIN_ASSET, VS_MCDATA_BIN_SIZE + VS_MCMAN_BIN_SIZE);
        vs_main_cdEnqueue(cdQueueSlot, _mcData);
        state = enqueued;
        /* (the files are in: a read is in when it is queued) */
        vs_main_freeCdQueueSlot(cdQueueSlot);
        vs_main_enableReset(0);
        return 1;
    default: /* (enqueued: done, the read freed) */
        return 0;
    }
}

static void _shutdownMemcard(void)
{
    vs_main_enableReset(1);
    vs_main_freeHeap(_spmcimg);
    pc_image_free_named("title.card_sheet"); /* (the title runs no page retirements: its sheet goes with its data) */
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
    unsigned char slotId;
    char outertextBlendFactor;
    char innertextBlendFactor;
    char selected;
    char slotUnavailable;
    char saveLocation;
    char picture; /* 1 + the row picture cell the panel draws instead of the place's own, 0 none */
    short targetPosition;
    short reservedA;
    short x;
    short y;
    short w;
    short h;
    char text[32];
} fileMenuElements_t;
static int _pcBindCell(int j, fileMenuElements_t* element);

static fileMenuElements_t _fileMenuElements[10];
static char _2[8] __attribute__((unused));

/* `art`: the logo's PC_UI_ART_* (ui_damage.h), its level published for the present pass (the logo fades by its colour), or 0. */
static void _drawSprtWithFade(int xy, int uvClut, int wh, int tpage, int art)
{
    int first = vs_now_begin();
    int brightness = 0x80 - (tpage >> 16);
    vs_now_sprite(tpage & 0x9FF, 0, brightness * 0x010101, xy, uvClut, wh);
#ifdef ROOD_PC
    if (art)
        pc_frame_screen_art(first, pc_frame_count(), art, brightness, 0, 1); /* (from the black screen before it) */
#endif
    vs_now_end(first);
}

static void _drawSprt(int xy, int uvClut, int wh, int tpage)
{
    _drawSprtWithFade(xy, uvClut, wh, tpage, 0);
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
        _titleIconsPage(semiTransparencyHalf));
}

static void _drawInteger(int xy, u_int value, u_int placeDivisor)
{
    do {
        _drawSprt(xy, vs_getUV0Clut(((value / placeDivisor) * 6), 0, 832, 223),
            vs_getWH(6, 10), _titleIconsPage(0));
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
            (((currentValue / placeDivisor) << 3) + 64) | (_titleFontClut(0) << 16),
            vs_getWH(7, 12), _titleIconsPage(0));
        currentValue = currentValue % placeDivisor;
        placeDivisor /= 10;
        xy += 6;
    } while (placeDivisor != 0);
    _drawSaveInfoUI(xy + 1, vs_uiids_dot);
    _drawInteger(xy + 6, maxValue, _digitDivisors[maxValueDigits]);
}

static int _selectCursorXy;
static char* _memoryCardMessage;
PC_SNAPSHOT_POINTERS(_memoryCardMessage, 1);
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
            pc_image palette = pc_image_create("title.card_palette", 256, 1), location_palette = pc_image_create("title.location_palette", 256, 1);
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
                _printString((char*)pc_save_auto_text(_pcFileNo[var2], (unsigned char[PC_SAVE_AUTO_TEXT]) { 0 }), element->x + PC_SAVE_AUTO_TEXT_X, element->y - 2, 0);
            } else {
                _drawSaveInfoUI((element->x - 22) | y, vs_uiids_number);
                _drawInteger((element->x - 9) | y, _pcFileNo[var2], 0xAU);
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
                _printString(_saveLocationText(saveInfo, (unsigned char[PC_SAVE_ROOM_TEXT]) { 0 }), element->x + 6, element->y + 4, 0);
                if (element->saveLocation != PC_SAVE_LOCATION_ROOM) { /* (a room's name can reach over the column) */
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
                        _titleIconsPage(semiTransparencyHalf));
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
    record.edge = pc_classic_edge_code(layer);
    memcpy(record.palette, "title.card_palette", sizeof "title.card_palette");
    memcpy(record.location_palette, "title.location_palette", sizeof "title.location_palette");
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
    _pcScreen(1);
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
    _pcScreen(0);
}
#endif

/* Rows [y, y + h) of the save screen's background (title.save_menu_bg), its two pages side by side. */
static void _drawSaveMenuBg(int y, int h)
{
    int u, v;
    u_short right = _titlePage("title.save_menu_bg", 128, y, clut8Bit, semiTransparencyHalf, &u, &v);
    _drawSprt(vs_getXY(256, y), _titleUVClut(u, v, "title.save_menu_palette", 0, 0), vs_getWH(64, h), right);
    u_short left = _titlePage("title.save_menu_bg", 0, y, clut8Bit, semiTransparencyHalf, &u, &v);
    _drawSprt(vs_getXY(0, y), _titleUVClut(u, v, "title.save_menu_palette", 0, 0), vs_getWH(256, h), left);
}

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
    _drawSaveMenuBg(176, 64);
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
                    | _titleIconsPage(semiTransparencyHalf)));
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
    if (_memoryCardMessage != NULL) {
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
    _drawSaveMenuBg(0, 176);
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
    return pc_save_picture_bind(j, key, inUse ? _pcSlots[row] : -1, _pcFileNo[row], 0); /* (the title takes no picture: its NEW row has none) */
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
                    vs_main_playSfxDefault(0x7E, VS_SFX_INVALID);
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
                _fileProgressCounter = 0;
                _rMemcpy(&vs_main_settings, &settingsBackup, sizeof vs_main_settings);
                
                _memoryCardMessage = _saveFileInfo[saveId].summary.base.slotState == slotStateAvailable
                    ? (char*)(_textTable + VS_MCMAN_BIN_OFFSET_saveFailed)
                    : pc_save_overwrite_failed_text(_pcLines[2]);
            } else {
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
        noFiles = 9,
    };

    static char state;
    static char _[3] __attribute__((unused));

    
    fileMenuElements_t* element;
    int currentSave;
    int val;

    if (initState != 0) {
        _containerDataEmpty = 0;
        _isSaving = 1;
        state = (initState - 1) * 3;
        element = _initFileMenuElement(0, vs_getXY(320, 34), vs_getWH(140, 12),
            (char*)(_textTable + VS_MCMAN_BIN_OFFSET_save));
        element->state = fileMenuElementStateAnimateX;
        element->targetPosition = 180;
        element->innertextBlendFactor = 8;
        element->selected = 1;
        _memoryCardMessage = 0;
        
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
        state = returnNoSave;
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
        val = _promptConfirm(0);
        if (val != 0) {
            if (val < 0) {
                _fileMenuElements[0].state = fileMenuElementStateAnimateX;
                _fileMenuElements[0].targetPosition = 320;
                state = returnNoSave;
                break;
            }
            _containerDataEmpty = 1;
            memset(&_nativeLoadedSave.container, 0, sizeof _nativeLoadedSave.container);
            state = startFiles;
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
    vs_main_setDisplay(PC_FRAME_SAVE_1, &(RECT) { 0, 0, 320, 240 }, 224, 0);
    vs_main_setDrawArea(PC_FRAME_SAVE_0, &(RECT) { 0, 0, 320, 240 }, 10, 0, 0, 0, 0);
    setRECT(&rect, 0, 0, 640, 240);
    pc_surface_clear(&rect, 0, 0, 0);
    vs_main_setDisplayOn(1);
}

static void _saveScreenSwapBuf(void)
{
    _frameBuf = (1 - _frameBuf);
    vs_main_setDisplay(_frameBuf ? PC_FRAME_SAVE_0 : PC_FRAME_SAVE_1, &(RECT) { 0, 0, 320, 240 }, 224, 0);
    vs_main_setDrawArea(_frameBuf ? PC_FRAME_SAVE_1 : PC_FRAME_SAVE_0, &(RECT) { 0, 0, 320, 240 }, 10, 0, 0, 0, 0);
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
    _titleImage("title.ui_page0", &_uiTable.page0, 64, 224);
    _titleImage("title.ui_page1", &_uiTable.page1, 64, 256);
    _titleImage("title.font0", &_fontTable[0], 64, 224);
    _titleImage("title.font1", &_fontTable[1], 64, 224);
    _titleImage("title.debug_font", _debugFont, 64, 158);
    _titleImage("title.save_menu_palette", &_saveMenuBg_clut.clut, 256, 1);
    { /* The save screen's background: 320 x 240 texels at 8 bits, its picture in the middle 96 words, black either side. */
        static const u_short black[32 * 240];
        pc_image image = pc_image_create("title.save_menu_bg", 160, 240);
        pc_image_write(image, 0, 0, 32, 240, black);
        pc_image_write(image, 32, 0, 96, 240, &_saveMenuBg_clut.data);
        pc_image_write(image, 128, 0, 32, 240, black);
    }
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

static void _beginSaveFileProbe(void)
{
    _initMemcard(1);
    _waitCardField(1);
}

static int _stepSaveFileProbe(int* present)
{
    unsigned char slots[PC_LIST_MAX], files[PC_LIST_MAX];
    pc_game_save preview;
    int count, i;

    if (!_cardFieldReady())
        return 0;
    if (_initMemcard(0) == 0) {
        _waitCardField(1);
        --_titleCardFields;
        return 0;
    }
    pc_save_card_probe(0);
    pc_save_card_probe(1);
    *present = 0;
    count = pc_native_save_list(slots, files, PC_LIST_MAX);
    for (i = 0; i < count && !*present; ++i) {
        *present = pc_native_save_read(slots[i], files[i], &preview) == PC_NATIVE_SAVE_OK;
    }
    _shutdownMemcard();
    return 1;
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
        if (vs_main_buttonsPressed.all & PAD_CROSS) {
            vs_main_playSfxDefault(0x7E, VS_SFX_INVALID);
        }
        if (vs_main_buttonsPressed.all & PAD_CIRCLE) {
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
        if (vs_main_buttonRepeat & (PAD_UP | PAD_DOWN)) {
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
        pc_frames_page(_frameBuf ? PC_FRAME_SAVE_0 : PC_FRAME_SAVE_1, 256, 0, semiTransparencySubtract));
    _drawSprt(0, 0, vs_getWH(256, 224),
        pc_frames_page(_frameBuf ? PC_FRAME_SAVE_0 : PC_FRAME_SAVE_1, 0, 0, semiTransparencySubtract));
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
    vs_main_setDisplay((frame & 1) ? PC_FRAME_LOGO_1 : PC_FRAME_LOGO_0, &(RECT) { 0, 0, 320, 240 }, 224, 0);
    vs_main_setDrawArea((frame & 1) ? PC_FRAME_LOGO_0 : PC_FRAME_LOGO_1, &(RECT) { 0, 0, 320, 240 }, 10, 0, 0, 0, 0);
}

/* The logos' images given up once they are shown (the title runs no page retirements). */
static void _freeTitleLogos(void)
{
    pc_image_free_named("title.publisher_logo");
    pc_image_free_named("title.publisher_logo_palette");
    pc_image_free_named("title.developer_logo");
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
        _titleImage("title.publisher_logo_palette", publisher_clut, 16, 1);
        _titleImage("title.publisher_logo", publisher_clut + 32, 256 / 4, 48);
        vs_main_setDisplay(PC_FRAME_LOGO_1, &(RECT) { 0, 0, 320, 240 }, 224, 0);
        vs_main_setDrawArea(PC_FRAME_LOGO_0, &(RECT) { 0, 0, 320, 240 }, 10, 0, 0, 0, 0);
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
                _freeTitleLogos();
                return 1;
            }

            /* Both publisher buffers must be cleared before drawing the smaller logo. */
            for (int i = 0; i < 2; ++i)
                pc_vram_rect(32, i * 256 + 88, 256, 48, 0, 0, 0);
            _titleImage("title.developer_logo", developer, 128 / 4, 14);
            _titleLogoPhase = logoDeveloper;
            _titleLogoFrame = 0;
        }

        int fade = 0;
        if (_titleLogoFrame < 32)
            fade = (31 - _titleLogoFrame) * 4;
        else if (_titleLogoFrame > 331)
            fade = (_titleLogoFrame - 331) * 4;

        int u, v;
        if (_titleLogoPhase == logoPublisher) {
            u_short page = _titlePage("title.publisher_logo", 0, 0, clut4Bit, semiTransparencyHalf, &u, &v);
            _drawSprtWithFade(vs_getXY(32, 88), _titleUVClut(u, v, "title.publisher_logo_palette", 0, 0), vs_getWH(256, 48),
                (fade << 16) | page, PC_UI_ART_PUBLISHER_LOGO);
        } else {
            if (_titleLogoFrame >= 32 && _titleLogoFrame <= 331 && (vs_main_buttonsState & PAD_ALL) != 0)
                _titleLogoFrame = 331;
            u_short page = _titlePage("title.developer_logo", 0, 0, clut4Bit, semiTransparencyHalf, &u, &v);
            /* (its CLUT is its last row) */
            _drawSprtWithFade(vs_getXY(96, 104), _titleUVClut(u, v, "title.developer_logo", 0, 13), vs_getWH(128, 13),
                (fade << 16) | page, PC_UI_ART_DEVELOPER_LOGO);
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
        PAD_CIRCLE | PAD_START)) {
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
/* Each label's text palette as the game last uploaded it (_setMenuItemClut), published with the label's pose. */
static u_short _titleMenuClut[10][16];
/* The labels' poses of the game frame drawn last and of the one before it, and when that frame's first field was drawn (vsyncs) and how long after
 * the frame before's (publish_title_menu): kept whatever the settings, so the game's memory is the same with the present pass on or off. */
static pc_ui_title_pose _titleMenuShown[PC_UI_TITLE_LABELS], _titleMenuBefore[PC_UI_TITLE_LABELS];
static int _titleMenuFrameVsync, _titleMenuPeriod;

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

/* What the menu's erase patch is made of (_initMenu, _prepareMenuPatch), kept from the title's pictures as they are loaded: the backdrop's
 * texels under the menu (160 x 128 words from (208, 256) of title.background) and the disc's darker panel under it (the two 160 x 64 halves
 * from (192, 0) and (352, 0) of title.outlines_menu_bg). The title draws those pictures; it does not read them back. */
static u_short _titleBackdropPatch[160 * 128];
static u_short _titleDiscPanel[160 * 128];

static void _copyTitleBgData(void)
{
    RECT rect;
    int j;
    u_int pixelCounts;
    u_int i;
    u_long* data;
    u_long* p;

    i = 0;
    data = VS_HEAP_BYTES(vram_backup, 544 * (512 + 64) * sizeof(u_short));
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
    pc_surface_upload(&rect, data, PC_UPLOAD_SCREEN_PICTURE, PC_IMAGE_PICTURE, "title.background");
#else
    pc_texture_upload(&rect, data, "title.background");
#endif
    setRECT(&rect, 0, 448, 544, 64);
    pc_texture_upload(&rect, data + 0x22000, "title.outlines_menu_bg"); // Outlines and menu BG
    {
        const u_short* picture = (const u_short*)data;
        const u_short* outlines = (const u_short*)(data + 0x22000);
        for (i = 0; i < 128; ++i)
            memcpy(&_titleBackdropPatch[i * 160], &picture[(256 + i) * 544 + 208], 160 * sizeof(u_short));
        for (i = 0; i < 64; ++i) {
            memcpy(&_titleDiscPanel[i * 160], &outlines[i * 544 + 192], 160 * sizeof(u_short));
            memcpy(&_titleDiscPanel[(64 + i) * 160], &outlines[i * 544 + 352], 160 * sizeof(u_short));
        }
    }

    for (i = 0; i < 8; ++i) {
        setRECT(&rect, 480, i + 384, 16, 1);
        pc_palette_upload(&rect, _menuItemTextClut, "title.menu_text_palette");
    }
    for (i = 0; i < 10; ++i)
        memcpy(_titleMenuClut[i], _menuItemTextClut[0], sizeof _titleMenuClut[i]);
    setRECT(&rect, 480, 394, 16, 1);
    pc_palette_upload(&rect, _menuItemTextClut[2], "title.menu_text_palette");
    vs_main_freeHeap(data);
}

enum { titleMenuDrawX = 512, titleMenuDrawY = 0 };

/* (The original waited here for the beam to pass line 248 before changing the display; there is no beam.) */
static void _initTitleScreen(void)
{
    vs_main_setDisplay(PC_FRAME_TITLE_MENU, &(RECT) { 0, 16, 512, 480 }, 224, 1);
    vs_main_setDrawArea(PC_FRAME_TITLE_MENU, NULL, 10, 0, 0, 0, 0);
}

static void* _initMenu(int menuItem)
{
    u_long* p;
    u_long* offset;
    int i;

    for (i = 9; i >= 0; --i) {
        _menuItemStates[i].enabled = 0;
    }
    memset(_titleMenuShown, 0, sizeof _titleMenuShown); /* (the menu comes in: its first frame has no pose before it) */

    _setMenuItemFadeIn(menuItem, 64);
    _setMenuItemFadeIn((menuItem + 1) & 3, 96);
    _setMenuItemFadeIn((menuItem + 3) & 3, 32);
    p = VS_HEAP_BYTES(vram_backup, 0x22380);
    offset = p + 160 * 64;
    /* The patch that erases the menu each field is the backdrop's own texels under it (the picture the title loaded at 480,0, shown from row
     * 16), not the original disc's darker panel (0, 448) with its hard edges (a second picture there cut the ring's lines and text off at a rectangle;
     * _prepareMenuPatch lays that panel over it again, feathered, by the setting title_menu_panel, and the fade-in crossfades to it). */
    memcpy(offset, _titleBackdropPatch, sizeof _titleBackdropPatch);
    offset += 160 * 64 / sizeof(u_short);
    pc_frames_capture(PC_FRAME_TITLE_COPYRIGHT, 0, 0, 180, 24, offset + 160 * 64 * 3 / sizeof(u_short));
    return p;
}

static void _freeHeap(void* arg0) { vs_main_freeHeap(arg0); }

extern int pc_title_menu_panel, pc_title_menu_feather; /* project_settings.cpp: title_menu_panel, title_menu_feather */

/* The erase patch (160 x 128: the two sprites' texels) at the two ends of the menu's fade-in, in the heap the menu loaded: the backdrop's own
 * texels (data, as the patch read them) and, with title_menu_panel 1, the original disc's darker panel (0, 448) laid over them, feathered into the
 * backdrop at its edges over title_menu_feather pixels (data + 160 * 128). The copyright's top rows, which the patch covers, are the copyright's own
 * in both. */
static void _prepareMenuPatch(u_short* data)
{
    u_short* backdrop = data;
    u_short* patch = data + 160 * 64 * 2;
    u_short* panel = patch + 160 * 64 * 2;
    int x, y, i;

    for (y = 0; y < 8; ++y)
        for (x = 0; x < 160; ++x)
            patch[(120 + y) * 160 + x] = _menuCopyright[y * 180 + x + 10];
    memcpy(backdrop, patch, 160 * 128 * sizeof *patch);
    if (!pc_title_menu_panel)
        return;
    int feather = pc_title_menu_feather < 0 ? 0 : pc_title_menu_feather > 64 ? 64 : pc_title_menu_feather;
    memcpy(panel, _titleDiscPanel, sizeof _titleDiscPanel);
    for (y = 0; y < 120; ++y) {
        for (x = 0; x < 160; ++x) {
            int edge = x < 159 - x ? x : 159 - x;
            int edgeY = y < 127 - y ? y : 127 - y;
            float t = (float)(edge < edgeY ? edge : edgeY) / (float)(feather ? feather : 1);
            float w = feather == 0 || t >= 1.0f ? 1.0f : t * t * (3.0f - 2.0f * t);
            u_short b = patch[y * 160 + x], q = panel[y * 160 + x];
            u_short out = 0;
            for (i = 0; i < 15; i += 5) {
                int cb = (b >> i) & 31, cq = (q >> i) & 31;
                out |= (u_short)((int)(cb + (cq - cb) * w + 0.5f) << i);
            }
            patch[y * 160 + x] = out;
        }
    }
}

/* The patch at a level of the menu's fade-in into the texture pages the menu's sprites draw it from, opaque (a black texel is the patch's own
 * black): the backdrop at textBlendFactor 32, the panel at 0, as the original crossfades its panel in with the labels (_fadeInMenu) rather than
 * laying it all at once before them (a darker rectangle appeared in one image as the menu began to come in). The panel and the backdrop differ by
 * a level or two of the 5-bit texels over most of it, so the level between them is ordered-dithered: rounded down as the original does, those
 * texels all took the panel's at the first step (two thirds of the darkening in one image); the ends are exact. */
static void _uploadMenuPatch(u_short* data, int textBlendFactor)
{
    static const u_char order[4][4] = { { 0, 16, 4, 20 }, { 24, 8, 28, 12 }, { 6, 22, 2, 18 }, { 30, 14, 26, 10 } };
    RECT rect;
    const u_short* backdrop = data;
    const u_short* patch = data + 160 * 64 * 2;
    u_short* out = data + 160 * 64 * 4;
    int i, c;

    for (i = 0; i < 160 * 128; ++i) {
        const int threshold = order[(i / 160) & 3][(i % 160) & 3] + 1;
        u_short level = 0x8000;
        for (c = 0; c < 15; c += 5) {
            int from = (patch[i] >> c) & 31, to = (backdrop[i] >> c) & 31;
            level |= (u_short)((((from << 5) + (to - from) * textBlendFactor + threshold) >> 5) << c);
        }
        out[i] = level;
    }
    setRECT(&rect, 192, 448, 160, 64);
    pc_texture_upload(&rect, out, "title.menu_patch");
    setRECT(&rect, 352, 448, 160, 64);
    pc_texture_upload(&rect, out + 160 * 64, "title.menu_patch");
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
    u_short* dst = data + 0xF000 + 180 * 24;
#ifdef ROOD_PC
    int at = pc_frames_xy(PC_FRAME_TITLE_COPYRIGHT, 0, 0);
    RECT rect = { at & 0xFFFF, at >> 16, 180, 24 };
    pc_surface_upload(&rect, dst, PC_UPLOAD_SCREEN_IMAGE, PC_IMAGE_PICTURE, "title.copyright");
#else
    RECT rect = { 678, 376, 180, 24 };
    pc_texture_upload(&rect, dst, "title.copyright");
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
    pc_palette_upload(&rect, clut, "title.menu_item_palette");
    memcpy(_titleMenuClut[menuItem], clut, sizeof clut);
}

static void _setTitleMenuState(void)
{
    int i;
    int saturation;
    int textBlendFactor;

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

static pc_ui_title_pose title_pose(int i)
{
    const menuItemState_t* state = &_menuItemStates[i];
    pc_ui_title_pose pose = {
        state->enabled, state->state == menuItemStateSubmenu,
        state->outlinePos, state->outlineSaturation, state->textPos, state->textSaturation,
    };
    memcpy(pose.clut, _titleMenuClut[i], sizeof pose.clut);
    return pose;
}

static void publish_title_menu(int field)
{
    const int vsync = vs_main_frameCount();
    if (field == 0) { /* a new game frame: what was shown is the pose before it */
        const int period = vsync - _titleMenuFrameVsync;
        _titleMenuPeriod = period >= 1 && period <= 8 ? period : 2;
        _titleMenuFrameVsync = vsync;
        memcpy(_titleMenuBefore, _titleMenuShown, sizeof _titleMenuBefore);
        for (int i = 0; i < PC_UI_TITLE_LABELS; ++i)
            _titleMenuShown[i] = title_pose(i);
    }
    pc_ui_record record = {
        .kind = PC_UI_TITLE_MENU,
        .title = {
            .elapsed = vsync - _titleMenuFrameVsync, .period = _titleMenuPeriod,
            .draw_x = titleMenuDrawX, .draw_y = titleMenuDrawY,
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
            .before = _titleMenuBefore[i], .now = _titleMenuShown[i],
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
    publish_title_menu(field);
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
            if (haveInput && (vs_main_buttonsState & (PAD_START | PAD_CIRCLE | PAD_CROSS))) {
                if (vs_main_buttonsState & (PAD_START | PAD_CIRCLE)) {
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
            if (haveInput && (vs_main_buttonsPressed.all & (PAD_UP | PAD_DOWN | PAD_SELECT))) {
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
PC_SNAPSHOT_POINTERS(_titleFadeMenuData, 1);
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
            _prepareMenuPatch(_titleFadeMenuData);
            _titleFadeBlend = 32;
            _titleFadeWarmup = 0;
            _titleFadePhase = titleFadeItems;
            _waitTitleFade(1);
            break;
        case titleFadeItems:
            _uploadMenuPatch(_titleFadeMenuData, _titleFadeBlend);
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

/* The title's placed images given up as it is left, so the game has their pages (the title runs no page retirements). */
static void _freeTitleImages(void)
{
    pc_image_free_named("title.save_menu_bg");
    _freeTitleLogos();
}

void vs_title_begin(void)
{
    _titlePhase = titleEnter;
    pc_image_free_placed(); /* (the title starts with every page its own: what the battle placed, the game left with it) */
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
                _freeTitleImages();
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
    if ((vs_main_buttonsState & PAD_ALL) != 0) {
        buttonsLastPressed = vs_main_frameCount();
    }
    if (((vs_main_frameCount() - buttonsLastPressed) > 1000)
        && ((vs_main_frameCount() - introMovieLastPlayed) > 100)) {
        selectedOption = menuItemTimeout;
        goto titleChoice;
    }
    if (vs_main_buttonsState & (PAD_CIRCLE | PAD_START)) {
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
    if (vs_main_buttonsState & (PAD_UP | PAD_LEFT)) {
        --i;
    }
    if (vs_main_buttonsState & (PAD_SELECT | PAD_RIGHT | PAD_DOWN)) {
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
        pc_screen_fade_step(8, 0);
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
    _freeTitleImages();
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
